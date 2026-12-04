/**
 * @file export.c
 * @brief Faster-than-realtime offline renderer (3 s Song Fade or 4 s Seamless Loop)
 *        and lock-free RT-to-disk Live Recorder with 3 s lookahead auto fade-in/fade-out.
 */

#include "internal.h"
#include <math.h>
#include <sndfile.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/** @brief Streaming export sink supporting 3 s Song Fade-In/Out or 4 s Seamless Loop crossfade. */
typedef struct {
    SNDFILE *sf;
    int song_fade;
    float *head_l;
    float *head_r;
    float *io_buf;
    uint64_t io_cap;
    uint64_t io_len;
    uint64_t preroll_frames;
    uint64_t total_frames;
    uint64_t xfade_frames;
    uint64_t body_frames;
    uint64_t fade_frames;
    uint64_t cursor;
    int io_err;
} PsExportSink;

static void export_sink_flush(PsExportSink *s) {
    if (s->io_len == 0 || s->io_err) {
        s->io_len = 0;
        return;
    }
    sf_count_t wrote = sf_writef_float(s->sf, s->io_buf, (sf_count_t)s->io_len);
    if (wrote != (sf_count_t)s->io_len) {
        s->io_err = 1;
    }
    s->io_len = 0;
}

static inline void export_sink_push(PsExportSink *s, float l, float r) {
    uint64_t c = s->cursor++;
    if (c < s->preroll_frames) {
        return;
    }
    c -= s->preroll_frames;

    if (s->song_fade) {
        if (c >= s->total_frames) {
            return;
        }
        float g = 1.0f;
        if (s->fade_frames > 0 && c < s->fade_frames) {
            float t = (float)c / (float)s->fade_frames;
            g *= 0.5f * (1.0f - cosf((float)M_PI * t));
        }
        uint64_t rem = s->total_frames - 1u - c;
        if (s->fade_frames > 0 && rem < s->fade_frames) {
            float t = (float)rem / (float)s->fade_frames;
            g *= 0.5f * (1.0f - cosf((float)M_PI * t));
        }
        s->io_buf[s->io_len * 2u + 0u] = l * g;
        s->io_buf[s->io_len * 2u + 1u] = r * g;
        if (++s->io_len >= s->io_cap) {
            export_sink_flush(s);
        }
        return;
    }

    if (c < s->xfade_frames) {
        s->head_l[c] = l;
        s->head_r[c] = r;
        return;
    }
    c -= s->xfade_frames;
    if (c < s->body_frames) {
        s->io_buf[s->io_len * 2u + 0u] = l;
        s->io_buf[s->io_len * 2u + 1u] = r;
        if (++s->io_len >= s->io_cap) {
            export_sink_flush(s);
        }
        return;
    }
    c -= s->body_frames;
    if (c < s->xfade_frames) {
        float t = (float)c / (float)s->xfade_frames;
        float g_tail = cosf(t * (float)(M_PI * 0.5));
        float g_head = sinf(t * (float)(M_PI * 0.5));
        s->io_buf[s->io_len * 2u + 0u] = l * g_tail + s->head_l[c] * g_head;
        s->io_buf[s->io_len * 2u + 1u] = r * g_tail + s->head_r[c] * g_head;
        if (++s->io_len >= s->io_cap) {
            export_sink_flush(s);
        }
    }
}

/** @brief Opens a stereo 24-bit WAV (if path ends in .wav/.WAV) or 24-bit FLAC output file. */
static SNDFILE *open_output_audio(const char *out_path, double sr) {
    int is_wav = 0;
    const char *dot = strrchr(out_path, '.');
    if (dot && (strcmp(dot, ".wav") == 0 || strcmp(dot, ".WAV") == 0)) {
        is_wav = 1;
    }
    SF_INFO sfinfo;
    memset(&sfinfo, 0, sizeof(sfinfo));
    sfinfo.samplerate = (int)llround(sr);
    sfinfo.channels = 2;
    sfinfo.format = is_wav ? (SF_FORMAT_WAV | SF_FORMAT_PCM_24) : (SF_FORMAT_FLAC | SF_FORMAT_PCM_24);
    return sf_open(out_path, SFM_WRITE, &sfinfo);
}

