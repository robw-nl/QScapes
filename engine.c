/**
 * @file engine.c
 * @brief Core lifecycle, audio file loading with RMS normalization, lock-free custom
 *        sample handshake, and RT-safe JACK callback for PaulStretch Lab.
 */

#include "internal.h"
#include "rhythm_loops.h"
#include <math.h>
#include <rubberband/rubberband-c.h>
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

_Static_assert(PS_RHYTHM_LOOP_COUNT == PS_RHYTHM_ANALOG_COUNT, "Rhythm loop count mismatch");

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

/** @brief Signature interval walks (semitones, folded to [-5..+5] without harsh +1/+6/+11 rubs) per mode for Mode-Aware Drift. */
const float PS_MODE_DRIFT_STEPS[PS_SCALE_COUNT][PS_DRIFT_STEPS] = {{0.0f, -5.0f, 3.0f, 5.0f, -2.0f, 0.0f},  {0.0f, -5.0f, 4.0f, 2.0f, -3.0f, 0.0f},
                                                                   {0.0f, -5.0f, -3.0f, 3.0f, 5.0f, 0.0f},  {0.0f, -5.0f, 2.0f, 4.0f, -3.0f, 0.0f},
                                                                   {0.0f, -5.0f, -4.0f, 3.0f, -2.0f, 0.0f}, {0.0f, -5.0f, 4.0f, -4.0f, -2.0f, 0.0f},
                                                                   {0.0f, -5.0f, -4.0f, 5.0f, 3.0f, 0.0f}};

