/**
 * @file internal.h
 * @brief Internal shared structs, constants, inline helpers, and module prototypes
 *        for the modular PaulStretch spectral synthesizer engine.
 */

#ifndef PS_INTERNAL_H
#define PS_INTERNAL_H

#include "engine.h"
#include <fftw3.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define PS_TWO_PI (2.0 * M_PI)
#define PS_RING_FRAMES 65536u
#define PS_RING_MASK (PS_RING_FRAMES - 1u)
#define PS_MAX_WIN 32768
#define PS_DRIFT_STEPS 6

#define PS_FX_AP_STAGES 2
#define PS_FX_AP_MAX 1024
#define PS_FX_FDN_CH 4
#define PS_FX_FDN_MAX 8192
#define PS_FX_DLY_MAX 131072u
#define PS_FX_DLY_MASK (PS_FX_DLY_MAX - 1u)

#define PS_LC_PARTIALS 6
#define PS_CREEK_BUBBLES 3
#define PS_CUSTOM_VOICES 2
#define PS_CUST_IDLE 0
#define PS_CUST_READY 1
#define PS_CUST_DRAINING 2
#define PS_ACCENT_GUARD_SEC 2.5

#define PS_REC_RING_FRAMES 131072u
#define PS_REC_RING_MASK (PS_REC_RING_FRAMES - 1u)
#define PS_REC_IDLE 0
#define PS_REC_ACTIVE 1
#define PS_REC_DRAINING 2
#define PS_REC_DONE 3

typedef struct PsRecorder PsRecorder;

extern const uint16_t PS_SCALE_MASKS[PS_SCALE_COUNT];
extern const float PS_MODE_DRIFT_STEPS[PS_SCALE_COUNT][PS_DRIFT_STEPS];

static inline float ps_clampf(float x, float lo, float hi) {
    return (x < lo) ? lo : ((x > hi) ? hi : x);
}

static inline float ps_flush_denormal(float x) {
    return (!isfinite(x) || fabsf(x) < 1e-15f) ? 0.0f : x;
}