int ps_engine_export_file(PsEngine *eng, const char *out_path, double duration_sec, int song_fade, _Atomic float *progress, _Atomic int *cancel_flag) {
    if (!eng || !out_path || out_path[0] == '\0') {
        return -1;
    }
    if (progress) {
        atomic_store_explicit(progress, 0.0f, memory_order_relaxed);
    }

    PsParams *p = &eng->params;
    double sr = (eng->sample_rate > 0.0) ? eng->sample_rate : 48000.0;
    if (duration_sec < 15.0) {
        duration_sec = 15.0;
    }
    if (duration_sec > 900.0) {
        duration_sec = 900.0;
    }

    float *snap_l[PS_LAYER_COUNT] = {NULL, NULL};
    float *snap_r[PS_LAYER_COUNT] = {NULL, NULL};
    uint64_t snap_frames[PS_LAYER_COUNT] = {0, 0};
    double snap_sr[PS_LAYER_COUNT] = {sr, sr};
    int loaded[PS_LAYER_COUNT] = {0, 0};

    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        PsLayerSource *ls = &eng->src[l];
        pthread_mutex_lock(&ls->src_lock);
        if (ls->src_l && ls->src_r && ls->src_frames >= 64) {
            size_t bytes = (size_t)ls->src_frames * sizeof(float);
            snap_l[l] = (float *)malloc(bytes);
            snap_r[l] = (float *)malloc(bytes);
            if (snap_l[l] && snap_r[l]) {
                memcpy(snap_l[l], ls->src_l, bytes);
                memcpy(snap_r[l], ls->src_r, bytes);
                snap_frames[l] = ls->src_frames;
                snap_sr[l] = ls->src_sr;
                loaded[l] = 1;
            }
        }
        pthread_mutex_unlock(&ls->src_lock);
    }

    float *cust_l_buf[PS_CUSTOM_SLOTS] = {NULL, NULL};
    float *cust_r_buf[PS_CUSTOM_SLOTS] = {NULL, NULL};
    uint64_t cust_frames[PS_CUSTOM_SLOTS] = {0, 0};
    uint64_t cust_acc_frames[PS_CUSTOM_SLOTS] = {0, 0};
    double cust_sr[PS_CUSTOM_SLOTS] = {sr, sr};
    int cust_loaded[PS_CUSTOM_SLOTS] = {0, 0};
    int any_cust_loaded = 0;
    pthread_mutex_lock(&eng->custom_io_lock);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        if (atomic_load_explicit(&p->custom[s].loaded, memory_order_acquire) && eng->custom_l[s] && eng->custom_r[s] && eng->custom_frames[s] >= 64) {
            size_t bytes = (size_t)eng->custom_frames[s] * sizeof(float);
            cust_l_buf[s] = (float *)malloc(bytes);
            cust_r_buf[s] = (float *)malloc(bytes);
            if (cust_l_buf[s] && cust_r_buf[s]) {
                memcpy(cust_l_buf[s], eng->custom_l[s], bytes);
                memcpy(cust_r_buf[s], eng->custom_r[s], bytes);
                cust_frames[s] = eng->custom_frames[s];
                cust_acc_frames[s] = eng->custom_accent_frames[s];
                cust_sr[s] = eng->custom_sr[s];
                cust_loaded[s] = 1;
                any_cust_loaded = 1;
            } else {
                free(cust_l_buf[s]);
                free(cust_r_buf[s]);
                cust_l_buf[s] = NULL;
                cust_r_buf[s] = NULL;
            }
        }
    }
    pthread_mutex_unlock(&eng->custom_io_lock);

    int rain_on = atomic_load_explicit(&p->rain_on, memory_order_relaxed);
    rain_on = (rain_on < 0) ? 0 : ((rain_on > 2) ? 2 : rain_on);
    int waves_on = atomic_load_explicit(&p->waves_on, memory_order_relaxed);
    waves_on = (waves_on < 0) ? 0 : ((waves_on > 2) ? 2 : waves_on);
    int creek_on = atomic_load_explicit(&p->creek_on, memory_order_relaxed);
    creek_on = (creek_on < 0) ? 0 : ((creek_on > 2) ? 2 : creek_on);
    int any_mel_on = 0;
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        if (atomic_load_explicit(&p->mel_voice[v].enabled, memory_order_relaxed)) {
            any_mel_on = 1;
        }
    }

    if (!loaded[0] && !loaded[1] && !rain_on && !waves_on && !creek_on && !any_mel_on && !any_cust_loaded) {
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            free(snap_l[l]);
            free(snap_r[l]);
        }
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            free(cust_l_buf[s]);
            free(cust_r_buf[s]);
        }
        return -2;
    }

    SNDFILE *sf = open_output_audio(out_path, sr);
    if (!sf) {
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            free(snap_l[l]);
            free(snap_r[l]);
        }
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            free(cust_l_buf[s]);
            free(cust_r_buf[s]);
        }
        return -1;
    }

    int cur_win = ps_win_size_from_idx(atomic_load_explicit(&p->win_idx, memory_order_relaxed));
    uint32_t hop = (uint32_t)(cur_win / 2);
    int bins = cur_win / 2 + 1;

    uint64_t total_frames = (uint64_t)llround(duration_sec * sr);
    uint64_t preroll_frames = (uint64_t)llround(2.0 * sr);
    uint64_t xfade_frames = song_fade ? 0u : (uint64_t)llround(4.0 * sr);
    if (!song_fade && xfade_frames > total_frames / 3u) {
        xfade_frames = total_frames / 3u;
    }
    uint64_t fade_frames = song_fade ? (uint64_t)llround(3.0 * sr) : 0u;
    if (song_fade && fade_frames > total_frames / 3u) {
        fade_frames = total_frames / 3u;
    }
    uint64_t body_frames = total_frames - xfade_frames;
    uint64_t render_total = preroll_frames + total_frames + xfade_frames;

    double *fft_in_l = (double *)fftw_alloc_real((size_t)cur_win);
    double *fft_in_r = (double *)fftw_alloc_real((size_t)cur_win);
    double *fft_out_l = (double *)fftw_alloc_real((size_t)cur_win);
    double *fft_out_r = (double *)fftw_alloc_real((size_t)cur_win);
    fftw_complex *spec_l = (fftw_complex *)fftw_alloc_complex((size_t)bins);
    fftw_complex *spec_r = (fftw_complex *)fftw_alloc_complex((size_t)bins);
    double *mag_l = (double *)calloc((size_t)bins, sizeof(double));
    double *mag_r = (double *)calloc((size_t)bins, sizeof(double));
    double *win = (double *)calloc((size_t)cur_win, sizeof(double));
    float *hop_l[PS_LAYER_COUNT] = {(float *)calloc(hop, sizeof(float)), (float *)calloc(hop, sizeof(float))};
    float *hop_r[PS_LAYER_COUNT] = {(float *)calloc(hop, sizeof(float)), (float *)calloc(hop, sizeof(float))};
    PsFXDSP *fx = (PsFXDSP *)calloc(1, sizeof(PsFXDSP));
    float *head_l = (!song_fade && xfade_frames > 0) ? (float *)calloc((size_t)xfade_frames, sizeof(float)) : NULL;
    float *head_r = (!song_fade && xfade_frames > 0) ? (float *)calloc((size_t)xfade_frames, sizeof(float)) : NULL;
    float *io_buf = (float *)malloc(4096u * 2u * sizeof(float));

    PsLayerWorker lw[PS_LAYER_COUNT];
    memset(lw, 0, sizeof(lw));
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        lw[l].read_dir = 1;
        lw[l].ola_l = (double *)calloc(hop, sizeof(double));
        lw[l].ola_r = (double *)calloc(hop, sizeof(double));
    }

    int ret = -1;
    fftw_plan fwd_l = NULL, fwd_r = NULL, inv_l = NULL, inv_r = NULL;

    if (!fft_in_l || !fft_in_r || !fft_out_l || !fft_out_r || !spec_l || !spec_r || !mag_l || !mag_r || !win || !hop_l[0] || !hop_l[1] || !hop_r[0] ||
        !hop_r[1] || !fx || (!song_fade && (!head_l || !head_r)) || !io_buf || !lw[0].ola_l || !lw[0].ola_r || !lw[1].ola_l || !lw[1].ola_r) {
        goto export_cleanup;
    }

    pthread_mutex_lock(&eng->fftw_plan_lock);
    fwd_l = fftw_plan_dft_r2c_1d(cur_win, fft_in_l, spec_l, FFTW_ESTIMATE);
    fwd_r = fftw_plan_dft_r2c_1d(cur_win, fft_in_r, spec_r, FFTW_ESTIMATE);
    inv_l = fftw_plan_dft_c2r_1d(cur_win, spec_l, fft_out_l, FFTW_ESTIMATE);
    inv_r = fftw_plan_dft_c2r_1d(cur_win, spec_r, fft_out_r, FFTW_ESTIMATE);
    pthread_mutex_unlock(&eng->fftw_plan_lock);
    if (!fwd_l || !fwd_r || !inv_l || !inv_r) {
        goto export_cleanup;
    }

    for (int n = 0; n < cur_win; n++) {
        win[n] = sin(M_PI * (double)n / (double)cur_win);
    }

    int target_key = atomic_load_explicit(&p->target_key, memory_order_relaxed) % 12;
    if (target_key < 0) {
        target_key += 12;
    }
    int key_auto = atomic_load_explicit(&p->key_auto, memory_order_relaxed) ? 1 : 0;
    int scale_mode = atomic_load_explicit(&p->scale_mode, memory_order_relaxed);
    if (scale_mode < 0 || scale_mode >= PS_SCALE_COUNT) {
        scale_mode = PS_SCALE_MINOR;
    }
    int mode_auto = atomic_load_explicit(&p->mode_auto, memory_order_relaxed) ? 1 : 0;
    uint16_t scale_mask = PS_SCALE_MASKS[scale_mode];
    int modal_sieve = atomic_load_explicit(&p->modal_sieve, memory_order_relaxed) ? 1 : 0;
    int randomize = atomic_load_explicit(&p->randomize, memory_order_relaxed) ? 1 : 0;
    double hold_sec = (double)ps_clampf(atomic_load_explicit(&p->drift_hold_sec, memory_order_relaxed), 10.0f, 60.0f);
    float vol = ps_clampf(atomic_load_explicit(&p->volume, memory_order_relaxed), 0.0f, 1.0f);
    float bal = ps_clampf(atomic_load_explicit(&p->balance, memory_order_relaxed), -1.0f, 1.0f);
    float breathe = ps_clampf(atomic_load_explicit(&p->breathe, memory_order_relaxed), 0.0f, 1.0f);
    float tone_lfo = ps_clampf(atomic_load_explicit(&p->tone_lfo, memory_order_relaxed), 0.0f, 1.0f);
    float swell_b = ps_clampf(atomic_load_explicit(&p->swell_b, memory_order_relaxed), 0.0f, 1.0f);

    int fx_target = atomic_load_explicit(&p->fx_target, memory_order_relaxed);
    float rev_mix = ps_clampf(atomic_load_explicit(&p->rev_mix, memory_order_relaxed), 0.0f, 1.0f);
    float rev_decay = ps_clampf(atomic_load_explicit(&p->rev_decay, memory_order_relaxed), 0.0f, 1.0f);
    float dly_mix = ps_clampf(atomic_load_explicit(&p->dly_mix, memory_order_relaxed), 0.0f, 1.0f);
    float dly_ms = ps_clampf(atomic_load_explicit(&p->dly_time_ms, memory_order_relaxed), 120.0f, 1200.0f);
    float dly_fb = ps_clampf(atomic_load_explicit(&p->dly_fb, memory_order_relaxed), 0.0f, 0.82f);

    float rain_lvl = ps_clampf(atomic_load_explicit(&p->rain_level, memory_order_relaxed), 0.0f, 1.0f);
    float waves_lvl = ps_clampf(atomic_load_explicit(&p->waves_level, memory_order_relaxed), 0.0f, 1.0f);
    float creek_lvl = ps_clampf(atomic_load_explicit(&p->creek_level, memory_order_relaxed), 0.0f, 1.0f);
    PsMelVoiceCfg mel_cfg[PS_MEL_VOICE_COUNT];
    int d1_tonal_wants[3] = {0, 0, 0};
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
        if (mel_cfg[v].enabled && v < 3 && mel_cfg[v].on_drift) {
            d1_tonal_wants[v] = 1;
        }
    }
    int d1_thunder_wants = (mel_cfg[PS_MEL_VOICE_THUNDER].enabled && mel_cfg[PS_MEL_VOICE_THUNDER].on_drift) ? 1 : 0;
    float d_dissolve = ps_clampf(atomic_load_explicit(&p->layer_d_dissolve, memory_order_relaxed), 0.0f, 1.0f);
    float d_tone_hz = ps_clampf(atomic_load_explicit(&p->layer_d_tone_hz, memory_order_relaxed), 400.0f, 14000.0f);

    int cust_loop[PS_CUSTOM_SLOTS], cust_klock[PS_CUSTOM_SLOTS], cust_fx[PS_CUSTOM_SLOTS], cust_on_drift[PS_CUSTOM_SLOTS];
    int cust_repeats[PS_CUSTOM_SLOTS], cust_det_pc[PS_CUSTOM_SLOTS], d2_wants[PS_CUSTOM_SLOTS];
    float cust_lvl[PS_CUSTOM_SLOTS], cust_spacing[PS_CUSTOM_SLOTS];
    double cust_pitch_ratio[PS_CUSTOM_SLOTS];
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        PsCustomParams *cp = &p->custom[s];
        int cmute = atomic_load_explicit(&cp->mute, memory_order_relaxed) ? 1 : 0;
        cust_loop[s] = atomic_load_explicit(&cp->loop, memory_order_relaxed) ? 1 : 0;
        cust_klock[s] = atomic_load_explicit(&cp->key_lock, memory_order_relaxed) ? 1 : 0;
        cust_fx[s] = atomic_load_explicit(&cp->fx, memory_order_relaxed) ? 1 : 0;
        cust_on_drift[s] = atomic_load_explicit(&cp->on_drift, memory_order_relaxed) ? 1 : 0;
        cust_repeats[s] = atomic_load_explicit(&cp->repeats, memory_order_relaxed);
        cust_lvl[s] = cmute ? 0.0f : ps_clampf(atomic_load_explicit(&cp->level, memory_order_relaxed), 0.0f, 1.0f);
        cust_spacing[s] = ps_clampf(atomic_load_explicit(&cp->spacing, memory_order_relaxed), 1.0f, 60.0f);
        cust_det_pc[s] = atomic_load_explicit(&cp->detected_pc, memory_order_relaxed);
        int shift = (cust_klock[s] && cust_det_pc[s] >= 0) ? ps_shortest_key_shift(cust_det_pc[s], target_key) : 0;
        cust_pitch_ratio[s] = pow(2.0, (double)shift / 12.0);
        d2_wants[s] = (cust_loaded[s] && !cust_loop[s] && cust_on_drift[s]) ? 1 : 0;
    }

    int l_drift_on[PS_LAYER_COUNT], l_klock[PS_LAYER_COUNT], l_det_pc[PS_LAYER_COUNT], l_frz[PS_LAYER_COUNT], l_pp[PS_LAYER_COUNT];
    int l_pos_seeded[PS_LAYER_COUNT] = {0, 0};
    float l_init_pos[PS_LAYER_COUNT] = {0.0f, 0.0f};
    float l_trim_start[PS_LAYER_COUNT] = {0.0f, 0.0f};
    float l_trim_end[PS_LAYER_COUNT] = {1.0f, 1.0f};
    float l_lvl[PS_LAYER_COUNT], l_str[PS_LAYER_COUNT], l_pit[PS_LAYER_COUNT], l_ton[PS_LAYER_COUNT], l_hpf[PS_LAYER_COUNT], l_shm[PS_LAYER_COUNT],
    l_fif[PS_LAYER_COUNT], l_sub[PS_LAYER_COUNT];
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        PsLayerParams *lp = &p->layer[l];
        l_drift_on[l] = atomic_load_explicit(&lp->drift_on, memory_order_relaxed) ? 1 : 0;
        l_klock[l] = atomic_load_explicit(&lp->key_lock, memory_order_relaxed) ? 1 : 0;
        l_det_pc[l] = atomic_load_explicit(&lp->ui_detected_pc, memory_order_relaxed);
        l_frz[l] = atomic_load_explicit(&lp->freeze, memory_order_relaxed) ? 1 : 0;
        l_trim_start[l] = ps_clampf(atomic_load_explicit(&lp->trim_start, memory_order_relaxed), 0.0f, 0.98f);
        l_trim_end[l] = ps_clampf(atomic_load_explicit(&lp->trim_end, memory_order_relaxed), l_trim_start[l] + 0.02f, 1.0f);
        l_init_pos[l] = l_frz[l] ? ps_clampf(atomic_load_explicit(&lp->ui_pos_norm, memory_order_relaxed), l_trim_start[l], l_trim_end[l]) : l_trim_start[l];
        l_pp[l] = atomic_load_explicit(&lp->ping_pong, memory_order_relaxed) ? 1 : 0;
        int lmute = atomic_load_explicit(&lp->mute, memory_order_relaxed) ? 1 : 0;
        l_lvl[l] = lmute ? 0.0f : ps_clampf(atomic_load_explicit(&lp->level, memory_order_relaxed), 0.0f, 2.0f);
        l_str[l] = ps_clampf(atomic_load_explicit(&lp->stretch, memory_order_relaxed), 1.0f, 100.0f);
        l_pit[l] = ps_clampf(atomic_load_explicit(&lp->pitch_semi, memory_order_relaxed), -12.0f, 12.0f);
        l_ton[l] = ps_clampf(atomic_load_explicit(&lp->tone_hz, memory_order_relaxed), 400.0f, 14000.0f);
        l_hpf[l] = ps_clampf(atomic_load_explicit(&lp->hpf_hz, memory_order_relaxed), 20.0f, 1200.0f);
        l_shm[l] = ps_clampf(atomic_load_explicit(&lp->shimmer, memory_order_relaxed), 0.0f, 1.0f);
        l_fif[l] = ps_clampf(atomic_load_explicit(&lp->fifth, memory_order_relaxed), 0.0f, 1.0f);
        l_sub[l] = ps_clampf(atomic_load_explicit(&lp->sub_oct, memory_order_relaxed), 0.0f, 1.0f);
        lw[l].cur_hold_sec = hold_sec;
    }

    int any_drift_on = (loaded[0] && l_drift_on[0]) || (loaded[1] && l_drift_on[1]);
    int cust_drift_only[PS_CUSTOM_SLOTS];
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        cust_drift_only[s] = (cust_on_drift[s] && any_drift_on) ? 1 : 0;
    }

    ps_fx_configure_lengths(fx, sr);
    PsFXBlockCfg fx_cfg;
    ps_fx_prepare_block(&fx_cfg, sr, fx_target, rev_mix, rev_decay, dly_mix, dly_ms, dly_fb, d_tone_hz);
    fx->dly_smooth_samples = fx_cfg.target_dly;

    PsRainDSP rain;
    PsWavesDSP waves;
    PsCreekDSP creek;
    PsMelodicDSP melodic;
    PsCustomDSP custom[PS_CUSTOM_SLOTS];
    memset(&rain, 0, sizeof(rain));
    memset(&waves, 0, sizeof(waves));
    memset(&creek, 0, sizeof(creek));
    memset(&melodic, 0, sizeof(melodic));
    memset(custom, 0, sizeof(custom));
    rain.drop_w_l = 0.18f;
    rain.drop_w_r = 0.22f;
    waves.wave_ph_r = 0.42;
    creek.flow_ph_r = 0.37;
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        melodic.v[v].next_trig_sec = 1.8;
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        custom[s].next_trig_sec = (s == 1) ? 7.5 : 4.5;
    }

    PsExportSink sink;
    memset(&sink, 0, sizeof(sink));
    sink.sf = sf;
    sink.song_fade = song_fade ? 1 : 0;
    sink.head_l = head_l;
    sink.head_r = head_r;
    sink.io_buf = io_buf;
    sink.io_cap = 4096u;
    sink.preroll_frames = preroll_frames;
    sink.total_frames = total_frames;
    sink.xfade_frames = xfade_frames;
    sink.body_frames = body_frames;
    sink.fade_frames = fade_frames;

    double hop_sec = (double)hop / sr;
    double inv_sr = 1.0 / sr;
    double inc_ba = 0.023 * inv_sr;
    double inc_bb = 0.037 * inv_sr;
    double swell_period = 9.0;
    double inc_sw = (1.0 / swell_period) * inv_sr;
    double breathe_a = 0.0, breathe_b = 0.35, swell_ph = 0.0;
    float depth_a = 0.20f * breathe;
    float depth_b = 0.42f * breathe;

    float bal_ga = 1.0f, bal_gb = 1.0f;
    ps_balance_gains(bal, &bal_ga, &bal_gb);
    float ga_base = bal_ga * l_lvl[PS_LAYER_A] * (float)loaded[PS_LAYER_A];
    float gb_base = bal_gb * l_lvl[PS_LAYER_B] * (float)loaded[PS_LAYER_B];

    uint32_t fft_rng = 0x51A7C0DEu;
    uint32_t rt_rng = 0xA53C9E17u;
    int drift_turn = 0;
    double accent_guard = 10.0;
    int last_accent_slot = 0;
    double lfo_time = 0.0;
    double key_rot_sec = 0.0;
    double mode_rot_sec = 0.0;

    while (sink.cursor < render_total) {
        if (cancel_flag && atomic_load_explicit(cancel_flag, memory_order_acquire) != 0) {
            ret = 1;
            goto export_cleanup;
        }

        lfo_time += hop_sec;
        if (key_auto) {
            key_rot_sec += hop_sec;
            if (key_rot_sec >= 90.0) {
                key_rot_sec = 0.0;
                target_key = randomize ? (int)(ps_xorshift32(&fft_rng) % 12u) : ((target_key + 7) % 12);
                for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
                    int shift = (cust_klock[s] && cust_det_pc[s] >= 0) ? ps_shortest_key_shift(cust_det_pc[s], target_key) : 0;
                    cust_pitch_ratio[s] = pow(2.0, (double)shift / 12.0);
                }
            }
        }
        if (mode_auto) {
            mode_rot_sec += hop_sec;
            if (mode_rot_sec >= 60.0) {
                mode_rot_sec = 0.0;
                scale_mode = randomize ? (int)(ps_xorshift32(&fft_rng) % (uint32_t)PS_SCALE_COUNT) : ((scale_mode + 1) % PS_SCALE_COUNT);
                scale_mask = PS_SCALE_MASKS[scale_mode];
            }
        }

        int hop_drift_changed = 0;
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            if (!loaded[l]) {
                memset(hop_l[l], 0, (size_t)hop * sizeof(float));
                memset(hop_r[l], 0, (size_t)hop * sizeof(float));
                continue;
            }
            PsLayerWorker *w = &lw[l];
            float drift_semi = ps_spectral_step_drift(w, l_drift_on[l], scale_mode, randomize, hop_sec, hold_sec, &fft_rng, &hop_drift_changed);
            float key_shift = (l_klock[l] && l_det_pc[l] >= 0) ? (float)ps_shortest_key_shift(l_det_pc[l], target_key) : 0.0f;
            float total_pitch = ps_clampf(l_pit[l] + key_shift + drift_semi, -24.0f, 24.0f);
            float seed_seek = (!l_pos_seeded[l] && l_frz[l]) ? l_init_pos[l] : -1.0f;
            l_pos_seeded[l] = 1;

            ps_spectral_fill_window(w, snap_l[l], snap_r[l], snap_frames[l], snap_sr[l], sr, cur_win, total_pitch, l_str[l], l_frz[l], l_pp[l], seed_seek,
                                    l_trim_start[l], l_trim_end[l], win, fft_in_l, fft_in_r);
            ps_spectral_synth_hop(w, fwd_l, fwd_r, inv_l, inv_r, spec_l, spec_r, mag_l, mag_r, win, fft_out_l, fft_out_r, cur_win, sr, l, lfo_time, tone_lfo,
                                  l_ton[l], l_hpf[l], modal_sieve, target_key, scale_mask, l_shm[l], l_fif[l], l_sub[l], &fft_rng, hop_l[l], hop_r[l], 0u, 0u);
        }

        int mel_dtrig[PS_MEL_VOICE_COUNT] = {0, 0, 0, 0};
        int cust_dtrig[PS_CUSTOM_SLOTS] = {0, 0};
        if (hop_drift_changed) {
            ps_pick_drift_accent(d1_tonal_wants, d1_thunder_wants, d2_wants, randomize, &drift_turn, &rt_rng, mel_dtrig, cust_dtrig);
        }

        uint32_t run_n = hop;
        if (sink.cursor + run_n > render_total) {
            run_n = (uint32_t)(render_total - sink.cursor);
        }

        for (uint32_t i = 0; i < run_n; i++) {
            ps_step_mod_lfo(&breathe_a, &breathe_b, &swell_ph, &swell_period, &inc_sw, &accent_guard, inc_ba, inc_bb, inv_sr, randomize, &rt_rng);

            float ba = 1.0f, bb = 1.0f, sw_gain = 1.0f;
            ps_eval_mod_gains(breathe_a, breathe_b, swell_ph, depth_a, depth_b, swell_b, &ba, &bb, &sw_gain);

            float dry_al = hop_l[PS_LAYER_A][i] * ga_base * ba;
            float dry_ar = hop_r[PS_LAYER_A][i] * ga_base * ba;
            float dry_bl = hop_l[PS_LAYER_B][i] * gb_base * bb * sw_gain;
            float dry_br = hop_r[PS_LAYER_B][i] * gb_base * bb * sw_gain;

            float bed_l = 0.0f, bed_r = 0.0f;
            if (rain_on) {
                float rl = 0.0f, rr = 0.0f;
                ps_rain_process_sample(&rain, rain_on, &rt_rng, sr, &rl, &rr);
                bed_l += rl * rain_lvl;
                bed_r += rr * rain_lvl;
            }
            if (waves_on) {
                float wl = 0.0f, wr = 0.0f;
                ps_waves_process_sample(&waves, waves_on, &rt_rng, sr, &wl, &wr);
                bed_l += wl * waves_lvl;
                bed_r += wr * waves_lvl;
            }
            if (creek_on) {
                float cl = 0.0f, cr = 0.0f;
                ps_creek_process_sample(&creek, creek_on, &rt_rng, sr, &cl, &cr);
                bed_l += cl * creek_lvl;
                bed_r += cr * creek_lvl;
            }

            float d_acc_dry_l = 0.0f, d_acc_dry_r = 0.0f;
            float d_acc_fx_l = 0.0f, d_acc_fx_r = 0.0f;
            float d_loop_dry_l = 0.0f, d_loop_dry_r = 0.0f;
            float d_loop_fx_l = 0.0f, d_loop_fx_r = 0.0f;

            for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
                mel_cfg[v].drift_trig = (i == 0) ? mel_dtrig[v] : 0;
            }
            ps_melodic_process_sample(&melodic, mel_cfg, target_key, scale_mode, randomize, any_drift_on, 1, &accent_guard, &last_accent_slot, &rt_rng, sr,
                                      &d_acc_dry_l, &d_acc_dry_r, &d_acc_fx_l, &d_acc_fx_r);

            for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
                if (!cust_loaded[s]) {
                    continue;
                }
                float cl = 0.0f, cr = 0.0f;
                ps_custom_process_sample(&custom[s], cust_l_buf[s], cust_r_buf[s], cust_frames[s], cust_acc_frames[s], cust_sr[s], 1u, cust_loop[s],
                                         cust_pitch_ratio[s], randomize, cust_spacing[s], cust_repeats[s], cust_drift_only[s], 0, (i == 0 && cust_dtrig[s]) ? 1 : 0,
                                         4 + s, &accent_guard, &last_accent_slot, &rt_rng, sr, &cl, &cr);
                cl *= cust_lvl[s];
                cr *= cust_lvl[s];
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

            float fl = 0.0f, fr = 0.0f;
            ps_mix_fx_sample(fx, &fx_cfg, d_dissolve, vol, dry_al, dry_ar, dry_bl, dry_br, bed_l, bed_r, d_acc_dry_l, d_acc_dry_r, d_acc_fx_l, d_acc_fx_r,
                             d_loop_dry_l, d_loop_dry_r, d_loop_fx_l, d_loop_fx_r, &fl, &fr);
            export_sink_push(&sink, fl, fr);
        }

        if (sink.io_err) {
            ret = -1;
            goto export_cleanup;
        }
        if (progress) {
            atomic_store_explicit(progress, (float)((double)sink.cursor / (double)render_total), memory_order_relaxed);
        }
    }

    export_sink_flush(&sink);
    ret = sink.io_err ? -1 : 0;
    if (ret == 0 && progress) {
        atomic_store_explicit(progress, 1.0f, memory_order_relaxed);
    }

