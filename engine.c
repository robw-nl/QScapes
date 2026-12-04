/**
 * @file engine.c
 * @brief Core lifecycle, audio file loading with RMS normalization, lock-free custom
 *        sample handshake, and RT-safe JACK callback for PaulStretch Lab.
 */

#include "internal.h"
#include <math.h>
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/** @brief 12-bit pitch-class bitmasks for each PsScaleMode. */
const uint16_t PS_SCALE_MASKS[PS_SCALE_COUNT] = {
    0x5ADu, /* Natural Minor:      0, 2, 3, 5, 7, 8, 10 */
    0xAB5u, /* Major (Ionian):     0, 2, 4, 5, 7, 9, 11 */
    0x6ADu, /* Dorian:             0, 2, 3, 5, 7, 9, 10 */
    0xAD5u, /* Lydian:             0, 2, 4, 6, 7, 9, 11 */
    0x5ABu, /* Phrygian:           0, 1, 3, 5, 7, 8, 10 */
    0x5B3u, /* Phrygian Dominant:  0, 1, 4, 5, 7, 8, 10 */
    0x9ADu  /* Harmonic Minor:     0, 2, 3, 5, 7, 8, 11 */
};

/** @brief Signature interval walks (semitones) per mode for Mode-Aware Drift. */
const float PS_MODE_DRIFT_STEPS[PS_SCALE_COUNT][PS_DRIFT_STEPS] = {
    {0.0f, 7.0f, 3.0f, 5.0f, 10.0f, 0.0f}, /* Natural Minor */
    {0.0f, 7.0f, 4.0f, 2.0f, 9.0f, 0.0f},  /* Major */
    {0.0f, 7.0f, 9.0f, 3.0f, 5.0f, 0.0f},  /* Dorian */
    {0.0f, 7.0f, 6.0f, 2.0f, 11.0f, 0.0f}, /* Lydian */
    {0.0f, 1.0f, 7.0f, 8.0f, 5.0f, 0.0f},  /* Phrygian */
    {0.0f, 1.0f, 4.0f, 7.0f, 8.0f, 0.0f},  /* Phrygian Dominant (Arabian) */
    {0.0f, 7.0f, 8.0f, 11.0f, 3.0f, 0.0f}  /* Harmonic Minor */
};

