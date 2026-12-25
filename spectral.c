/**
 * @file spectral.c
 * @brief FFTW3 root pitch detection, shared PaulStretch spectral shaping,
 *        and the dedicated background worker thread for Layers A & B.
 */

#include "internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/** @brief Estimates dominant root pitch class (0..11) via multi-window FFT chroma histogram (off-RT). */
int ps_detect_root_pitch(PsEngine *eng, const float *sl, const float *sr_buf, uint64_t frames, double sr) {
    if (!eng || !sl || !sr_buf || frames < 64 || sr < 8000.0) {
        return -1;
    }

    const int N = 16384;
    double *in = (double *)fftw_alloc_real((size_t)N);
    fftw_complex *spec = (fftw_complex *)fftw_alloc_complex((size_t)(N / 2 + 1));
    if (!in || !spec) {
        fftw_free(in);
        fftw_free(spec);
        return -1;
    }

    pthread_mutex_lock(&eng->fftw_plan_lock);
    fftw_plan plan = fftw_plan_dft_r2c_1d(N, in, spec, FFTW_ESTIMATE);
    pthread_mutex_unlock(&eng->fftw_plan_lock);
    if (!plan) {
        fftw_free(in);
        fftw_free(spec);
        return -1;
    }

    double chroma[12] = {0.0};
    int num_segs = (frames > (uint64_t)N) ? 4 : 1;
    double bin_hz = sr / (double)N;
    int bins = N / 2 + 1;
    double ref_a = (double)ps_clampf(atomic_load_explicit(&eng->params.ref_a_hz, memory_order_relaxed), 415.0f, 466.0f);

    for (int s = 0; s < num_segs; s++) {
        uint64_t start = 0;
        if (num_segs > 1 && frames > (uint64_t)N) {
            start = ((frames - (uint64_t)N) * (uint64_t)s) / (uint64_t)(num_segs - 1);
        }
        uint64_t avail = (frames > start) ? (frames - start) : 0;
        int copy_n = (avail < (uint64_t)N) ? (int)avail : N;

        memset(in, 0, (size_t)N * sizeof(double));
        for (int n = 0; n < copy_n; n++) {
            double w = 0.5 * (1.0 - cos(PS_TWO_PI * (double)n / (double)copy_n));
            in[n] = 0.5 * ((double)sl[start + (uint64_t)n] + (double)sr_buf[start + (uint64_t)n]) * w;
        }

        fftw_execute(plan);

        for (int k = 1; k < bins; k++) {
            double hz = (double)k * bin_hz;
            if (hz < 55.0 || hz > 2200.0) {
                continue;
            }
            double mag2 = spec[k][0] * spec[k][0] + spec[k][1] * spec[k][1];
            double weight = 1.0 / (1.0 + hz / 600.0);
            double midi = 69.0 + 12.0 * log2(hz / ref_a);
            int pc = ((int)llround(midi)) % 12;
            if (pc < 0) {
                pc += 12;
            }
            chroma[pc] += mag2 * weight;
        }
    }

    pthread_mutex_lock(&eng->fftw_plan_lock);
    fftw_destroy_plan(plan);
    pthread_mutex_unlock(&eng->fftw_plan_lock);
    fftw_free(in);
    fftw_free(spec);

    double total = 0.0;
    double best = 0.0;
    int best_pc = -1;
    for (int c = 0; c < 12; c++) {
        total += chroma[c];
        if (chroma[c] > best) {
            best = chroma[c];
            best_pc = c;
        }
    }

    if (total <= 1e-12 || best_pc < 0) {
        return -1;
    }
    double ratio = best / (total / 12.0);
    return (ratio >= 1.85) ? best_pc : -1;
}