export_cleanup:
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

    sf_close(sf);
    if (ret != 0) {
        unlink(out_path);
    }

    fftw_free(fft_in_l);
    fftw_free(fft_in_r);
    fftw_free(fft_out_l);
    fftw_free(fft_out_r);
    fftw_free(spec_l);
    fftw_free(spec_r);
    free(mag_l);
    free(mag_r);
    free(win);
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        free(hop_l[l]);
        free(hop_r[l]);
        free(lw[l].ola_l);
        free(lw[l].ola_r);
        free(snap_l[l]);
        free(snap_r[l]);
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        free(cust_l_buf[s]);
        free(cust_r_buf[s]);
    }
    free(fx);
    free(head_l);
    free(head_r);
    free(io_buf);
    return ret;
}

/* ========================================================================= */
/* Lock-Free Live Recorder (RT -> SPSC Ring -> Background Disk Writer)       */
/* ========================================================================= */

struct PsRecorder {
    PsEngine *eng;
    SNDFILE *sf;
    pthread_t thread;
    double sr;
    uint64_t max_frames;
    uint64_t fade_frames;

    /* Lock-free SPSC ring (RT produces w_idx, writer thread consumes r_idx) */
    float ring_l[PS_REC_RING_FRAMES];
    float ring_r[PS_REC_RING_FRAMES];
    _Atomic uint32_t w_idx;
    _Atomic uint32_t r_idx;