const char *ps_note_name(int pc) {
    static const char *NAMES[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    if (pc < 0 || pc >= 12) {
        return "--";
    }
    return NAMES[pc];
}

/** @brief Direct Form II Transposed 2nd-order biquad state for K-weighting. */
typedef struct {
    double b0, b1, b2, a1, a2;
    double z1, z2;
} PsBiquad;

/** @brief Steps a Direct Form II Transposed biquad by one sample. */
static inline double biquad_tick(PsBiquad *f, double x) {
    double y = f->b0 * x + f->z1;
    f->z1 = f->b1 * x - f->a1 * y + f->z2;
    f->z2 = f->b2 * x - f->a2 * y;
    return y;
}

/** @brief Initializes ITU-R BS.1770-4 K-weighting Stage 1 (high-shelf) and Stage 2 (RLB HPF) for any sample rate. */
static void kweight_init(PsBiquad *shelf, PsBiquad *hpf, double sr) {
    double f0 = 1681.974450955533;
    double G = 3.999843853973347;
    double Q = 0.7071752369554196;
    double K = tan(M_PI * f0 / sr);
    double Vh = pow(10.0, G / 20.0);
    double Vb = pow(Vh, 0.4996667741545416);
    double a0 = 1.0 + K / Q + K * K;
    shelf->b0 = (Vh + Vb * K / Q + K * K) / a0;
    shelf->b1 = 2.0 * (K * K - Vh) / a0;
    shelf->b2 = (Vh - Vb * K / Q + K * K) / a0;
    shelf->a1 = 2.0 * (K * K - 1.0) / a0;
    shelf->a2 = (1.0 - K / Q + K * K) / a0;
    shelf->z1 = 0.0;
    shelf->z2 = 0.0;

    double f1 = 38.13547087602444;
    double Q1 = 0.5003270373238773;
    double K1 = tan(M_PI * f1 / sr);
    double a0_1 = 1.0 + K1 / Q1 + K1 * K1;
    hpf->b0 = 1.0 / a0_1;
    hpf->b1 = -2.0 / a0_1;
    hpf->b2 = 1.0 / a0_1;
    hpf->a1 = 2.0 * (K1 * K1 - 1.0) / a0_1;
    hpf->a2 = (1.0 - K1 / Q1 + K1 * K1) / a0_1;
    hpf->z1 = 0.0;
    hpf->z2 = 0.0;
}

/** @brief Loads and normalizes an audio file to ~-18 LUFS (gated K-weighted, 0.92 peak cap) into planar stereo float buffers. */
static int load_stereo_normalized(const char *path, float **out_l, float **out_r, uint64_t *out_frames, double *out_sr) {
    SF_INFO sfinfo;
    memset(&sfinfo, 0, sizeof(sfinfo));
    SNDFILE *sf = sf_open(path, SFM_READ, &sfinfo);
    if (!sf) {
        return -1;
    }

    if (sfinfo.frames < 64 || sfinfo.channels < 1 || sfinfo.channels > 32 || sfinfo.samplerate < 8000) {
        sf_close(sf);
        return -1;
    }

    uint64_t frames = (uint64_t)sfinfo.frames;
    int ch = sfinfo.channels;
    double sr = (double)sfinfo.samplerate;
    uint64_t max_frames = (uint64_t)sfinfo.samplerate * 3600u;
    if (frames > max_frames || frames > (uint64_t)(SIZE_MAX / ((size_t)ch * sizeof(float)))) {
        sf_close(sf);
        return -1;
    }
    float *interleaved = (float *)malloc((size_t)(frames * (uint64_t)ch) * sizeof(float));
    float *new_l = (float *)malloc((size_t)frames * sizeof(float));
    float *new_r = (float *)malloc((size_t)frames * sizeof(float));
    if (!interleaved || !new_l || !new_r) {
        free(interleaved);
        free(new_l);
        free(new_r);
        sf_close(sf);
        return -1;
    }

    sf_count_t got = sf_readf_float(sf, interleaved, sfinfo.frames);
    sf_close(sf);
    if (got < 64) {
        free(interleaved);
        free(new_l);
        free(new_r);
        return -1;
    }

    PsBiquad sh_l, hp_l, sh_r, hp_r;
    kweight_init(&sh_l, &hp_l, sr);
    kweight_init(&sh_r, &hp_r, sr);

    sf_count_t hop_len = (sf_count_t)llround(0.100 * sr);
    if (hop_len < 16) {
        hop_len = 16;
    }
    double block_len_d = (double)(hop_len * 4);
    double gate_thresh = pow(10.0, (-45.0 + 0.691) / 10.0);

    double sub_e[4] = {0.0, 0.0, 0.0, 0.0};
    int sub_idx = 0;
    int sub_filled = 0;
    sf_count_t sub_cnt = 0;
    double cur_sub = 0.0;
    double gated_sum = 0.0;
    uint64_t gated_cnt = 0;
    double total_k_sq = 0.0;
    float peak = 0.0f;

    for (sf_count_t i = 0; i < got; i++) {
        float vl = (ch == 1) ? interleaved[i] : interleaved[i * ch + 0];
        float vr = (ch == 1) ? interleaved[i] : interleaved[i * ch + 1];
        new_l[i] = vl;
        new_r[i] = vr;

        float al = fabsf(vl);
        float ar = fabsf(vr);
        if (al > peak) {
            peak = al;
        }
        if (ar > peak) {
            peak = ar;
        }

        double kl = biquad_tick(&hp_l, biquad_tick(&sh_l, (double)vl));
        double kr = biquad_tick(&hp_r, biquad_tick(&sh_r, (double)vr));
        double e = kl * kl + kr * kr;
        total_k_sq += e;
        cur_sub += e;

        if (++sub_cnt >= hop_len) {
            sub_e[sub_idx] = cur_sub;
            sub_idx = (sub_idx + 1) & 3;
            if (sub_filled < 4) {
                sub_filled++;
            }
            if (sub_filled == 4) {
                double block_ms = (sub_e[0] + sub_e[1] + sub_e[2] + sub_e[3]) / block_len_d;
                if (block_ms >= gate_thresh) {
                    gated_sum += block_ms;
                    gated_cnt++;
                }
            }
            cur_sub = 0.0;
            sub_cnt = 0;
        }
    }
    free(interleaved);

    double meas_z = (gated_cnt > 0) ? (gated_sum / (double)gated_cnt) : (total_k_sq / (double)got);
    if (meas_z > 1e-10 && peak > 1e-5f) {
        double target_z = pow(10.0, (-18.0 + 0.691) / 10.0);
        float norm_g = ps_clampf((float)sqrt(target_z / meas_z), 0.15f, 12.0f);
        if (peak * norm_g > 0.92f) {
            norm_g = 0.92f / peak;
        }
        for (sf_count_t i = 0; i < got; i++) {
            new_l[i] *= norm_g;
            new_r[i] *= norm_g;
        }
    }

    *out_l = new_l;
    *out_r = new_r;
    *out_frames = (uint64_t)got;
    *out_sr = sr;
    return 0;
}

/** @brief Formats basename, duration, and detected root key into out_info for UI display. */
static void format_loaded_info(const char *path, uint64_t frames, double sr, int det_pc, char *out_info, size_t info_sz) {
    if (!out_info || info_sz == 0) {
        return;
    }
    double dur = (sr > 0.0) ? ((double)frames / sr) : 0.0;
    const char *base = strrchr(path, '/');
    base = base ? (base + 1) : path;
    if (det_pc >= 0) {
        snprintf(out_info, info_sz, "%s  (%.1fs · Key: %s)", base, dur, ps_note_name(det_pc));
    } else {
        snprintf(out_info, info_sz, "%s  (%.1fs · Atonal)", base, dur);
    }
}

PsEngine *ps_engine_create(double sample_rate) {
    PsEngine *eng = (PsEngine *)calloc(1, sizeof(PsEngine));
    if (!eng) {
        return NULL;
    }

    eng->fx = (PsFXDSP *)calloc(1, sizeof(PsFXDSP));
    if (!eng->fx) {
        free(eng);
        return NULL;
    }

    eng->sample_rate = (sample_rate > 0.0) ? sample_rate : 48000.0;
    ps_fx_configure_lengths(eng->fx, eng->sample_rate);
    eng->fx->dly_smooth_samples = (float)(0.480 * eng->sample_rate);
    pthread_mutex_init(&eng->fftw_plan_lock, NULL);
    pthread_mutex_init(&eng->custom_io_lock, NULL);
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        pthread_mutex_init(&eng->src[l].src_lock, NULL);
    }

    PsParams *p = &eng->params;
    atomic_store_explicit(&p->playing, 0, memory_order_relaxed);
    atomic_store_explicit(&p->win_idx, PS_WIN_32768, memory_order_relaxed);
    atomic_store_explicit(&p->target_key, 9, memory_order_relaxed); /* Default: A */
    atomic_store_explicit(&p->key_auto, 0, memory_order_relaxed);
    atomic_store_explicit(&p->scale_mode, PS_SCALE_MINOR, memory_order_relaxed);
    atomic_store_explicit(&p->mode_auto, 0, memory_order_relaxed);
    atomic_store_explicit(&p->modal_sieve, 0, memory_order_relaxed);
    atomic_store_explicit(&p->randomize, 0, memory_order_relaxed);
    atomic_store_explicit(&p->balance, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->breathe, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->tone_lfo, 0.30f, memory_order_relaxed);
    atomic_store_explicit(&p->swell_b, 0.85f, memory_order_relaxed);
    atomic_store_explicit(&p->drift_hold_sec, 24.0f, memory_order_relaxed);
    atomic_store_explicit(&p->volume, 0.80f, memory_order_relaxed);

    atomic_store_explicit(&p->fx_target, 1, memory_order_relaxed); /* Layer B only */
    atomic_store_explicit(&p->rev_mix, 0.48f, memory_order_relaxed);
    atomic_store_explicit(&p->rev_decay, 0.82f, memory_order_relaxed);
    atomic_store_explicit(&p->dly_mix, 0.36f, memory_order_relaxed);
    atomic_store_explicit(&p->dly_time_ms, 480.0f, memory_order_relaxed);
    atomic_store_explicit(&p->dly_fb, 0.55f, memory_order_relaxed);

    atomic_store_explicit(&p->rain_on, 0, memory_order_relaxed);
    atomic_store_explicit(&p->rain_level, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->waves_on, 0, memory_order_relaxed);
    atomic_store_explicit(&p->waves_level, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->creek_on, 0, memory_order_relaxed);
    atomic_store_explicit(&p->creek_level, 0.35f, memory_order_relaxed);

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        atomic_store_explicit(&p->mel_voice[v].enabled, 0, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].fx, 1, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].on_drift, 0, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].repeats, 1, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].trig, 0, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].level, 0.45f, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].spacing, 22.0f, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].ui_elapsed, 0.0f, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].ui_next, 22.0f, memory_order_relaxed);
    }
    atomic_store_explicit(&p->layer_d_dissolve, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->layer_d_tone_hz, 14000.0f, memory_order_relaxed);

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        atomic_store_explicit(&p->custom[s].mute, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].loop, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].key_lock, 1, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].fx, 1, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].on_drift, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].repeats, 1, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].spacing, 22.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].level, 0.50f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].loaded, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].detected_pc, -1, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].trig, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].swap_mute, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_swap_gain, 1.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_elapsed, 0.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_next, 22.0f, memory_order_relaxed);
    }

    atomic_store_explicit(&p->drift_change_seq, 0u, memory_order_relaxed);
    atomic_store_explicit(&p->stop_reset_seq, 0u, memory_order_relaxed);
    atomic_store_explicit(&p->ui_peak_l, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->ui_peak_r, 0.0f, memory_order_relaxed);

    /* Layer A (Base / Bed) defaults */
    atomic_store_explicit(&p->ui_peak_r, 0.0f, memory_order_relaxed);

    atomic_store_explicit(&p->layer[PS_LAYER_A].mute, 0, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].freeze, 0, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].ping_pong, 1, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].key_lock, 1, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].drift_on, 0, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].level, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].stretch, 14.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].pitch_semi, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].tone_hz, 3200.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].hpf_hz, 20.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].shimmer, 0.05f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].fifth, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].sub_oct, 0.10f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].seek_req, -1.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].trim_start, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].trim_end, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].swap_mute, 0, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].ui_pos_norm, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].ui_drift_semi, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].ui_swap_gain, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].ui_detected_pc, -1, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].ui_loaded, 0, memory_order_relaxed);

    /* Layer B (Atmosphere / Top) defaults */
    atomic_store_explicit(&p->layer[PS_LAYER_A].ui_loaded, 0, memory_order_relaxed);

    atomic_store_explicit(&p->layer[PS_LAYER_B].mute, 0, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].freeze, 0, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].ping_pong, 1, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].key_lock, 1, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].drift_on, 1, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].level, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].stretch, 18.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].pitch_semi, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].tone_hz, 7200.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].hpf_hz, 300.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].shimmer, 0.20f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].fifth, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].sub_oct, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].seek_req, -1.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].trim_start, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].trim_end, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].swap_mute, 0, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].ui_pos_norm, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].ui_drift_semi, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].ui_swap_gain, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].ui_detected_pc, -1, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].ui_loaded, 0, memory_order_relaxed);

    eng->smooth_vol = 0.80f;
    eng->smooth_gain_a = 1.0f;
    eng->smooth_gain_b = 1.0f;
    eng->swap_fade[PS_LAYER_A] = 1.0f;
    eng->swap_fade[PS_LAYER_B] = 1.0f;
    eng->mute_fade[PS_LAYER_A] = 1.0f;
    eng->mute_fade[PS_LAYER_B] = 1.0f;
    eng->breathe_phase_a = 0.0;
    eng->breathe_phase_b = 0.35;
    eng->swell_period_sec = 9.0;
    eng->accent_guard_sec = 10.0;
    eng->rt_rng = 0xA53C9E17u;
    eng->rain.drop_w_l = 0.18f;
    eng->rain.drop_w_r = 0.22f;
    eng->waves.wave_ph_r = 0.42;
    eng->creek.flow_ph_r = 0.37;
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        eng->melodic.v[v].next_trig_sec = 1.8;
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        eng->custom_swap_fade[s] = 1.0f;
        eng->custom_mute_fade[s] = 1.0f;
        eng->custom[s].next_trig_sec = (s == 1) ? 7.5 : 4.5;
        atomic_store_explicit(&eng->custom_state[s], PS_CUST_IDLE, memory_order_relaxed);
        atomic_store_explicit(&eng->custom_rt_busy[s], 0, memory_order_relaxed);
    }
    atomic_store_explicit(&eng->rec_state, PS_REC_IDLE, memory_order_relaxed);
    atomic_store_explicit(&eng->rec_rt_busy, 0, memory_order_relaxed);

    if (pthread_create(&eng->worker, NULL, ps_worker_thread_fn, eng) != 0) {
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            pthread_mutex_destroy(&eng->src[l].src_lock);
        }
        pthread_mutex_destroy(&eng->custom_io_lock);
        pthread_mutex_destroy(&eng->fftw_plan_lock);
        free(eng->fx);
        free(eng);
        return NULL;
    }
    return eng;
}