/** @brief Applies Spectral Warmth, HPF Pocket, band-limited Shimmer/+5th/Sub harmonics, post-harmonic Modal Sieve, and L/R phase randomization. */
void ps_spectral_shape_and_rand(fftw_complex *spec_l, fftw_complex *spec_r, double *mag_l, double *mag_r, int bins, double bin_hz, float tone_hz, float hpf_hz,
                                int modal_sieve, int target_key, uint16_t scale_mask, float ref_a_hz, float shimmer, float fifth, float sub_oct, uint32_t *rng) {
    int use_hpf = (hpf_hz > 25.0f);
    double hpf2 = (double)hpf_hz * (double)hpf_hz;
    double sub_hpf = (hpf_hz > 42.0f) ? (double)hpf_hz : 42.0;
    double sub_hpf2 = sub_hpf * sub_hpf;
    double ref_a = (ref_a_hz >= 415.0f && ref_a_hz <= 466.0f) ? (double)ref_a_hz : 440.0;

    for (int k = 0; k < bins; k++) {
        double ml = hypot(spec_l[k][0], spec_l[k][1]);
        double mr = hypot(spec_r[k][0], spec_r[k][1]);
        double hz = (double)k * bin_hz;
        double ratio = hz / (double)tone_hz;
        double shape = 1.0 / (1.0 + ratio * ratio);
        if (use_hpf) {
            double hz2 = hz * hz;
            shape *= hz2 / (hz2 + hpf2);
        }
        if (k == 0) {
            shape = 0.0;
        }
        mag_l[k] = ml * shape;
        mag_r[k] = mr * shape;
    }

    for (int k = 0; k < bins; k++) {
        double ml = mag_l[k];
        double mr = mag_r[k];
        double hz = (double)k * bin_hz;

        if (shimmer > 0.005f && (k & 1) == 0 && (k / 2) > 0) {
            ml += mag_l[k / 2] * (double)shimmer * 0.45;
            mr += mag_r[k / 2] * (double)shimmer * 0.45;
        }
        if (fifth > 0.005f && hz >= 110.0) {
            double fk = (double)k * (2.0 / 3.0);
            int k0 = (int)fk;
            if (k0 > 0 && (k0 + 1) < bins) {
                double frac = fk - (double)k0;
                double fl = mag_l[k0] + frac * (mag_l[k0 + 1] - mag_l[k0]);
                double fr = mag_r[k0] + frac * (mag_r[k0 + 1] - mag_r[k0]);
                double f_hp = (hz < 220.0) ? ((hz - 110.0) / 110.0) : 1.0;
                double fg = (double)fifth * 0.32 * f_hp;
                ml += fl * fg;
                mr += fr * fg;
            }
        }
        if (sub_oct > 0.005f && (k * 2) < bins && hz >= 35.0) {
            double hz2 = hz * hz;
            double sub_hp = hz2 / (hz2 + sub_hpf2);
            double sub_lp = 1.0 / (1.0 + (hz / 360.0) * (hz / 360.0));
            double sg = (double)sub_oct * 0.48 * sub_hp * sub_lp;
            ml += mag_l[k * 2] * sg;
            mr += mag_r[k * 2] * sg;
        }
        if (modal_sieve && hz >= 55.0 && hz <= 5200.0) {
            double midi = 69.0 + 12.0 * log2(hz / ref_a);
            int semi = (int)llround(midi);
            double dist = fabs(midi - (double)semi);
            int rel_pc = (semi - target_key) % 12;
            if (rel_pc < 0) {
                rel_pc += 12;
            }
            double sieve_g = (scale_mask & (1u << rel_pc)) ? (1.0 + 0.72 * exp(-dist * dist * 16.0)) : 0.08;
            if (hz > 3600.0) {
                double fade = (hz - 3600.0) / 1600.0;
                sieve_g = sieve_g * (1.0 - fade) + fade;
            }
            ml *= sieve_g;
            mr *= sieve_g;
        }

        double ph_l = ps_rand_angle(rng);
        double ph_r = ps_rand_angle(rng);
        spec_l[k][0] = ml * cos(ph_l);
        spec_l[k][1] = ml * sin(ph_l);
        spec_r[k][0] = mr * cos(ph_r);
        spec_r[k][1] = mr * sin(ph_r);
    }
}

/** @brief Advances Mode-Aware Drift state for one hop, flagging step changes and 50% midpoint crossings. */
float ps_spectral_step_drift(PsLayerWorker *w, int drift_on, int scale_mode, int randomize, double hop_sec, double hold_sec, uint32_t *rng, int *out_changed,
                             int *out_mid) {
    if (drift_on != w->last_drift_on) {
        w->last_drift_on = drift_on;
        w->drift_timer = 0.0;
        w->drift_idx = 0;
        w->drift_mid_fired = 0;
        w->cur_hold_sec = hold_sec;
    }
    if (w->cur_hold_sec < 5.0) {
        w->cur_hold_sec = hold_sec;
    }
    if (!drift_on) {
        return 0.0f;
    }

    double eff_hold = randomize ? w->cur_hold_sec : hold_sec;
    w->drift_timer += hop_sec;
    if (!w->drift_mid_fired && w->drift_timer >= eff_hold * 0.5 && w->drift_timer < eff_hold) {
        w->drift_mid_fired = 1;
        if (out_mid) {
            *out_mid = 1;
        }
    }
    if (w->drift_timer >= eff_hold) {
        w->drift_timer = 0.0;
        w->drift_mid_fired = 0;
        if (randomize) {
            int nxt = (int)(ps_xorshift32(rng) % (uint32_t)PS_DRIFT_STEPS);
            if (nxt == w->drift_idx) {
                nxt = (nxt + 1) % PS_DRIFT_STEPS;
            }
            w->drift_idx = nxt;
            double jitter = 0.65 + 0.80 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
            w->cur_hold_sec = hold_sec * jitter;
        } else {
            w->drift_idx = (w->drift_idx + 1) % PS_DRIFT_STEPS;
            w->cur_hold_sec = hold_sec;
        }
        if (out_changed) {
            *out_changed = 1;
        }
    }
    return PS_MODE_DRIFT_STEPS[scale_mode][w->drift_idx];
}