    /* 3-second lookahead FIFO in writer thread for instant clickless fade-out on stop */
    float *tail_l;
    float *tail_r;
    uint64_t tail_cap;
    uint64_t tail_head;
    uint64_t tail_count;

    float io_buf[4096 * 2];
    uint64_t io_len;

    _Atomic int stop_req;
    _Atomic int auto_done;
    _Atomic int io_err;
    _Atomic uint64_t frames_in;
};

void ps_rec_push_sample(PsRecorder *rec, float l, float r) {
    uint32_t w = atomic_load_explicit(&rec->w_idx, memory_order_relaxed);
    uint32_t rd = atomic_load_explicit(&rec->r_idx, memory_order_acquire);
    if ((w - rd) < PS_REC_RING_FRAMES) {
        uint32_t idx = w & PS_REC_RING_MASK;
        rec->ring_l[idx] = l;
        rec->ring_r[idx] = r;
        atomic_store_explicit(&rec->w_idx, w + 1u, memory_order_release);
    }
}

static void rec_flush_io(PsRecorder *rec) {
    if (rec->io_len == 0 || atomic_load_explicit(&rec->io_err, memory_order_relaxed)) {
        rec->io_len = 0;
        return;
    }
    sf_count_t wrote = sf_writef_float(rec->sf, rec->io_buf, (sf_count_t)rec->io_len);
    if (wrote != (sf_count_t)rec->io_len) {
        atomic_store_explicit(&rec->io_err, 1, memory_order_relaxed);
    }
    rec->io_len = 0;
}