void ps_engine_destroy(PsEngine *eng) {
    if (!eng) {
        return;
    }
    ps_engine_rec_stop(eng);
    atomic_store_explicit(&eng->stop_worker, 1, memory_order_release);
    pthread_join(eng->worker, NULL);
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        pthread_mutex_destroy(&eng->src[l].src_lock);
        free(eng->src[l].src_l);
        free(eng->src[l].src_r);
    }
    pthread_mutex_destroy(&eng->custom_io_lock);
    pthread_mutex_destroy(&eng->fftw_plan_lock);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        free(eng->custom_l[s]);
        free(eng->custom_r[s]);
    }
    free(eng->fx);
    free(eng);
}

PsParams *ps_engine_params(PsEngine *eng) {
    return eng ? &eng->params : NULL;
}

void ps_engine_stop_reset(PsEngine *eng) {
    if (!eng) {
        return;
    }
    atomic_store_explicit(&eng->params.playing, 0, memory_order_release);
    atomic_store_explicit(&eng->params.layer[PS_LAYER_A].swap_mute, 0, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[PS_LAYER_B].swap_mute, 0, memory_order_relaxed);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        atomic_store_explicit(&eng->params.custom[s].swap_mute, 0, memory_order_relaxed);
    }
    atomic_store_explicit(&eng->swap_wait[PS_LAYER_A], 0, memory_order_release);
    atomic_store_explicit(&eng->swap_wait[PS_LAYER_B], 0, memory_order_release);
    atomic_fetch_add_explicit(&eng->params.stop_reset_seq, 1u, memory_order_release);
}

int ps_engine_load_file(PsEngine *eng, int layer_idx, const char *path, char *out_info, size_t info_sz) {
    if (!eng || layer_idx < 0 || layer_idx >= PS_LAYER_COUNT || !path || path[0] == '\0') {
        return -1;
    }

    float *new_l = NULL, *new_r = NULL;
    uint64_t frames = 0;
    double src_sr = 0.0;
    if (load_stereo_normalized(path, &new_l, &new_r, &frames, &src_sr) != 0) {
        return -1;
    }

    int det_pc = ps_detect_root_pitch(eng, new_l, new_r, frames, src_sr);

    PsLayerSource *ls = &eng->src[layer_idx];
    pthread_mutex_lock(&ls->src_lock);
    free(ls->src_l);
    free(ls->src_r);
    ls->src_l = new_l;
    ls->src_r = new_r;
    ls->src_frames = frames;
    ls->src_sr = src_sr;
    ls->src_gen++;
    if (atomic_load_explicit(&eng->params.layer[layer_idx].swap_mute, memory_order_relaxed) != 0) {
        atomic_store_explicit(&eng->swap_wait[layer_idx], 1, memory_order_release);
    }
    pthread_mutex_unlock(&ls->src_lock);

    atomic_store_explicit(&eng->params.layer[layer_idx].trim_start, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[layer_idx].trim_end, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[layer_idx].ui_detected_pc, det_pc, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[layer_idx].ui_loaded, 1, memory_order_release);
    format_loaded_info(path, frames, src_sr, det_pc, out_info, info_sz);
    return 0;
}

/** @brief Renders a 6.0 s built-in Layer D Bell (Layer A) or Sparkle (Layer B) seed into a spectral layer. */
int ps_engine_load_builtin(PsEngine *eng, int layer_idx, char *out_info, size_t info_sz) {
    if (!eng || layer_idx < 0 || layer_idx >= PS_LAYER_COUNT) {
        return -1;
    }

    double sr = (eng->sample_rate > 0.0) ? eng->sample_rate : 48000.0;
    uint64_t frames = (uint64_t)llround(6.0 * sr);
    float *new_l = (float *)calloc((size_t)frames, sizeof(float));
    float *new_r = (float *)calloc((size_t)frames, sizeof(float));
    if (!new_l || !new_r) {
        free(new_l);
        free(new_r);
        return -1;
    }

    PsMelodicDSP mel;
    memset(&mel, 0, sizeof(mel));
    PsMelVoiceCfg cfg[PS_MEL_VOICE_COUNT];
    memset(cfg, 0, sizeof(cfg));
    int voice = (layer_idx == PS_LAYER_A) ? PS_MEL_VOICE_BELL : PS_MEL_VOICE_SPARKLE;
    cfg[voice].enabled = 1;
    cfg[voice].fx = 0;
    cfg[voice].repeats = 1;
    cfg[voice].level = 1.0f;
    cfg[voice].spacing = 60.0f;

    double guard_sec = 10.0;
    int last_slot = 0;
    uint32_t rng = (layer_idx == PS_LAYER_A) ? 0x2468ACE1u : 0x13579BDFu;
    float peak = 0.0f;

    for (uint64_t i = 0; i < frames; i++) {
        cfg[voice].manual_trig = (i == 0) ? 1 : 0;
        float dl = 0.0f, dr = 0.0f, fl = 0.0f, fr = 0.0f;
        ps_melodic_process_sample(&mel, cfg, 9, PS_SCALE_MINOR, 0, 0, 0, &guard_sec, &last_slot, &rng, sr, &dl, &dr, &fl, &fr);
        new_l[i] = dl;
        new_r[i] = dr;
        float al = fabsf(dl);
        float ar = fabsf(dr);
        if (al > peak) {
            peak = al;
        }
        if (ar > peak) {
            peak = ar;
        }
    }

    if (peak > 1e-5f) {
        float g = 0.85f / peak;
        for (uint64_t i = 0; i < frames; i++) {
            new_l[i] *= g;
            new_r[i] *= g;
        }
    }

    PsLayerSource *ls = &eng->src[layer_idx];
    pthread_mutex_lock(&ls->src_lock);
    free(ls->src_l);
    free(ls->src_r);
    ls->src_l = new_l;
    ls->src_r = new_r;
    ls->src_frames = frames;
    ls->src_sr = sr;
    ls->src_gen++;
    pthread_mutex_unlock(&ls->src_lock);

    atomic_store_explicit(&eng->params.layer[layer_idx].trim_start, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[layer_idx].trim_end, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[layer_idx].ui_detected_pc, 9, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[layer_idx].ui_loaded, 1, memory_order_release);

    if (out_info && info_sz > 0) {
        snprintf(out_info, info_sz, "%s  (6.0s · Key: A)", (layer_idx == PS_LAYER_A) ? "Built-in: Bronze Bell" : "Built-in: Sparkle");
    }
    return 0;
}