const char *ps_note_name(int pc) {
    static const char *NAMES[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    if (pc < 0 || pc >= 12) {
        return "--";
    }
    return NAMES[pc];
}

double ps_calc_loop_rest_sec(double swap_int_sec, double clip_dur_sec, float crest) {
    if (swap_int_sec < 10.0) {
        return 0.0;
    }
    double rest;
    if (crest >= 3.5f) {
        rest = clip_dur_sec * 1.5;
        if (rest < 6.0) {
            rest = 6.0;
        }
        if (rest > 14.0) {
            rest = 14.0;
        }
    } else {
        rest = clip_dur_sec * 0.75;
        if (rest < 2.0) {
            rest = 2.0;
        }
        if (rest > 6.0) {
            rest = 6.0;
        }
    }
    if (rest > swap_int_sec * 0.45) {
        rest = swap_int_sec * 0.45;
    }
    return rest;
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

/** @brief Normalizes planar stereo float buffers in-place to target_lufs (gated K-weighted), with linear cap or C1 soft-knee transient tamer. */
static void ps_normalize_stereo_lufs(float *buf_l, float *buf_r, uint64_t frames, double sr, double target_lufs, float peak_cap, int soft_peak) {
    PsBiquad sh_l, hp_l, sh_r, hp_r;
    kweight_init(&sh_l, &hp_l, sr);
    kweight_init(&sh_r, &hp_r, sr);

    uint64_t hop_len = (uint64_t)llround(0.100 * sr);
    if (hop_len < 16u) {
        hop_len = 16u;
    }
    double block_len_d = (double)(hop_len * 4u);
    double gate_thresh = pow(10.0, (-45.0 + 0.691) / 10.0);

    double sub_e[4] = {0.0, 0.0, 0.0, 0.0};
    int sub_idx = 0;
    int sub_filled = 0;
    uint64_t sub_cnt = 0;
    double cur_sub = 0.0;
    double gated_sum = 0.0;
    uint64_t gated_cnt = 0;
    double total_k_sq = 0.0;
    float peak = 0.0f;

    for (uint64_t i = 0; i < frames; i++) {
        float vl = buf_l[i];
        float vr = buf_r[i];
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

    double meas_z = (gated_cnt > 0) ? (gated_sum / (double)gated_cnt) : (total_k_sq / (double)frames);
    if (meas_z > 1e-10 && peak > 1e-5f) {
        double target_z = pow(10.0, (target_lufs + 0.691) / 10.0);
        float norm_g = ps_clampf((float)sqrt(target_z / meas_z), 0.15f, 12.0f);
        if (!soft_peak) {
            if (peak * norm_g > peak_cap) {
                norm_g = peak_cap / peak;
            }
            for (uint64_t i = 0; i < frames; i++) {
                buf_l[i] *= norm_g;
                buf_r[i] *= norm_g;
            }
        } else {
            float knee = 0.78f;
            float span = (peak_cap > knee + 0.02f) ? (peak_cap - knee) : 0.14f;
            for (uint64_t i = 0; i < frames; i++) {
                float vl = buf_l[i] * norm_g;
                float vr = buf_r[i] * norm_g;
                float al = fabsf(vl);
                float ar = fabsf(vr);
                if (al > knee) {
                    float y = knee + span * tanhf((al - knee) / span);
                    vl = (vl < 0.0f) ? -y : y;
                }
                if (ar > knee) {
                    float y = knee + span * tanhf((ar - knee) / span);
                    vr = (vr < 0.0f) ? -y : y;
                }
                buf_l[i] = vl;
                buf_r[i] = vr;
            }
        }
    }
}

/** @brief Loads and normalizes an audio file to ~-18 LUFS (gated K-weighted, 0.78 peak cap) into planar stereo float buffers. */
int ps_load_stereo_normalized(const char *path, float **out_l, float **out_r, uint64_t *out_frames, double *out_sr) {
    SF_INFO sfinfo;
    memset(&sfinfo, 0, sizeof(sfinfo));
    SNDFILE *sf = sf_open(path, SFM_READ, &sfinfo);
    if (!sf) {
        fprintf(stderr, "[QScapes] Audio open failed (%s): %s\n", path, sf_strerror(NULL));
        return -1;
    }

    if (sfinfo.frames < 64 || sfinfo.channels < 1 || sfinfo.channels > 32 || sfinfo.samplerate < 8000) {
        fprintf(stderr, "[QScapes] Unsupported audio format (%s): frames=%lld ch=%d sr=%d\n", path, (long long)sfinfo.frames, sfinfo.channels,
                sfinfo.samplerate);
        sf_close(sf);
        return -1;
    }

    uint64_t frames = (uint64_t)sfinfo.frames;
    int ch = sfinfo.channels;
    double sr = (double)sfinfo.samplerate;
    uint64_t max_frames = (uint64_t)sfinfo.samplerate * 3600u;
    if (frames > max_frames || frames > (uint64_t)(SIZE_MAX / ((size_t)ch * sizeof(float)))) {
        fprintf(stderr, "[QScapes] Audio file exceeds 1-hour safety limit (%s): frames=%llu\n", path, (unsigned long long)frames);
        sf_close(sf);
        return -1;
    }
    float *interleaved = (float *)malloc((size_t)(frames * (uint64_t)ch) * sizeof(float));
    float *new_l = (float *)malloc((size_t)frames * sizeof(float));
    float *new_r = (float *)malloc((size_t)frames * sizeof(float));
    if (!interleaved || !new_l || !new_r) {
        fprintf(stderr, "[QScapes] Out of memory loading audio (%s): frames=%llu ch=%d\n", path, (unsigned long long)frames, ch);
        free(interleaved);
        free(new_l);
        free(new_r);
        sf_close(sf);
        return -1;
    }

    sf_count_t got = sf_readf_float(sf, interleaved, sfinfo.frames);
    if (got < 64) {
        fprintf(stderr, "[QScapes] Audio decode failed/too short (%s): got=%lld (%s)\n", path, (long long)got, sf_strerror(sf));
        sf_close(sf);
        free(interleaved);
        free(new_l);
        free(new_r);
        return -1;
    }
    sf_close(sf);

    for (sf_count_t i = 0; i < got; i++) {
        new_l[i] = (ch == 1) ? interleaved[i] : interleaved[i * ch + 0];
        new_r[i] = (ch == 1) ? interleaved[i] : interleaved[i * ch + 1];
    }
    free(interleaved);

    ps_normalize_stereo_lufs(new_l, new_r, (uint64_t)got, sr, -18.0, 0.88f, 0);

    *out_l = new_l;
    *out_r = new_r;
    *out_frames = (uint64_t)got;
    *out_sr = sr;
    return 0;
}

/** @brief In-memory virtual I/O cursor for decoding embedded FLAC assets via libsndfile. */
typedef struct {
    const uint8_t *data;
    sf_count_t size;
    sf_count_t pos;
} PsMemVio;

static sf_count_t ps_vio_get_filelen(void *ud) {
    return ((PsMemVio *)ud)->size;
}

static sf_count_t ps_vio_seek(sf_count_t offset, int whence, void *ud) {
    PsMemVio *m = (PsMemVio *)ud;
    sf_count_t np = m->pos;
    if (whence == SEEK_SET) {
        np = offset;
    } else if (whence == SEEK_CUR) {
        np = m->pos + offset;
    } else if (whence == SEEK_END) {
        np = m->size + offset;
    }
    if (np < 0) {
        np = 0;
    }
    if (np > m->size) {
        np = m->size;
    }
    m->pos = np;
    return np;
}

static sf_count_t ps_vio_read(void *ptr, sf_count_t count, void *ud) {
    PsMemVio *m = (PsMemVio *)ud;
    if (count <= 0 || m->pos >= m->size) {
        return 0;
    }
    sf_count_t avail = m->size - m->pos;
    sf_count_t take = (count < avail) ? count : avail;
    memcpy(ptr, m->data + m->pos, (size_t)take);
    m->pos += take;
    return take;
}

static sf_count_t ps_vio_write(const void *ptr, sf_count_t count, void *ud) {
    (void)ptr;
    (void)count;
    (void)ud;
    return 0;
}

static sf_count_t ps_vio_tell(void *ud) {
    return ((PsMemVio *)ud)->pos;
}

/** @brief Decodes and normalizes an embedded FLAC asset from .rodata into planar stereo float buffers. */
static int ps_decode_embedded_flac(const PsRhythmLoopAsset *asset, float **out_l, float **out_r, uint64_t *out_frames, double *out_sr) {
    if (!asset || !asset->start || asset->end <= asset->start) {
        return -1;
    }
    PsMemVio vio = {asset->start, (sf_count_t)ps_rhythm_loop_size(asset), 0};
    SF_VIRTUAL_IO sfvio = {ps_vio_get_filelen, ps_vio_seek, ps_vio_read, ps_vio_write, ps_vio_tell};
    SF_INFO sfinfo;
    memset(&sfinfo, 0, sizeof(sfinfo));
    SNDFILE *sf = sf_open_virtual(&sfvio, SFM_READ, &sfinfo, &vio);
    if (!sf) {
        fprintf(stderr, "[QScapes] Embedded rhythm decode failed (%s): %s\n", asset->label, sf_strerror(NULL));
        return -1;
    }
    if (sfinfo.frames < 64 || sfinfo.channels < 1 || sfinfo.channels > 8 || sfinfo.samplerate < 8000) {
        sf_close(sf);
        return -1;
    }
    uint64_t frames = (uint64_t)sfinfo.frames;
    int ch = sfinfo.channels;
    double sr = (double)sfinfo.samplerate;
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
    for (sf_count_t i = 0; i < got; i++) {
        new_l[i] = (ch == 1) ? interleaved[i] : interleaved[i * ch + 0];
        new_r[i] = (ch == 1) ? interleaved[i] : interleaved[i * ch + 1];
    }
    free(interleaved);

    ps_normalize_stereo_lufs(new_l, new_r, (uint64_t)got, sr, -17.0, 0.92f, 1);

    *out_l = new_l;
    *out_r = new_r;
    *out_frames = (uint64_t)got;
    *out_sr = sr;
    return 0;
}

/** @brief Formats basename, duration, and optionally detected root key into out_info for UI display. */
static void format_loaded_info(const char *path, uint64_t frames, double sr, int det_pc, int show_key, char *out_info, size_t info_sz) {
    if (!out_info || info_sz == 0) {
        return;
    }
    double dur = (sr > 0.0) ? ((double)frames / sr) : 0.0;
    const char *base = strrchr(path, '/');
    base = base ? (base + 1) : path;
    if (!show_key) {
        snprintf(out_info, info_sz, "%s  (%.1fs)", base, dur);
    } else if (det_pc >= 0) {
        snprintf(out_info, info_sz, "%s  (%.1fs · Key: %s)", base, dur, ps_note_name(det_pc));
    } else {
        snprintf(out_info, info_sz, "%s  (%.1fs · Atonal)", base, dur);
    }
}

/** @brief Dedicated background worker thread running off-RT RubberBand pitch-shifts (Layer D) and loop stretches (Rhythm). */
static void *ps_pitch_worker_fn(void *arg) {
    PsEngine *eng = (PsEngine *)arg;
    while (!atomic_load_explicit(&eng->stop_worker, memory_order_acquire)) {
        ps_engine_sync_custom_pitch(eng);
        ps_engine_sync_rhythm_loop(eng);
        usleep(10000);
    }
    return NULL;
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

    double sr = (sample_rate > 0.0) ? sample_rate : 48000.0;
    atomic_store_explicit(&eng->sample_rate, (int)llround(sr), memory_order_relaxed);
    ps_fx_configure_lengths(eng->fx, sr);
    eng->fx->dly_smooth_samples = (float)(0.480 * sr);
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
    atomic_store_explicit(&p->ref_a_hz, 440.0f, memory_order_relaxed);
    atomic_store_explicit(&p->randomize, 0, memory_order_relaxed);
    atomic_store_explicit(&p->balance, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->breathe, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->tone_lfo, 0.30f, memory_order_relaxed);
    atomic_store_explicit(&p->swell_b, 0.85f, memory_order_relaxed);
    atomic_store_explicit(&p->drift_hold_sec, 24.0f, memory_order_relaxed);
    atomic_store_explicit(&p->mood_follow, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->volume, 1.0f, memory_order_relaxed);

    atomic_store_explicit(&p->fx_target, 1, memory_order_relaxed);
    atomic_store_explicit(&p->rev_mix, 0.48f, memory_order_relaxed);
    atomic_store_explicit(&p->rev_decay, 0.82f, memory_order_relaxed);
    atomic_store_explicit(&p->dly_mix, 0.36f, memory_order_relaxed);
    atomic_store_explicit(&p->dly_time_ms, 480.0f, memory_order_relaxed);
    atomic_store_explicit(&p->dly_fb, 0.55f, memory_order_relaxed);
    atomic_store_explicit(&p->space_tone, 0.60f, memory_order_relaxed);

    atomic_store_explicit(&p->rain_on, 0, memory_order_relaxed);
    atomic_store_explicit(&p->rain_level, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->waves_on, 0, memory_order_relaxed);
    atomic_store_explicit(&p->waves_level, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->creek_on, 0, memory_order_relaxed);
    atomic_store_explicit(&p->creek_level, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->cymbal_on, 0, memory_order_relaxed);
    atomic_store_explicit(&p->cymbal_level, 0.35f, memory_order_relaxed);
    atomic_store_explicit(&p->cymbal_nudge, 0, memory_order_relaxed);
    atomic_store_explicit(&p->cymbal_sync_mode, 0, memory_order_relaxed);
    atomic_store_explicit(&p->cymbal_sync_ratio, 0, memory_order_relaxed);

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
        atomic_store_explicit(&p->custom[s].wide, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].on_drift, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].repeats, 1, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].spacing, 22.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].drift_len, 61.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].level, 0.50f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].loaded, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].detected_pc, -1, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].trig, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].swap_mute, 0, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_swap_gain, 1.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_elapsed, 0.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_next, 22.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_loop_wraps, 0u, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_accent_done, 0u, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_crest, 1.0f, memory_order_relaxed);
    }

    atomic_store_explicit(&p->drift_change_seq, 0u, memory_order_relaxed);
    atomic_store_explicit(&p->drift_mid_seq, 0u, memory_order_relaxed);
    atomic_store_explicit(&p->stop_reset_seq, 0u, memory_order_relaxed);
    atomic_store_explicit(&p->solo_target, 0, memory_order_relaxed);
    atomic_store_explicit(&p->ui_peak_l, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->ui_peak_r, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->ui_rms_l, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->ui_rms_r, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->ui_mood, 0.5f, memory_order_relaxed);
    atomic_store_explicit(&p->ui_beat_pulse, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->ui_cymbal_bpm, 108.0f, memory_order_relaxed);
    atomic_store_explicit(&p->ui_cymbal_base_bpm, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&p->ui_cymbal_src, 0, memory_order_relaxed);
    atomic_store_explicit(&p->ui_cymbal_ratio, 0, memory_order_relaxed);

    /* Layer A (Base / Bed) defaults */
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

    eng->smooth_vol = 1.0f;
    eng->smooth_gain_a = 1.0f;
    eng->smooth_gain_b = 1.0f;
    eng->swap_fade[PS_LAYER_A] = 1.0f;
    eng->swap_fade[PS_LAYER_B] = 1.0f;
    eng->mute_fade[PS_LAYER_A] = 1.0f;
    eng->mute_fade[PS_LAYER_B] = 1.0f;
    eng->mel_solo_fade = 1.0f;
    eng->breathe_phase_a = 0.0;
    eng->breathe_phase_b = 0.35;
    eng->swell_period_sec = 9.0;
    eng->accent_guard_sec = 10.0;
    eng->rt_rng = 0xA53C9E17u;
    eng->rain.drop_w_l = 0.18f;
    eng->rain.drop_w_r = 0.22f;
    eng->waves.wave_ph_r = 0.42;
    eng->creek.flow_ph_r = 0.37;
    eng->cymbal.cur_bpm = 108.0;
    eng->cymbal.last_step = -1;
    eng->cymbal.dyn_gain = 1.0f;
    eng->cymbal_last_sync_mode = 0;
    eng->cymbal_held_bpm = 0.0;
    eng->cymbal_last_on = 1;
    eng->rloop_play_idx = -1;
    eng->rloop_rt_idx = -1;
    eng->rloop_swap_fade = 1.0f;
    atomic_store_explicit(&eng->rloop_gen, 0u, memory_order_relaxed);
    atomic_store_explicit(&eng->rloop_state, PS_CUST_IDLE, memory_order_relaxed);
    atomic_store_explicit(&eng->rloop_rt_busy, 0, memory_order_relaxed);
    atomic_store_explicit(&eng->rloop_want_idx, -1, memory_order_relaxed);
    atomic_store_explicit(&eng->rloop_want_bpm, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->rloop_swap_mute, 0, memory_order_relaxed);
    atomic_store_explicit(&eng->rloop_swap_gain, 1.0f, memory_order_relaxed);
    for (int r = 0; r < PS_RHYTHM_ANALOG_COUNT; r++) {
        float *rl = NULL, *rr = NULL;
        uint64_t rf = 0;
        double rsr = 0.0;
        if (ps_decode_embedded_flac(&PS_RHYTHM_LOOPS[r], &rl, &rr, &rf, &rsr) == 0 && rf >= 64 && rsr > 0.0) {
            eng->rloop_orig_l[r] = rl;
            eng->rloop_orig_r[r] = rr;
            eng->rloop_orig_frames[r] = rf;
            eng->rloop_orig_sr[r] = rsr;
            eng->rloop_bars[r] = (PS_RHYTHM_LOOPS[r].bars > 0) ? PS_RHYTHM_LOOPS[r].bars : 4;
            eng->rloop_native_bpm[r] = ((double)eng->rloop_bars[r] * 240.0 * rsr) / (double)rf;
        }
    }
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        eng->melodic.v[v].next_trig_sec = 1.8;
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        eng->custom_swap_fade[s] = 1.0f;
        eng->custom_pitch_fade[s] = 1.0f;
        eng->custom_mute_fade[s] = 1.0f;
        eng->custom[s].next_trig_sec = (s == 1) ? 12.0 : 6.0;
        atomic_store_explicit(&eng->custom_state[s], PS_CUST_IDLE, memory_order_relaxed);
        atomic_store_explicit(&eng->custom_rt_busy[s], 0, memory_order_relaxed);
        atomic_store_explicit(&eng->custom_pitch_mute[s], 0, memory_order_relaxed);
        atomic_store_explicit(&eng->custom_pitch_gain[s], 1.0f, memory_order_relaxed);
        atomic_store_explicit(&eng->custom_accent_busy[s], 0, memory_order_relaxed);
        atomic_store_explicit(&eng->custom_duration_sec[s], 0.0f, memory_order_relaxed);
    }
    atomic_store_explicit(&eng->rec_state, PS_REC_IDLE, memory_order_relaxed);
    atomic_store_explicit(&eng->rec_rt_busy, 0, memory_order_relaxed);

    RubberBandOptions rb_opts = RubberBandOptionProcessOffline | RubberBandOptionPitchHighQuality | RubberBandOptionTransientsCrisp |
                                RubberBandOptionFormantPreserved;
    RubberBandState rb_ka = rubberband_new((unsigned int)llround(sr), 2u, rb_opts, 1.0, 1.0);
    if (rb_ka) {
        static const float ZERO_BLK[2048] = {0.0f};
        const float *zptrs[2] = {ZERO_BLK, ZERO_BLK};
        rubberband_set_max_process_size(rb_ka, 2048u);
        rubberband_study(rb_ka, zptrs, 2048u, 0);
        eng->rb_keepalive = rb_ka;
    }

    if (pthread_create(&eng->worker, NULL, ps_worker_thread_fn, eng) != 0) {
        if (eng->rb_keepalive) {
            rubberband_delete((RubberBandState)eng->rb_keepalive);
        }
        for (int r = 0; r < PS_RHYTHM_ANALOG_COUNT; r++) {
            free(eng->rloop_orig_l[r]);
            free(eng->rloop_orig_r[r]);
        }
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            pthread_mutex_destroy(&eng->src[l].src_lock);
        }
        pthread_mutex_destroy(&eng->custom_io_lock);
        pthread_mutex_destroy(&eng->fftw_plan_lock);
        free(eng->fx);
        free(eng);
        return NULL;
    }
    if (pthread_create(&eng->pitch_worker, NULL, ps_pitch_worker_fn, eng) != 0) {
        atomic_store_explicit(&eng->stop_worker, 1, memory_order_release);
        pthread_join(eng->worker, NULL);
        if (eng->rb_keepalive) {
            rubberband_delete((RubberBandState)eng->rb_keepalive);
        }
        for (int r = 0; r < PS_RHYTHM_ANALOG_COUNT; r++) {
            free(eng->rloop_orig_l[r]);
            free(eng->rloop_orig_r[r]);
        }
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
    pthread_join(eng->pitch_worker, NULL);
    if (eng->rb_keepalive) {
        rubberband_delete((RubberBandState)eng->rb_keepalive);
        eng->rb_keepalive = NULL;
    }
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        pthread_mutex_destroy(&eng->src[l].src_lock);
        free(eng->src[l].src_l);
        free(eng->src[l].src_r);
    }
    pthread_mutex_destroy(&eng->custom_io_lock);
    pthread_mutex_destroy(&eng->fftw_plan_lock);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        free(eng->custom_orig_l[s]);
        free(eng->custom_orig_r[s]);
        free(eng->custom_shift_l[s]);
        free(eng->custom_shift_r[s]);
    }
    free(eng->rloop_stretch_l);
    free(eng->rloop_stretch_r);
    for (int r = 0; r < PS_RHYTHM_ANALOG_COUNT; r++) {
        free(eng->rloop_orig_l[r]);
        free(eng->rloop_orig_r[r]);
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
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        float t_lo = atomic_load_explicit(&eng->params.layer[l].trim_start, memory_order_relaxed);
        atomic_store_explicit(&eng->params.layer[l].seek_req, -1.0f, memory_order_relaxed);
        atomic_store_explicit(&eng->params.layer[l].ui_pos_norm, t_lo, memory_order_relaxed);
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        atomic_store_explicit(&eng->params.custom[s].swap_mute, 0, memory_order_relaxed);
        atomic_store_explicit(&eng->custom_pitch_mute[s], 0, memory_order_relaxed);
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
    if (ps_load_stereo_normalized(path, &new_l, &new_r, &frames, &src_sr) != 0) {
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
    format_loaded_info(path, frames, src_sr, det_pc, 0, out_info, info_sz);
    return 0;
}

/** @brief Renders a 6.0 s built-in Layer D Bell (Layer A) or Sparkle (Layer B) seed into a spectral layer. */
int ps_engine_load_builtin(PsEngine *eng, int layer_idx, char *out_info, size_t info_sz) {
    if (!eng || layer_idx < 0 || layer_idx >= PS_LAYER_COUNT) {
        return -1;
    }

    int sr_i = atomic_load_explicit(&eng->sample_rate, memory_order_relaxed);
    double sr = (sr_i > 0) ? (double)sr_i : 48000.0;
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
    cfg[voice].enabled = (layer_idx == PS_LAYER_A) ? 2 : 1;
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
        float dl = 0.0f, dr = 0.0f, rl = 0.0f, rr = 0.0f, fl = 0.0f, fr = 0.0f;
        ps_melodic_process_sample(&mel, cfg, 9, PS_SCALE_MINOR, 0, 0, 0, 0, 440.0f, &guard_sec, &last_slot, &rng, sr, &dl, &dr, &rl, &rr, &fl, &fr);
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
        snprintf(out_info, info_sz, "%s  (6.0s)", (layer_idx == PS_LAYER_A) ? "Built-in: Bronze Bell" : "Built-in: Sparkle");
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

/** @brief Renders a time-preserving pitch-shifted stereo copy via RubberBand (off-RT only; serialized against FFTW3 planner). */
int ps_rubberband_pitch_stereo(PsEngine *eng, const float *src_l, const float *src_r, uint64_t frames, double sr, int shift_semi, float **out_l,
                               float **out_r) {
    if (!eng || !src_l || !src_r || frames < 64 || sr < 8000.0 || shift_semi == 0) {
        return -1;
    }
    float *dl = (float *)calloc((size_t)frames, sizeof(float));
    float *dr = (float *)calloc((size_t)frames, sizeof(float));
    if (!dl || !dr) {
        free(dl);
        free(dr);
        return -1;
    }

    double pitch_scale = pow(2.0, (double)shift_semi / 12.0);
    RubberBandOptions opts = RubberBandOptionProcessOffline | RubberBandOptionPitchHighQuality | RubberBandOptionTransientsCrisp |
                             RubberBandOptionFormantPreserved;

    pthread_mutex_lock(&eng->fftw_plan_lock);
    RubberBandState rb = rubberband_new((unsigned int)llround(sr), 2u, opts, 1.0, pitch_scale);
    if (!rb) {
        pthread_mutex_unlock(&eng->fftw_plan_lock);
        free(dl);
        free(dr);
        return -1;
    }
    rubberband_set_expected_input_duration(rb, (unsigned int)frames);

    const uint64_t chunk = 2048u;
    rubberband_set_max_process_size(rb, (unsigned int)chunk);
    for (uint64_t off = 0; off < frames; off += chunk) {
        uint64_t n = ((frames - off) < chunk) ? (frames - off) : chunk;
        int final = (off + n >= frames) ? 1 : 0;
        const float *in_ptrs[2] = {src_l + off, src_r + off};
        rubberband_study(rb, in_ptrs, (unsigned int)n, final);
    }

    uint64_t written = 0;
    for (uint64_t off = 0; off < frames; off += chunk) {
        uint64_t n = ((frames - off) < chunk) ? (frames - off) : chunk;
        int final = (off + n >= frames) ? 1 : 0;
        const float *in_ptrs[2] = {src_l + off, src_r + off};
        rubberband_process(rb, in_ptrs, (unsigned int)n, final);

        int avail;
        while ((avail = rubberband_available(rb)) > 0 && written < frames) {
            uint64_t take = ((uint64_t)avail > (frames - written)) ? (frames - written) : (uint64_t)avail;
            float *out_ptrs[2] = {dl + written, dr + written};
            unsigned int got = rubberband_retrieve(rb, out_ptrs, (unsigned int)take);
            if (got == 0u) {
                break;
            }
            written += (uint64_t)got;
        }
    }

    rubberband_delete(rb);
    pthread_mutex_unlock(&eng->fftw_plan_lock);

    *out_l = dl;
    *out_r = dr;
    return 0;
}

/** @brief Renders a wrap-padded, pitch-preserving percussive time-stretched stereo loop via RubberBand (off-RT only). */
int ps_rubberband_stretch_loop(PsEngine *eng, const float *src_l, const float *src_r, uint64_t frames, double sr, double time_ratio, float **out_l,
                               float **out_r, uint64_t *out_frames) {
    if (!eng || !src_l || !src_r || frames < 64 || sr < 8000.0 || time_ratio < 0.5 || time_ratio > 2.0) {
        return -1;
    }

    uint64_t pad = (uint64_t)llround(0.5 * sr);
    if (pad > frames) {
        pad = frames;
    }
    uint64_t in_total = frames + pad * 2u;
    uint64_t target_out = (uint64_t)llround((double)frames * time_ratio);
    uint64_t skip = (uint64_t)llround((double)pad * time_ratio);
    uint64_t full_cap = (uint64_t)llround((double)in_total * time_ratio) + 4096u;
    if (target_out < 64) {
        return -1;
    }

    float *in_l = (float *)malloc((size_t)in_total * sizeof(float));
    float *in_r = (float *)malloc((size_t)in_total * sizeof(float));
    float *tmp_l = (float *)calloc((size_t)full_cap, sizeof(float));
    float *tmp_r = (float *)calloc((size_t)full_cap, sizeof(float));
    float *dl = (float *)calloc((size_t)target_out, sizeof(float));
    float *dr = (float *)calloc((size_t)target_out, sizeof(float));
    if (!in_l || !in_r || !tmp_l || !tmp_r || !dl || !dr) {
        free(in_l);
        free(in_r);
        free(tmp_l);
        free(tmp_r);
        free(dl);
        free(dr);
        return -1;
    }

    /* Wrap-pad pre-roll from tail and post-roll from head so loop seams stay phase-continuous */
    memcpy(in_l, src_l + (frames - pad), (size_t)pad * sizeof(float));
    memcpy(in_r, src_r + (frames - pad), (size_t)pad * sizeof(float));
    memcpy(in_l + pad, src_l, (size_t)frames * sizeof(float));
    memcpy(in_r + pad, src_r, (size_t)frames * sizeof(float));
    memcpy(in_l + pad + frames, src_l, (size_t)pad * sizeof(float));
    memcpy(in_r + pad + frames, src_r, (size_t)pad * sizeof(float));

    RubberBandOptions opts = RubberBandOptionProcessOffline | RubberBandOptionTransientsCrisp | RubberBandOptionDetectorPercussive;

    pthread_mutex_lock(&eng->fftw_plan_lock);
    RubberBandState rb = rubberband_new((unsigned int)llround(sr), 2u, opts, time_ratio, 1.0);
    if (!rb) {
        pthread_mutex_unlock(&eng->fftw_plan_lock);
        free(in_l);
        free(in_r);
        free(tmp_l);
        free(tmp_r);
        free(dl);
        free(dr);
        return -1;
    }
    rubberband_set_expected_input_duration(rb, (unsigned int)in_total);

    const uint64_t chunk = 2048u;
    rubberband_set_max_process_size(rb, (unsigned int)chunk);
    for (uint64_t off = 0; off < in_total; off += chunk) {
        uint64_t n = ((in_total - off) < chunk) ? (in_total - off) : chunk;
        int final = (off + n >= in_total) ? 1 : 0;
        const float *in_ptrs[2] = {in_l + off, in_r + off};
        rubberband_study(rb, in_ptrs, (unsigned int)n, final);
    }

    uint64_t written = 0;
    for (uint64_t off = 0; off < in_total; off += chunk) {
        uint64_t n = ((in_total - off) < chunk) ? (in_total - off) : chunk;
        int final = (off + n >= in_total) ? 1 : 0;
        const float *in_ptrs[2] = {in_l + off, in_r + off};
        rubberband_process(rb, in_ptrs, (unsigned int)n, final);

        int avail;
        while ((avail = rubberband_available(rb)) > 0 && written < full_cap) {
            uint64_t take = ((uint64_t)avail > (full_cap - written)) ? (full_cap - written) : (uint64_t)avail;
            float *out_ptrs[2] = {tmp_l + written, tmp_r + written};
            unsigned int got = rubberband_retrieve(rb, out_ptrs, (unsigned int)take);
            if (got == 0u) {
                break;
            }
            written += (uint64_t)got;
        }
    }

    rubberband_delete(rb);
    pthread_mutex_unlock(&eng->fftw_plan_lock);

    free(in_l);
    free(in_r);

    if (written <= skip + 64u) {
        free(tmp_l);
        free(tmp_r);
        free(dl);
        free(dr);
        return -1;
    }

    uint64_t avail_mid = written - skip;
    uint64_t copy_n = (avail_mid < target_out) ? avail_mid : target_out;
    memcpy(dl, tmp_l + skip, (size_t)copy_n * sizeof(float));
    memcpy(dr, tmp_r + skip, (size_t)copy_n * sizeof(float));

    /* Micro-crossfade (32 samples) across wrap boundary using post-roll continuation */
    uint64_t seam = 32u;
    if (skip + target_out + seam <= written && target_out > seam) {
        for (uint64_t i = 0; i < seam; i++) {
            float t = (float)i / (float)seam;
            float w_head = 0.5f * (1.0f - cosf((float)M_PI * t));
            float w_post = 1.0f - w_head;
            dl[i] = dl[i] * w_head + tmp_l[skip + target_out + i] * w_post;
            dr[i] = dr[i] * w_head + tmp_r[skip + target_out + i] * w_post;
        }
    }

    free(tmp_l);
    free(tmp_r);

    *out_l = dl;
    *out_r = dr;
    *out_frames = target_out;
    return 0;
}

/** @brief Off-RT helper updating the active embedded analog rhythm loop when mode or target BPM changes. */
void ps_engine_sync_rhythm_loop(PsEngine *eng) {
    if (!eng) {
        return;
    }
    int want_idx = atomic_load_explicit(&eng->rloop_want_idx, memory_order_relaxed);
    double want_bpm = (double)atomic_load_explicit(&eng->rloop_want_bpm, memory_order_relaxed);
    if (want_idx < 0 || want_idx >= PS_RHYTHM_ANALOG_COUNT || want_bpm <= 1.0) {
        return;
    }
    if (!eng->rloop_orig_l[want_idx] || !eng->rloop_orig_r[want_idx] || eng->rloop_orig_frames[want_idx] < 64) {
        return;
    }

    double native_bpm = eng->rloop_native_bpm[want_idx];
    double eff_bpm = ps_rhythm_fold_bpm(native_bpm, want_bpm);
    if (eng->rloop_play_idx == want_idx && eng->rloop_play_l != NULL && fabs(eng->rloop_play_bpm - eff_bpm) < 0.05) {
        return;
    }

    int playing = atomic_load_explicit(&eng->params.playing, memory_order_acquire) ? 1 : 0;
    int do_fade = (playing && eng->rloop_play_l != NULL) ? 1 : 0;
    if (do_fade) {
        atomic_store_explicit(&eng->rloop_swap_mute, 1, memory_order_release);
    }

    double ratio = native_bpm / eff_bpm;
    float *new_sl = NULL, *new_sr = NULL;
    uint64_t new_frames = eng->rloop_orig_frames[want_idx];
    int use_stretch = 0;
    if (fabs(ratio - 1.0) >= 0.004) {
        if (ps_rubberband_stretch_loop(eng, eng->rloop_orig_l[want_idx], eng->rloop_orig_r[want_idx], eng->rloop_orig_frames[want_idx],
                                       eng->rloop_orig_sr[want_idx], ratio, &new_sl, &new_sr, &new_frames) == 0) {
            use_stretch = 1;
        } else {
            fprintf(stderr, "[QScapes] RubberBand rhythm stretch failed (idx=%d, ratio=%.3f)\n", want_idx, ratio);
            eff_bpm = native_bpm;
            new_frames = eng->rloop_orig_frames[want_idx];
        }
    }

    if (do_fade) {
        int wt = 0;
        while (atomic_load_explicit(&eng->rloop_swap_gain, memory_order_relaxed) > 0.002f &&
               atomic_load_explicit(&eng->params.playing, memory_order_acquire) != 0 && atomic_load_explicit(&eng->stop_worker, memory_order_acquire) == 0 &&
               wt < 100) {
            usleep(2000);
            wt++;
        }
    }

    atomic_store_explicit(&eng->rloop_state, PS_CUST_DRAINING, memory_order_seq_cst);
    int tries = 0;
    while (atomic_load_explicit(&eng->rloop_rt_busy, memory_order_seq_cst) != 0 && tries < 2000) {
        usleep(500);
        tries++;
    }
    if (atomic_load_explicit(&eng->rloop_rt_busy, memory_order_seq_cst) == 0) {
        free(eng->rloop_stretch_l);
        free(eng->rloop_stretch_r);
        if (use_stretch && new_sl && new_sr) {
            eng->rloop_stretch_l = new_sl;
            eng->rloop_stretch_r = new_sr;
            eng->rloop_play_l = new_sl;
            eng->rloop_play_r = new_sr;
        } else {
            eng->rloop_stretch_l = NULL;
            eng->rloop_stretch_r = NULL;
            eng->rloop_play_l = eng->rloop_orig_l[want_idx];
            eng->rloop_play_r = eng->rloop_orig_r[want_idx];
            free(new_sl);
            free(new_sr);
        }
        eng->rloop_play_frames = new_frames;
        eng->rloop_play_idx = want_idx;
        eng->rloop_play_bars = eng->rloop_bars[want_idx];
        eng->rloop_play_bpm = eff_bpm;
        atomic_fetch_add_explicit(&eng->rloop_gen, 1u, memory_order_release);
    } else {
        free(new_sl);
        free(new_sr);
    }
    atomic_store_explicit(&eng->rloop_state, PS_CUST_READY, memory_order_seq_cst);
    if (do_fade) {
        atomic_store_explicit(&eng->rloop_swap_mute, 0, memory_order_release);
    }
}

/** @brief Off-RT helper updating Layer D1/D2 RubberBand pitch-shifted buffers when Target Key or Key Lock changes,
 *         with 0.35 s cosine fade-out/in on active loops and tail-safe deferral on ringing One-Shots. */
void ps_engine_sync_custom_pitch(PsEngine *eng) {
    if (!eng) {
        return;
    }
    PsParams *p = &eng->params;

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        int target_key = atomic_load_explicit(&p->target_key, memory_order_relaxed) % 12;
        if (target_key < 0) {
            target_key += 12;
        }
        if (!atomic_load_explicit(&p->custom[s].loaded, memory_order_acquire)) {
            continue;
        }
        int klock = atomic_load_explicit(&p->custom[s].key_lock, memory_order_relaxed) ? 1 : 0;
        int det_pc = atomic_load_explicit(&p->custom[s].detected_pc, memory_order_relaxed);
        int want_shift = (klock && det_pc >= 0) ? ps_shortest_key_shift(det_pc, target_key) : 0;
        if (want_shift == atomic_load_explicit(&eng->custom_shift_semi[s], memory_order_relaxed)) {
            continue;
        }

        int playing = atomic_load_explicit(&p->playing, memory_order_acquire) ? 1 : 0;
        int is_loop = atomic_load_explicit(&p->custom[s].loop, memory_order_relaxed) ? 1 : 0;
        if (playing && !is_loop && atomic_load_explicit(&eng->custom_accent_busy[s], memory_order_relaxed)) {
            continue;
        }

        pthread_mutex_lock(&eng->custom_io_lock);
        if (!atomic_load_explicit(&p->custom[s].loaded, memory_order_acquire) || !eng->custom_orig_l[s] || !eng->custom_orig_r[s] ||
            eng->custom_frames[s] < 64) {
            pthread_mutex_unlock(&eng->custom_io_lock);
            continue;
        }

        target_key = atomic_load_explicit(&p->target_key, memory_order_relaxed) % 12;
        if (target_key < 0) {
            target_key += 12;
        }
        klock = atomic_load_explicit(&p->custom[s].key_lock, memory_order_relaxed) ? 1 : 0;
        det_pc = atomic_load_explicit(&p->custom[s].detected_pc, memory_order_relaxed);
        want_shift = (klock && det_pc >= 0) ? ps_shortest_key_shift(det_pc, target_key) : 0;
        if (want_shift == atomic_load_explicit(&eng->custom_shift_semi[s], memory_order_relaxed)) {
            pthread_mutex_unlock(&eng->custom_io_lock);
            continue;
        }

        playing = atomic_load_explicit(&p->playing, memory_order_acquire) ? 1 : 0;
        is_loop = atomic_load_explicit(&p->custom[s].loop, memory_order_relaxed) ? 1 : 0;
        int is_mute = atomic_load_explicit(&p->custom[s].mute, memory_order_relaxed) ? 1 : 0;
        if (playing && !is_loop && atomic_load_explicit(&eng->custom_accent_busy[s], memory_order_relaxed)) {
            pthread_mutex_unlock(&eng->custom_io_lock);
            continue;
        }

        int do_fade = (playing && is_loop && !is_mute) ? 1 : 0;
        if (do_fade) {
            atomic_store_explicit(&eng->custom_pitch_mute[s], 1, memory_order_release);
        }

        float *new_sl = NULL, *new_sr = NULL;
        int shift_ok = 0;
        if (want_shift != 0) {
            shift_ok = (ps_rubberband_pitch_stereo(eng, eng->custom_orig_l[s], eng->custom_orig_r[s], eng->custom_frames[s], eng->custom_sr[s], want_shift,
                                                   &new_sl, &new_sr) == 0);
            if (!shift_ok) {
                fprintf(stderr, "[QScapes] RubberBand pitch shift failed on custom slot %d (shift=%+d st)\n", s, want_shift);
            }
        }

        if (do_fade) {
            int wt = 0;
            while (atomic_load_explicit(&eng->custom_pitch_gain[s], memory_order_relaxed) > 0.002f &&
                   atomic_load_explicit(&p->playing, memory_order_acquire) != 0 && atomic_load_explicit(&eng->stop_worker, memory_order_acquire) == 0 &&
                   wt < 250) {
                usleep(2000);
                wt++;
            }
        }

        atomic_store_explicit(&eng->custom_state[s], PS_CUST_DRAINING, memory_order_seq_cst);
        int tries = 0;
        while (atomic_load_explicit(&eng->custom_rt_busy[s], memory_order_seq_cst) != 0 && tries < 2000) {
            usleep(500);
            tries++;
        }
        if (atomic_load_explicit(&eng->custom_rt_busy[s], memory_order_seq_cst) == 0) {
            free(eng->custom_shift_l[s]);
            free(eng->custom_shift_r[s]);
            if (want_shift != 0 && shift_ok) {
                eng->custom_shift_l[s] = new_sl;
                eng->custom_shift_r[s] = new_sr;
                eng->custom_l[s] = new_sl;
                eng->custom_r[s] = new_sr;
                atomic_store_explicit(&eng->custom_shift_semi[s], want_shift, memory_order_relaxed);
            } else {
                eng->custom_shift_l[s] = NULL;
                eng->custom_shift_r[s] = NULL;
                eng->custom_l[s] = eng->custom_orig_l[s];
                eng->custom_r[s] = eng->custom_orig_r[s];
                atomic_store_explicit(&eng->custom_shift_semi[s], want_shift, memory_order_relaxed);
                free(new_sl);
                free(new_sr);
            }
        } else {
            free(new_sl);
            free(new_sr);
        }
        atomic_store_explicit(&eng->custom_state[s], PS_CUST_READY, memory_order_seq_cst);
        if (do_fade) {
            atomic_store_explicit(&eng->custom_pitch_mute[s], 0, memory_order_release);
        }
        pthread_mutex_unlock(&eng->custom_io_lock);
    }
}

/** @brief Loads an unstretched custom audio file into slot 0/1 with Lead-aware pitch shift, export-safe lock, and bounded RT drain. */
int ps_engine_load_custom(PsEngine *eng, int slot, const char *path, int lead_mode, char *out_info, size_t info_sz) {
    if (!eng || slot < 0 || slot >= PS_CUSTOM_SLOTS || !path || path[0] == '\0') {
        return -1;
    }

    float *new_l = NULL, *new_r = NULL;
    uint64_t frames = 0;
    double src_sr = 0.0;
    if (ps_load_stereo_normalized(path, &new_l, &new_r, &frames, &src_sr) != 0) {
        return -1;
    }

    int det_pc = ps_detect_root_pitch(eng, new_l, new_r, frames, src_sr);
    float crest = ps_calc_crest(new_l, new_r, frames);
    double clip_bpm = 0.0, clip_beat_off = 0.0;
    ps_detect_clip_tempo(new_l, new_r, frames, src_sr, &clip_bpm, &clip_beat_off);

    uint64_t max_acc = (uint64_t)(12.0 * src_sr);
    uint64_t acc_frames = (frames > max_acc) ? max_acc : frames;
    double dur = (src_sr > 0.0) ? ((double)frames / src_sr) : 0.0;

    int target_key = atomic_load_explicit(&eng->params.target_key, memory_order_relaxed) % 12;
    if (target_key < 0) {
        target_key += 12;
    }
    int klock;
    if (lead_mode) {
        klock = (det_pc >= 0 && dur < 3.0) ? 1 : 0;
    } else {
        klock = atomic_load_explicit(&eng->params.custom[slot].key_lock, memory_order_relaxed) ? 1 : 0;
    }
    int shift = (klock && det_pc >= 0) ? ps_shortest_key_shift(det_pc, target_key) : 0;
    float *new_sl = NULL, *new_sr = NULL;
    if (shift != 0 && ps_rubberband_pitch_stereo(eng, new_l, new_r, frames, src_sr, shift, &new_sl, &new_sr) != 0) {
        shift = 0;
    }

    pthread_mutex_lock(&eng->custom_io_lock);
    int prev_ready = (eng->custom_l[slot] != NULL && eng->custom_r[slot] != NULL);
    atomic_store_explicit(&eng->custom_state[slot], PS_CUST_DRAINING, memory_order_seq_cst);
    int tries = 0;
    while (atomic_load_explicit(&eng->custom_rt_busy[slot], memory_order_seq_cst) != 0 && tries < 2000) {
        usleep(500);
        tries++;
    }
    if (atomic_load_explicit(&eng->custom_rt_busy[slot], memory_order_seq_cst) != 0) {
        fprintf(stderr, "[QScapes] Timed out waiting for RT audio drain on custom slot %d load\n", slot);
        atomic_store_explicit(&eng->custom_state[slot], prev_ready ? PS_CUST_READY : PS_CUST_IDLE, memory_order_seq_cst);
        pthread_mutex_unlock(&eng->custom_io_lock);
        free(new_l);
        free(new_r);
        free(new_sl);
        free(new_sr);
        return -1;
    }

    free(eng->custom_orig_l[slot]);
    free(eng->custom_orig_r[slot]);
    free(eng->custom_shift_l[slot]);
    free(eng->custom_shift_r[slot]);
    eng->custom_orig_l[slot] = new_l;
    eng->custom_orig_r[slot] = new_r;
    eng->custom_shift_l[slot] = new_sl;
    eng->custom_shift_r[slot] = new_sr;
    eng->custom_l[slot] = (shift != 0 && new_sl) ? new_sl : new_l;
    eng->custom_r[slot] = (shift != 0 && new_sr) ? new_sr : new_r;
    eng->custom_frames[slot] = frames;
    eng->custom_accent_frames[slot] = acc_frames;
    eng->custom_sr[slot] = src_sr;
    eng->custom_bpm[slot] = clip_bpm;
    eng->custom_beat_off[slot] = clip_beat_off;
    eng->custom_gen[slot]++;

    atomic_store_explicit(&eng->custom_duration_sec[slot], (float)dur, memory_order_relaxed);
    atomic_store_explicit(&eng->custom_shift_semi[slot], shift, memory_order_relaxed);
    if (lead_mode) {
        atomic_store_explicit(&eng->params.custom[slot].key_lock, klock, memory_order_relaxed);
    }
    atomic_store_explicit(&eng->params.custom[slot].detected_pc, det_pc, memory_order_relaxed);
    atomic_store_explicit(&eng->params.custom[slot].ui_crest, crest, memory_order_relaxed);
    atomic_store_explicit(&eng->params.custom[slot].loaded, 1, memory_order_release);
    atomic_store_explicit(&eng->custom_state[slot], PS_CUST_READY, memory_order_seq_cst);
    pthread_mutex_unlock(&eng->custom_io_lock);
    format_loaded_info(path, frames, src_sr, det_pc, 0, out_info, info_sz);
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
    atomic_store_explicit(&eng->params.custom[slot].ui_crest, 1.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->custom_shift_semi[slot], 0, memory_order_relaxed);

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

    free(eng->custom_orig_l[slot]);
    free(eng->custom_orig_r[slot]);
    free(eng->custom_shift_l[slot]);
    free(eng->custom_shift_r[slot]);
    eng->custom_orig_l[slot] = NULL;
    eng->custom_orig_r[slot] = NULL;
    eng->custom_shift_l[slot] = NULL;
    eng->custom_shift_r[slot] = NULL;
    eng->custom_l[slot] = NULL;
    eng->custom_r[slot] = NULL;
    eng->custom_frames[slot] = 0;
    eng->custom_accent_frames[slot] = 0;
    eng->custom_bpm[slot] = 0.0;
    eng->custom_beat_off[slot] = 0.0;
    eng->custom_gen[slot]++;
    atomic_store_explicit(&eng->custom_duration_sec[slot], 0.0f, memory_order_relaxed);
    atomic_store_explicit(&eng->custom_state[slot], PS_CUST_IDLE, memory_order_seq_cst);
    pthread_mutex_unlock(&eng->custom_io_lock);
}

/** @brief Returns the loaded custom sample duration in seconds for slot 0/1, or 0.0 if empty (lock-free, UI-safe). */
double ps_engine_custom_duration(PsEngine *eng, int slot) {
    if (!eng || slot < 0 || slot >= PS_CUSTOM_SLOTS) {
        return 0.0;
    }
    return (double)atomic_load_explicit(&eng->custom_duration_sec[slot], memory_order_relaxed);
}

void ps_engine_process(PsEngine *eng, float *out_l, float *out_r, uint32_t nframes, double sample_rate) {
    if (!eng || !out_l || !out_r || nframes == 0 || sample_rate <= 0.0) {
        return;
    }

    PsParams *p = &eng->params;
    PsFXDSP *fx = eng->fx;
    if (fx && fabs(fx->last_sr - sample_rate) > 1.0) {
        ps_fx_configure_lengths(fx, sample_rate);
        atomic_store_explicit(&eng->sample_rate, (int)llround(sample_rate), memory_order_relaxed);
    }

    int playing = atomic_load_explicit(&p->playing, memory_order_acquire);
    int loaded_a = atomic_load_explicit(&p->layer[PS_LAYER_A].ui_loaded, memory_order_acquire);
    int loaded_b = atomic_load_explicit(&p->layer[PS_LAYER_B].ui_loaded, memory_order_acquire);

    uint32_t cur_stop_seq = atomic_load_explicit(&p->stop_reset_seq, memory_order_acquire);
    if (cur_stop_seq != eng->rt_stop_seq) {
        eng->rt_stop_seq = cur_stop_seq;
        eng->rt_flush_pending = 1;
        eng->breathe_phase_a = 0.0;
        eng->breathe_phase_b = 0.35;
        eng->swell_phase = 0.0;
        eng->swell_period_sec = 9.0;
        eng->drift_turn = 0;
        eng->drift_turn_d = 0;
        eng->accent_guard_sec = 10.0;
        eng->last_accent_slot = 0;
        eng->rt_rng = 0xA53C9E17u;
        eng->beat_env_slow = 0.0f;
        eng->beat_pulse = 0.0f;
        eng->bed_duck_env = 0.0f;
        eng->cymbal.beat_phase = 0.0;
        eng->cymbal.drift_ph = 0.0;
        eng->cymbal.last_step = -1;
        eng->cymbal.bar_count = 0;
        eng->cymbal.soft_bars = 0;
        eng->cymbal.flurry_bar = 0;
        eng->cymbal.mix_env = 0.0f;
        eng->cymbal.dyn_gain = 1.0f;
        eng->cymbal.env_main = 0.0f;
        eng->cymbal.env_stick = 0.0f;
        eng->cymbal.env_chick = 0.0f;
        eng->cymbal.env_kick = 0.0f;
        eng->cymbal.kick_p_env = 0.0f;
        eng->cymbal.env_snare = 0.0f;
        eng->cymbal.env_sn_body = 0.0f;
        eng->cymbal.shk_atk = 1.0f;
        eng->cymbal_held_bpm = 0.0;
        eng->rloop_phase = 0.0;
        eng->rloop_rt_synced = 0;
        atomic_store_explicit(&p->ui_cymbal_base_bpm, 0.0f, memory_order_relaxed);
        atomic_store_explicit(&p->ui_cymbal_src, 0, memory_order_relaxed);
        atomic_store_explicit(&p->ui_cymbal_ratio, 0, memory_order_relaxed);

        for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
            eng->mel_audition[v] = 0;
            PsMelVoiceDSP *vd = &eng->melodic.v[v];
            vd->last_enabled = 0;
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
            eng->custom[s].loop_wraps = 0u;
            eng->custom[s].wide_lp_l = 0.0f;
            eng->custom[s].wide_lp_r = 0.0f;
            eng->custom[s].wide_lp2_l = 0.0f;
            eng->custom[s].wide_lp2_r = 0.0f;
            eng->custom[s].trig_timer = 0.0;
            eng->custom[s].next_trig_sec = (s == 1) ? 12.0 : 6.0;
            eng->custom[s].last_spacing = 0.0f;
            eng->custom[s].rep_left = 0;
            eng->custom[s].rep_timer = 0.0;
            eng->custom[s].was_playing = 0;
            eng->custom[s].drift_pending = 0;
            eng->custom[s].accent_done = 0u;
            for (int v = 0; v < PS_CUSTOM_VOICES; v++) {
                eng->custom[s].voices[v].active = 0;
            }
        }
    }
    if (playing) {
        eng->rt_flush_pending = 0;
    }

    int solo = atomic_load_explicit(&p->solo_target, memory_order_relaxed);
    if (solo < 0 || solo > 4) {
        solo = 0;
    }

    int rain_on = (solo != 0) ? 0 : atomic_load_explicit(&p->rain_on, memory_order_relaxed);
    rain_on = (rain_on < 0) ? 0 : ((rain_on > 2) ? 2 : rain_on);
    float rain_lvl = ps_clampf(atomic_load_explicit(&p->rain_level, memory_order_relaxed), 0.0f, 1.0f);
    int waves_on = (solo != 0) ? 0 : atomic_load_explicit(&p->waves_on, memory_order_relaxed);
    waves_on = (waves_on < 0) ? 0 : ((waves_on > 2) ? 2 : waves_on);
    float waves_lvl = ps_clampf(atomic_load_explicit(&p->waves_level, memory_order_relaxed), 0.0f, 1.0f);
    int creek_on = (solo != 0) ? 0 : atomic_load_explicit(&p->creek_on, memory_order_relaxed);
    creek_on = (creek_on < 0) ? 0 : ((creek_on > 2) ? 2 : creek_on);
    float creek_lvl = ps_clampf(atomic_load_explicit(&p->creek_level, memory_order_relaxed), 0.0f, 1.0f);
    int cymbal_on = (solo != 0) ? 0 : atomic_load_explicit(&p->cymbal_on, memory_order_relaxed);
    cymbal_on = (cymbal_on < 0) ? 0 : ((cymbal_on > PS_RHYTHM_TOTAL_COUNT) ? PS_RHYTHM_TOTAL_COUNT : cymbal_on);
    if (cymbal_on > 0) {
        eng->cymbal_last_on = cymbal_on;
    }
    int active_cym = (cymbal_on > 0) ? cymbal_on : ((eng->cymbal_last_on > 0) ? eng->cymbal_last_on : 1);
    float cymbal_lvl = ps_clampf(atomic_load_explicit(&p->cymbal_level, memory_order_relaxed), 0.0f, 1.0f);
    int cymbal_nudge = atomic_load_explicit(&p->cymbal_nudge, memory_order_relaxed);
    int cymbal_sync_mode = atomic_load_explicit(&p->cymbal_sync_mode, memory_order_relaxed);
    cymbal_sync_mode = (cymbal_sync_mode < 0) ? 0 : ((cymbal_sync_mode > 3) ? 3 : cymbal_sync_mode);
    int cymbal_sync_ratio = atomic_load_explicit(&p->cymbal_sync_ratio, memory_order_relaxed);

    PsMelVoiceCfg mel_cfg[PS_MEL_VOICE_COUNT];
    int mel_man_trig[PS_MEL_VOICE_COUNT];
    int e_wants[PS_MEL_VOICE_COUNT] = {0, 0, 0, 0};
    int any_mel_on = 0;
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        PsMelVoiceParams *vp = &p->mel_voice[v];
        int en_v = atomic_load_explicit(&vp->enabled, memory_order_relaxed);
        mel_cfg[v].enabled = (en_v < 0) ? 0 : ((en_v > 3) ? 3 : en_v);
        int mfx = atomic_load_explicit(&vp->fx, memory_order_relaxed);
        mel_cfg[v].fx = (mfx < 0) ? 0 : ((mfx > 2) ? 2 : mfx);
        mel_cfg[v].on_drift = atomic_load_explicit(&vp->on_drift, memory_order_relaxed) ? 1 : 0;
        mel_cfg[v].repeats = atomic_load_explicit(&vp->repeats, memory_order_relaxed);
        mel_cfg[v].manual_trig = 0;
        mel_cfg[v].drift_trig = 0;
        mel_cfg[v].level = ps_clampf(atomic_load_explicit(&vp->level, memory_order_relaxed), 0.0f, 1.0f);
        mel_cfg[v].spacing = ps_clampf(atomic_load_explicit(&vp->spacing, memory_order_relaxed), 1.0f, 60.0f);
        mel_man_trig[v] = atomic_exchange_explicit(&vp->trig, 0, memory_order_relaxed) ? 1 : 0;
        if (mel_cfg[v].enabled) {
            any_mel_on = 1;
            if (mel_cfg[v].on_drift) {
                e_wants[v] = 1;
            }
        }
    }
    float d_dissolve = ps_clampf(atomic_load_explicit(&p->layer_d_dissolve, memory_order_relaxed), 0.0f, 1.0f);
    float d_tone_hz = ps_clampf(atomic_load_explicit(&p->layer_d_tone_hz, memory_order_relaxed), 400.0f, 14000.0f);

    int target_key = atomic_load_explicit(&p->target_key, memory_order_relaxed) % 12;
    if (target_key < 0) {
        target_key += 12;
    }
    int scale_mode = atomic_load_explicit(&p->scale_mode, memory_order_relaxed);
    float ref_a_hz = ps_clampf(atomic_load_explicit(&p->ref_a_hz, memory_order_relaxed), 415.0f, 466.0f);
    int randomize = atomic_load_explicit(&p->randomize, memory_order_relaxed) ? 1 : 0;
    int drift_a_on = (loaded_a && !atomic_load_explicit(&p->layer[PS_LAYER_A].mute, memory_order_relaxed) &&
                      atomic_load_explicit(&p->layer[PS_LAYER_A].drift_on, memory_order_relaxed))
                         ? 1
                         : 0;
    int drift_b_on = (loaded_b && !atomic_load_explicit(&p->layer[PS_LAYER_B].mute, memory_order_relaxed) &&
                      atomic_load_explicit(&p->layer[PS_LAYER_B].drift_on, memory_order_relaxed))
                         ? 1
                         : 0;
    int any_drift_on = (drift_a_on || drift_b_on) ? 1 : 0;
    int harm_drift_a = (drift_a_on && atomic_load_explicit(&p->layer[PS_LAYER_A].key_lock, memory_order_relaxed) &&
                        atomic_load_explicit(&p->layer[PS_LAYER_A].ui_detected_pc, memory_order_relaxed) >= 0)
                           ? 1
                           : 0;
    int harm_drift_b = (drift_b_on && atomic_load_explicit(&p->layer[PS_LAYER_B].key_lock, memory_order_relaxed) &&
                        atomic_load_explicit(&p->layer[PS_LAYER_B].ui_detected_pc, memory_order_relaxed) >= 0)
                           ? 1
                           : 0;
    int mel_drift_locked = (harm_drift_a || harm_drift_b) ? 1 : 0;
    int active_drift_semi = 0;
    if (harm_drift_b) {
        active_drift_semi = (int)llround((double)atomic_load_explicit(&p->layer[PS_LAYER_B].ui_drift_semi, memory_order_relaxed));
    } else if (harm_drift_a) {
        active_drift_semi = (int)llround((double)atomic_load_explicit(&p->layer[PS_LAYER_A].ui_drift_semi, memory_order_relaxed));
    }

    int cust_loaded[PS_CUSTOM_SLOTS], cust_mute[PS_CUSTOM_SLOTS], cust_loop[PS_CUSTOM_SLOTS], cust_fx[PS_CUSTOM_SLOTS];
    int cust_wide[PS_CUSTOM_SLOTS], cust_od[PS_CUSTOM_SLOTS], cust_repeats[PS_CUSTOM_SLOTS], cust_swap_mute[PS_CUSTOM_SLOTS], cust_pitch_mute[PS_CUSTOM_SLOTS],
        cust_man_trig[PS_CUSTOM_SLOTS];
    int d_cust_wants[PS_CUSTOM_SLOTS] = {0, 0};
    float cust_spacing[PS_CUSTOM_SLOTS], cust_drift_len[PS_CUSTOM_SLOTS], cust_lvl[PS_CUSTOM_SLOTS];
    double cust_pitch_ratio[PS_CUSTOM_SLOTS];
    int any_cust_loaded = 0;

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        PsCustomParams *cp = &p->custom[s];
        cust_loaded[s] = atomic_load_explicit(&cp->loaded, memory_order_acquire) ? 1 : 0;
        cust_mute[s] = (solo != 0) ? ((solo != (3 + s)) ? 1 : 0) : (atomic_load_explicit(&cp->mute, memory_order_relaxed) ? 1 : 0);
        cust_loop[s] = atomic_load_explicit(&cp->loop, memory_order_relaxed) ? 1 : 0;
        int cfx = atomic_load_explicit(&cp->fx, memory_order_relaxed);
        cust_fx[s] = (cfx < 0) ? 0 : ((cfx > 2) ? 2 : cfx);
        cust_wide[s] = atomic_load_explicit(&cp->wide, memory_order_relaxed) ? 1 : 0;
        cust_od[s] = atomic_load_explicit(&cp->on_drift, memory_order_relaxed) ? 1 : 0;
        cust_repeats[s] = atomic_load_explicit(&cp->repeats, memory_order_relaxed);
        cust_spacing[s] = ps_clampf(atomic_load_explicit(&cp->spacing, memory_order_relaxed), 1.0f, 60.0f);
        cust_drift_len[s] = ps_clampf(atomic_load_explicit(&cp->drift_len, memory_order_relaxed), 4.0f, 61.0f);
        cust_lvl[s] = ps_clampf(atomic_load_explicit(&cp->level, memory_order_relaxed), 0.0f, 1.0f);
        cust_swap_mute[s] = atomic_load_explicit(&cp->swap_mute, memory_order_relaxed) ? 1 : 0;
        cust_pitch_mute[s] = atomic_load_explicit(&eng->custom_pitch_mute[s], memory_order_acquire) ? 1 : 0;
        cust_man_trig[s] = atomic_exchange_explicit(&cp->trig, 0, memory_order_relaxed) ? 1 : 0;
        cust_pitch_ratio[s] = 1.0;
        if (cust_loaded[s]) {
            any_cust_loaded = 1;
            if (!cust_loop[s] && cust_od[s] && !cust_mute[s]) {
                d_cust_wants[s] = 1;
            }
        }
    }

    uint32_t cur_drift_seq = atomic_load_explicit(&p->drift_change_seq, memory_order_acquire);
    int mel_drift_trig[PS_MEL_VOICE_COUNT] = {0, 0, 0, 0};
    if (cur_drift_seq != eng->last_drift_seq) {
        eng->last_drift_seq = cur_drift_seq;
        ps_pick_drift_accent(e_wants, randomize, &eng->drift_turn, &eng->rt_rng, mel_drift_trig);
    }

    uint32_t cur_mid_seq = atomic_load_explicit(&p->drift_mid_seq, memory_order_acquire);
    int cust_drift_trig[PS_CUSTOM_SLOTS] = {0, 0};
    if (cur_mid_seq != eng->last_drift_mid_seq) {
        eng->last_drift_mid_seq = cur_mid_seq;
        ps_pick_drift_custom(d_cust_wants, randomize, &eng->drift_turn_d, &eng->rt_rng, cust_drift_trig);
    }

    int any_active = (loaded_a || loaded_b || rain_on || waves_on || creek_on || cymbal_on || any_mel_on || any_cust_loaded);

    float target_vol = ps_clampf(atomic_load_explicit(&p->volume, memory_order_relaxed), 0.0f, 2.0f);
    float bal = ps_clampf(atomic_load_explicit(&p->balance, memory_order_relaxed), -1.0f, 1.0f);
    float breathe = ps_clampf(atomic_load_explicit(&p->breathe, memory_order_relaxed), 0.0f, 1.0f);
    float swell_b = ps_clampf(atomic_load_explicit(&p->swell_b, memory_order_relaxed), 0.0f, 1.0f);

    int fx_target = atomic_load_explicit(&p->fx_target, memory_order_relaxed);
    float rev_mix = ps_clampf(atomic_load_explicit(&p->rev_mix, memory_order_relaxed), 0.0f, 1.0f);
    float rev_decay = ps_clampf(atomic_load_explicit(&p->rev_decay, memory_order_relaxed), 0.0f, 1.0f);
    float dly_mix = ps_clampf(atomic_load_explicit(&p->dly_mix, memory_order_relaxed), 0.0f, 1.0f);
    float dly_ms = ps_clampf(atomic_load_explicit(&p->dly_time_ms, memory_order_relaxed), 120.0f, 1200.0f);
    float dly_fb = ps_clampf(atomic_load_explicit(&p->dly_fb, memory_order_relaxed), 0.0f, 0.82f);
    float space_tone = ps_clampf(atomic_load_explicit(&p->space_tone, memory_order_relaxed), 0.0f, 1.0f);
    float mood_follow = ps_clampf(atomic_load_explicit(&p->mood_follow, memory_order_relaxed), 0.0f, 1.0f);
    float cur_mood = ps_clampf(atomic_load_explicit(&p->ui_mood, memory_order_relaxed), 0.0f, 1.0f);

    float eff_rev_mix = rev_mix, eff_dly_mix = dly_mix, eff_space_tone = space_tone;
    ps_mood_mod_fx(cur_mood, mood_follow, rev_mix, dly_mix, space_tone, &eff_rev_mix, &eff_dly_mix, &eff_space_tone);

    PsFXBlockCfg fx_cfg;
    ps_fx_prepare_block(&fx_cfg, sample_rate, fx_target, eff_rev_mix, rev_decay, eff_dly_mix, dly_ms, dly_fb, eff_space_tone, d_tone_hz);

    float lvl_a = ps_clampf(atomic_load_explicit(&p->layer[PS_LAYER_A].level, memory_order_relaxed), 0.0f, 2.0f);
    float lvl_b = ps_clampf(atomic_load_explicit(&p->layer[PS_LAYER_B].level, memory_order_relaxed), 0.0f, 2.0f);
    float bal_ga = 1.0f, bal_gb = 1.0f;
    ps_balance_gains(bal, &bal_ga, &bal_gb);
    float target_ga = bal_ga * lvl_a;
    float target_gb = bal_gb * lvl_b;

    double inv_sr = 1.0 / sample_rate;
    float smooth_c = 1.0f - expf((float)(-1.0 / (0.015 * sample_rate)));
    float duck_atk = 1.0f - expf((float)(-1.0 / (0.35 * sample_rate)));
    float duck_rel = 1.0f - expf((float)(-1.0 / (2.40 * sample_rate)));
    float fade_step = 1.0f / (float)(0.045 * sample_rate);
    float swap_step = 1.0f / (float)(2.5 * sample_rate);
    float cswap_step = 1.0f / (float)(2.0 * sample_rate);
    float cpitch_step = 1.0f / (float)(0.35 * sample_rate);
    float rswap_step = 1.0f / (float)(0.08 * sample_rate);
    int swap_mute[2] = {atomic_load_explicit(&p->layer[PS_LAYER_A].swap_mute, memory_order_relaxed) ? 1 : 0,
                        atomic_load_explicit(&p->layer[PS_LAYER_B].swap_mute, memory_order_relaxed) ? 1 : 0};
    int layer_mute[2] = {(solo != 0) ? ((solo != 1) ? 1 : 0) : (atomic_load_explicit(&p->layer[PS_LAYER_A].mute, memory_order_relaxed) ? 1 : 0),
                         (solo != 0) ? ((solo != 2) ? 1 : 0) : (atomic_load_explicit(&p->layer[PS_LAYER_B].mute, memory_order_relaxed) ? 1 : 0)};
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
    atomic_store_explicit(&eng->rloop_rt_busy, 1, memory_order_seq_cst);
    int rloop_ready = (atomic_load_explicit(&eng->rloop_state, memory_order_seq_cst) == PS_CUST_READY && eng->rloop_play_l != NULL &&
                       eng->rloop_play_r != NULL && eng->rloop_play_frames >= 64);
    int rloop_swap_mute = atomic_load_explicit(&eng->rloop_swap_mute, memory_order_acquire) ? 1 : 0;
    if (rloop_ready) {
        uint32_t cur_rgen = atomic_load_explicit(&eng->rloop_gen, memory_order_acquire);
        if (cur_rgen != eng->rloop_rt_gen) {
            eng->rloop_rt_gen = cur_rgen;
            if (eng->rloop_play_idx != eng->rloop_rt_idx) {
                eng->rloop_rt_idx = eng->rloop_play_idx;
                eng->rloop_phase = 0.0;
                eng->rloop_rt_synced = 0;
            }
        }
    }

    if (cymbal_sync_mode != eng->cymbal_last_sync_mode) {
        eng->cymbal_last_sync_mode = cymbal_sync_mode;
        eng->cymbal_held_bpm = 0.0;
        eng->rloop_rt_synced = 0;
    }
    int cym_sync_slot = -1;
    int cym_sync_src = 0;
    double cym_base_bpm = 0.0;
    if (cymbal_sync_mode != 3) {
        int s_lo = (cymbal_sync_mode == 2) ? 1 : 0;
        int s_hi = (cymbal_sync_mode == 1) ? 0 : (PS_CUSTOM_SLOTS - 1);
        for (int s = s_lo; s <= s_hi && s < PS_CUSTOM_SLOTS; s++) {
            if (cust_ready[s] && cust_loop[s] && !cust_mute[s] && eng->custom_bpm[s] > 0.0 && eng->custom_sr[s] > 0.0) {
                cym_sync_slot = s;
                cym_sync_src = s + 1;
                cym_base_bpm = eng->custom_bpm[s];
                eng->cymbal_held_bpm = cym_base_bpm;
                break;
            }
        }
        if (cym_sync_slot < 0 && eng->cymbal_held_bpm > 0.0) {
            cym_base_bpm = eng->cymbal_held_bpm;
        }
    }
    int cym_eff_ratio = 0;
    double cym_target_bpm = ps_cymbal_resolve_bpm(active_cym, cymbal_nudge, cymbal_sync_ratio, cym_sync_slot >= 0, cym_base_bpm, &cym_eff_ratio);
    if (active_cym > PS_RHYTHM_DIGITAL_COUNT) {
        atomic_store_explicit(&eng->rloop_want_idx, active_cym - PS_RHYTHM_DIGITAL_COUNT - 1, memory_order_relaxed);
        atomic_store_explicit(&eng->rloop_want_bpm, (float)cym_target_bpm, memory_order_relaxed);
    }
    if (cym_sync_slot < 0) {
        eng->rloop_rt_synced = 0;
    }

    float block_max_l = 0.0f;
    float block_max_r = 0.0f;
    float block_sum_sq_l = 0.0f;
    float block_sum_sq_r = 0.0f;
    float block_beat_peak = 0.0f;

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

            if (!playing || !cust_ready[s]) {
                eng->custom_pitch_fade[s] = cust_pitch_mute[s] ? 0.0f : 1.0f;
            } else if (cust_pitch_mute[s]) {
                eng->custom_pitch_fade[s] -= cpitch_step;
                if (eng->custom_pitch_fade[s] < 0.0f) {
                    eng->custom_pitch_fade[s] = 0.0f;
                }
            } else if (eng->custom_pitch_fade[s] < 1.0f) {
                eng->custom_pitch_fade[s] += cpitch_step;
                if (eng->custom_pitch_fade[s] > 1.0f) {
                    eng->custom_pitch_fade[s] = 1.0f;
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
        if (cymbal_on) {
            eng->cymbal.fade += fade_step;
            if (eng->cymbal.fade > 1.0f) {
                eng->cymbal.fade = 1.0f;
            }
        } else {
            eng->cymbal.fade -= fade_step;
            if (eng->cymbal.fade < 0.0f) {
                eng->cymbal.fade = 0.0f;
            }
        }
        if (!playing || !rloop_ready) {
            eng->rloop_swap_fade = rloop_swap_mute ? 0.0f : 1.0f;
        } else if (rloop_swap_mute) {
            eng->rloop_swap_fade -= rswap_step;
            if (eng->rloop_swap_fade < 0.0f) {
                eng->rloop_swap_fade = 0.0f;
            }
        } else if (eng->rloop_swap_fade < 1.0f) {
            eng->rloop_swap_fade += rswap_step;
            if (eng->rloop_swap_fade > 1.0f) {
                eng->rloop_swap_fade = 1.0f;
            }
        }
        if (solo != 0) {
            eng->mel_solo_fade -= fade_step;
            if (eng->mel_solo_fade < 0.0f) {
                eng->mel_solo_fade = 0.0f;
            }
        } else {
            eng->mel_solo_fade += fade_step;
            if (eng->mel_solo_fade > 1.0f) {
                eng->mel_solo_fade = 1.0f;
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
        float d_acc_rev_l = 0.0f, d_acc_rev_r = 0.0f;
        float d_acc_fx_l = 0.0f, d_acc_fx_r = 0.0f;
        float d_loop_dry_l = 0.0f, d_loop_dry_r = 0.0f;
        float d_loop_fx_l = 0.0f, d_loop_fx_r = 0.0f;
        float d_cust_rd_l = 0.0f, d_cust_rd_r = 0.0f;

        if (eng->play_fade > 1e-5f) {
            for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
                eng->mel_audition[v] = 0;
                mel_cfg[v].manual_trig = (i == 0) ? mel_man_trig[v] : 0;
                mel_cfg[v].drift_trig = (i == 0) ? mel_drift_trig[v] : 0;
            }
            ps_melodic_process_sample(&eng->melodic, mel_cfg, target_key, scale_mode, randomize, mel_drift_locked, active_drift_semi, 1, ref_a_hz,
                                      &eng->accent_guard_sec, &eng->last_accent_slot, &eng->rt_rng, sample_rate, &d_acc_dry_l, &d_acc_dry_r, &d_acc_rev_l,
                                      &d_acc_rev_r, &d_acc_fx_l, &d_acc_fx_r);
            float mel_g = eng->play_fade * eng->mel_solo_fade;
            d_acc_dry_l *= mel_g;
            d_acc_dry_r *= mel_g;
            d_acc_rev_l *= mel_g;
            d_acc_rev_r *= mel_g;
            d_acc_fx_l *= mel_g;
            d_acc_fx_r *= mel_g;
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
                ps_melodic_process_sample(&eng->melodic, mel_cfg, target_key, scale_mode, randomize, mel_drift_locked, active_drift_semi, 0, ref_a_hz,
                                          &eng->accent_guard_sec, &eng->last_accent_slot, &eng->rt_rng, sample_rate, &d_acc_dry_l, &d_acc_dry_r, &d_acc_rev_l,
                                          &d_acc_rev_r, &d_acc_fx_l, &d_acc_fx_r);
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
                int do_dt = (i == 0 && cust_drift_trig[s] && !cust_loop[s]) ? 1 : 0;
                if (eng->play_fade > 1e-5f) {
                    eng->cust_audition[s] = 0;
                    ps_custom_process_sample(&eng->custom[s], eng->custom_l[s], eng->custom_r[s], eng->custom_frames[s], eng->custom_accent_frames[s],
                                             eng->custom_sr[s], eng->custom_gen[s], cust_loop[s], cust_wide[s], cust_od[s], any_drift_on, do_dt,
                                             cust_drift_len[s], cust_pitch_ratio[s], randomize, cust_spacing[s], cust_repeats[s], do_ct, 4 + s,
                                             &eng->accent_guard_sec, &eng->last_accent_slot, &eng->rt_rng, sample_rate, &cl, &cr);
                    float csw_g = 0.5f * (1.0f - cosf((float)M_PI * eng->custom_swap_fade[s]));
                    float cpit_g = 0.5f * (1.0f - cosf((float)M_PI * eng->custom_pitch_fade[s]));
                    float cg = cust_lvl[s] * eng->play_fade * csw_g * cpit_g * eng->custom_mute_fade[s];
                    cl *= cg;
                    cr *= cg;
                } else if (!cust_loop[s]) {
                    if (do_ct) {
                        eng->cust_audition[s] = 1;
                    }
                    if (eng->cust_audition[s]) {
                        double saved_t = eng->custom[s].trig_timer;
                        uint32_t saved_done = eng->custom[s].accent_done;
                        ps_custom_process_sample(&eng->custom[s], eng->custom_l[s], eng->custom_r[s], eng->custom_frames[s], eng->custom_accent_frames[s],
                                                 eng->custom_sr[s], eng->custom_gen[s], 0, cust_wide[s], cust_od[s], 0, 0, cust_drift_len[s],
                                                 cust_pitch_ratio[s], randomize, cust_spacing[s], cust_repeats[s], do_ct, 4 + s, &eng->accent_guard_sec,
                                                 &eng->last_accent_slot, &eng->rt_rng, sample_rate, &cl, &cr);
                        eng->custom[s].trig_timer = saved_t;
                        eng->custom[s].accent_done = saved_done;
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

            if (cust_fx[s] == 2) {
                d_cust_rd_l += cl;
                d_cust_rd_r += cr;
            } else if (cust_fx[s] == 1) {
                d_loop_fx_l += cl;
                d_loop_fx_r += cr;
            } else {
                d_loop_dry_l += cl;
                d_loop_dry_r += cr;
            }
        }

        float sw_ga = 0.5f * (1.0f - cosf((float)M_PI * eng->swap_fade[PS_LAYER_A]));
        float sw_gb = 0.5f * (1.0f - cosf((float)M_PI * eng->swap_fade[PS_LAYER_B]));
        float ga = eng->smooth_gain_a * eng->layer_fade[PS_LAYER_A] * eng->mute_fade[PS_LAYER_A] * sw_ga * ba * eng->play_fade;
        float gb = eng->smooth_gain_b * eng->layer_fade[PS_LAYER_B] * eng->mute_fade[PS_LAYER_B] * sw_gb * bb * sw_gain * eng->play_fade;

        float cym_l = 0.0f, cym_r = 0.0f;
        if (eng->play_fade > 1e-5f && eng->cymbal.fade > 1e-5f) {
            double cym_ph = 0.0;
            if (cym_sync_slot >= 0) {
                cym_ph = ps_cymbal_sync_phase(eng->custom[cym_sync_slot].loop_pos, eng->custom_sr[cym_sync_slot], cym_target_bpm,
                                              eng->custom_beat_off[cym_sync_slot]);
            }
            if (active_cym > PS_RHYTHM_DIGITAL_COUNT) {
                if (rloop_ready && eng->rloop_play_bars > 0 && eng->rloop_play_bpm > 1.0) {
                    if (cym_sync_slot >= 0 && !eng->rloop_rt_synced) {
                        eng->rloop_phase = cym_ph / ((double)eng->rloop_play_bars * 4.0);
                        eng->rloop_rt_synced = 1;
                    }
                    double pos = eng->rloop_phase * (double)eng->rloop_play_frames;
                    ps_read_src_interp(eng->rloop_play_l, eng->rloop_play_r, eng->rloop_play_frames, pos, &cym_l, &cym_r);
                    eng->rloop_phase += eng->rloop_play_bpm / ((double)eng->rloop_play_bars * 240.0 * sample_rate);
                    if (eng->rloop_phase >= 1.0) {
                        eng->rloop_phase -= floor(eng->rloop_phase);
                    }
                    float rsw_g = 0.5f * (1.0f - cosf((float)M_PI * eng->rloop_swap_fade));
                    float cg = cymbal_lvl * eng->cymbal.fade * eng->play_fade * rsw_g;
                    cym_l *= cg;
                    cym_r *= cg;
                }
            } else {
                float mix_lvl = (loaded_a || loaded_b || any_cust_loaded) ? fmaxf(fabsf(al_s * ga + bl_s * gb + d_loop_dry_l + d_loop_fx_l + d_cust_rd_l),
                                                                                  fabsf(ar_s * ga + br_s * gb + d_loop_dry_r + d_loop_fx_r + d_cust_rd_r))
                                                                          : -1.0f;
                ps_cymbal_process_sample(&eng->cymbal, active_cym, randomize, cym_target_bpm, cym_sync_slot >= 0, cym_ph, mix_lvl, &eng->rt_rng, sample_rate,
                                         &cym_l, &cym_r);
                float cg = cymbal_lvl * eng->cymbal.fade * eng->play_fade;
                cym_l *= cg;
                cym_r *= cg;
            }
        }

        float beat_l = d_acc_dry_l + d_acc_rev_l + d_acc_fx_l + d_loop_dry_l + d_loop_fx_l + d_cust_rd_l + cym_l;
        float beat_r = d_acc_dry_r + d_acc_rev_r + d_acc_fx_r + d_loop_dry_r + d_loop_fx_r + d_cust_rd_r + cym_r;
        float b_abs = fmaxf(fabsf(beat_l), fabsf(beat_r));
        if (b_abs > block_beat_peak) {
            block_beat_peak = b_abs;
        }

        float bed_duck = ps_bed_duck_step(&eng->bed_duck_env, al_s * ga + bl_s * gb + beat_l, ar_s * ga + br_s * gb + beat_r, duck_atk, duck_rel);
        bed_l *= bed_duck;
        bed_r *= bed_duck;

        float fl = 0.0f, fr = 0.0f, pre_l = 0.0f, pre_r = 0.0f;
        ps_mix_fx_sample(fx, &fx_cfg, d_dissolve, eng->smooth_vol, al_s * ga, ar_s * ga, bl_s * gb, br_s * gb, bed_l, bed_r, cym_l, cym_r, d_acc_dry_l,
                         d_acc_dry_r, d_acc_rev_l, d_acc_rev_r, d_acc_fx_l, d_acc_fx_r, d_loop_dry_l, d_loop_dry_r, d_loop_fx_l, d_loop_fx_r, d_cust_rd_l,
                         d_cust_rd_r, &fl, &fr, &pre_l, &pre_r);
        out_l[i] = fl;
        out_r[i] = fr;
        if (rec_ready && eng->play_fade > 1e-5f) {
            ps_rec_push_sample(eng->rec, fl, fr);
        }

        block_sum_sq_l += pre_l * pre_l;
        block_sum_sq_r += pre_r * pre_r;
        float pl = fabsf(pre_l);
        float pr = fabsf(pre_r);
        if (pl > block_max_l) {
            block_max_l = pl;
        }
        if (pr > block_max_r) {
            block_max_r = pr;
        }
    }

    float cust_loop_rem[PS_CUSTOM_SLOTS] = {0.0f, 0.0f};
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        if (cust_ready[s] && cust_loop[s] && eng->custom_sr[s] > 0.0 && cust_pitch_ratio[s] > 0.0) {
            double rem_f = (double)eng->custom_frames[s] - eng->custom[s].loop_pos;
            if (rem_f > 0.0) {
                cust_loop_rem[s] = (float)(rem_f / (eng->custom_sr[s] * cust_pitch_ratio[s]));
            }
        }
    }

    atomic_store_explicit(&eng->rloop_rt_busy, 0, memory_order_release);
    atomic_store_explicit(&eng->rec_rt_busy, 0, memory_order_release);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        atomic_store_explicit(&eng->custom_rt_busy[s], 0, memory_order_release);
    }
    atomic_store_explicit(&eng->ring_read, r_idx, memory_order_release);
    atomic_store_explicit(&eng->rloop_swap_gain, eng->rloop_swap_fade, memory_order_relaxed);

    float peak_decay = expf(-(float)nframes / (0.26f * (float)sample_rate));
    eng->peak_l = (block_max_l > eng->peak_l) ? block_max_l : (eng->peak_l * peak_decay);
    eng->peak_r = (block_max_r > eng->peak_r) ? block_max_r : (eng->peak_r * peak_decay);
    if (eng->peak_l < 1e-4f) {
        eng->peak_l = 0.0f;
    }
    if (eng->peak_r < 1e-4f) {
        eng->peak_r = 0.0f;
    }
    atomic_store_explicit(&p->ui_peak_l, eng->peak_l, memory_order_relaxed);
    atomic_store_explicit(&p->ui_peak_r, eng->peak_r, memory_order_relaxed);
    float blk_dt = (float)nframes / (float)sample_rate;
    float blk_rms_l = sqrtf(block_sum_sq_l / (float)nframes);
    float blk_rms_r = sqrtf(block_sum_sq_r / (float)nframes);
    float rms_a = 1.0f - expf(-blk_dt / 0.18f);
    eng->rms_l += rms_a * (blk_rms_l - eng->rms_l);
    eng->rms_r += rms_a * (blk_rms_r - eng->rms_r);
    if (eng->rms_l < 1e-4f) {
        eng->rms_l = 0.0f;
    }
    if (eng->rms_r < 1e-4f) {
        eng->rms_r = 0.0f;
    }
    atomic_store_explicit(&p->ui_rms_l, eng->rms_l, memory_order_relaxed);
    atomic_store_explicit(&p->ui_rms_r, eng->rms_r, memory_order_relaxed);
    float beat_slow_a = 1.0f - expf(-blk_dt / 0.35f);
    eng->beat_env_slow += beat_slow_a * (block_beat_peak - eng->beat_env_slow);
    float beat_floor = fmaxf(0.012f, eng->beat_env_slow * 1.08f);
    float beat_denom = fmaxf(0.08f, eng->beat_env_slow * 1.15f);
    float beat_hit = ps_clampf(((block_beat_peak - beat_floor) / beat_denom) * 1.35f, 0.0f, 1.0f);
    float beat_decay = expf(-blk_dt / 0.28f);
    eng->beat_pulse = (beat_hit > eng->beat_pulse) ? beat_hit : (eng->beat_pulse * beat_decay);
    if (eng->beat_pulse < 1e-4f) {
        eng->beat_pulse = 0.0f;
    }
    atomic_store_explicit(&p->ui_beat_pulse, eng->beat_pulse, memory_order_relaxed);
    atomic_store_explicit(&p->ui_cymbal_bpm, (float)cym_target_bpm, memory_order_relaxed);
    atomic_store_explicit(&p->ui_cymbal_base_bpm, (float)cym_base_bpm, memory_order_relaxed);
    atomic_store_explicit(&p->ui_cymbal_src, cym_sync_src, memory_order_relaxed);
    atomic_store_explicit(&p->ui_cymbal_ratio, cym_eff_ratio, memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_A].ui_swap_gain, eng->swap_fade[PS_LAYER_A], memory_order_relaxed);
    atomic_store_explicit(&p->layer[PS_LAYER_B].ui_swap_gain, eng->swap_fade[PS_LAYER_B], memory_order_relaxed);
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        atomic_store_explicit(&p->mel_voice[v].ui_elapsed, mel_cfg[v].enabled ? (float)eng->melodic.v[v].trig_timer : 0.0f, memory_order_relaxed);
        atomic_store_explicit(&p->mel_voice[v].ui_next, (float)eng->melodic.v[v].next_trig_sec, memory_order_relaxed);
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        atomic_store_explicit(&eng->custom_pitch_gain[s], eng->custom_pitch_fade[s], memory_order_relaxed);
        int acc_busy = (eng->custom[s].rep_left > 0) ? 1 : 0;
        for (int v = 0; v < PS_CUSTOM_VOICES && !acc_busy; v++) {
            if (eng->custom[s].voices[v].active) {
                acc_busy = 1;
            }
        }
        atomic_store_explicit(&eng->custom_accent_busy[s], acc_busy, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_swap_gain, eng->custom_swap_fade[s], memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_elapsed, (cust_ready[s] && !cust_loop[s]) ? (float)eng->custom[s].trig_timer : 0.0f, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_next, (float)eng->custom[s].next_trig_sec, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_loop_wraps, eng->custom[s].loop_wraps, memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_loop_rem, cust_loop_rem[s], memory_order_relaxed);
        atomic_store_explicit(&p->custom[s].ui_accent_done, eng->custom[s].accent_done, memory_order_relaxed);
    }
}