static inline void rec_emit_sample(PsRecorder *rec, float l, float r) {
    rec->io_buf[rec->io_len * 2u + 0u] = l;
    rec->io_buf[rec->io_len * 2u + 1u] = r;
    if (++rec->io_len >= 4096u) {
        rec_flush_io(rec);
    }
}

static void *rec_writer_thread_fn(void *arg) {
    PsRecorder *rec = (PsRecorder *)arg;
    uint64_t total_in = 0;

    for (;;) {
        uint32_t rd = atomic_load_explicit(&rec->r_idx, memory_order_relaxed);
        uint32_t w = atomic_load_explicit(&rec->w_idx, memory_order_acquire);
        uint32_t avail = w - rd;

        if (avail == 0u) {
            if (atomic_load_explicit(&rec->stop_req, memory_order_acquire) != 0) {
                break;
            }
            usleep(2000);
            continue;
        }

        int hit_limit = 0;
        for (uint32_t i = 0; i < avail; i++) {
            uint32_t idx = (rd + i) & PS_REC_RING_MASK;
            float l = rec->ring_l[idx];
            float r = rec->ring_r[idx];

            /* Apply 3 s cosine fade-in on initial frames */
            if (rec->fade_frames > 0 && total_in < rec->fade_frames) {
                float t = (float)total_in / (float)rec->fade_frames;
                float g = 0.5f * (1.0f - cosf((float)M_PI * t));
                l *= g;
                r *= g;
            }

            /* Push through 3 s lookahead FIFO; oldest frame spills to disk */
            if (rec->tail_count == rec->tail_cap) {
                rec_emit_sample(rec, rec->tail_l[rec->tail_head], rec->tail_r[rec->tail_head]);
                rec->tail_l[rec->tail_head] = l;
                rec->tail_r[rec->tail_head] = r;
                if (++rec->tail_head >= rec->tail_cap) {
                    rec->tail_head = 0;
                }
            } else {
                uint64_t pos = (rec->tail_head + rec->tail_count) % rec->tail_cap;
                rec->tail_l[pos] = l;
                rec->tail_r[pos] = r;
                rec->tail_count++;
            }

            total_in++;
            if (rec->max_frames > 0 && total_in >= rec->max_frames) {
                hit_limit = 1;
                rd += (i + 1u);
                break;
            }
        }

        if (!hit_limit) {
            rd += avail;
        }
        atomic_store_explicit(&rec->r_idx, rd, memory_order_release);
        atomic_store_explicit(&rec->frames_in, total_in, memory_order_relaxed);

        if (hit_limit) {
            atomic_store_explicit(&rec->eng->rec_state, PS_REC_DONE, memory_order_release);
            break;
        }
    }

    /* Apply 3 s cosine fade-out across the buffered lookahead tail and flush to disk */
    uint64_t n = rec->tail_count;
    for (uint64_t i = 0; i < n; i++) {
        uint64_t pos = (rec->tail_head + i) % rec->tail_cap;
        float t = (n > 1) ? ((float)i / (float)(n - 1)) : 1.0f;
        float g = 0.5f * (1.0f + cosf((float)M_PI * t));
        rec_emit_sample(rec, rec->tail_l[pos] * g, rec->tail_r[pos] * g);
    }
    rec_flush_io(rec);
    sf_close(rec->sf);
    rec->sf = NULL;

    if (rec->max_frames > 0 && total_in >= rec->max_frames) {
        atomic_store_explicit(&rec->auto_done, 1, memory_order_release);
    }
    return NULL;
}