static inline uint32_t ps_xorshift32(uint32_t *st) {
    uint32_t x = *st;
    if (x == 0u) {
        x = 0x9E3779B9u;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

static inline double ps_rand_angle(uint32_t *st) {
    return ((double)(ps_xorshift32(st) & 0xFFFFFFu) / 16777216.0) * PS_TWO_PI;
}

static inline int ps_win_size_from_idx(int idx) {
    return (idx == PS_WIN_16384) ? 16384 : 32768;
}

/** @brief Computes shortest semitone transposition [-6..+5] from detected pitch class to target key. */
static inline int ps_shortest_key_shift(int det_pc, int target_pc) {
    if (det_pc < 0 || det_pc >= 12) {
        return 0;
    }
    int tgt = target_pc % 12;
    if (tgt < 0) {
        tgt += 12;
    }
    int diff = tgt - det_pc;
    while (diff > 5) {
        diff -= 12;
    }
    while (diff < -6) {
        diff += 12;
    }
    return diff;
}

/** @brief Reads a stereo sample from source buffers with 4-point cubic Hermite interpolation and safe edge clamping. */
static inline void ps_read_src_interp(const float *sl, const float *sr, uint64_t frames, double pos, float *out_l, float *out_r) {
    if (frames == 0) {
        *out_l = 0.0f;
        *out_r = 0.0f;
        return;
    }
    if (frames == 1) {
        *out_l = sl[0];
        *out_r = sr[0];
        return;
    }
    if (pos < 0.0) {
        pos = 0.0;
    }
    double max_p = (double)(frames - 1);
    if (pos >= max_p) {
        pos = max_p - 1e-6;
    }

    uint64_t i1 = (uint64_t)pos;
    uint64_t i0 = (i1 > 0) ? (i1 - 1) : 0;
    uint64_t i2 = (i1 + 1 < frames) ? (i1 + 1) : (frames - 1);
    uint64_t i3 = (i1 + 2 < frames) ? (i1 + 2) : (frames - 1);
    float t = (float)(pos - (double)i1);

    float l0 = sl[i0], l1 = sl[i1], l2 = sl[i2], l3 = sl[i3];
    float cl1 = 0.5f * (l2 - l0);
    float cl2 = l0 - 2.5f * l1 + 2.0f * l2 - 0.5f * l3;
    float cl3 = 0.5f * (l3 - l0) + 1.5f * (l1 - l2);
    *out_l = ((cl3 * t + cl2) * t + cl1) * t + l1;

    float r0 = sr[i0], r1 = sr[i1], r2 = sr[i2], r3 = sr[i3];
    float cr1 = 0.5f * (r2 - r0);
    float cr2 = r0 - 2.5f * r1 + 2.0f * r2 - 0.5f * r3;
    float cr3 = 0.5f * (r3 - r0) + 1.5f * (r1 - r2);
    *out_r = ((cr3 * t + cr2) * t + cr1) * t + r1;
}

/** @brief Source audio storage for a single PaulStretch layer (UI <-> worker only). */
typedef struct {
    pthread_mutex_t src_lock;
    float *src_l;
    float *src_r;
    uint64_t src_frames;
    double src_sr;
    uint32_t src_gen;
} PsLayerSource;

/** @brief Worker-private synthesis state for one PaulStretch layer. */
typedef struct {
    uint32_t last_gen;
    double read_pos;
    int read_dir;
    double drift_timer;
    double cur_hold_sec;
    int drift_idx;
    int last_drift_on;
    double *ola_l;
    double *ola_r;
} PsLayerWorker;

/** @brief Single Schroeder all-pass diffuser stage for Hall Reverb. */
typedef struct {
    float buf[PS_FX_AP_MAX];
    int len;
    int idx;
} PsFXAllpass;

/** @brief Heap-allocated RT-safe Stereo Hall Reverb (FDN) + Ambient Ping-Pong Delay. */
typedef struct {
    double last_sr;
    PsFXAllpass ap_l[PS_FX_AP_STAGES];
    PsFXAllpass ap_r[PS_FX_AP_STAGES];
    float fdn_buf[PS_FX_FDN_CH][PS_FX_FDN_MAX];
    int fdn_len[PS_FX_FDN_CH];
    int fdn_idx[PS_FX_FDN_CH];
    float fdn_damp[PS_FX_FDN_CH];
    float rev_hpf_xl, rev_hpf_yl;
    float rev_hpf_xr, rev_hpf_yr;

    float dly_buf_l[PS_FX_DLY_MAX];
    float dly_buf_r[PS_FX_DLY_MAX];
    uint32_t dly_write_idx;
    float dly_smooth_samples;
    float dly_lp_l;
    float dly_lp_r;
    double mod_phase;

    PsFXAllpass dis_ap_l[PS_FX_AP_STAGES];
    PsFXAllpass dis_ap_r[PS_FX_AP_STAGES];
    float dis_buf[PS_FX_FDN_CH][PS_FX_FDN_MAX];
    int dis_len[PS_FX_FDN_CH];
    int dis_idx[PS_FX_FDN_CH];
    float dis_damp[PS_FX_FDN_CH];
    float dis_hpf_xl, dis_hpf_yl;
    float dis_hpf_xr, dis_hpf_yr;

    float d_lp_l[4];
    float d_lp_r[4];
} PsFXDSP;

/** @brief Precomputed per-block FX coefficients shared by live RT and offline export. */
typedef struct {
    int fx_target;
    float rev_mix;
    float dly_mix;
    float fx_dry_g;
    float dly_fb;
    float fdn_fb;
    float fdn_lp_c;
    float rev_hpf_r;
    float dis_hpf_r;
    float d_tone_c;
    float target_dly;
    float dly_tc;
    float dly_lp_c;
    double fx_mod_inc;
    float fx_mod_depth;
} PsFXBlockCfg;

/** @brief RT-safe state for continuous Soft Rain bed. */
typedef struct {
    float pink_l[3], pink_r[3];
    float lp_l, lp_r;
    float hp_xl, hp_yl;
    float hp_xr, hp_yr;
    float drop_s1_l, drop_s2_l, drop_w_l;
    float drop_s1_r, drop_s2_r, drop_w_r;
    float fade;
} PsRainDSP;

/** @brief RT-safe state for continuous Ocean Waves bed. */
typedef struct {
    float pink_l[3], pink_r[3];
    float lp_l, lp_r;
    float hp_xl, hp_yl;
    float hp_xr, hp_yr;
    double wave_ph_l, wave_ph_r;
    float wave_lp_l, wave_lp_r;
    float fade;
} PsWavesDSP;

/** @brief RT-safe state for continuous Running Creek bed with chirping water bubbles. */
typedef struct {
    float pink_l[3], pink_r[3];
    float lp_l, lp_r;
    float hp_xl, hp_yl;
    float hp_xr, hp_yr;
    double flow_ph_l, flow_ph_r;
    float b_s1[PS_CREEK_BUBBLES];
    float b_s2[PS_CREEK_BUBBLES];
    float b_w[PS_CREEK_BUBBLES];
    float b_w_inc[PS_CREEK_BUBBLES];
    float b_damp[PS_CREEK_BUBBLES];
    float b_pan_l[PS_CREEK_BUBBLES];
    float b_pan_r[PS_CREEK_BUBBLES];
    int next_bubble;
    float fade;
} PsCreekDSP;

/** @brief Per-block parameter snapshot for one Layer D1 procedural voice. */
typedef struct {
    int enabled;
    int fx;
    int on_drift;
    int repeats;
    int manual_trig;
    int drift_trig;
    float level;
    float spacing;
} PsMelVoiceCfg;

/** @brief RT-safe state for a single independent Layer D1 procedural voice. */
typedef struct {
    int last_enabled;
    double trig_timer;
    double next_trig_sec;
    float last_spacing;
    int last_rand;
    int note_step;
    int rep_left;
    double rep_timer;
    double rep_next_sec;
    float rep_vel;

    double ph[PS_LC_PARTIALS];
    double inc[PS_LC_PARTIALS];
    float amp[PS_LC_PARTIALS];
    float dec[PS_LC_PARTIALS];
    float pan_l[PS_LC_PARTIALS];
    float pan_r[PS_LC_PARTIALS];
    float strike_env;
    float strike_rate;

    int spk_left;
    double spk_timer;
    double spk_next_sec;

    int th_active;
    int th_variant;
    double th_time;
    double th_dur;
    float th_vel;
    float th_p1, th_p2, th_p3;
    float th_lp1_l, th_lp2_l;
    float th_lp1_r, th_lp2_r;
    float th_pan_l, th_pan_r;
} PsMelVoiceDSP;

/** @brief RT-safe polyphonic state for all 4 independent Layer D1 voices. */
typedef struct {
    PsMelVoiceDSP v[PS_MEL_VOICE_COUNT];
} PsMelodicDSP;

/** @brief Single playback voice for Layer D2 Custom Sample Accent overlaps. */
typedef struct {
    int active;
    double pos;
    float vel;
} PsCustomVoice;

/** @brief RT-safe state for Layer D2 Custom Sample (Accent & Loop modes). */
typedef struct {
    uint32_t last_gen;
    int last_loop;
    double loop_pos;
    float loop_fade;
    double trig_timer;
    double next_trig_sec;
    float last_spacing;
    int last_rand;
    int rep_left;
    double rep_timer;
    double rep_next_sec;
    float rep_vel;
    int next_voice;
    PsCustomVoice voices[PS_CUSTOM_VOICES];
} PsCustomDSP;

struct PsEngine {
    PsParams params;
    double sample_rate;

    PsLayerSource src[PS_LAYER_COUNT];
    pthread_mutex_t fftw_plan_lock; /**< Serializes FFTW3 plan create/destroy between UI and workers */
    pthread_mutex_t custom_io_lock; /**< Serializes UI custom load/clear against offline export snapshots (never RT) */

    pthread_t worker;
    _Atomic int stop_worker;

    float ring_l[PS_LAYER_COUNT][PS_RING_FRAMES];
    float ring_r[PS_LAYER_COUNT][PS_RING_FRAMES];
    _Atomic uint32_t ring_write;
    _Atomic uint32_t ring_read;
    _Atomic int swap_wait[PS_LAYER_COUNT]; /**< 0=idle, 1=wait worker write, 2=wait RT r_idx */
    _Atomic uint32_t swap_ready_idx[PS_LAYER_COUNT];

    PsFXDSP *fx;
    PsRainDSP rain;
    PsWavesDSP waves;
    PsCreekDSP creek;
    PsMelodicDSP melodic;
    PsCustomDSP custom[PS_CUSTOM_SLOTS];

    float *custom_l[PS_CUSTOM_SLOTS];
    float *custom_r[PS_CUSTOM_SLOTS];
    uint64_t custom_frames[PS_CUSTOM_SLOTS];
    uint64_t custom_accent_frames[PS_CUSTOM_SLOTS];
    double custom_sr[PS_CUSTOM_SLOTS];
    uint32_t custom_gen[PS_CUSTOM_SLOTS];
    _Atomic int custom_state[PS_CUSTOM_SLOTS];
    _Atomic int custom_rt_busy[PS_CUSTOM_SLOTS];

    PsRecorder *rec;
    _Atomic int rec_state;
    _Atomic int rec_rt_busy;

    float smooth_vol;
    float smooth_gain_a;
    float smooth_gain_b;
    float play_fade;
    float layer_fade[PS_LAYER_COUNT];
    float mute_fade[PS_LAYER_COUNT];
    float swap_fade[PS_LAYER_COUNT];
    float custom_swap_fade[PS_CUSTOM_SLOTS];
    float custom_mute_fade[PS_CUSTOM_SLOTS];
    double breathe_phase_a;
    double breathe_phase_b;
    double swell_phase;
    double swell_period_sec;
    uint32_t last_drift_seq;
    uint32_t rt_stop_seq;
    int rt_flush_pending;
    int mel_audition[PS_MEL_VOICE_COUNT];
    int cust_audition[PS_CUSTOM_SLOTS];
    int drift_turn;
    double accent_guard_sec;
    int last_accent_slot;
    uint32_t rt_rng;
    float peak_l;
    float peak_r;
};

/** @brief Scales all-pass and FDN prime delay lengths for the active sample rate. */
void ps_fx_configure_lengths(PsFXDSP *fx, double sample_rate);

/** @brief Precomputes per-block Reverb/Delay and Layer D Tone coefficients for live RT or offline render. */
void ps_fx_prepare_block(PsFXBlockCfg *cfg, double sample_rate, int fx_target, float rev_mix, float rev_decay, float dly_mix, float dly_ms, float dly_fb,
                         float d_tone_hz);

/** @brief Processes one stereo sample through Modulated Ping-Pong Delay + FDN Hall Reverb (RT-safe). */
void ps_fx_process_sample(PsFXDSP *fx, const PsFXBlockCfg *cfg, float fx_in_l, float fx_in_r, float bed_l, float bed_r, float cloop_l, float cloop_r,
                          float *out_wet_l, float *out_wet_r);

/** @brief Processes one stereo sample of Layer D accents through the Dissolve / Smear cloud (RT-safe). */
void ps_dissolve_process_sample(PsFXDSP *fx, float in_l, float in_r, float amount, float hpf_r, float *out_l, float *out_r);

/** @brief Renders one stereo sample of Soft Rain (1 = Drizzle, 2 = Rain on Roof, RT-safe). */
void ps_rain_process_sample(PsRainDSP *r, int variant, uint32_t *rng, double sr, float *out_l, float *out_r);

/** @brief Renders one stereo sample of Ocean Waves (1 = Surf, 2 = Deep Swell, RT-safe). */
void ps_waves_process_sample(PsWavesDSP *w, int variant, uint32_t *rng, double sr, float *out_l, float *out_r);

/** @brief Renders one stereo sample of Running Creek (1 = Forest Creek, 2 = Mountain Brook, RT-safe). */
void ps_creek_process_sample(PsCreekDSP *c, int variant, uint32_t *rng, double sr, float *out_l, float *out_r);

/** @brief Renders one stereo sample of all 4 independent Layer D1 voices with cross-voice tonal clash guard (RT-safe). */
void ps_melodic_process_sample(PsMelodicDSP *m, const PsMelVoiceCfg cfg[PS_MEL_VOICE_COUNT], int target_key, int scale_mode, int randomize, int any_drift_on,
                               int allow_auto, double *guard_sec, int *last_slot, uint32_t *rng, double sr, float *out_dry_l, float *out_dry_r, float *out_fx_l,
                               float *out_fx_r);

/** @brief Pushes one stereo sample from the RT audio callback into the lock-free recorder SPSC ring. */
void ps_rec_push_sample(PsRecorder *rec, float l, float r);

/** @brief Renders one stereo sample of a Layer D custom sample slot with cross-slot clash guard (RT-safe). */
void ps_custom_process_sample(PsCustomDSP *c, const float *sl, const float *sr_buf, uint64_t frames, uint64_t accent_frames, double src_sr, uint32_t gen,
                              int loop_mode, double pitch_ratio, int randomize, float spacing_sec, int repeats, int on_drift_only, int manual_trig,
                              int drift_trig, int slot_id, double *guard_sec, int *last_slot, uint32_t *rng, double sr, float *out_l, float *out_r);

/** @brief Estimates dominant root pitch class (0..11) via multi-window FFT chroma histogram (off-RT). */
int ps_detect_root_pitch(PsEngine *eng, const float *sl, const float *sr_buf, uint64_t frames, double sr);

/** @brief Applies Spectral Warmth, HPF Pocket, Modal Sieve, Shimmer, +5th, Sub, and L/R phase randomization. */
void ps_spectral_shape_and_rand(fftw_complex *spec_l, fftw_complex *spec_r, double *mag_l, double *mag_r, int bins, double bin_hz, float tone_hz, float hpf_hz,
                                int modal_sieve, int target_key, uint16_t scale_mask, float shimmer, float fifth, float sub_oct, uint32_t *rng);

/** @brief Advances Mode-Aware Drift state for one hop and returns active drift offset in semitones. */
float ps_spectral_step_drift(PsLayerWorker *w, int drift_on, int scale_mode, int randomize, double hop_sec, double hold_sec, uint32_t *rng, int *out_changed);

/** @brief Windows one PaulStretch frame with equal-power Wrap blend, advances playhead within [trim_start, trim_end], and returns normalized position. */
float ps_spectral_fill_window(PsLayerWorker *w, const float *src_l, const float *src_r, uint64_t src_frames, double src_sr, double eng_sr, int cur_win,
                              float total_pitch, float stretch, int freeze, int ping_pong, float seek_norm, float trim_start, float trim_end, const double *win,
                              double *fft_in_l, double *fft_in_r);

/** @brief Executes FFTW r2c/shape/c2r + OLA synthesis for one layer hop into a linear or ring output buffer. */
void ps_spectral_synth_hop(PsLayerWorker *w, fftw_plan fwd_l, fftw_plan fwd_r, fftw_plan inv_l, fftw_plan inv_r, fftw_complex *spec_l, fftw_complex *spec_r,
                           double *mag_l, double *mag_r, const double *win, const double *fft_out_l, const double *fft_out_r, int cur_win, double eng_sr,
                           int layer_idx, double lfo_time, float tone_lfo, float base_tone_hz, float hpf_hz, int modal_sieve, int target_key,
                           uint16_t scale_mask, float shimmer, float fifth, float sub_oct, uint32_t *rng, float *out_l, float *out_r, uint32_t ring_w_idx,
                           uint32_t ring_mask);

/** @brief Dedicated background worker thread computing PaulStretch spectral frames into SPSC rings. */
void *ps_worker_thread_fn(void *arg);

/** @brief Computes equal-power cosine crossfade gains for A <-> B balance (-1.0 .. +1.0). */
static inline void ps_balance_gains(float bal, float *out_ga, float *out_gb) {
    *out_ga = (bal <= 0.0f) ? 1.0f : cosf(bal * (float)(M_PI * 0.5));
    *out_gb = (bal >= 0.0f) ? 1.0f : cosf((-bal) * (float)(M_PI * 0.5));
}

/** @brief Resolves Layer D1 (Bell/Bowl/Sparkle/Thunder) vs D2/D3 On-Drift triggers without tonal clashes (RT-safe). */
static inline void ps_pick_drift_accent(const int d1_tonal_wants[3], int d1_thunder_wants, const int d2_wants[PS_CUSTOM_SLOTS], int randomize, int *drift_turn,
                                        uint32_t *rng, int out_mel_trig[PS_MEL_VOICE_COUNT], int out_cust_trig[PS_CUSTOM_SLOTS]) {
    for (int i = 0; i < PS_MEL_VOICE_COUNT; i++) {
        out_mel_trig[i] = 0;
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        out_cust_trig[s] = 0;
    }
    if (d1_thunder_wants) {
        out_mel_trig[PS_MEL_VOICE_THUNDER] = 1;
    }

    int cand[3 + PS_CUSTOM_SLOTS];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        if (d1_tonal_wants[i]) {
            cand[n++] = i;
        }
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        if (d2_wants[s]) {
            cand[n++] = 3 + s;
        }
    }
    if (n == 0) {
        return;
    }

    int pick = (n == 1) ? cand[0] : (randomize ? cand[ps_xorshift32(rng) % (uint32_t)n] : cand[*drift_turn % n]);
    *drift_turn = (*drift_turn + 1) % 60;
    if (pick < 3) {
        out_mel_trig[pick] = 1;
    } else {
        out_cust_trig[pick - 3] = 1;
    }
}

/** @brief Advances asynchronous breathing LFOs, Layer B swell phase/period, and accent clash guard (RT-safe). */
static inline void ps_step_mod_lfo(double *breathe_a, double *breathe_b, double *swell_ph, double *swell_period, double *inc_sw, double *accent_guard,
                                   double inc_ba, double inc_bb, double inv_sr, int randomize, uint32_t *rng) {
    *breathe_a += inc_ba;
    if (*breathe_a >= 1.0) {
        *breathe_a -= 1.0;
    }
    *breathe_b += inc_bb;
    if (*breathe_b >= 1.0) {
        *breathe_b -= 1.0;
    }
    *swell_ph += *inc_sw;
    if (*swell_ph >= 1.0) {
        *swell_ph -= 1.0;
        *swell_period = randomize ? (6.5 + 8.5 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0)) : 9.0;
        *inc_sw = (1.0 / *swell_period) * inv_sr;
    }
    if (*accent_guard < 100.0) {
        *accent_guard += inv_sr;
    }
}