/** @brief Windows one PaulStretch frame with equal-power Wrap blend, advances playhead within [trim_start, trim_end], and returns normalized position. */
float ps_spectral_fill_window(PsLayerWorker *w, const float *src_l, const float *src_r, uint64_t src_frames, double src_sr, double eng_sr, int cur_win,
                              float total_pitch, float stretch, int freeze, int ping_pong, float seek_norm, float trim_start, float trim_end, const double *win,
                              double *fft_in_l, double *fft_in_r) {
    uint32_t hop = (uint32_t)(cur_win / 2);
    double sr_ratio = src_sr / eng_sr;
    double pitch_ratio = pow(2.0, (double)total_pitch / 12.0) * sr_ratio;
    double win_span = (double)cur_win * pitch_ratio;
    double max_start = (double)src_frames - win_span - 2.0;
    if (max_start < 0.0) {
        max_start = 0.0;
    }

    float t_lo = ps_clampf(trim_start, 0.0f, 0.98f);
    float t_hi = ps_clampf(trim_end, t_lo + 0.02f, 1.0f);
    double min_pos = (double)t_lo * max_start;
    double max_pos = (double)t_hi * max_start;
    double span = max_pos - min_pos;

    if (seek_norm >= 0.0f) {
        double sp_seek = (double)ps_clampf(seek_norm, t_lo, t_hi) * max_start;
        w->read_pos = sp_seek;
        w->read_dir = 1;
    }
    if (w->read_pos < min_pos) {
        w->read_pos = min_pos;
    }
    if (w->read_pos > max_pos) {
        w->read_pos = max_pos;
    }

    int wrap_blend = 0;
    float wrap_g_end = 1.0f;
    float wrap_g_beg = 0.0f;
    if (!ping_pong && span > 1.0) {
        double blend_src = (1.8 * src_sr) / (double)stretch;
        if (blend_src > span * 0.25) {
            blend_src = span * 0.25;
        }
        double wrap_rem = max_pos - w->read_pos;
        if (blend_src > 1.0 && wrap_rem < blend_src) {
            double u = 1.0 - (wrap_rem / blend_src);
            wrap_g_end = cosf((float)(u * M_PI * 0.5));
            wrap_g_beg = sinf((float)(u * M_PI * 0.5));
            wrap_blend = 1;
        }
    }

    for (int n = 0; n < cur_win; n++) {
        double sp = w->read_pos + (double)n * pitch_ratio;
        float sl = 0.0f, sr_v = 0.0f;
        ps_read_src_interp(src_l, src_r, src_frames, sp, &sl, &sr_v);
        if (wrap_blend) {
            float bl = 0.0f, br = 0.0f;
            ps_read_src_interp(src_l, src_r, src_frames, min_pos + (double)n * pitch_ratio, &bl, &br);
            sl = sl * wrap_g_end + bl * wrap_g_beg;
            sr_v = sr_v * wrap_g_end + br * wrap_g_beg;
        }
        fft_in_l[n] = (double)sl * win[n];
        fft_in_r[n] = (double)sr_v * win[n];
    }

    if (!freeze && span > 1.0) {
        double step = ((double)hop * sr_ratio) / (double)stretch;
        if (ping_pong) {
            w->read_pos += (double)w->read_dir * step;
            if (w->read_pos >= max_pos) {
                w->read_pos = max_pos;
                w->read_dir = -1;
            } else if (w->read_pos <= min_pos) {
                w->read_pos = min_pos;
                w->read_dir = 1;
            }
        } else {
            w->read_pos += step;
            if (w->read_pos >= max_pos) {
                w->read_pos = min_pos + fmod(w->read_pos - min_pos, span);
            }
        }
    }

    float pos_norm = (max_start > 1.0) ? (float)(w->read_pos / max_start) : 0.0f;
    return ps_clampf(pos_norm, 0.0f, 1.0f);
}

/** @brief Measures pre-shaping log-frequency spectral centroid (mapped over 140-2800 Hz) with low-energy floor bias. */
static float ps_spectral_measure_mood(const fftw_complex *spec_l, const fftw_complex *spec_r, int bins, double bin_hz) {
    const double inv_log_span = 1.0 / log2(2800.0 / 140.0);
    double sum_w = 0.0;
    double sum_lf = 0.0;
    for (int k = 1; k < bins; k++) {
        double hz = (double)k * bin_hz;
        if (hz < 80.0) {
            continue;
        }
        if (hz > 8000.0) {
            break;
        }
        double m = hypot(spec_l[k][0], spec_l[k][1]) + hypot(spec_r[k][0], spec_r[k][1]);
        double lf = log2(hz / 140.0) * inv_log_span;
        if (lf < 0.0) {
            lf = 0.0;
        }
        if (lf > 1.0) {
            lf = 1.0;
        }
        sum_w += m;
        sum_lf += m * lf;
    }
    return ps_clampf((float)(sum_lf / (sum_w + 15.0)), 0.0f, 1.0f);
}