void ps_engine_clear_layer(PsEngine *eng, int layer_idx) {
    if (!eng || layer_idx < 0 || layer_idx >= PS_LAYER_COUNT) {
        return;
    }
    atomic_store_explicit(&eng->params.layer[layer_idx].ui_loaded, 0, memory_order_release);
    atomic_store_explicit(&eng->params.layer[layer_idx].ui_detected_pc, -1, memory_order_relaxed);
    atomic_store_explicit(&eng->swap_wait[layer_idx], 0, memory_order_release);
    PsLayerSource *ls = &eng->src[layer_idx];
    pthread_mutex_lock(&ls->src_lock);
    free(ls->src_l);
    free(ls->src_r);
    ls->src_l = NULL;
    ls->src_r = NULL;
    ls->src_frames = 0;
    ls->src_gen++;
    pthread_mutex_unlock(&ls->src_lock);
    atomic_store_explicit(&eng->params.layer[layer_idx].trim_start, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[layer_idx].trim_end, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[layer_idx].ui_pos_norm, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->params.layer[layer_idx].ui_drift_semi, 0.0f, memory_order_relaxed);
}

double ps_engine_layer_duration(PsEngine *eng, int layer_idx) {
    if (!eng || layer_idx < 0 || layer_idx >= PS_LAYER_COUNT) {
        return 0.0;
    }
    PsLayerSource *ls = &eng->src[layer_idx];
    double dur = 0.0;
    pthread_mutex_lock(&ls->src_lock);
    if (ls->src_frames > 0 && ls->src_sr > 0.0) {
        dur = (double)ls->src_frames / ls->src_sr;
    }
    pthread_mutex_unlock(&ls->src_lock);
    return dur;
}

/** @brief Loads an unstretched custom audio file into slot 0/1 with export-safe lock and bounded RT drain. */
int ps_engine_load_custom(PsEngine *eng, int slot, const char *path, char *out_info, size_t info_sz) {
    if (!eng || slot < 0 || slot >= PS_CUSTOM_SLOTS || !path || path[0] == '\0') {
        return -1;
    }

    float *new_l = NULL, *new_r = NULL;
    uint64_t frames = 0;
    double src_sr = 0.0;
    if (load_stereo_normalized(path, &new_l, &new_r, &frames, &src_sr) != 0) {
        return -1;
    }

    int det_pc = ps_detect_root_pitch(eng, new_l, new_r, frames, src_sr);
    uint64_t max_acc = (uint64_t)(12.0 * src_sr);
    uint64_t acc_frames = (frames > max_acc) ? max_acc : frames;

    pthread_mutex_lock(&eng->custom_io_lock);
    int prev_ready = (eng->custom_l[slot] != NULL && eng->custom_r[slot] != NULL);
    atomic_store_explicit(&eng->custom_state[slot], PS_CUST_DRAINING, memory_order_seq_cst);
    int tries = 0;
    while (atomic_load_explicit(&eng->custom_rt_busy[slot], memory_order_seq_cst) != 0 && tries < 2000) {
        usleep(500);
        tries++;
    }
    if (atomic_load_explicit(&eng->custom_rt_busy[slot], memory_order_seq_cst) != 0) {
        atomic_store_explicit(&eng->custom_state[slot], prev_ready ? PS_CUST_READY : PS_CUST_IDLE, memory_order_seq_cst);
        pthread_mutex_unlock(&eng->custom_io_lock);
        free(new_l);
        free(new_r);
        return -1;
    }

    free(eng->custom_l[slot]);
    free(eng->custom_r[slot]);
    eng->custom_l[slot] = new_l;
    eng->custom_r[slot] = new_r;
    eng->custom_frames[slot] = frames;
    eng->custom_accent_frames[slot] = acc_frames;
    eng->custom_sr[slot] = src_sr;
    eng->custom_gen[slot]++;

    atomic_store_explicit(&eng->params.custom[slot].detected_pc, det_pc, memory_order_relaxed);
    atomic_store_explicit(&eng->params.custom[slot].loaded, 1, memory_order_release);
    atomic_store_explicit(&eng->custom_state[slot], PS_CUST_READY, memory_order_seq_cst);
    pthread_mutex_unlock(&eng->custom_io_lock);
    format_loaded_info(path, frames, src_sr, det_pc, out_info, info_sz);
    return 0;
}

/** @brief Unloads a Layer D custom sample slot cleanly with export-safe lock and bounded RT drain. */
void ps_engine_clear_custom(PsEngine *eng, int slot) {
    if (!eng || slot < 0 || slot >= PS_CUSTOM_SLOTS) {
        return;
    }
    pthread_mutex_lock(&eng->custom_io_lock);
    atomic_store_explicit(&eng->params.custom[slot].loaded, 0, memory_order_release);
    atomic_store_explicit(&eng->params.custom[slot].detected_pc, -1, memory_order_relaxed);

    atomic_store_explicit(&eng->custom_state[slot], PS_CUST_DRAINING, memory_order_seq_cst);
    int tries = 0;
    while (atomic_load_explicit(&eng->custom_rt_busy[slot], memory_order_seq_cst) != 0 && tries < 2000) {
        usleep(500);
        tries++;
    }
    if (atomic_load_explicit(&eng->custom_rt_busy[slot], memory_order_seq_cst) != 0) {
        pthread_mutex_unlock(&eng->custom_io_lock);
        return;
    }

    free(eng->custom_l[slot]);
    free(eng->custom_r[slot]);
    eng->custom_l[slot] = NULL;
    eng->custom_r[slot] = NULL;
    eng->custom_frames[slot] = 0;
    eng->custom_accent_frames[slot] = 0;
    eng->custom_gen[slot]++;
    atomic_store_explicit(&eng->custom_state[slot], PS_CUST_IDLE, memory_order_seq_cst);
    pthread_mutex_unlock(&eng->custom_io_lock);
}