/** @brief Evaluates current Layer A/B breathing gains and Layer B pre-FX swell gain (RT-safe). */
static inline void ps_eval_mod_gains(double breathe_a, double breathe_b, double swell_ph, float depth_a, float depth_b, float swell_b, float *out_ba,
                                     float *out_bb, float *out_sw_gain) {
    float sw_env = 0.0f;
    if (swell_ph < 0.22) {
        sw_env = 0.5f * (1.0f - cosf((float)(M_PI * swell_ph / 0.22)));
    } else if (swell_ph < 0.34) {
        sw_env = 1.0f;
    } else if (swell_ph < 0.56) {
        sw_env = 0.5f * (1.0f + cosf((float)(M_PI * (swell_ph - 0.34) / 0.22)));
    }
    *out_sw_gain = (1.0f - swell_b) + swell_b * sw_env;
    *out_ba = 1.0f - depth_a * (0.5f + 0.5f * sinf((float)(PS_TWO_PI * breathe_a)));
    *out_bb = 1.0f - depth_b * (0.5f + 0.5f * sinf((float)(PS_TWO_PI * breathe_b)));
}

/** @brief Applies one stereo 1-pole LP step for Layer D Warmth/Tone (transparent bypass at >= 14 kHz). */
static inline void ps_d_tone_tick(float *st_l, float *st_r, float c, float *io_l, float *io_r) {
    if (c >= 0.9999f) {
        *st_l = *io_l;
        *st_r = *io_r;
        return;
    }
    *st_l = ps_flush_denormal(*st_l + c * (*io_l - *st_l));
    *st_r = ps_flush_denormal(*st_r + c * (*io_r - *st_r));
    *io_l = *st_l;
    *io_r = *st_r;
}