/** @brief Executes FFTW r2c/shape/c2r + OLA synthesis for one layer hop, measuring pre-shaping spectral mood and applying Mood Follow. */
void ps_spectral_synth_hop(PsLayerWorker *w, fftw_plan fwd_l, fftw_plan fwd_r, fftw_plan inv_l, fftw_plan inv_r, fftw_complex *spec_l, fftw_complex *spec_r,
                           double *mag_l, double *mag_r, const double *win, const double *fft_out_l, const double *fft_out_r, int cur_win, double eng_sr,
                           int layer_idx, double lfo_time, float tone_lfo, float mood_follow, float cur_mood, float base_tone_hz, float hpf_hz, int modal_sieve,
                           int target_key, uint16_t scale_mask, float ref_a_hz, float shimmer, float fifth, float sub_oct, uint32_t *rng, float *out_l,
                           float *out_r, uint32_t ring_w_idx, uint32_t ring_mask, float *out_raw_mood) {
    uint32_t hop = (uint32_t)(cur_win / 2);
    int bins = cur_win / 2 + 1;
    double bin_hz = eng_sr / (double)cur_win;
    double inv_norm = 1.41421356 / (double)cur_win;

    fftw_execute(fwd_l);
    fftw_execute(fwd_r);

    if (out_raw_mood) {
        *out_raw_mood = ps_spectral_measure_mood(spec_l, spec_r, bins, bin_hz);
    }

    double lfo_rate = (layer_idx == PS_LAYER_A) ? (1.0 / 38.0) : (1.0 / 29.0);
    float lfo_mod = 1.0f + 0.40f * tone_lfo * sinf((float)(PS_TWO_PI * lfo_rate * lfo_time + (double)layer_idx * 1.7));
    float m_dev = (ps_clampf(cur_mood, 0.0f, 1.0f) - 0.5f) * 2.0f * ps_clampf(mood_follow, 0.0f, 1.0f);
    float eff_tone = ps_clampf(base_tone_hz * lfo_mod * (1.0f + 0.35f * m_dev), 400.0f, 14000.0f);
    float eff_shimmer = ps_clampf(shimmer * (1.0f + 0.35f * m_dev), 0.0f, 1.0f);
    ps_spectral_shape_and_rand(spec_l, spec_r, mag_l, mag_r, bins, bin_hz, eff_tone, hpf_hz, modal_sieve, target_key, scale_mask, ref_a_hz, eff_shimmer, fifth,
                               sub_oct, rng);

    fftw_execute(inv_l);
    fftw_execute(inv_r);

    for (uint32_t n = 0; n < hop; n++) {
        double ol = w->ola_l[n] + (fft_out_l[n] * inv_norm * win[n]);
        double or_v = w->ola_r[n] + (fft_out_r[n] * inv_norm * win[n]);
        w->ola_l[n] = fft_out_l[n + hop] * inv_norm * win[n + hop];
        w->ola_r[n] = fft_out_r[n + hop] * inv_norm * win[n + hop];

        uint32_t idx = (ring_mask != 0u) ? ((ring_w_idx + n) & ring_mask) : n;
        out_l[idx] = (float)ol;
        out_r[idx] = (float)or_v;
    }
}

void ps_spectral_check_harm_xfade(PsLayerWorker *w, uint32_t hop, double eng_sr, int target_key, int scale_mode, int modal_sieve, float base_pitch,
                                  float key_shift, float drift_semi) {
    if (!w->harm_init) {
        w->harm_init = 1;
        w->last_target_key = target_key;
        w->last_scale_mode = scale_mode;
        w->last_modal_sieve = modal_sieve;
        w->last_base_pitch = base_pitch;
        w->last_key_shift = key_shift;
        w->last_drift_semi = drift_semi;
        return;
    }
    int pitch_changed = (fabsf(base_pitch - w->last_base_pitch) > 0.01f || fabsf(key_shift - w->last_key_shift) > 0.01f ||
                         fabsf(drift_semi - w->last_drift_semi) > 0.01f);
    int sieve_changed = (modal_sieve != w->last_modal_sieve) || (modal_sieve && (target_key != w->last_target_key || scale_mode != w->last_scale_mode));
    if (pitch_changed || sieve_changed) {
        if (w->xf_active && w->xf_len > 0u) {
            double t_cur = (double)w->xf_pos / (double)w->xf_len;
            if (t_cur > 1.0) {
                t_cur = 1.0;
            }
            double g_old = cos(t_cur * M_PI * 0.5);
            double g_new = sin(t_cur * M_PI * 0.5);
            for (uint32_t n = 0; n < hop; n++) {
                w->xf_ola_l[n] = w->xf_ola_l[n] * g_old + w->ola_l[n] * g_new;
                w->xf_ola_r[n] = w->xf_ola_r[n] * g_old + w->ola_r[n] * g_new;
            }
        } else {
            double *tmp_l = w->xf_ola_l;
            double *tmp_r = w->xf_ola_r;
            w->xf_ola_l = w->ola_l;
            w->xf_ola_r = w->ola_r;
            w->ola_l = tmp_l;
            w->ola_r = tmp_r;
        }
        memset(w->ola_l, 0, (size_t)hop * sizeof(double));
        memset(w->ola_r, 0, (size_t)hop * sizeof(double));
        w->xf_target_key = w->last_target_key;
        w->xf_scale_mask = PS_SCALE_MASKS[w->last_scale_mode];
        w->xf_modal_sieve = w->last_modal_sieve;
        w->xf_base_pitch = w->last_base_pitch;
        w->xf_key_shift = w->last_key_shift;
        w->xf_drift_semi = w->last_drift_semi;
        w->xf_pos = 0u;
        w->xf_len = (uint32_t)llround(2.5 * eng_sr);
        if (w->xf_len < hop) {
            w->xf_len = hop;
        }
        w->xf_active = 1;
    }
    w->last_target_key = target_key;
    w->last_scale_mode = scale_mode;
    w->last_modal_sieve = modal_sieve;
    w->last_base_pitch = base_pitch;
    w->last_key_shift = key_shift;
    w->last_drift_semi = drift_semi;
}

