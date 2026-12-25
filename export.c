/**
 * @file export.c
 * @brief Faster-than-realtime offline renderer (3 s Song Fade or 4 s Seamless Loop)
 *        and lock-free RT-to-disk Live Recorder with 3 s lookahead auto fade-in/fade-out.
 */

#include "internal.h"
#include <math.h>
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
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
        fprintf(stderr, "[QScapes] Export write error: %s\n", sf_strerror(s->sf));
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

/** @brief Opens a stereo 24-bit WAV (if path ends in .wav/.WAV) or 24-bit FLAC output file and writes standard metadata tags. */
static SNDFILE *open_output_audio(const char *out_path, double sr, const char *title) {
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
    SNDFILE *sf = sf_open(out_path, SFM_WRITE, &sfinfo);
    if (!sf) {
        fprintf(stderr, "[QScapes] Failed to open output audio (%s): %s\n", out_path, sf_strerror(NULL));
        return NULL;
    }
    if (title && title[0] != '\0') {
        sf_set_string(sf, SF_STR_TITLE, title);
    }
    time_t now = time(NULL);
    struct tm tm_buf;
    char date_str[16];
    if (localtime_r(&now, &tm_buf) != NULL && strftime(date_str, sizeof(date_str), "%Y-%m-%d", &tm_buf) > 0) {
        sf_set_string(sf, SF_STR_DATE, date_str);
    }
    sf_set_string(sf, SF_STR_ALBUM, "QScapes");
    sf_set_string(sf, SF_STR_GENRE, "Ambient");
    return sf;
}

/** @brief Offline per-slot Layer D state mirroring live playlist, Loop Swap/Rest, and RubberBand pitch sync. */
typedef struct {
    float *orig_l;
    float *orig_r;
    float *shift_l;
    float *shift_r;
    const float *play_l;
    const float *play_r;
    uint64_t frames;
    uint64_t acc_frames;
    double src_sr;
    double bpm;
    double beat_off;
    uint32_t gen;
    int det_pc;
    int shift_semi;
    int key_lock;
    int key_mode;
    float crest;
    int loaded;
    int mute;

    int loop;
    int fx;
    int wide;
    int on_drift;
    int repeats;
    float lvl;
    float spacing;
    float drift_len;

    int pool_idx;
    double swap_sec;
    double auto_sec;
    int swap_phase;
    uint32_t swap_wraps;
    double swap_wait_sec;
    double rest_target;
    uint32_t rest_drift_seq;
    uint32_t last_accent_done;
    int swap_mute;
    float swap_fade;
    int pitch_mute;
    float pitch_fade;
    int pending_pitch_sync;
} PsExportCust;

/** @brief Re-renders a Layer D offline slot's RubberBand pitch-shifted buffer when target_key changes. */
static void export_cust_sync_pitch(PsEngine *eng, PsExportCust *ec, int target_key) {
    if (!eng || !ec || !ec->loaded || !ec->orig_l || !ec->orig_r || ec->frames < 64) {
        return;
    }
    int want_shift = (ec->key_lock && ec->det_pc >= 0) ? ps_shortest_key_shift(ec->det_pc, target_key) : 0;
    if (want_shift == ec->shift_semi) {
        ec->pending_pitch_sync = 0;
        return;
    }
    free(ec->shift_l);
    free(ec->shift_r);
    ec->shift_l = NULL;
    ec->shift_r = NULL;
    if (want_shift != 0 && ps_rubberband_pitch_stereo(eng, ec->orig_l, ec->orig_r, ec->frames, ec->src_sr, want_shift, &ec->shift_l, &ec->shift_r) == 0) {
        ec->play_l = ec->shift_l;
        ec->play_r = ec->shift_r;
        ec->shift_semi = want_shift;
    } else {
        ec->play_l = ec->orig_l;
        ec->play_r = ec->orig_r;
        ec->shift_semi = 0;
    }
    ec->pending_pitch_sync = 0;
}

/** @brief Loads a new playlist clip into an offline Layer D slot, applying Lead key rules and RubberBand shift. */
static int export_cust_load_clip(PsEngine *eng, PsExportCust *ec, const char *path, int *io_target_key) {
    if (!eng || !ec || !path || path[0] == '\0') {
        return 0;
    }
    float *new_l = NULL, *new_r = NULL;
    uint64_t frames = 0;
    double src_sr = 0.0;
    if (ps_load_stereo_normalized(path, &new_l, &new_r, &frames, &src_sr) != 0) {
        return 0;
    }

    int det_pc = ps_detect_root_pitch(eng, new_l, new_r, frames, src_sr);
    float crest = ps_calc_crest(new_l, new_r, frames);
    double clip_bpm = 0.0, clip_beat_off = 0.0;
    ps_detect_clip_tempo(new_l, new_r, frames, src_sr, &clip_bpm, &clip_beat_off);

    double dur = (src_sr > 0.0) ? ((double)frames / src_sr) : 0.0;
    uint64_t max_acc = (uint64_t)(12.0 * src_sr);
    uint64_t acc_frames = (frames > max_acc) ? max_acc : frames;

    if (ec->key_mode == 2) {
        if (det_pc >= 0 && dur >= 3.0) {
            ec->key_lock = 0;
            *io_target_key = det_pc;
        } else if (det_pc >= 0) {
            ec->key_lock = 1;
        } else {
            ec->key_lock = 0;
        }
    } else {
        ec->key_lock = (ec->key_mode == 1) ? 1 : 0;
    }

    free(ec->orig_l);
    free(ec->orig_r);
    free(ec->shift_l);
    free(ec->shift_r);
    ec->orig_l = new_l;
    ec->orig_r = new_r;
    ec->shift_l = NULL;
    ec->shift_r = NULL;
    ec->play_l = new_l;
    ec->play_r = new_r;
    ec->frames = frames;
    ec->acc_frames = acc_frames;
    ec->src_sr = src_sr;
    ec->bpm = clip_bpm;
    ec->beat_off = clip_beat_off;
    ec->det_pc = det_pc;
    ec->crest = crest;
    ec->shift_semi = 0;
    ec->gen++;
    ec->loaded = 1;

    export_cust_sync_pitch(eng, ec, *io_target_key);
    return 1;
}

/** @brief Advances an offline Layer D slot to the next playlist clip (sequential or random). */
static int export_cust_advance(PsEngine *eng, PsExportCust *ec, const PsExportCfg *cfg, int s, int randomize, uint32_t *rng, int *io_target_key) {
    if (!cfg || !cfg->custom_paths[s] || cfg->custom_count[s] <= 1) {
        return 0;
    }
    int n = cfg->custom_count[s];
    int nxt;
    if (randomize) {
        nxt = (int)(ps_xorshift32(rng) % (uint32_t)n);
        if (nxt == ec->pool_idx) {
            nxt = (nxt + 1) % n;
        }
    } else {
        nxt = (ec->pool_idx + 1) % n;
    }
    if (export_cust_load_clip(eng, ec, cfg->custom_paths[s][nxt], io_target_key)) {
        ec->pool_idx = nxt;
        return 1;
    }
    return 0;
}