/** @brief Routes dry layers + Layer D (filtered by shared Tone LP) through Post-Cloud Space, Dissolve, and soft limiter (RT-safe). */
static inline void ps_mix_fx_sample(PsFXDSP *fx, const PsFXBlockCfg *cfg, float d_dissolve, float master_vol, float dry_al, float dry_ar, float dry_bl,
                                    float dry_br, float bed_l, float bed_r, float d_acc_dry_l, float d_acc_dry_r, float d_acc_fx_l, float d_acc_fx_r,
                                    float d_loop_dry_l, float d_loop_dry_r, float d_loop_fx_l, float d_loop_fx_r, float *out_l, float *out_r) {
    float wet_l = 0.0f, wet_r = 0.0f;
    float dis_l = 0.0f, dis_r = 0.0f;
    if (fx) {
        float tc = cfg->d_tone_c;
        ps_d_tone_tick(&fx->d_lp_l[0], &fx->d_lp_r[0], tc, &d_acc_dry_l, &d_acc_dry_r);
        ps_d_tone_tick(&fx->d_lp_l[1], &fx->d_lp_r[1], tc, &d_acc_fx_l, &d_acc_fx_r);
        ps_d_tone_tick(&fx->d_lp_l[2], &fx->d_lp_r[2], tc, &d_loop_dry_l, &d_loop_dry_r);
        ps_d_tone_tick(&fx->d_lp_l[3], &fx->d_lp_r[3], tc, &d_loop_fx_l, &d_loop_fx_r);

        float fx_in_l = (cfg->fx_target == 2) ? (dry_al + dry_bl) : ((cfg->fx_target == 1) ? dry_bl : 0.0f);
        float fx_in_r = (cfg->fx_target == 2) ? (dry_ar + dry_br) : ((cfg->fx_target == 1) ? dry_br : 0.0f);
        fx_in_l += d_acc_fx_l;
        fx_in_r += d_acc_fx_r;
        ps_fx_process_sample(fx, cfg, fx_in_l, fx_in_r, bed_l, bed_r, d_loop_fx_l, d_loop_fx_r, &wet_l, &wet_r);

        float dis_in_l = d_acc_dry_l + d_acc_fx_l;
        float dis_in_r = d_acc_dry_r + d_acc_fx_r;
        ps_dissolve_process_sample(fx, dis_in_l, dis_in_r, d_dissolve, cfg->dis_hpf_r, &dis_l, &dis_r);
    }

    float dry_g = cfg->fx_dry_g;
    float out_dry_l = (cfg->fx_target == 2) ? ((dry_al + dry_bl) * dry_g) : ((cfg->fx_target == 1) ? (dry_al + dry_bl * dry_g) : (dry_al + dry_bl));
    float out_dry_r = (cfg->fx_target == 2) ? ((dry_ar + dry_br) * dry_g) : ((cfg->fx_target == 1) ? (dry_ar + dry_br * dry_g) : (dry_ar + dry_br));
    float acc_fx_dry_g = 0.55f + 0.45f * dry_g;

    *out_l = tanhf((out_dry_l + bed_l + d_acc_dry_l + d_acc_fx_l * acc_fx_dry_g + d_loop_dry_l + d_loop_fx_l + wet_l + dis_l) * master_vol);
    *out_r = tanhf((out_dry_r + bed_r + d_acc_dry_r + d_acc_fx_r * acc_fx_dry_g + d_loop_dry_r + d_loop_fx_r + wet_r + dis_r) * master_vol);
}

#endif