void ps_spectral_render_hop(PsLayerWorker *w, fftw_plan fwd_l, fftw_plan fwd_r, fftw_plan inv_l, fftw_plan inv_r, fftw_complex *spec_l, fftw_complex *spec_r,
                            double *mag_l, double *mag_r, const double *win, double *fft_in_l, double *fft_in_r, const double *xf_in_l, const double *xf_in_r,
                            const double *fft_out_l, const double *fft_out_r, float *xf_old_l, float *xf_old_r, float *xf_new_l, float *xf_new_r, int cur_win,
                            double eng_sr, int layer_idx, double lfo_time, float tone_lfo, float mood_follow, float cur_mood, float base_tone_hz, float hpf_hz,
                            int modal_sieve, int target_key, uint16_t scale_mask, float ref_a_hz, float shimmer, float fifth, float sub_oct, uint32_t *rng,
                            float *out_l, float *out_r, uint32_t ring_w_idx, uint32_t ring_mask, float *out_raw_mood) {
    if (!w->xf_active) {
        ps_spectral_synth_hop(w, fwd_l, fwd_r, inv_l, inv_r, spec_l, spec_r, mag_l, mag_r, win, fft_out_l, fft_out_r, cur_win, eng_sr, layer_idx, lfo_time,
                              tone_lfo, mood_follow, cur_mood, base_tone_hz, hpf_hz, modal_sieve, target_key, scale_mask, ref_a_hz, shimmer, fifth, sub_oct,
                              rng, out_l, out_r, ring_w_idx, ring_mask, out_raw_mood);
        return;
    }

    uint32_t hop = (uint32_t)(cur_win / 2);
    ps_spectral_synth_hop(w, fwd_l, fwd_r, inv_l, inv_r, spec_l, spec_r, mag_l, mag_r, win, fft_out_l, fft_out_r, cur_win, eng_sr, layer_idx, lfo_time,
                          tone_lfo, mood_follow, cur_mood, base_tone_hz, hpf_hz, modal_sieve, target_key, scale_mask, ref_a_hz, shimmer, fifth, sub_oct, rng,
                          xf_new_l, xf_new_r, 0u, 0u, out_raw_mood);

    memcpy(fft_in_l, xf_in_l, (size_t)cur_win * sizeof(double));
    memcpy(fft_in_r, xf_in_r, (size_t)cur_win * sizeof(double));
    double *save_ola_l = w->ola_l;
    double *save_ola_r = w->ola_r;
    w->ola_l = w->xf_ola_l;
    w->ola_r = w->xf_ola_r;
    ps_spectral_synth_hop(w, fwd_l, fwd_r, inv_l, inv_r, spec_l, spec_r, mag_l, mag_r, win, fft_out_l, fft_out_r, cur_win, eng_sr, layer_idx, lfo_time,
                          tone_lfo, mood_follow, cur_mood, base_tone_hz, hpf_hz, w->xf_modal_sieve, w->xf_target_key, w->xf_scale_mask, ref_a_hz, shimmer,
                          fifth, sub_oct, rng, xf_old_l, xf_old_r, 0u, 0u, NULL);
    w->ola_l = save_ola_l;
    w->ola_r = save_ola_r;

    uint32_t pos = w->xf_pos;
    uint32_t len = w->xf_len;
    for (uint32_t n = 0; n < hop; n++) {
        uint32_t idx = (ring_mask != 0u) ? ((ring_w_idx + n) & ring_mask) : n;
        if (pos < len) {
            double t = (double)pos / (double)len;
            float g_old = cosf((float)(t * M_PI * 0.5));
            float g_new = sinf((float)(t * M_PI * 0.5));
            out_l[idx] = xf_old_l[n] * g_old + xf_new_l[n] * g_new;
            out_r[idx] = xf_old_r[n] * g_old + xf_new_r[n] * g_new;
            pos++;
        } else {
            out_l[idx] = xf_new_l[n];
            out_r[idx] = xf_new_r[n];
        }
    }
    w->xf_pos = pos;
    if (w->xf_pos >= w->xf_len) {
        w->xf_active = 0;
    }
}

/** @brief Dedicated background worker thread computing PaulStretch spectral frames into SPSC rings
 *         with equal-power dual-spectrum crossfading on harmonic Key/Mode/Drift changes. */