int ps_engine_export_file(PsEngine *eng, const char *out_path, const char *title, double duration_sec, int song_fade, const PsExportCfg *cfg,
                          _Atomic float *progress, _Atomic int *cancel_flag) {
    if (!eng || !out_path || out_path[0] == '\0') {
        return -1;
    }
    if (progress) {
        atomic_store_explicit(progress, 0.0f, memory_order_relaxed);
    }

    PsParams *p = &eng->params;
    int sr_i = atomic_load_explicit(&eng->sample_rate, memory_order_relaxed);
    double sr = (sr_i > 0) ? (double)sr_i : 48000.0;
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

    PsExportCust ec[PS_CUSTOM_SLOTS];
    memset(ec, 0, sizeof(ec));
    int any_cust_loaded = 0;
    pthread_mutex_lock(&eng->custom_io_lock);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        PsCustomParams *cp = &p->custom[s];
        int cmute = atomic_load_explicit(&cp->mute, memory_order_relaxed) ? 1 : 0;
        ec[s].mute = cmute;
        ec[s].loop = atomic_load_explicit(&cp->loop, memory_order_relaxed) ? 1 : 0;
        int cfx = atomic_load_explicit(&cp->fx, memory_order_relaxed);
        ec[s].fx = (cfx < 0) ? 0 : ((cfx > 2) ? 2 : cfx);
        ec[s].wide = atomic_load_explicit(&cp->wide, memory_order_relaxed) ? 1 : 0;
        ec[s].on_drift = (!ec[s].loop && atomic_load_explicit(&cp->on_drift, memory_order_relaxed)) ? 1 : 0;
        ec[s].repeats = atomic_load_explicit(&cp->repeats, memory_order_relaxed);
        ec[s].lvl = cmute ? 0.0f : ps_clampf(atomic_load_explicit(&cp->level, memory_order_relaxed), 0.0f, 1.0f);
        ec[s].spacing = ps_clampf(atomic_load_explicit(&cp->spacing, memory_order_relaxed), 1.0f, 60.0f);
        ec[s].drift_len = ps_clampf(atomic_load_explicit(&cp->drift_len, memory_order_relaxed), 4.0f, 61.0f);
        ec[s].key_lock = atomic_load_explicit(&cp->key_lock, memory_order_relaxed) ? 1 : 0;
        ec[s].key_mode = cfg ? cfg->custom_key_mode[s] : (ec[s].key_lock ? 1 : 0);
        ec[s].swap_sec = (cfg && cfg->custom_swap_sec[s] >= 1.0) ? cfg->custom_swap_sec[s] : 60.0;
        ec[s].pool_idx = (cfg && cfg->custom_count[s] > 0 && cfg->custom_start_idx[s] >= 0 && cfg->custom_start_idx[s] < cfg->custom_count[s])
                             ? cfg->custom_start_idx[s]
                             : 0;
        ec[s].swap_fade = 1.0f;
        ec[s].pitch_fade = 1.0f;

        if (atomic_load_explicit(&cp->loaded, memory_order_acquire) && eng->custom_orig_l[s] && eng->custom_orig_r[s] && eng->custom_frames[s] >= 64) {
            size_t bytes = (size_t)eng->custom_frames[s] * sizeof(float);
            ec[s].orig_l = (float *)malloc(bytes);
            ec[s].orig_r = (float *)malloc(bytes);
            if (ec[s].orig_l && ec[s].orig_r) {
                memcpy(ec[s].orig_l, eng->custom_orig_l[s], bytes);
                memcpy(ec[s].orig_r, eng->custom_orig_r[s], bytes);
                ec[s].frames = eng->custom_frames[s];
                ec[s].acc_frames = eng->custom_accent_frames[s];
                ec[s].src_sr = eng->custom_sr[s];
                ec[s].bpm = eng->custom_bpm[s];
                ec[s].beat_off = eng->custom_beat_off[s];
                ec[s].det_pc = atomic_load_explicit(&cp->detected_pc, memory_order_relaxed);
                ec[s].crest = atomic_load_explicit(&cp->ui_crest, memory_order_relaxed);
                ec[s].gen = 1u;
                ec[s].loaded = 1;
                any_cust_loaded = 1;

                int sh_semi = atomic_load_explicit(&eng->custom_shift_semi[s], memory_order_relaxed);
                if (sh_semi != 0 && eng->custom_shift_l[s] && eng->custom_shift_r[s]) {
                    ec[s].shift_l = (float *)malloc(bytes);
                    ec[s].shift_r = (float *)malloc(bytes);
                    if (ec[s].shift_l && ec[s].shift_r) {
                        memcpy(ec[s].shift_l, eng->custom_shift_l[s], bytes);
                        memcpy(ec[s].shift_r, eng->custom_shift_r[s], bytes);
                        ec[s].play_l = ec[s].shift_l;
                        ec[s].play_r = ec[s].shift_r;
                        ec[s].shift_semi = sh_semi;
                    } else {
                        free(ec[s].shift_l);
                        free(ec[s].shift_r);
                        ec[s].shift_l = NULL;
                        ec[s].shift_r = NULL;
                        ec[s].play_l = ec[s].orig_l;
                        ec[s].play_r = ec[s].orig_r;
                        ec[s].shift_semi = 0;
                    }
                } else {
                    ec[s].play_l = ec[s].orig_l;
                    ec[s].play_r = ec[s].orig_r;
                    ec[s].shift_semi = 0;
                }
            } else {
                free(ec[s].orig_l);
                free(ec[s].orig_r);
                ec[s].orig_l = NULL;
                ec[s].orig_r = NULL;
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
    int cymbal_on = atomic_load_explicit(&p->cymbal_on, memory_order_relaxed);
    cymbal_on = (cymbal_on < 0) ? 0 : ((cymbal_on > PS_RHYTHM_TOTAL_COUNT) ? PS_RHYTHM_TOTAL_COUNT : cymbal_on);
    int cymbal_nudge = atomic_load_explicit(&p->cymbal_nudge, memory_order_relaxed);
    int cymbal_sync_mode = atomic_load_explicit(&p->cymbal_sync_mode, memory_order_relaxed);
    cymbal_sync_mode = (cymbal_sync_mode < 0) ? 0 : ((cymbal_sync_mode > 3) ? 3 : cymbal_sync_mode);
    int cymbal_sync_ratio = atomic_load_explicit(&p->cymbal_sync_ratio, memory_order_relaxed);
    int any_mel_on = 0;
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        if (atomic_load_explicit(&p->mel_voice[v].enabled, memory_order_relaxed)) {
            any_mel_on = 1;
        }
    }

    if (!loaded[0] && !loaded[1] && !rain_on && !waves_on && !creek_on && !cymbal_on && !any_mel_on && !any_cust_loaded) {
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            free(snap_l[l]);
            free(snap_r[l]);
        }
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            free(ec[s].orig_l);
            free(ec[s].orig_r);
            free(ec[s].shift_l);
            free(ec[s].shift_r);
        }
        return -2;
    }

    SNDFILE *sf = open_output_audio(out_path, sr, title);
    if (!sf) {
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            free(snap_l[l]);
            free(snap_r[l]);
        }
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            free(ec[s].orig_l);
            free(ec[s].orig_r);
            free(ec[s].shift_l);
            free(ec[s].shift_r);
        }
        return -1;
    }

    int cur_win = ps_win_size_from_idx(atomic_load_explicit(&p->win_idx, memory_order_relaxed));
    uint32_t hop = (uint32_t)(cur_win / 2);
    int bins = cur_win / 2 + 1;

    uint64_t total_frames = (uint64_t)llround(duration_sec * sr);
    uint64_t preroll_frames = song_fade ? 0u : (uint64_t)llround(2.0 * sr);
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
    double *xf_in_l = (double *)fftw_alloc_real((size_t)cur_win);
    double *xf_in_r = (double *)fftw_alloc_real((size_t)cur_win);
    double *fft_out_l = (double *)fftw_alloc_real((size_t)cur_win);
    double *fft_out_r = (double *)fftw_alloc_real((size_t)cur_win);
    fftw_complex *spec_l = (fftw_complex *)fftw_alloc_complex((size_t)bins);
    fftw_complex *spec_r = (fftw_complex *)fftw_alloc_complex((size_t)bins);
    double *mag_l = (double *)calloc((size_t)bins, sizeof(double));
    double *mag_r = (double *)calloc((size_t)bins, sizeof(double));
    double *win = (double *)calloc((size_t)cur_win, sizeof(double));
    float *xf_old_l = (float *)calloc(hop, sizeof(float));
    float *xf_old_r = (float *)calloc(hop, sizeof(float));
    float *xf_new_l = (float *)calloc(hop, sizeof(float));
    float *xf_new_r = (float *)calloc(hop, sizeof(float));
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
        lw[l].xf_ola_l = (double *)calloc(hop, sizeof(double));
        lw[l].xf_ola_r = (double *)calloc(hop, sizeof(double));
    }

    int ret = -1;
    fftw_plan fwd_l = NULL, fwd_r = NULL, inv_l = NULL, inv_r = NULL;

    if (!fft_in_l || !fft_in_r || !xf_in_l || !xf_in_r || !fft_out_l || !fft_out_r || !spec_l || !spec_r || !mag_l || !mag_r || !win || !xf_old_l ||
        !xf_old_r || !xf_new_l || !xf_new_r || !hop_l[0] || !hop_l[1] || !hop_r[0] || !hop_r[1] || !fx || (!song_fade && (!head_l || !head_r)) || !io_buf ||
        !lw[0].ola_l || !lw[0].ola_r || !lw[1].ola_l || !lw[1].ola_r || !lw[0].xf_ola_l || !lw[0].xf_ola_r || !lw[1].xf_ola_l || !lw[1].xf_ola_r) {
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
    float ref_a_hz = ps_clampf(atomic_load_explicit(&p->ref_a_hz, memory_order_relaxed), 415.0f, 466.0f);
    int rand_raw = atomic_load_explicit(&p->randomize, memory_order_relaxed);
    int randomize = (rand_raw > 0) ? 1 : 0;
    int rand_playlist = (rand_raw >= 2) ? 1 : 0;
    double hold_sec = (double)ps_clampf(atomic_load_explicit(&p->drift_hold_sec, memory_order_relaxed), 10.0f, 60.0f);
    float vol = ps_clampf(atomic_load_explicit(&p->volume, memory_order_relaxed), 0.0f, 2.0f);
    float bal = ps_clampf(atomic_load_explicit(&p->balance, memory_order_relaxed), -1.0f, 1.0f);
    float breathe = ps_clampf(atomic_load_explicit(&p->breathe, memory_order_relaxed), 0.0f, 1.0f);
    float tone_lfo = ps_clampf(atomic_load_explicit(&p->tone_lfo, memory_order_relaxed), 0.0f, 1.0f);
    float mood_follow = ps_clampf(atomic_load_explicit(&p->mood_follow, memory_order_relaxed), 0.0f, 1.0f);
    float swell_b = ps_clampf(atomic_load_explicit(&p->swell_b, memory_order_relaxed), 0.0f, 1.0f);

    int fx_target = atomic_load_explicit(&p->fx_target, memory_order_relaxed);
    float rev_mix = ps_clampf(atomic_load_explicit(&p->rev_mix, memory_order_relaxed), 0.0f, 1.0f);
    float rev_decay = ps_clampf(atomic_load_explicit(&p->rev_decay, memory_order_relaxed), 0.0f, 1.0f);
    float dly_mix = ps_clampf(atomic_load_explicit(&p->dly_mix, memory_order_relaxed), 0.0f, 1.0f);
    float dly_ms = ps_clampf(atomic_load_explicit(&p->dly_time_ms, memory_order_relaxed), 120.0f, 1200.0f);
    float dly_fb = ps_clampf(atomic_load_explicit(&p->dly_fb, memory_order_relaxed), 0.0f, 0.82f);
    float space_tone = ps_clampf(atomic_load_explicit(&p->space_tone, memory_order_relaxed), 0.0f, 1.0f);

    float rain_lvl = ps_clampf(atomic_load_explicit(&p->rain_level, memory_order_relaxed), 0.0f, 1.0f);
    float waves_lvl = ps_clampf(atomic_load_explicit(&p->waves_level, memory_order_relaxed), 0.0f, 1.0f);
    float creek_lvl = ps_clampf(atomic_load_explicit(&p->creek_level, memory_order_relaxed), 0.0f, 1.0f);
    float cymbal_lvl = ps_clampf(atomic_load_explicit(&p->cymbal_level, memory_order_relaxed), 0.0f, 1.0f);
    PsMelVoiceCfg mel_cfg[PS_MEL_VOICE_COUNT];
    int e_wants[PS_MEL_VOICE_COUNT] = {0, 0, 0, 0};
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
        if (mel_cfg[v].enabled && mel_cfg[v].on_drift) {
            e_wants[v] = 1;
        }
    }
    float d_dissolve = ps_clampf(atomic_load_explicit(&p->layer_d_dissolve, memory_order_relaxed), 0.0f, 1.0f);
    float d_tone_hz = ps_clampf(atomic_load_explicit(&p->layer_d_tone_hz, memory_order_relaxed), 400.0f, 14000.0f);

    int d_cust_wants[PS_CUSTOM_SLOTS] = {0, 0};
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        if (ec[s].loaded && !ec[s].loop && ec[s].on_drift && ec[s].lvl > 0.0f) {
            d_cust_wants[s] = 1;
        }
    }

    int l_drift_on[PS_LAYER_COUNT], l_klock[PS_LAYER_COUNT], l_det_pc[PS_LAYER_COUNT], l_frz[PS_LAYER_COUNT], l_pp[PS_LAYER_COUNT], l_mute[PS_LAYER_COUNT];
    int l_pos_seeded[PS_LAYER_COUNT] = {0, 0};
    float l_init_pos[PS_LAYER_COUNT] = {0.0f, 0.0f};
    float l_trim_start[PS_LAYER_COUNT] = {0.0f, 0.0f};
    float l_trim_end[PS_LAYER_COUNT] = {1.0f, 1.0f};
    float l_lvl[PS_LAYER_COUNT], l_str[PS_LAYER_COUNT], l_pit[PS_LAYER_COUNT], l_ton[PS_LAYER_COUNT], l_hpf[PS_LAYER_COUNT], l_shm[PS_LAYER_COUNT],
        l_fif[PS_LAYER_COUNT], l_sub[PS_LAYER_COUNT];
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        PsLayerParams *lp = &p->layer[l];
        int lmute = atomic_load_explicit(&lp->mute, memory_order_relaxed) ? 1 : 0;
        l_mute[l] = lmute;
        l_drift_on[l] = (!lmute && atomic_load_explicit(&lp->drift_on, memory_order_relaxed)) ? 1 : 0;
        l_klock[l] = atomic_load_explicit(&lp->key_lock, memory_order_relaxed) ? 1 : 0;
        l_det_pc[l] = atomic_load_explicit(&lp->ui_detected_pc, memory_order_relaxed);
        l_frz[l] = atomic_load_explicit(&lp->freeze, memory_order_relaxed) ? 1 : 0;
        l_trim_start[l] = ps_clampf(atomic_load_explicit(&lp->trim_start, memory_order_relaxed), 0.0f, 0.98f);
        l_trim_end[l] = ps_clampf(atomic_load_explicit(&lp->trim_end, memory_order_relaxed), l_trim_start[l] + 0.02f, 1.0f);
        l_init_pos[l] = ps_clampf(atomic_load_explicit(&lp->ui_pos_norm, memory_order_relaxed), l_trim_start[l], l_trim_end[l]);
        l_pp[l] = atomic_load_explicit(&lp->ping_pong, memory_order_relaxed) ? 1 : 0;
        l_lvl[l] = lmute ? 0.0f : ps_clampf(atomic_load_explicit(&lp->level, memory_order_relaxed), 0.0f, 2.0f);
        l_str[l] = ps_clampf(atomic_load_explicit(&lp->stretch, memory_order_relaxed), 1.0f, 100.0f);
        l_pit[l] = ps_effective_layer_pitch(atomic_load_explicit(&lp->pitch_semi, memory_order_relaxed), l_klock[l]);
        l_ton[l] = ps_clampf(atomic_load_explicit(&lp->tone_hz, memory_order_relaxed), 400.0f, 14000.0f);
        l_hpf[l] = ps_clampf(atomic_load_explicit(&lp->hpf_hz, memory_order_relaxed), 20.0f, 1200.0f);
        l_shm[l] = ps_clampf(atomic_load_explicit(&lp->shimmer, memory_order_relaxed), 0.0f, 1.0f);
        l_fif[l] = ps_clampf(atomic_load_explicit(&lp->fifth, memory_order_relaxed), 0.0f, 1.0f);
        l_sub[l] = ps_clampf(atomic_load_explicit(&lp->sub_oct, memory_order_relaxed), 0.0f, 1.0f);
        lw[l].cur_hold_sec = hold_sec;
    }

    int any_drift_on = (loaded[0] && l_drift_on[0]) || (loaded[1] && l_drift_on[1]);

    ps_fx_configure_lengths(fx, sr);
    PsFXBlockCfg fx_cfg;
    ps_fx_prepare_block(&fx_cfg, sr, fx_target, rev_mix, rev_decay, dly_mix, dly_ms, dly_fb, space_tone, d_tone_hz);
    fx->dly_smooth_samples = fx_cfg.target_dly;

    PsRainDSP rain;
    PsWavesDSP waves;
    PsCreekDSP creek;
    PsCymbalDSP cymbal;
    PsMelodicDSP melodic;
    PsCustomDSP custom[PS_CUSTOM_SLOTS];
    memset(&rain, 0, sizeof(rain));
    memset(&waves, 0, sizeof(waves));
    memset(&creek, 0, sizeof(creek));
    memset(&cymbal, 0, sizeof(cymbal));
    memset(&melodic, 0, sizeof(melodic));
    memset(custom, 0, sizeof(custom));
    rain.drop_w_l = 0.18f;
    rain.drop_w_r = 0.22f;
    waves.wave_ph_r = 0.42;
    creek.flow_ph_r = 0.37;
    cymbal.cur_bpm = ps_cymbal_default_bpm((cymbal_on > 0) ? cymbal_on : 1);
    cymbal.last_step = -1;
    cymbal.dyn_gain = 1.0f;
    double cym_held_bpm = 0.0;
    float *rl_stretch_l = NULL;
    float *rl_stretch_r = NULL;
    const float *rl_play_l = NULL;
    const float *rl_play_r = NULL;
    uint64_t rl_play_frames = 0;
    double rl_play_bpm = 0.0;
    int rl_play_bars = 0;
    double rl_phase = 0.0;
    int rl_synced = 0;
    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        melodic.v[v].next_trig_sec = 1.8;
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        custom[s].next_trig_sec = (s == 1) ? 12.0 : 6.0;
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
    float duck_atk = 1.0f - expf((float)(-1.0 / (0.35 * sr)));
    float duck_rel = 1.0f - expf((float)(-1.0 / (2.40 * sr)));
    float bed_duck_env = 0.0f;
    float cswap_step = 1.0f / (float)(2.0 * sr);
    float cpitch_step = 1.0f / (float)(0.35 * sr);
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
    int drift_turn_d = 0;
    double accent_guard = 10.0;
    int last_accent_slot = 0;
    double lfo_time = 0.0;
    double key_rot_sec = 0.0;
    double mode_rot_sec = 0.0;
    int pending_key_auto = 0;
    int pending_mode_auto = 0;
    double key_defer_sec = 0.0;
    double mode_defer_sec = 0.0;
    double swap_cooldown_sec = 0.0;
    double auto_mel_sec[PS_MEL_VOICE_COUNT] = {0.0, 0.0, 0.0, 0.0};
    static const double AUTO_MEL_INT[PS_MEL_VOICE_COUNT] = {105.0, 125.0, 135.0, 165.0};
    uint32_t drift_change_seq = 0u;
    float smooth_mood = 0.5f;
    float mood_base = 0.45f;
    float eff_mood = 0.5f;

    while (sink.cursor < render_total) {
        if (cancel_flag && atomic_load_explicit(cancel_flag, memory_order_acquire) != 0) {
            ret = 1;
            goto export_cleanup;
        }

        lfo_time += hop_sec;
        int prev_target_key = target_key;

        if (sink.cursor >= preroll_frames) {
            if (swap_cooldown_sec > 0.0) {
                swap_cooldown_sec -= hop_sec;
                if (swap_cooldown_sec < 0.0) {
                    swap_cooldown_sec = 0.0;
                }
            }

            int d_pitched_loop = 0;
            int d_in_rest = 0;
            for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
                int has_pool = (cfg && cfg->custom_paths[s] && cfg->custom_count[s] > 1);
                if (ec[s].loaded && !ec[s].mute && ec[s].loop && ec[s].key_lock && ec[s].det_pc >= 0 && has_pool && ec[s].swap_sec >= 10.0 &&
                    ec[s].swap_sec <= 240.0) {
                    d_pitched_loop = 1;
                    if (ec[s].swap_phase == 3) {
                        d_in_rest = 1;
                    }
                }
            }

            if (key_auto) {
                if (!pending_key_auto) {
                    key_rot_sec += hop_sec;
                    if (key_rot_sec >= 90.0) {
                        key_rot_sec = 0.0;
                        pending_key_auto = 1;
                        key_defer_sec = 0.0;
                    }
                }
                if (pending_key_auto) {
                    key_defer_sec += hop_sec;
                    if (!d_pitched_loop || d_in_rest || key_defer_sec >= 45.0) {
                        pending_key_auto = 0;
                        key_defer_sec = 0.0;
                        int nxt = randomize ? (int)(ps_xorshift32(&fft_rng) % 12u) : ((target_key + 7) % 12);
                        if (nxt == target_key) {
                            nxt = (nxt + 7) % 12;
                        }
                        target_key = nxt;
                    }
                }
            }

            if (mode_auto) {
                if (!pending_mode_auto) {
                    mode_rot_sec += hop_sec;
                    if (mode_rot_sec >= 60.0) {
                        mode_rot_sec = 0.0;
                        pending_mode_auto = 1;
                        mode_defer_sec = 0.0;
                    }
                }
                if (pending_mode_auto) {
                    mode_defer_sec += hop_sec;
                    if (!d_pitched_loop || d_in_rest || mode_defer_sec >= 45.0) {
                        pending_mode_auto = 0;
                        mode_defer_sec = 0.0;
                        int nxt = randomize ? (int)(ps_xorshift32(&fft_rng) % (uint32_t)PS_SCALE_COUNT) : ((scale_mode + 1) % PS_SCALE_COUNT);
                        if (nxt == scale_mode) {
                            nxt = (nxt + 1) % PS_SCALE_COUNT;
                        }
                        scale_mode = nxt;
                        scale_mask = PS_SCALE_MASKS[scale_mode];
                    }
                }
            }

            /* Layer D1/D2 playlist evolution (Accent quiet-gap rotation & Loop Swap/Rest state machine) */
            int rotated = 0;
            for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
                int has_pool = (cfg && cfg->custom_paths[s] && cfg->custom_count[s] > 1);
                if (!has_pool || ec[s].mute) {
                    continue;
                }
                if (!ec[s].loop) {
                    ec[s].swap_phase = 0;
                    uint32_t done = custom[s].accent_done;
                    if (done != ec[s].last_accent_done) {
                        int advance = (done > ec[s].last_accent_done);
                        ec[s].last_accent_done = done;
                        if (advance) {
                            export_cust_advance(eng, &ec[s], cfg, s, rand_playlist, &rt_rng, &target_key);
                        }
                    }
                } else if (ec[s].swap_sec > 240.0) {
                    ec[s].auto_sec = 0.0;
                    ec[s].swap_phase = 0;
                } else if (ec[s].swap_phase == 0) {
                    double target_int = (ec[s].swap_sec >= 1.0) ? ec[s].swap_sec : 60.0;
                    int cool_ok = (target_int < 20.0) ? 1 : (swap_cooldown_sec <= 0.0);
                    ec[s].auto_sec += hop_sec;
                    if (!rotated && cool_ok && ec[s].auto_sec >= target_int) {
                        ec[s].auto_sec = 0.0;
                        if (target_int >= 20.0) {
                            swap_cooldown_sec = 18.0;
                        }
                        double dur = (ec[s].src_sr > 0.0) ? ((double)ec[s].frames / ec[s].src_sr) : 0.0;
                        if (dur > 0.1 && dur <= 12.0) {
                            ec[s].swap_wraps = custom[s].loop_wraps;
                            ec[s].swap_wait_sec = 0.0;
                            ec[s].swap_phase = 1;
                        } else {
                            ec[s].swap_phase = 2;
                            ec[s].swap_mute = 1;
                        }
                        rotated = 1;
                    }
                } else if (ec[s].swap_phase == 1) {
                    ec[s].swap_wait_sec += hop_sec;
                    uint32_t cur_w = custom[s].loop_wraps;
                    double dur = (ec[s].src_sr > 0.0) ? ((double)ec[s].frames / ec[s].src_sr) : 0.0;
                    double rem = (ec[s].src_sr > 0.0 && (double)ec[s].frames > custom[s].loop_pos)
                                     ? (((double)ec[s].frames - custom[s].loop_pos) / ec[s].src_sr)
                                     : 0.0;
                    int fade_now = (dur <= 2.5) ? (cur_w != ec[s].swap_wraps) : (rem <= 2.10 && rem >= 1.20);
                    if (fade_now || ec[s].swap_wait_sec >= (dur + 2.5)) {
                        ec[s].swap_phase = 2;
                        ec[s].swap_mute = 1;
                    }
                } else if (ec[s].swap_phase == 2) {
                    if (ec[s].swap_fade <= 0.002f) {
                        double target_int = (ec[s].swap_sec >= 1.0) ? ec[s].swap_sec : 60.0;
                        double dur = (ec[s].src_sr > 0.0) ? ((double)ec[s].frames / ec[s].src_sr) : 0.0;
                        double rest = ps_calc_loop_rest_sec(target_int, dur, ec[s].crest);
                        export_cust_advance(eng, &ec[s], cfg, s, rand_playlist, &rt_rng, &target_key);
                        if (rest > 0.5) {
                            ec[s].swap_phase = 3;
                            ec[s].swap_wait_sec = 0.0;
                            ec[s].rest_target = rest;
                            ec[s].rest_drift_seq = drift_change_seq;
                        } else {
                            ec[s].swap_phase = 0;
                            ec[s].swap_mute = 0;
                        }
                    }
                } else if (ec[s].swap_phase == 3) {
                    ec[s].swap_wait_sec += hop_sec;
                    int ready = 0;
                    if (ec[s].swap_wait_sec >= ec[s].rest_target) {
                        if (any_drift_on) {
                            if (drift_change_seq != ec[s].rest_drift_seq || ec[s].swap_wait_sec >= (ec[s].rest_target + 12.0)) {
                                ready = 1;
                            }
                        } else {
                            ready = 1;
                        }
                    }
                    if (ready) {
                        ec[s].swap_phase = 0;
                        ec[s].auto_sec = 0.0;
                        ec[s].swap_mute = 0;
                    }
                }
            }

            /* Layer E Auto variant rotation (1..3) */
            if (cfg) {
                for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
                    if (cfg->mel_roll[v] && mel_cfg[v].enabled > 0) {
                        auto_mel_sec[v] += hop_sec;
                        if (auto_mel_sec[v] >= AUTO_MEL_INT[v]) {
                            auto_mel_sec[v] = 0.0;
                            int cur = mel_cfg[v].enabled;
                            int nxt = randomize ? (1 + (int)(ps_xorshift32(&rt_rng) % 3u)) : ((cur % 3) + 1);
                            if (nxt == cur) {
                                nxt = (cur % 3) + 1;
                            }
                            mel_cfg[v].enabled = nxt;
                        }
                    }
                }
            }
        }

        /* Trigger RubberBand re-pitch on Layer D slots if target_key changed (via Key Auto or Lead) */
        if (target_key != prev_target_key) {
            for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
                if (!ec[s].loaded) {
                    continue;
                }
                int want_shift = (ec[s].key_lock && ec[s].det_pc >= 0) ? ps_shortest_key_shift(ec[s].det_pc, target_key) : 0;
                if (want_shift != ec[s].shift_semi) {
                    ec[s].pending_pitch_sync = 1;
                    if (ec[s].loop && ec[s].lvl > 0.0f && ec[s].swap_fade > 0.002f) {
                        ec[s].pitch_mute = 1;
                    }
                }
            }
        }
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            if (!ec[s].pending_pitch_sync) {
                continue;
            }
            if (ec[s].loop) {
                if (!ec[s].pitch_mute || ec[s].pitch_fade <= 0.002f || ec[s].swap_fade <= 0.002f) {
                    export_cust_sync_pitch(eng, &ec[s], target_key);
                    ec[s].pitch_mute = 0;
                }
            } else {
                int acc_busy = (custom[s].rep_left > 0) ? 1 : 0;
                for (int v = 0; v < PS_CUSTOM_VOICES && !acc_busy; v++) {
                    if (custom[s].voices[v].active) {
                        acc_busy = 1;
                    }
                }
                if (!acc_busy) {
                    export_cust_sync_pitch(eng, &ec[s], target_key);
                }
            }
        }

        int hop_drift_changed = 0;
        int hop_drift_mid = 0;
        float hop_drift[PS_LAYER_COUNT] = {0.0f, 0.0f};
        float mood_sum = 0.0f;
        int mood_cnt = 0;
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            if (!loaded[l]) {
                memset(hop_l[l], 0, (size_t)hop * sizeof(float));
                memset(hop_r[l], 0, (size_t)hop * sizeof(float));
                continue;
            }
            PsLayerWorker *w = &lw[l];
            float drift_semi = ps_spectral_step_drift(w, l_drift_on[l], scale_mode, randomize, hop_sec, hold_sec, &fft_rng, &hop_drift_changed, &hop_drift_mid);
            hop_drift[l] = drift_semi;
            float key_shift = (l_klock[l] && l_det_pc[l] >= 0) ? (float)ps_shortest_key_shift(l_det_pc[l], target_key) : 0.0f;
            float total_pitch = ps_clampf(l_pit[l] + key_shift + drift_semi, -24.0f, 24.0f);
            float seed_seek = !l_pos_seeded[l] ? l_init_pos[l] : -1.0f;
            l_pos_seeded[l] = 1;

            ps_spectral_check_harm_xfade(w, hop, sr, target_key, scale_mode, modal_sieve, l_pit[l], key_shift, drift_semi);

            if (w->xf_active) {
                double saved_pos = w->read_pos;
                int saved_dir = w->read_dir;
                float xf_pitch = ps_clampf(w->xf_base_pitch + w->xf_key_shift + w->xf_drift_semi, -24.0f, 24.0f);
                ps_spectral_fill_window(w, snap_l[l], snap_r[l], snap_frames[l], snap_sr[l], sr, cur_win, xf_pitch, l_str[l], l_frz[l], l_pp[l], seed_seek,
                                        l_trim_start[l], l_trim_end[l], win, xf_in_l, xf_in_r);
                w->read_pos = saved_pos;
                w->read_dir = saved_dir;
            }

            ps_spectral_fill_window(w, snap_l[l], snap_r[l], snap_frames[l], snap_sr[l], sr, cur_win, total_pitch, l_str[l], l_frz[l], l_pp[l], seed_seek,
                                    l_trim_start[l], l_trim_end[l], win, fft_in_l, fft_in_r);
            float raw_mood = 0.0f;
            ps_spectral_render_hop(w, fwd_l, fwd_r, inv_l, inv_r, spec_l, spec_r, mag_l, mag_r, win, fft_in_l, fft_in_r, xf_in_l, xf_in_r, fft_out_l,
                                   fft_out_r, xf_old_l, xf_old_r, xf_new_l, xf_new_r, cur_win, sr, l, lfo_time, tone_lfo, mood_follow, eff_mood, l_ton[l],
                                   l_hpf[l], modal_sieve, target_key, scale_mask, ref_a_hz, l_shm[l], l_fif[l], l_sub[l], &fft_rng, hop_l[l], hop_r[l], 0u, 0u,
                                   &raw_mood);
            if (!l_mute[l]) {
                mood_sum += raw_mood;
                mood_cnt++;
            }
        }

        if (hop_drift_changed) {
            drift_change_seq++;
        }

        float hop_mood = (mood_cnt > 0) ? (mood_sum / (float)mood_cnt) : 0.0f;
        eff_mood = ps_mood_step(&smooth_mood, &mood_base, hop_mood, hop_sec);
        float eff_rev_mix = rev_mix, eff_dly_mix = dly_mix, eff_space_tone = space_tone;
        ps_mood_mod_fx(eff_mood, mood_follow, rev_mix, dly_mix, space_tone, &eff_rev_mix, &eff_dly_mix, &eff_space_tone);
        ps_fx_prepare_block(&fx_cfg, sr, fx_target, eff_rev_mix, rev_decay, eff_dly_mix, dly_ms, dly_fb, eff_space_tone, d_tone_hz);

        int harm_drift_a = (loaded[PS_LAYER_A] && l_drift_on[PS_LAYER_A] && l_klock[PS_LAYER_A] && l_det_pc[PS_LAYER_A] >= 0) ? 1 : 0;
        int harm_drift_b = (loaded[PS_LAYER_B] && l_drift_on[PS_LAYER_B] && l_klock[PS_LAYER_B] && l_det_pc[PS_LAYER_B] >= 0) ? 1 : 0;
        int mel_drift_locked = (harm_drift_a || harm_drift_b) ? 1 : 0;
        int active_drift_semi = 0;
        if (harm_drift_b) {
            active_drift_semi = (int)llround((double)hop_drift[PS_LAYER_B]);
        } else if (harm_drift_a) {
            active_drift_semi = (int)llround((double)hop_drift[PS_LAYER_A]);
        }

        int mel_dtrig[PS_MEL_VOICE_COUNT] = {0, 0, 0, 0};
        if (hop_drift_changed) {
            ps_pick_drift_accent(e_wants, randomize, &drift_turn, &rt_rng, mel_dtrig);
        }
        int cust_dtrig[PS_CUSTOM_SLOTS] = {0, 0};
        if (hop_drift_mid) {
            ps_pick_drift_custom(d_cust_wants, randomize, &drift_turn_d, &rt_rng, cust_dtrig);
        }

        int cym_sync_slot = -1;
        double cym_base_bpm = 0.0;
        if (cymbal_sync_mode != 3) {
            int s_lo = (cymbal_sync_mode == 2) ? 1 : 0;
            int s_hi = (cymbal_sync_mode == 1) ? 0 : (PS_CUSTOM_SLOTS - 1);
            for (int s = s_lo; s <= s_hi && s < PS_CUSTOM_SLOTS; s++) {
                if (ec[s].loaded && ec[s].loop && !ec[s].mute && ec[s].bpm > 0.0 && ec[s].src_sr > 0.0) {
                    cym_sync_slot = s;
                    cym_base_bpm = ec[s].bpm;
                    cym_held_bpm = cym_base_bpm;
                    break;
                }
            }
            if (cym_sync_slot < 0 && cym_held_bpm > 0.0) {
                cym_base_bpm = cym_held_bpm;
            }
        }
        double cym_target_bpm = ps_cymbal_resolve_bpm((cymbal_on > 0) ? cymbal_on : 1, cymbal_nudge, cymbal_sync_ratio, cym_sync_slot >= 0, cym_base_bpm, NULL);
        if (cymbal_on > PS_RHYTHM_DIGITAL_COUNT) {
            int aidx = cymbal_on - PS_RHYTHM_DIGITAL_COUNT - 1;
            if (aidx >= 0 && aidx < PS_RHYTHM_ANALOG_COUNT && eng->rloop_orig_l[aidx] && eng->rloop_orig_r[aidx] && eng->rloop_orig_frames[aidx] >= 64) {
                double nat_bpm = eng->rloop_native_bpm[aidx];
                double eff_bpm = ps_rhythm_fold_bpm(nat_bpm, cym_target_bpm);
                if (!rl_play_l || fabs(rl_play_bpm - eff_bpm) >= 0.05) {
                    free(rl_stretch_l);
                    free(rl_stretch_r);
                    rl_stretch_l = NULL;
                    rl_stretch_r = NULL;
                    double ratio = nat_bpm / eff_bpm;
                    if (fabs(ratio - 1.0) >= 0.004 &&
                        ps_rubberband_stretch_loop(eng, eng->rloop_orig_l[aidx], eng->rloop_orig_r[aidx], eng->rloop_orig_frames[aidx],
                                                   eng->rloop_orig_sr[aidx], ratio, &rl_stretch_l, &rl_stretch_r, &rl_play_frames) == 0) {
                        rl_play_l = rl_stretch_l;
                        rl_play_r = rl_stretch_r;
                        rl_play_bpm = eff_bpm;
                    } else {
                        rl_play_l = eng->rloop_orig_l[aidx];
                        rl_play_r = eng->rloop_orig_r[aidx];
                        rl_play_frames = eng->rloop_orig_frames[aidx];
                        rl_play_bpm = nat_bpm;
                    }
                    rl_play_bars = eng->rloop_bars[aidx];
                }
            }
            if (cym_sync_slot < 0) {
                rl_synced = 0;
            }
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
            float d_acc_rev_l = 0.0f, d_acc_rev_r = 0.0f;
            float d_acc_fx_l = 0.0f, d_acc_fx_r = 0.0f;
            float d_loop_dry_l = 0.0f, d_loop_dry_r = 0.0f;
            float d_loop_fx_l = 0.0f, d_loop_fx_r = 0.0f;
            float d_cust_rd_l = 0.0f, d_cust_rd_r = 0.0f;

            for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
                mel_cfg[v].drift_trig = (i == 0) ? mel_dtrig[v] : 0;
            }
            ps_melodic_process_sample(&melodic, mel_cfg, target_key, scale_mode, randomize, mel_drift_locked, active_drift_semi, 1, ref_a_hz, &accent_guard,
                                      &last_accent_slot, &rt_rng, sr, &d_acc_dry_l, &d_acc_dry_r, &d_acc_rev_l, &d_acc_rev_r, &d_acc_fx_l, &d_acc_fx_r);

            for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
                if (!ec[s].loaded) {
                    continue;
                }
                if (ec[s].swap_mute) {
                    ec[s].swap_fade -= cswap_step;
                    if (ec[s].swap_fade < 0.0f) {
                        ec[s].swap_fade = 0.0f;
                    }
                } else if (ec[s].swap_fade < 1.0f) {
                    ec[s].swap_fade += cswap_step;
                    if (ec[s].swap_fade > 1.0f) {
                        ec[s].swap_fade = 1.0f;
                    }
                }
                if (ec[s].pitch_mute) {
                    ec[s].pitch_fade -= cpitch_step;
                    if (ec[s].pitch_fade < 0.0f) {
                        ec[s].pitch_fade = 0.0f;
                    }
                } else if (ec[s].pitch_fade < 1.0f) {
                    ec[s].pitch_fade += cpitch_step;
                    if (ec[s].pitch_fade > 1.0f) {
                        ec[s].pitch_fade = 1.0f;
                    }
                }

                float cl = 0.0f, cr = 0.0f;
                ps_custom_process_sample(&custom[s], ec[s].play_l, ec[s].play_r, ec[s].frames, ec[s].acc_frames, ec[s].src_sr, ec[s].gen, ec[s].loop,
                                         ec[s].wide, ec[s].on_drift, any_drift_on, (i == 0) ? cust_dtrig[s] : 0, ec[s].drift_len, 1.0, randomize, ec[s].spacing,
                                         ec[s].repeats, 0, 4 + s, &accent_guard, &last_accent_slot, &rt_rng, sr, &cl, &cr);
                float csw_g = 0.5f * (1.0f - cosf((float)M_PI * ec[s].swap_fade));
                float cpit_g = 0.5f * (1.0f - cosf((float)M_PI * ec[s].pitch_fade));
                float cg = ec[s].lvl * csw_g * cpit_g;
                cl *= cg;
                cr *= cg;
                if (ec[s].fx == 2) {
                    d_cust_rd_l += cl;
                    d_cust_rd_r += cr;
                } else if (ec[s].fx == 1) {
                    d_loop_fx_l += cl;
                    d_loop_fx_r += cr;
                } else {
                    d_loop_dry_l += cl;
                    d_loop_dry_r += cr;
                }
            }

            float cym_l = 0.0f, cym_r = 0.0f;
            if (cymbal_on) {
                double cym_ph = 0.0;
                if (cym_sync_slot >= 0) {
                    cym_ph = ps_cymbal_sync_phase(custom[cym_sync_slot].loop_pos, ec[cym_sync_slot].src_sr, cym_target_bpm, ec[cym_sync_slot].beat_off);
                }
                if (cymbal_on > PS_RHYTHM_DIGITAL_COUNT) {
                    if (rl_play_l && rl_play_r && rl_play_frames >= 64 && rl_play_bars > 0 && rl_play_bpm > 1.0) {
                        if (cym_sync_slot >= 0 && !rl_synced) {
                            rl_phase = cym_ph / ((double)rl_play_bars * 4.0);
                            rl_synced = 1;
                        }
                        double pos = rl_phase * (double)rl_play_frames;
                        ps_read_src_interp(rl_play_l, rl_play_r, rl_play_frames, pos, &cym_l, &cym_r);
                        rl_phase += rl_play_bpm / ((double)rl_play_bars * 240.0 * sr);
                        if (rl_phase >= 1.0) {
                            rl_phase -= floor(rl_phase);
                        }
                        cym_l *= cymbal_lvl;
                        cym_r *= cymbal_lvl;
                    }
                } else {
                    float mix_lvl = (loaded[0] || loaded[1] || any_cust_loaded) ? fmaxf(fabsf(dry_al + dry_bl + d_loop_dry_l + d_loop_fx_l + d_cust_rd_l),
                                                                                        fabsf(dry_ar + dry_br + d_loop_dry_r + d_loop_fx_r + d_cust_rd_r))
                                                                                : -1.0f;
                    ps_cymbal_process_sample(&cymbal, cymbal_on, randomize, cym_target_bpm, cym_sync_slot >= 0, cym_ph, mix_lvl, &rt_rng, sr, &cym_l, &cym_r);
                    cym_l *= cymbal_lvl;
                    cym_r *= cymbal_lvl;
                }
            }

            float fg_l = dry_al + dry_bl + d_acc_dry_l + d_acc_rev_l + d_acc_fx_l + d_loop_dry_l + d_loop_fx_l + d_cust_rd_l + cym_l;
            float fg_r = dry_ar + dry_br + d_acc_dry_r + d_acc_rev_r + d_acc_fx_r + d_loop_dry_r + d_loop_fx_r + d_cust_rd_r + cym_r;
            float bed_duck = ps_bed_duck_step(&bed_duck_env, fg_l, fg_r, duck_atk, duck_rel);
            bed_l *= bed_duck;
            bed_r *= bed_duck;

            float fl = 0.0f, fr = 0.0f;
            ps_mix_fx_sample(fx, &fx_cfg, d_dissolve, vol, dry_al, dry_ar, dry_bl, dry_br, bed_l, bed_r, cym_l, cym_r, d_acc_dry_l, d_acc_dry_r, d_acc_rev_l,
                             d_acc_rev_r, d_acc_fx_l, d_acc_fx_r, d_loop_dry_l, d_loop_dry_r, d_loop_fx_l, d_loop_fx_r, d_cust_rd_l, d_cust_rd_r, &fl, &fr,
                             NULL, NULL);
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
        free(hop_l[l]);
        free(hop_r[l]);
        free(lw[l].ola_l);
        free(lw[l].ola_r);
        free(lw[l].xf_ola_l);
        free(lw[l].xf_ola_r);
        free(snap_l[l]);
        free(snap_r[l]);
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        free(ec[s].orig_l);
        free(ec[s].orig_r);
        free(ec[s].shift_l);
        free(ec[s].shift_r);
    }
    free(fx);
    free(head_l);
    free(head_r);
    free(io_buf);
    free(rl_stretch_l);
    free(rl_stretch_r);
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
    _Atomic uint64_t dropped_frames;
};