void ps_engine_process(PsEngine *eng, float *out_l, float *out_r, uint32_t nframes, double sample_rate) {
    if (!eng || !out_l || !out_r || nframes == 0 || sample_rate <= 0.0) {
        return;
    }

    PsParams *p = &eng->params;
    PsFXDSP *fx = eng->fx;
    if (fx && fabs(fx->last_sr - sample_rate) > 1.0) {
        ps_fx_configure_lengths(fx, sample_rate);
    }

    int playing = atomic_load_explicit(&p->playing, memory_order_acquire);
    int loaded_a = atomic_load_explicit(&p->layer[PS_LAYER_A].ui_loaded, memory_order_acquire);
    int loaded_b = atomic_load_explicit(&p->layer[PS_LAYER_B].ui_loaded, memory_order_acquire);

    uint32_t cur_stop_seq = atomic_load_explicit(&p->stop_reset_seq, memory_order_acquire);
    if (cur_stop_seq != eng->rt_stop_seq) {
        eng->rt_stop_seq = cur_stop_seq;
        eng->rt_flush_pending = 1;
        eng->swell_phase = 0.0;
        eng->drift_turn = 0;
        eng->accent_guard_sec = 10.0;
        eng->last_accent_slot = 0;

        for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
            eng->mel_audition[v] = 0;
            PsMelVoiceDSP *vd = &eng->melodic.v[v];
            vd->trig_timer = 0.0;
            vd->next_trig_sec = 1.8;
            vd->last_spacing = 0.0f;
            vd->note_step = 0;
            vd->rep_left = 0;
            vd->rep_timer = 0.0;
            vd->spk_left = 0;
            vd->th_active = 0;
            for (int k = 0; k < PS_LC_PARTIALS; k++) {
                vd->amp[k] = 0.0f;
            }
        }

        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            eng->cust_audition[s] = 0;
            eng->custom[s].loop_pos = 0.0;
            eng->custom[s].loop_fade = 0.0f;
            eng->custom[s].trig_timer = 0.0;
            eng->custom[s].next_trig_sec = (s == 1) ? 7.5 : 4.5;
            eng->custom[s].last_spacing = 0.0f;
            eng->custom[s].rep_left = 0;
            eng->custom[s].rep_timer = 0.0;
            for (int v = 0; v < PS_CUSTOM_VOICES; v++) {
                eng->custom[s].voices[v].active = 0;
            }
        }
    }
    if (playing) {
        eng->rt_flush_pending = 0;
    }

    int rain_on = atomic_load_explicit(&p->rain_on, memory_order_relaxed);
    rain_on = (rain_on < 0) ? 0 : ((rain_on > 2) ? 2 : rain_on);
    float rain_lvl = ps_clampf(atomic_load_explicit(&p->rain_level, memory_order_relaxed), 0.0f, 1.0f);
    int waves_on = atomic_load_explicit(&p->waves_on, memory_order_relaxed);
    waves_on = (waves_on < 0) ? 0 : ((waves_on > 2) ? 2 : waves_on);
    float waves_lvl = ps_clampf(atomic_load_explicit(&p->waves_level, memory_order_relaxed), 0.0f, 1.0f);
    int creek_on = atomic_load_explicit(&p->creek_on, memory_order_relaxed);
    creek_on = (creek_on < 0) ? 0 : ((creek_on > 2) ? 2 : creek_on);
    float creek_lvl = ps_clampf(atomic_load_explicit(&p->creek_level, memory_order_relaxed), 0.0f, 1.0f);

    PsMelVoiceCfg mel_cfg[PS_MEL_VOICE_COUNT];
    int mel_man_trig[PS_MEL_VOICE_COUNT];
    int d1_tonal_wants[3] = {0, 0, 0};
    int any_mel_on = 0;
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        PsMelVoiceParams *vp = &p->mel_voice[v];
        int en_v = atomic_load_explicit(&vp->enabled, memory_order_relaxed);
        mel_cfg[v].enabled = (en_v < 0) ? 0 : ((en_v > 3) ? 3 : en_v);
        mel_cfg[v].fx = atomic_load_explicit(&vp->fx, memory_order_relaxed) ? 1 : 0;
        mel_cfg[v].on_drift = atomic_load_explicit(&vp->on_drift, memory_order_relaxed) ? 1 : 0;
        mel_cfg[v].repeats = atomic_load_explicit(&vp->repeats, memory_order_relaxed);
        mel_cfg[v].manual_trig = 0;
        mel_cfg[v].drift_trig = 0;
        mel_cfg[v].level = ps_clampf(atomic_load_explicit(&vp->level, memory_order_relaxed), 0.0f, 1.0f);
        mel_cfg[v].spacing = ps_clampf(atomic_load_explicit(&vp->spacing, memory_order_relaxed), 1.0f, 60.0f);
        mel_man_trig[v] = atomic_exchange_explicit(&vp->trig, 0, memory_order_relaxed) ? 1 : 0;
        if (mel_cfg[v].enabled) {
            any_mel_on = 1;
            if (v < 3 && mel_cfg[v].on_drift) {
                d1_tonal_wants[v] = 1;
            }
        }
    }
    int d1_thunder_wants = (mel_cfg[PS_MEL_VOICE_THUNDER].enabled && mel_cfg[PS_MEL_VOICE_THUNDER].on_drift) ? 1 : 0;
    float d_dissolve = ps_clampf(atomic_load_explicit(&p->layer_d_dissolve, memory_order_relaxed), 0.0f, 1.0f);
    float d_tone_hz = ps_clampf(atomic_load_explicit(&p->layer_d_tone_hz, memory_order_relaxed), 400.0f, 14000.0f);

    int target_key = atomic_load_explicit(&p->target_key, memory_order_relaxed) % 12;
    if (target_key < 0) {
        target_key += 12;
    }
    int scale_mode = atomic_load_explicit(&p->scale_mode, memory_order_relaxed);
    int randomize = atomic_load_explicit(&p->randomize, memory_order_relaxed) ? 1 : 0;
    int any_drift_on = (loaded_a && atomic_load_explicit(&p->layer[PS_LAYER_A].drift_on, memory_order_relaxed)) ||
                       (loaded_b && atomic_load_explicit(&p->layer[PS_LAYER_B].drift_on, memory_order_relaxed));

    int cust_loaded[PS_CUSTOM_SLOTS], cust_mute[PS_CUSTOM_SLOTS], cust_loop[PS_CUSTOM_SLOTS], cust_klock[PS_CUSTOM_SLOTS], cust_fx[PS_CUSTOM_SLOTS];
    int cust_on_drift[PS_CUSTOM_SLOTS], cust_repeats[PS_CUSTOM_SLOTS], cust_swap_mute[PS_CUSTOM_SLOTS], cust_man_trig[PS_CUSTOM_SLOTS];
    int cust_drift_only[PS_CUSTOM_SLOTS], d2_wants[PS_CUSTOM_SLOTS];
    float cust_spacing[PS_CUSTOM_SLOTS], cust_lvl[PS_CUSTOM_SLOTS];
    double cust_pitch_ratio[PS_CUSTOM_SLOTS];
    int any_cust_loaded = 0;

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        PsCustomParams *cp = &p->custom[s];
        cust_loaded[s] = atomic_load_explicit(&cp->loaded, memory_order_acquire) ? 1 : 0;
        cust_mute[s] = atomic_load_explicit(&cp->mute, memory_order_relaxed) ? 1 : 0;
        cust_loop[s] = atomic_load_explicit(&cp->loop, memory_order_relaxed) ? 1 : 0;
        cust_klock[s] = atomic_load_explicit(&cp->key_lock, memory_order_relaxed) ? 1 : 0;
        cust_fx[s] = atomic_load_explicit(&cp->fx, memory_order_relaxed) ? 1 : 0;
        cust_on_drift[s] = atomic_load_explicit(&cp->on_drift, memory_order_relaxed) ? 1 : 0;
        cust_repeats[s] = atomic_load_explicit(&cp->repeats, memory_order_relaxed);
        cust_spacing[s] = ps_clampf(atomic_load_explicit(&cp->spacing, memory_order_relaxed), 1.0f, 60.0f);
        cust_lvl[s] = ps_clampf(atomic_load_explicit(&cp->level, memory_order_relaxed), 0.0f, 1.0f);
        cust_swap_mute[s] = atomic_load_explicit(&cp->swap_mute, memory_order_relaxed) ? 1 : 0;
        cust_man_trig[s] = atomic_exchange_explicit(&cp->trig, 0, memory_order_relaxed) ? 1 : 0;
        int det_pc = atomic_load_explicit(&cp->detected_pc, memory_order_relaxed);
        int shift = (cust_klock[s] && det_pc >= 0) ? ps_shortest_key_shift(det_pc, target_key) : 0;
        cust_pitch_ratio[s] = pow(2.0, (double)shift / 12.0);
        cust_drift_only[s] = (cust_on_drift[s] && any_drift_on) ? 1 : 0;
        d2_wants[s] = (cust_loaded[s] && !cust_loop[s] && cust_on_drift[s]) ? 1 : 0;
        if (cust_loaded[s]) {
            any_cust_loaded = 1;
        }
    }

    uint32_t cur_drift_seq = atomic_load_explicit(&p->drift_change_seq, memory_order_acquire);
    int mel_drift_trig[PS_MEL_VOICE_COUNT] = {0, 0, 0, 0};
    int cust_drift_trig[PS_CUSTOM_SLOTS] = {0, 0};
    if (cur_drift_seq != eng->last_drift_seq) {
        eng->last_drift_seq = cur_drift_seq;
        ps_pick_drift_accent(d1_tonal_wants, d1_thunder_wants, d2_wants, randomize, &eng->drift_turn, &eng->rt_rng, mel_drift_trig, cust_drift_trig);
    }

    int any_active = (loaded_a || loaded_b || rain_on || waves_on || creek_on || any_mel_on || any_cust_loaded);

    float target_vol = ps_clampf(atomic_load_explicit(&p->volume, memory_order_relaxed), 0.0f, 1.0f);
    float bal = ps_clampf(atomic_load_explicit(&p->balance, memory_order_relaxed), -1.0f, 1.0f);
    float breathe = ps_clampf(atomic_load_explicit(&p->breathe, memory_order_relaxed), 0.0f, 1.0f);
    float swell_b = ps_clampf(atomic_load_explicit(&p->swell_b, memory_order_relaxed), 0.0f, 1.0f);

    int fx_target = atomic_load_explicit(&p->fx_target, memory_order_relaxed);
    float rev_mix = ps_clampf(atomic_load_explicit(&p->rev_mix, memory_order_relaxed), 0.0f, 1.0f);
    float rev_decay = ps_clampf(atomic_load_explicit(&p->rev_decay, memory_order_relaxed), 0.0f, 1.0f);
    float dly_mix = ps_clampf(atomic_load_explicit(&p->dly_mix, memory_order_relaxed), 0.0f, 1.0f);
    float dly_ms = ps_clampf(atomic_load_explicit(&p->dly_time_ms, memory_order_relaxed), 120.0f, 1200.0f);
    float dly_fb = ps_clampf(atomic_load_explicit(&p->dly_fb, memory_order_relaxed), 0.0f, 0.82f);

    PsFXBlockCfg fx_cfg;
    ps_fx_prepare_block(&fx_cfg, sample_rate, fx_target, rev_mix, rev_decay, dly_mix, dly_ms, dly_fb, d_tone_hz);

    float lvl_a = ps_clampf(atomic_load_explicit(&p->layer[PS_LAYER_A].level, memory_order_relaxed), 0.0f, 2.0f);
    float lvl_b = ps_clampf(atomic_load_explicit(&p->layer[PS_LAYER_B].level, memory_order_relaxed), 0.0f, 2.0f);
    float bal_ga = 1.0f, bal_gb = 1.0f;
    ps_balance_gains(bal, &bal_ga, &bal_gb);
    float target_ga = bal_ga * lvl_a;
    float target_gb = bal_gb * lvl_b;

    double inv_sr = 1.0 / sample_rate;
    float smooth_c = 1.0f - expf((float)(-1.0 / (0.015 * sample_rate)));
    float fade_step = 1.0f / (float)(0.045 * sample_rate);
    float swap_step = 1.0f / (float)(2.5 * sample_rate);
    float cswap_step = 1.0f / (float)(2.0 * sample_rate);
    int swap_mute[2] = {atomic_load_explicit(&p->layer[PS_LAYER_A].swap_mute, memory_order_relaxed) ? 1 : 0,
                        atomic_load_explicit(&p->layer[PS_LAYER_B].swap_mute, memory_order_relaxed) ? 1 : 0};
    int layer_mute[2] = {atomic_load_explicit(&p->layer[PS_LAYER_A].mute, memory_order_relaxed) ? 1 : 0,
                         atomic_load_explicit(&p->layer[PS_LAYER_B].mute, memory_order_relaxed) ? 1 : 0};
    int sw_wait[2] = {atomic_load_explicit(&eng->swap_wait[PS_LAYER_A], memory_order_acquire),
                      atomic_load_explicit(&eng->swap_wait[PS_LAYER_B], memory_order_acquire)};
    uint32_t sw_ready[2] = {atomic_load_explicit(&eng->swap_ready_idx[PS_LAYER_A], memory_order_relaxed),
                            atomic_load_explicit(&eng->swap_ready_idx[PS_LAYER_B], memory_order_relaxed)};
    double inc_ba = 0.023 * inv_sr;
    double inc_bb = 0.037 * inv_sr;
    if (eng->swell_period_sec < 5.0) {
        eng->swell_period_sec = 9.0;
    }
    double inc_sw = (1.0 / eng->swell_period_sec) * inv_sr;
    float depth_a = 0.20f * breathe;
    float depth_b = 0.42f * breathe;

    int audible = (playing && any_active);
    uint32_t r_idx = atomic_load_explicit(&eng->ring_read, memory_order_relaxed);
    uint32_t w_idx = atomic_load_explicit(&eng->ring_write, memory_order_acquire);

    int cust_ready[PS_CUSTOM_SLOTS];
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        atomic_store_explicit(&eng->custom_rt_busy[s], 1, memory_order_seq_cst);
        cust_ready[s] = (atomic_load_explicit(&eng->custom_state[s], memory_order_seq_cst) == PS_CUST_READY);
    }
    atomic_store_explicit(&eng->rec_rt_busy, 1, memory_order_seq_cst);
    int rec_ready = (atomic_load_explicit(&eng->rec_state, memory_order_seq_cst) == PS_REC_ACTIVE && eng->rec != NULL);

    for (uint32_t i = 0; i < nframes; i++) {
        eng->smooth_vol += smooth_c * (target_vol - eng->smooth_vol);
        eng->smooth_gain_a += smooth_c * (target_ga - eng->smooth_gain_a);
        eng->smooth_gain_b += smooth_c * (target_gb - eng->smooth_gain_b);

        if (audible) {
            eng->play_fade += fade_step;
            if (eng->play_fade > 1.0f) {
                eng->play_fade = 1.0f;
            }
        } else {
            eng->play_fade -= fade_step;
            if (eng->play_fade < 0.0f) {
                eng->play_fade = 0.0f;
            }
        }

        if (eng->rt_flush_pending && eng->play_fade <= 1e-5f) {
            r_idx = w_idx;
            eng->rt_flush_pending = 0;
        }

        int l_on[2] = {loaded_a, loaded_b};
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            if (l_on[l]) {
                eng->layer_fade[l] += fade_step;
                if (eng->layer_fade[l] > 1.0f) {
                    eng->layer_fade[l] = 1.0f;
                }
            } else {
                eng->layer_fade[l] -= fade_step;
                if (eng->layer_fade[l] < 0.0f) {
                    eng->layer_fade[l] = 0.0f;
                }
            }

            if (layer_mute[l]) {
                eng->mute_fade[l] -= fade_step;
                if (eng->mute_fade[l] < 0.0f) {
                    eng->mute_fade[l] = 0.0f;
                }
            } else {
                eng->mute_fade[l] += fade_step;
                if (eng->mute_fade[l] > 1.0f) {
                    eng->mute_fade[l] = 1.0f;
                }
            }

            if (sw_wait[l] == 2 && (int32_t)(r_idx - sw_ready[l]) >= 0) {
                sw_wait[l] = 0;
                atomic_store_explicit(&eng->swap_wait[l], 0, memory_order_release);
            }

            int eff_mute = (swap_mute[l] || sw_wait[l] != 0) ? 1 : 0;
            if (!playing || !l_on[l]) {
                eng->swap_fade[l] = eff_mute ? 0.0f : 1.0f;
            } else if (eff_mute) {
                eng->swap_fade[l] -= swap_step;
                if (eng->swap_fade[l] < 0.0f) {
                    eng->swap_fade[l] = 0.0f;
                }
            } else if (eng->swap_fade[l] < 1.0f) {
                eng->swap_fade[l] += swap_step;
                if (eng->swap_fade[l] > 1.0f) {
                    eng->swap_fade[l] = 1.0f;
                }
            }
        }

        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            if (!playing || !cust_ready[s]) {
                eng->custom_swap_fade[s] = cust_swap_mute[s] ? 0.0f : 1.0f;
            } else if (cust_swap_mute[s]) {
                eng->custom_swap_fade[s] -= cswap_step;
                if (eng->custom_swap_fade[s] < 0.0f) {
                    eng->custom_swap_fade[s] = 0.0f;
                }
            } else if (eng->custom_swap_fade[s] < 1.0f) {
                eng->custom_swap_fade[s] += cswap_step;
                if (eng->custom_swap_fade[s] > 1.0f) {
                    eng->custom_swap_fade[s] = 1.0f;
                }
            }

            if (cust_mute[s]) {
                eng->custom_mute_fade[s] -= fade_step;
                if (eng->custom_mute_fade[s] < 0.0f) {
                    eng->custom_mute_fade[s] = 0.0f;
                }
            } else {
                eng->custom_mute_fade[s] += fade_step;
                if (eng->custom_mute_fade[s] > 1.0f) {
                    eng->custom_mute_fade[s] = 1.0f;
                }
            }
        }

        if (rain_on) {
            eng->rain.fade += fade_step;
            if (eng->rain.fade > 1.0f) {
                eng->rain.fade = 1.0f;
            }
        } else {
            eng->rain.fade -= fade_step;
            if (eng->rain.fade < 0.0f) {
                eng->rain.fade = 0.0f;
            }
        }
        if (waves_on) {
            eng->waves.fade += fade_step;
            if (eng->waves.fade > 1.0f) {
                eng->waves.fade = 1.0f;
            }
        } else {
            eng->waves.fade -= fade_step;
            if (eng->waves.fade < 0.0f) {
                eng->waves.fade = 0.0f;
            }
        }
        if (creek_on) {
            eng->creek.fade += fade_step;
            if (eng->creek.fade > 1.0f) {
                eng->creek.fade = 1.0f;
            }
        } else {
            eng->creek.fade -= fade_step;
            if (eng->creek.fade < 0.0f) {
                eng->creek.fade = 0.0f;
            }
        }

        if (eng->play_fade > 1e-5f) {
            ps_step_mod_lfo(&eng->breathe_phase_a, &eng->breathe_phase_b, &eng->swell_phase, &eng->swell_period_sec, &inc_sw, &eng->accent_guard_sec, inc_ba,
                            inc_bb, inv_sr, randomize, &eng->rt_rng);
        }

        float ba = 1.0f, bb = 1.0f, sw_gain = 1.0f;
        ps_eval_mod_gains(eng->breathe_phase_a, eng->breathe_phase_b, eng->swell_phase, depth_a, depth_b, swell_b, &ba, &bb, &sw_gain);

        float al_s = 0.0f, ar_s = 0.0f, bl_s = 0.0f, br_s = 0.0f;
        if (eng->play_fade > 1e-5f && (w_idx - r_idx) > 0u) {
            uint32_t idx = r_idx & PS_RING_MASK;
            al_s = eng->ring_l[PS_LAYER_A][idx];
            ar_s = eng->ring_r[PS_LAYER_A][idx];
            bl_s = eng->ring_l[PS_LAYER_B][idx];
            br_s = eng->ring_r[PS_LAYER_B][idx];
            r_idx++;
        }

        float bed_l = 0.0f, bed_r = 0.0f;
        if (eng->play_fade > 1e-5f) {
            if (eng->rain.fade > 1e-5f) {
                float rl = 0.0f, rr = 0.0f;
                ps_rain_process_sample(&eng->rain, (rain_on > 0) ? rain_on : 1, &eng->rt_rng, sample_rate, &rl, &rr);
                float rg = rain_lvl * eng->rain.fade * eng->play_fade;
                bed_l += rl * rg;
                bed_r += rr * rg;
            }
            if (eng->waves.fade > 1e-5f) {
                float wl = 0.0f, wr = 0.0f;
                ps_waves_process_sample(&eng->waves, (waves_on > 0) ? waves_on : 1, &eng->rt_rng, sample_rate, &wl, &wr);
                float wg = waves_lvl * eng->waves.fade * eng->play_fade;
                bed_l += wl * wg;
                bed_r += wr * wg;
            }
            if (eng->creek.fade > 1e-5f) {
                float cl = 0.0f, cr = 0.0f;
                ps_creek_process_sample(&eng->creek, (creek_on > 0) ? creek_on : 1, &eng->rt_rng, sample_rate, &cl, &cr);
                float cg = creek_lvl * eng->creek.fade * eng->play_fade;
                bed_l += cl * cg;
                bed_r += cr * cg;
            }
        }

        float d_acc_dry_l = 0.0f, d_acc_dry_r = 0.0f;
        float d_acc_fx_l = 0.0f, d_acc_fx_r = 0.0f;
        float d_loop_dry_l = 0.0f, d_loop_dry_r = 0.0f;
        float d_loop_fx_l = 0.0f, d_loop_fx_r = 0.0f;

        if (eng->play_fade > 1e-5f) {
            for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
                eng->mel_audition[v] = 0;
                mel_cfg[v].manual_trig = (i == 0) ? mel_man_trig[v] : 0;
                mel_cfg[v].drift_trig = (i == 0) ? mel_drift_trig[v] : 0;
            }
            ps_melodic_process_sample(&eng->melodic, mel_cfg, target_key, scale_mode, randomize, any_drift_on, 1, &eng->accent_guard_sec,
                                      &eng->last_accent_slot, &eng->rt_rng, sample_rate, &d_acc_dry_l, &d_acc_dry_r, &d_acc_fx_l, &d_acc_fx_r);
            d_acc_dry_l *= eng->play_fade;
            d_acc_dry_r *= eng->play_fade;
            d_acc_fx_l *= eng->play_fade;
            d_acc_fx_r *= eng->play_fade;
        } else {
            int any_aud = 0;
            for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
                if (i == 0 && mel_man_trig[v]) {
                    eng->mel_audition[v] = 1;
                }
                mel_cfg[v].manual_trig = (i == 0) ? mel_man_trig[v] : 0;
                mel_cfg[v].drift_trig = 0;
                if (eng->mel_audition[v]) {
                    any_aud = 1;
                }
            }
            if (any_aud) {
                ps_melodic_process_sample(&eng->melodic, mel_cfg, target_key, scale_mode, randomize, any_drift_on, 0, &eng->accent_guard_sec,
                                          &eng->last_accent_slot, &eng->rt_rng, sample_rate, &d_acc_dry_l, &d_acc_dry_r, &d_acc_fx_l, &d_acc_fx_r);
                for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
                    if (eng->mel_audition[v]) {
                        PsMelVoiceDSP *vd = &eng->melodic.v[v];
                        if (!vd->th_active && vd->spk_left == 0 && vd->rep_left == 0) {
                            int ringing = 0;
                            for (int k = 0; k < PS_LC_PARTIALS; k++) {
                                if (vd->amp[k] > 1e-6f) {
                                    ringing = 1;
                                    break;
                                }
                            }
                            if (!ringing) {
                                eng->mel_audition[v] = 0;
                            }
                        }
                    }
                }
            }
        }

        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            float cl = 0.0f, cr = 0.0f;
            if (cust_ready[s]) {
                int do_ct = (i == 0 && cust_man_trig[s] && !cust_loop[s]) ? 1 : 0;
                if (eng->play_fade > 1e-5f) {
                    eng->cust_audition[s] = 0;
                    int do_cd = (i == 0 && cust_drift_trig[s]) ? 1 : 0;
                    ps_custom_process_sample(&eng->custom[s], eng->custom_l[s], eng->custom_r[s], eng->custom_frames[s], eng->custom_accent_frames[s],
                                             eng->custom_sr[s], eng->custom_gen[s], cust_loop[s], cust_pitch_ratio[s], randomize, cust_spacing[s],
                                             cust_repeats[s], cust_drift_only[s], do_ct, do_cd, 4 + s, &eng->accent_guard_sec, &eng->last_accent_slot,
                                             &eng->rt_rng, sample_rate, &cl, &cr);
                    float csw_g = 0.5f * (1.0f - cosf((float)M_PI * eng->custom_swap_fade[s]));
                    float cg = cust_lvl[s] * eng->play_fade * csw_g * eng->custom_mute_fade[s];
                    cl *= cg;
                    cr *= cg;
                } else if (!cust_loop[s]) {
                    if (do_ct) {
                        eng->cust_audition[s] = 1;
                    }
                    if (eng->cust_audition[s]) {
                        double saved_t = eng->custom[s].trig_timer;
                        ps_custom_process_sample(&eng->custom[s], eng->custom_l[s], eng->custom_r[s], eng->custom_frames[s], eng->custom_accent_frames[s],
                                                 eng->custom_sr[s], eng->custom_gen[s], 0, cust_pitch_ratio[s], randomize, cust_spacing[s], cust_repeats[s], 1,
                                                 do_ct, 0, 4 + s, &eng->accent_guard_sec, &eng->last_accent_slot, &eng->rt_rng, sample_rate, &cl, &cr);
                        eng->custom[s].trig_timer = saved_t;
                        cl *= cust_lvl[s];
                        cr *= cust_lvl[s];
                        if (eng->custom[s].rep_left == 0) {
                            int active_v = 0;
                            for (int v = 0; v < PS_CUSTOM_VOICES; v++) {
                                if (eng->custom[s].voices[v].active) {
                                    active_v = 1;
                                    break;
                                }
                            }
                            if (!active_v) {
                                eng->cust_audition[s] = 0;
                            }
                        }
                    }
                } else {
                    eng->cust_audition[s] = 0;
                }
            } else {
                eng->cust_audition[s] = 0;
            }

            if (cust_loop[s]) {
                if (cust_fx[s]) {
                    d_loop_fx_l += cl;
                    d_loop_fx_r += cr;
                } else {
                    d_loop_dry_l += cl;
                    d_loop_dry_r += cr;
                }
            } else {
                if (cust_fx[s]) {
                    d_acc_fx_l += cl;
                    d_acc_fx_r += cr;
                } else {
                    d_acc_dry_l += cl;
                    d_acc_dry_r += cr;
                }
            }
        }

        float sw_ga = 0.5f * (1.0f - cosf((float)M_PI * eng->swap_fade[PS_LAYER_A]));
        float sw_gb = 0.5f * (1.0f - cosf((float)M_PI * eng->swap_fade[PS_LAYER_B]));
        float ga = eng->smooth_gain_a * eng->layer_fade[PS_LAYER_A] * eng->mute_fade[PS_LAYER_A] * sw_ga * ba * eng->play_fade;
        float gb = eng->smooth_gain_b * eng->layer_fade[PS_LAYER_B] * eng->mute_fade[PS_LAYER_B] * sw_gb * bb * sw_gain * eng->play_fade;

        float fl = 0.0f, fr = 0.0f;
        ps_mix_fx_sample(fx, &fx_cfg, d_dissolve, eng->smooth_vol, al_s * ga, ar_s * ga, bl_s * gb, br_s * gb, bed_l, bed_r, d_acc_dry_l, d_acc_dry_r,
                         d_acc_fx_l, d_acc_fx_r, d_loop_dry_l, d_loop_dry_r, d_loop_fx_l, d_loop_fx_r, &fl, &fr);
        out_l[i] = fl;
        out_r[i] = fr;
        if (rec_ready) {
            ps_rec_push_sample(eng->rec, fl, fr);
        }

        float pl = fabsf(fl);
        float pr = fabsf(fr);
        eng->peak_l = (pl > eng->peak_l) ? pl : (eng->peak_l * 0.9992f);
        eng->peak_r = (pr > eng->peak_r) ? pr : (eng->peak_r * 0.9992f);
    }

    atomic_store_explicit(&eng->rec_rt_busy, 0, memory_order_release);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        atomic_store_explicit(&eng->custom_rt_busy[s], 0, memory_order_release);
    }
    atomic_store_explicit(&eng->ring_read, r_idx, memory_order_release);

    if (eng->peak_l < 1e-5f) {
        eng->peak_l = 0.0f;
    }
    if (eng->peak_r < 1e-5f) {
        eng->peak_r = 0.0f;
    }
    atomic_store_explicit(&p->ui_peak_l, eng->peak_l, memory_order_relaxed);
    atomic_store_explicit(&p->ui_peak_r, eng->peak_r, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].ui_swap_gain, eng->swap_fade[PS_LAYER_A], memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].ui_swap_gain, eng->swap_fade[PS_LAYER_B], memory_order_relaxed);
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        atomic_store_explicit(&p->mel_voice[v].ui_elapsed, mel_cfg[v].enabled ? (float)eng->melodic.v[v].trig_timer : 0.0f, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].ui_next, (float)eng->melodic.v[v].next_trig_sec, memory_order_relaxed);
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        atomic_store_explicit(&p->custom[s].ui_swap_gain, eng->custom_swap_fade[s], memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_elapsed, (cust_ready[s] && !cust_loop[s]) ? (float)eng->custom[s].trig_timer : 0.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_next, (float)eng->custom[s].next_trig_sec, memory_order_relaxed);
    }
}