int ps_engine_rec_start(PsEngine *eng, const char *out_path, double max_sec) {
    if (!eng || !out_path || out_path[0] == '\0') {
        return -1;
    }
    if (eng->rec != NULL) {
        return -1;
    }

    double sr = (eng->sample_rate > 0.0) ? eng->sample_rate : 48000.0;
    SNDFILE *sf = open_output_audio(out_path, sr);
    if (!sf) {
        return -1;
    }

    PsRecorder *rec = (PsRecorder *)calloc(1, sizeof(PsRecorder));
    if (!rec) {
        sf_close(sf);
        return -1;
    }

    uint64_t fade_frames = (uint64_t)llround(3.0 * sr);
    if (fade_frames < 1024u) {
        fade_frames = 1024u;
    }
    rec->tail_l = (float *)calloc((size_t)fade_frames, sizeof(float));
    rec->tail_r = (float *)calloc((size_t)fade_frames, sizeof(float));
    if (!rec->tail_l || !rec->tail_r) {
        free(rec->tail_l);
        free(rec->tail_r);
        free(rec);
        sf_close(sf);
        return -1;
    }

    rec->eng = eng;
    rec->sf = sf;
    rec->sr = sr;
    rec->fade_frames = fade_frames;
    rec->tail_cap = fade_frames;
    rec->max_frames = (max_sec > 0.0) ? (uint64_t)llround(max_sec * sr) : 0u;

    eng->rec = rec;
    if (pthread_create(&rec->thread, NULL, rec_writer_thread_fn, rec) != 0) {
        eng->rec = NULL;
        free(rec->tail_l);
        free(rec->tail_r);
        free(rec);
        sf_close(sf);
        return -1;
    }

    atomic_store_explicit(&eng->rec_state, PS_REC_ACTIVE, memory_order_seq_cst);
    return 0;
}