/** @brief Pushes one stereo sample from the RT audio callback into the lock-free recorder SPSC ring. */
void ps_rec_push_sample(PsRecorder *rec, float l, float r) {
    uint32_t w = atomic_load_explicit(&rec->w_idx, memory_order_relaxed);
    uint32_t rd = atomic_load_explicit(&rec->r_idx, memory_order_acquire);
    if ((w - rd) < PS_REC_RING_FRAMES) {
        uint32_t idx = w & PS_REC_RING_MASK;
        rec->ring_l[idx] = l;
        rec->ring_r[idx] = r;
        atomic_store_explicit(&rec->w_idx, w + 1u, memory_order_release);
    } else {
        atomic_fetch_add_explicit(&rec->dropped_frames, 1u, memory_order_relaxed);
    }
}

static void rec_flush_io(PsRecorder *rec) {
    if (rec->io_len == 0 || atomic_load_explicit(&rec->io_err, memory_order_relaxed)) {
        rec->io_len = 0;
        return;
    }
    sf_count_t wrote = sf_writef_float(rec->sf, rec->io_buf, (sf_count_t)rec->io_len);
    if (wrote != (sf_count_t)rec->io_len) {
        fprintf(stderr, "[QScapes] Live recording write error: %s\n", sf_strerror(rec->sf));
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

int ps_engine_rec_start(PsEngine *eng, const char *out_path, const char *title, double max_sec) {
    if (!eng || !out_path || out_path[0] == '\0') {
        return -1;
    }
    if (eng->rec != NULL) {
        return -1;
    }

    int sr_i = atomic_load_explicit(&eng->sample_rate, memory_order_relaxed);
    double sr = (sr_i > 0) ? (double)sr_i : 48000.0;
    SNDFILE *sf = open_output_audio(out_path, sr, title);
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
    eng->last_rec_dropped = 0;

    eng->rec = rec;
    if (pthread_create(&rec->thread, NULL, rec_writer_thread_fn, rec) != 0) {
        fprintf(stderr, "[QScapes] Failed to spawn live recorder writer thread\n");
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
    uint64_t dropped = atomic_load_explicit(&rec->dropped_frames, memory_order_relaxed);
    eng->last_rec_dropped = dropped;
    eng->rec = NULL;
    atomic_store_explicit(&eng->rec_state, PS_REC_IDLE, memory_order_seq_cst);

    if (!drained) {
        fprintf(stderr, "[QScapes] Warning: live recorder RT drain timed out; leaking recorder struct for safety\n");
    }
    if (dropped > 0) {
        fprintf(stderr, "[QScapes] Warning: live recorder dropped %llu frames due to disk I/O stall\n", (unsigned long long)dropped);
    }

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

/** @brief Returns the number of frames dropped due to ring overruns during the most recent live recording. */
uint64_t ps_engine_rec_dropped(PsEngine *eng) {
    return eng ? eng->last_rec_dropped : 0u;
}

static void put_be32(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)((v >> 24) & 0xFFu);
    dst[1] = (uint8_t)((v >> 16) & 0xFFu);
    dst[2] = (uint8_t)((v >> 8) & 0xFFu);
    dst[3] = (uint8_t)(v & 0xFFu);
}

static uint32_t get_be32(const uint8_t *src) {
    return ((uint32_t)src[0] << 24) | ((uint32_t)src[1] << 16) | ((uint32_t)src[2] << 8) | (uint32_t)src[3];
}

int ps_flac_embed_png(const char *flac_path, const uint8_t *png_data, size_t png_len) {
    static const uint8_t PNG_SIG[8] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    if (!flac_path || flac_path[0] == '\0' || !png_data || png_len < 26 || png_len > 0xF00000u) {
        return -1;
    }
    if (memcmp(png_data, PNG_SIG, 8) != 0) {
        return -1;
    }

    FILE *in = fopen(flac_path, "rb");
    if (!in) {
        return -1;
    }

    uint8_t head[42];
    if (fread(head, 1, sizeof(head), in) != sizeof(head) || memcmp(head, "fLaC", 4) != 0) {
        fclose(in);
        return 0;
    }
    uint8_t btype = head[4] & 0x7Fu;
    uint32_t blen = ((uint32_t)head[5] << 16) | ((uint32_t)head[6] << 8) | (uint32_t)head[7];
    if (btype != 0u || blen != 34u) {
        fclose(in);
        return -1;
    }

    size_t tmp_sz = strlen(flac_path) + 32u;
    char *tmp_path = (char *)malloc(tmp_sz);
    if (!tmp_path) {
        fclose(in);
        return -1;
    }
    snprintf(tmp_path, tmp_sz, "%s.cover.%ld", flac_path, (long)getpid());

    FILE *out = fopen(tmp_path, "wb");
    if (!out) {
        free(tmp_path);
        fclose(in);
        return -1;
    }

    int was_last = (head[4] & 0x80u) != 0u;
    head[4] &= 0x7Fu;

    uint32_t img_w = get_be32(png_data + 16);
    uint32_t img_h = get_be32(png_data + 20);
    uint32_t bpc = (uint32_t)png_data[24];
    uint32_t ctype = (uint32_t)png_data[25];
    uint32_t ch = (ctype == 6u) ? 4u : ((ctype == 2u) ? 3u : ((ctype == 4u) ? 2u : 1u));
    uint32_t depth = bpc * ch;

    uint32_t payload_len = 41u + (uint32_t)png_len;
    uint8_t pic_hdr[4 + 41];
    pic_hdr[0] = (uint8_t)((was_last ? 0x80u : 0x00u) | 6u);
    pic_hdr[1] = (uint8_t)((payload_len >> 16) & 0xFFu);
    pic_hdr[2] = (uint8_t)((payload_len >> 8) & 0xFFu);
    pic_hdr[3] = (uint8_t)(payload_len & 0xFFu);
    put_be32(pic_hdr + 4, 3u);
    put_be32(pic_hdr + 8, 9u);
    memcpy(pic_hdr + 12, "image/png", 9);
    put_be32(pic_hdr + 21, 0u);
    put_be32(pic_hdr + 25, img_w);
    put_be32(pic_hdr + 29, img_h);
    put_be32(pic_hdr + 33, depth);
    put_be32(pic_hdr + 37, 0u);
    put_be32(pic_hdr + 41, (uint32_t)png_len);

    int err = 0;
    if (fwrite(head, 1, sizeof(head), out) != sizeof(head) || fwrite(pic_hdr, 1, sizeof(pic_hdr), out) != sizeof(pic_hdr) ||
        fwrite(png_data, 1, png_len, out) != png_len) {
        err = 1;
    }

    uint8_t buf[65536];
    size_t n;
    while (!err && (n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            err = 1;
        }
    }
    if (ferror(in) || ferror(out)) {
        err = 1;
    }
    fclose(in);
    if (fclose(out) != 0) {
        err = 1;
    }

    if (err || rename(tmp_path, flac_path) != 0) {
        unlink(tmp_path);
        free(tmp_path);
        return -1;
    }
    free(tmp_path);
    return 0;
}