void *ps_worker_thread_fn(void *arg) {
    PsEngine *eng = (PsEngine *)arg;
    PsParams *p = &eng->params;

    double *fft_in_l = (double *)fftw_alloc_real((size_t)PS_MAX_WIN);
    double *fft_in_r = (double *)fftw_alloc_real((size_t)PS_MAX_WIN);
    double *xf_in_l = (double *)fftw_alloc_real((size_t)PS_MAX_WIN);
    double *xf_in_r = (double *)fftw_alloc_real((size_t)PS_MAX_WIN);
    double *fft_out_l = (double *)fftw_alloc_real((size_t)PS_MAX_WIN);
    double *fft_out_r = (double *)fftw_alloc_real((size_t)PS_MAX_WIN);
    fftw_complex *spec_l = (fftw_complex *)fftw_alloc_complex((size_t)(PS_MAX_WIN / 2 + 1));
    fftw_complex *spec_r = (fftw_complex *)fftw_alloc_complex((size_t)(PS_MAX_WIN / 2 + 1));
    double *mag_l = (double *)calloc((size_t)(PS_MAX_WIN / 2 + 1), sizeof(double));
    double *mag_r = (double *)calloc((size_t)(PS_MAX_WIN / 2 + 1), sizeof(double));
    double *win = (double *)calloc((size_t)PS_MAX_WIN, sizeof(double));
    float *xf_old_l = (float *)calloc((size_t)(PS_MAX_WIN / 2), sizeof(float));
    float *xf_old_r = (float *)calloc((size_t)(PS_MAX_WIN / 2), sizeof(float));
    float *xf_new_l = (float *)calloc((size_t)(PS_MAX_WIN / 2), sizeof(float));
    float *xf_new_r = (float *)calloc((size_t)(PS_MAX_WIN / 2), sizeof(float));

    PsLayerWorker lw[PS_LAYER_COUNT];
    memset(lw, 0, sizeof(lw));
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        lw[l].read_dir = 1;
        lw[l].ola_l = (double *)calloc((size_t)(PS_MAX_WIN / 2), sizeof(double));
        lw[l].ola_r = (double *)calloc((size_t)(PS_MAX_WIN / 2), sizeof(double));
        lw[l].xf_ola_l = (double *)calloc((size_t)(PS_MAX_WIN / 2), sizeof(double));
        lw[l].xf_ola_r = (double *)calloc((size_t)(PS_MAX_WIN / 2), sizeof(double));
    }

    if (!fft_in_l || !fft_in_r || !xf_in_l || !xf_in_r || !fft_out_l || !fft_out_r || !spec_l || !spec_r || !mag_l || !mag_r || !win || !xf_old_l ||
        !xf_old_r || !xf_new_l || !xf_new_r || !lw[0].ola_l || !lw[0].ola_r || !lw[1].ola_l || !lw[1].ola_r || !lw[0].xf_ola_l || !lw[0].xf_ola_r ||
        !lw[1].xf_ola_l || !lw[1].xf_ola_r) {
        goto cleanup;
    }

    const int cur_win = PS_MAX_WIN;
    pthread_mutex_lock(&eng->fftw_plan_lock);
    fftw_plan fwd_l = fftw_plan_dft_r2c_1d(cur_win, fft_in_l, spec_l, FFTW_ESTIMATE);
    fftw_plan fwd_r = fftw_plan_dft_r2c_1d(cur_win, fft_in_r, spec_r, FFTW_ESTIMATE);
    fftw_plan inv_l = fftw_plan_dft_c2r_1d(cur_win, spec_l, fft_out_l, FFTW_ESTIMATE);
    fftw_plan inv_r = fftw_plan_dft_c2r_1d(cur_win, spec_r, fft_out_r, FFTW_ESTIMATE);
    pthread_mutex_unlock(&eng->fftw_plan_lock);

    if (!fwd_l || !fwd_r || !inv_l || !inv_r) {
        pthread_mutex_lock(&eng->fftw_plan_lock);
        if (fwd_l) {
            fftw_destroy_plan(fwd_l);
        }
        if (fwd_r) {
            fftw_destroy_plan(fwd_r);
        }
        if (inv_l) {
            fftw_destroy_plan(inv_l);
        }
        if (inv_r) {
            fftw_destroy_plan(inv_r);
        }
        pthread_mutex_unlock(&eng->fftw_plan_lock);
        goto cleanup;
    }

    for (int n = 0; n < cur_win; n++) {
        win[n] = sin(M_PI * (double)n / (double)cur_win);
    }

    uint32_t rng = 0x51A7C0DEu;
    uint32_t last_stop_seq = 0;
    double lfo_time = 0.0;
    float smooth_mood = 0.5f;
    float mood_base = 0.45f;

    while (!atomic_load_explicit(&eng->stop_worker, memory_order_acquire)) {
        uint32_t cur_stop_seq = atomic_load_explicit(&p->stop_reset_seq, memory_order_acquire);
        if (cur_stop_seq != last_stop_seq) {
            last_stop_seq = cur_stop_seq;
            rng = 0x51A7C0DEu;
            lfo_time = 0.0;
            smooth_mood = 0.5f;
            mood_base = 0.45f;
            atomic_store_explicit(&p->ui_mood, 0.5f, memory_order_relaxed);
            for (int l = 0; l < PS_LAYER_COUNT; l++) {
                float t_lo = atomic_load_explicit(&p->layer[l].trim_start, memory_order_relaxed);
                lw[l].read_pos = 0.0;
                lw[l].read_dir = 1;
                lw[l].drift_timer = 0.0;
                lw[l].drift_idx = 0;
                lw[l].drift_mid_fired = 0;
                lw[l].harm_init = 0;
                lw[l].xf_active = 0;
                lw[l].xf_pos = 0u;
                memset(lw[l].ola_l, 0, (size_t)(PS_MAX_WIN / 2) * sizeof(double));
                memset(lw[l].ola_r, 0, (size_t)(PS_MAX_WIN / 2) * sizeof(double));
                memset(lw[l].xf_ola_l, 0, (size_t)(PS_MAX_WIN / 2) * sizeof(double));
                memset(lw[l].xf_ola_r, 0, (size_t)(PS_MAX_WIN / 2) * sizeof(double));
                atomic_store_explicit(&p->layer[l].seek_req, -1.0f, memory_order_relaxed);
                atomic_store_explicit(&p->layer[l].ui_pos_norm, t_lo, memory_order_relaxed);
                atomic_store_explicit(&p->layer[l].ui_drift_semi, 0.0f, memory_order_relaxed);
            }
        }

        uint32_t hop = (uint32_t)(cur_win / 2);
        uint32_t r_idx = atomic_load_explicit(&eng->ring_read, memory_order_acquire);
        uint32_t w_idx = atomic_load_explicit(&eng->ring_write, memory_order_relaxed);
        uint32_t used = w_idx - r_idx;
        uint32_t free_sp = PS_RING_FRAMES - used;

        int playing = atomic_load_explicit(&p->playing, memory_order_acquire);
        int any_loaded = atomic_load_explicit(&p->layer[0].ui_loaded, memory_order_acquire) ||
                         atomic_load_explicit(&p->layer[1].ui_loaded, memory_order_acquire);

        if (!playing || free_sp < hop || !any_loaded) {
            usleep(2000);
            continue;
        }

        int sr_i = atomic_load_explicit(&eng->sample_rate, memory_order_relaxed);
        double eng_sr = (sr_i > 0) ? (double)sr_i : 48000.0;
        double hop_sec = (double)hop / eng_sr;
        lfo_time += hop_sec;
        double hold_sec = (double)ps_clampf(atomic_load_explicit(&p->drift_hold_sec, memory_order_relaxed), 10.0f, 60.0f);
        float tone_lfo = ps_clampf(atomic_load_explicit(&p->tone_lfo, memory_order_relaxed), 0.0f, 1.0f);
        float mood_follow = ps_clampf(atomic_load_explicit(&p->mood_follow, memory_order_relaxed), 0.0f, 1.0f);
        int target_key = atomic_load_explicit(&p->target_key, memory_order_relaxed) % 12;
        if (target_key < 0) {
            target_key += 12;
        }
        int scale_mode = atomic_load_explicit(&p->scale_mode, memory_order_relaxed);
        if (scale_mode < 0 || scale_mode >= PS_SCALE_COUNT) {
            scale_mode = PS_SCALE_MINOR;
        }
        int modal_sieve = atomic_load_explicit(&p->modal_sieve, memory_order_relaxed) ? 1 : 0;
        float ref_a_hz = ps_clampf(atomic_load_explicit(&p->ref_a_hz, memory_order_relaxed), 415.0f, 466.0f);
        int randomize = atomic_load_explicit(&p->randomize, memory_order_relaxed) ? 1 : 0;
        uint16_t scale_mask = PS_SCALE_MASKS[scale_mode];

        int hop_drift_step = 0;
        int hop_drift_mid = 0;
        float mood_sum = 0.0f;
        int mood_cnt = 0;
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            PsLayerParams *lp = &p->layer[l];
            PsLayerSource *ls = &eng->src[l];
            PsLayerWorker *w = &lw[l];

            int loaded = atomic_load_explicit(&lp->ui_loaded, memory_order_acquire);
            if (!loaded) {
                for (uint32_t n = 0; n < hop; n++) {
                    uint32_t idx = (w_idx + n) & PS_RING_MASK;
                    eng->ring_l[l][idx] = 0.0f;
                    eng->ring_r[l][idx] = 0.0f;
                }
                w->drift_timer = 0.0;
                w->drift_idx = 0;
                w->drift_mid_fired = 0;
                w->harm_init = 0;
                w->xf_active = 0;
                w->xf_pos = 0u;
                atomic_store_explicit(&lp->ui_drift_semi, 0.0f, memory_order_relaxed);
                continue;
            }

            int lmute = atomic_load_explicit(&lp->mute, memory_order_relaxed) ? 1 : 0;
            int drift_on = (!lmute && atomic_load_explicit(&lp->drift_on, memory_order_relaxed)) ? 1 : 0;
            float drift_semi = ps_spectral_step_drift(w, drift_on, scale_mode, randomize, hop_sec, hold_sec, &rng, &hop_drift_step, &hop_drift_mid);
            atomic_store_explicit(&lp->ui_drift_semi, drift_semi, memory_order_relaxed);

            float stretch = ps_clampf(atomic_load_explicit(&lp->stretch, memory_order_relaxed), 1.0f, 100.0f);
            int key_lock = atomic_load_explicit(&lp->key_lock, memory_order_relaxed);
            float base_pitch = ps_effective_layer_pitch(atomic_load_explicit(&lp->pitch_semi, memory_order_relaxed), key_lock);
            int det_pc = atomic_load_explicit(&lp->ui_detected_pc, memory_order_relaxed);
            float key_shift = (key_lock && det_pc >= 0) ? (float)ps_shortest_key_shift(det_pc, target_key) : 0.0f;
            float total_pitch = ps_clampf(base_pitch + key_shift + drift_semi, -24.0f, 24.0f);
            float base_tone_hz = ps_clampf(atomic_load_explicit(&lp->tone_hz, memory_order_relaxed), 400.0f, 14000.0f);
            float hpf_hz = ps_clampf(atomic_load_explicit(&lp->hpf_hz, memory_order_relaxed), 20.0f, 1200.0f);
            float shimmer = ps_clampf(atomic_load_explicit(&lp->shimmer, memory_order_relaxed), 0.0f, 1.0f);
            float fifth = ps_clampf(atomic_load_explicit(&lp->fifth, memory_order_relaxed), 0.0f, 1.0f);
            float sub_oct = ps_clampf(atomic_load_explicit(&lp->sub_oct, memory_order_relaxed), 0.0f, 1.0f);
            int freeze = atomic_load_explicit(&lp->freeze, memory_order_relaxed);
            int ping_pong = atomic_load_explicit(&lp->ping_pong, memory_order_relaxed);
            float seek = atomic_exchange_explicit(&lp->seek_req, -1.0f, memory_order_relaxed);
            float trim_start = atomic_load_explicit(&lp->trim_start, memory_order_relaxed);
            float trim_end = atomic_load_explicit(&lp->trim_end, memory_order_relaxed);

            int have_audio = 0;
            int new_src_started = 0;
            pthread_mutex_lock(&ls->src_lock);
            if (ls->src_l && ls->src_r && ls->src_frames >= 64) {
                have_audio = 1;
                if (ls->src_gen != w->last_gen) {
                    w->last_gen = ls->src_gen;
                    w->read_pos = 0.0;
                    w->read_dir = 1;
                    w->drift_timer = 0.0;
                    w->drift_idx = 0;
                    w->drift_mid_fired = 0;
                    w->harm_init = 0;
                    w->xf_active = 0;
                    w->xf_pos = 0u;
                    memset(w->ola_l, 0, (size_t)(PS_MAX_WIN / 2) * sizeof(double));
                    memset(w->ola_r, 0, (size_t)(PS_MAX_WIN / 2) * sizeof(double));
                    memset(w->xf_ola_l, 0, (size_t)(PS_MAX_WIN / 2) * sizeof(double));
                    memset(w->xf_ola_r, 0, (size_t)(PS_MAX_WIN / 2) * sizeof(double));
                    new_src_started = 1;
                }

                ps_spectral_check_harm_xfade(w, hop, eng_sr, target_key, scale_mode, modal_sieve, base_pitch, key_shift, drift_semi);

                if (w->xf_active) {
                    double saved_pos = w->read_pos;
                    int saved_dir = w->read_dir;
                    float xf_pitch = ps_clampf(w->xf_base_pitch + w->xf_key_shift + w->xf_drift_semi, -24.0f, 24.0f);
                    ps_spectral_fill_window(w, ls->src_l, ls->src_r, ls->src_frames, ls->src_sr, eng_sr, cur_win, xf_pitch, stretch, freeze, ping_pong, seek,
                                            trim_start, trim_end, win, xf_in_l, xf_in_r);
                    w->read_pos = saved_pos;
                    w->read_dir = saved_dir;
                }

                float pos_norm = ps_spectral_fill_window(w, ls->src_l, ls->src_r, ls->src_frames, ls->src_sr, eng_sr, cur_win, total_pitch, stretch, freeze,
                                                         ping_pong, seek, trim_start, trim_end, win, fft_in_l, fft_in_r);
                atomic_store_explicit(&lp->ui_pos_norm, pos_norm, memory_order_relaxed);
            }
            pthread_mutex_unlock(&ls->src_lock);

            if (!have_audio) {
                for (uint32_t n = 0; n < hop; n++) {
                    uint32_t idx = (w_idx + n) & PS_RING_MASK;
                    eng->ring_l[l][idx] = 0.0f;
                    eng->ring_r[l][idx] = 0.0f;
                }
                continue;
            }

            float raw_mood = 0.0f;
            ps_spectral_render_hop(w, fwd_l, fwd_r, inv_l, inv_r, spec_l, spec_r, mag_l, mag_r, win, fft_in_l, fft_in_r, xf_in_l, xf_in_r, fft_out_l,
                                   fft_out_r, xf_old_l, xf_old_r, xf_new_l, xf_new_r, cur_win, eng_sr, l, lfo_time, tone_lfo, mood_follow, smooth_mood,
                                   base_tone_hz, hpf_hz, modal_sieve, target_key, scale_mask, ref_a_hz, shimmer, fifth, sub_oct, &rng, eng->ring_l[l],
                                   eng->ring_r[l], w_idx, PS_RING_MASK, &raw_mood);
            if (!lmute) {
                mood_sum += raw_mood;
                mood_cnt++;
            }

            if (new_src_started && atomic_load_explicit(&eng->swap_wait[l], memory_order_acquire) == 1) {
                atomic_store_explicit(&eng->swap_ready_idx[l], w_idx, memory_order_relaxed);
                atomic_store_explicit(&eng->swap_wait[l], 2, memory_order_release);
            }
        }

        float hop_mood = (mood_cnt > 0) ? (mood_sum / (float)mood_cnt) : 0.0f;
        float eff_mood = ps_mood_step(&smooth_mood, &mood_base, hop_mood, hop_sec);
        atomic_store_explicit(&p->ui_mood, eff_mood, memory_order_relaxed);

        if (hop_drift_step) {
            atomic_fetch_add_explicit(&p->drift_change_seq, 1u, memory_order_release);
        }
        if (hop_drift_mid) {
            atomic_fetch_add_explicit(&p->drift_mid_seq, 1u, memory_order_release);
        }

        atomic_store_explicit(&eng->ring_write, w_idx + hop, memory_order_release);
    }

    pthread_mutex_lock(&eng->fftw_plan_lock);
    if (fwd_l) {
        fftw_destroy_plan(fwd_l);
    }
    if (fwd_r) {
        fftw_destroy_plan(fwd_r);
    }
    if (inv_l) {
        fftw_destroy_plan(inv_l);
    }
    if (inv_r) {
        fftw_destroy_plan(inv_r);
    }
    pthread_mutex_unlock(&eng->fftw_plan_lock);

cleanup:
    fftw_free(fft_in_l);
    fftw_free(fft_in_r);
    fftw_free(xf_in_l);
    fftw_free(xf_in_r);
    fftw_free(fft_out_l);
    fftw_free(fft_out_r);
    fftw_free(spec_l);
    fftw_free(spec_r);
    free(mag_l);
    free(mag_r);
    free(win);
    free(xf_old_l);
    free(xf_old_r);
    free(xf_new_l);
    free(xf_new_r);
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        free(lw[l].ola_l);
        free(lw[l].ola_r);
        free(lw[l].xf_ola_l);
        free(lw[l].xf_ola_r);
    }
    return NULL;
}