int ps_engine_rec_stop(PsEngine *eng) {
    if (!eng || !eng->rec) {
        return -1;
    }

    atomic_store_explicit(&eng->rec_state, PS_REC_DRAINING, memory_order_seq_cst);
    int tries = 0;
    while (atomic_load_explicit(&eng->rec_rt_busy, memory_order_seq_cst) != 0 && tries < 2000) {
        usleep(500);
        tries++;
    }
    int drained = (atomic_load_explicit(&eng->rec_rt_busy, memory_order_seq_cst) == 0);

    PsRecorder *rec = eng->rec;
    atomic_store_explicit(&rec->stop_req, 1, memory_order_release);
    pthread_join(rec->thread, NULL);

    int err = atomic_load_explicit(&rec->io_err, memory_order_relaxed);
    eng->rec = NULL;
    atomic_store_explicit(&eng->rec_state, PS_REC_IDLE, memory_order_seq_cst);

    free(rec->tail_l);
    free(rec->tail_r);
    if (drained) {
        free(rec);
    }
    return (err || !drained) ? -1 : 0;
}

int ps_engine_rec_status(PsEngine *eng, double *out_elapsed, int *out_auto_end) {
    if (!eng || !eng->rec) {
        if (out_elapsed) {
            *out_elapsed = 0.0;
        }
        if (out_auto_end) {
            *out_auto_end = 0;
        }
        return 0;
    }
    PsRecorder *rec = eng->rec;
    if (out_elapsed) {
        uint64_t f = atomic_load_explicit(&rec->frames_in, memory_order_relaxed);
        *out_elapsed = (rec->sr > 0.0) ? ((double)f / rec->sr) : 0.0;
    }
    if (out_auto_end) {
        *out_auto_end = atomic_load_explicit(&rec->auto_done, memory_order_acquire) ? 1 : 0;
    }
    return 1;
}
