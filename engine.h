/**
 * @file engine.h
 * @brief Lock-free, RT-safe pure-C Dual-Layer PaulStretch spectral drone engine
 *        with Layer C atmospheric beds, Layer D accents/custom sample, and Post-Cloud Space.
 */

#ifndef PS_ENGINE_H
#define PS_ENGINE_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define PS_LAYER_A 0
#define PS_LAYER_B 1
#define PS_LAYER_COUNT 2

typedef struct PsEngine PsEngine;

/** @brief Available FFT window sizes (power of 2; hop = window / 2). */
typedef enum {
    PS_WIN_16384 = 0, /**< ~0.34 s @ 48 kHz (classic PaulStretch) */
    PS_WIN_32768 = 1  /**< ~0.68 s @ 48 kHz (ultra-smooth cloud) */
} PsWinSize;

/** @brief Musical scale / mode presets for Modal Sieve and Mode-Aware Drift. */
typedef enum {
    PS_SCALE_MINOR = 0,      /**< Natural Minor (Aeolian) */
    PS_SCALE_MAJOR = 1,      /**< Major (Ionian) */
    PS_SCALE_DORIAN = 2,     /**< Dorian */
    PS_SCALE_LYDIAN = 3,     /**< Lydian */
    PS_SCALE_PHRYGIAN = 4,   /**< Phrygian */
    PS_SCALE_PHRYG_DOM = 5,  /**< Phrygian Dominant (Arabian) */
    PS_SCALE_HARM_MINOR = 6, /**< Harmonic Minor */
    PS_SCALE_COUNT = 7
} PsScaleMode;

/** @brief Independent Layer D1 procedural voice indices. */
typedef enum {
    PS_MEL_VOICE_BELL = 0,    /**< Sparse key/mode-tuned bronze chime bell */
    PS_MEL_VOICE_BOWL = 1,    /**< Sparse key/mode-tuned beating singing bowl */
    PS_MEL_VOICE_SPARKLE = 2, /**< High-register crystalline twinkle cluster */
    PS_MEL_VOICE_THUNDER = 3, /**< Rolling low-passed distant thunder rumble */
    PS_MEL_VOICE_COUNT = 4
} PsMelVoice;

/** @brief Legacy melodic / procedural accent modes for config backward compatibility. */
typedef enum {
    PS_MELODIC_OFF = 0,     /**< Disabled */
    PS_MELODIC_BELL = 1,    /**< Sparse key/mode-tuned bronze chime bell */
    PS_MELODIC_BOWL = 2,    /**< Sparse key/mode-tuned beating singing bowl */
    PS_MELODIC_SPARKLE = 3, /**< High-register crystalline twinkle cluster */
    PS_MELODIC_THUNDER = 4, /**< Rolling low-passed distant thunder rumble */
    PS_MELODIC_AUTO = 5,    /**< Legacy auto-rotate value (maps to PS_MEL_MASK_ALL) */
    PS_MELODIC_COUNT = 6
} PsMelodicMode;

#define PS_MEL_MASK_BELL (1u << 0)
#define PS_MEL_MASK_BOWL (1u << 1)
#define PS_MEL_MASK_SPARKLE (1u << 2)
#define PS_MEL_MASK_THUNDER (1u << 3)
#define PS_MEL_MASK_ALL 0x0Fu

/** @brief Lock-free parameters for a single independent Layer D1 procedural voice. */
typedef struct {
    _Atomic int enabled;      /**< 1 = voice active */
    _Atomic int fx;           /**< 1 = route voice to Post-Cloud Space */
    _Atomic int on_drift;     /**< 1 = trigger on Layer A/B pitch-drift shifts */
    _Atomic int repeats;      /**< Strikes per trigger 1 .. 3 (ignored on Thunder) */
    _Atomic int trig;         /**< UI -> RT manual test strike trigger (1 = strike now) */
    _Atomic float level;      /**< Voice gain 0.0 .. 1.0 */
    _Atomic float spacing;    /**< Auto-trigger interval 1.0 .. 60.0 s */
    _Atomic float ui_elapsed; /**< RT -> UI elapsed seconds since last trigger */
    _Atomic float ui_next; /**< RT -> UI active target interval in seconds */
} PsMelVoiceParams;

#define PS_CUSTOM_SLOTS 2

/** @brief Lock-free parameters for a single Layer D external sample slot (D2 / D3). */
typedef struct {
    _Atomic int mute; /**< 1 = mute slot output (keeps loop phase-aligned) */
    _Atomic int loop; /**< 0 = Accent (capped 12 s), 1 = Continuous Loop */
    _Atomic int key_lock; /**< 1 = auto-transpose detected root to target_key */
    _Atomic int fx; /**< 1 = route to Post-Cloud Space when active */
    _Atomic int on_drift; /**< 1 = trigger on pitch-drift shifts (Accent mode) */
    _Atomic int repeats; /**< Strikes per trigger 1 .. 3 (Accent mode) */
    _Atomic float spacing; /**< Auto-trigger interval 1.0 .. 60.0 s (Accent mode) */
    _Atomic float level; /**< Custom sample gain 0.0 .. 1.0 */
    _Atomic int loaded; /**< 1 if a custom sample is loaded */
    _Atomic int detected_pc; /**< Detected root pitch class (0..11) or -1 */
    _Atomic int trig; /**< UI -> RT one-shot manual test trigger */
    _Atomic int swap_mute; /**< 1 = smooth 2.0 s fade-out for Loop swap */
    _Atomic float ui_swap_gain; /**< Current custom swap fade envelope 0.0 .. 1.0 */
    _Atomic float ui_elapsed; /**< RT -> UI elapsed seconds since last trigger */
    _Atomic float ui_next; /**< RT -> UI active target interval in seconds */
} PsCustomParams;

/** @brief Lock-free parameters for a single PaulStretch layer. */
typedef struct {
    _Atomic int mute; /**< 1 = mute layer output (keeps playhead aligned) */
    _Atomic int freeze; /**< 1 = lock readhead at current position */
    _Atomic int ping_pong; /**< 1 = bounce at file edges, 0 = wrap */
    _Atomic int key_lock;     /**< 1 = auto-transpose detected root to target_key */
    _Atomic int drift_on;     /**< 1 = slow mode-aware harmonic pitch drift, 0 = static */
    _Atomic float level;      /**< Independent layer gain 0.0 .. 2.0 (1.0 = unity) */
    _Atomic float stretch;    /**< Stretch factor 1.0 .. 100.0 */
    _Atomic float pitch_semi; /**< Base pitch shift -12.0 .. +12.0 semitones */
    _Atomic float tone_hz;    /**< Spectral low-pass warmth 400 .. 14000 Hz */
    _Atomic float hpf_hz; /**< Spectral high-pass pocket 20 .. 1200 Hz */
    _Atomic float shimmer; /**< +1 octave spectral blend 0.0 .. 1.0 */
    _Atomic float fifth; /**< +5th (3:2) harmonic spectral blend 0.0 .. 1.0 */
    _Atomic float sub_oct; /**< -1 octave spectral blend 0.0 .. 1.0 */

    /* UI -> Worker seek request (-1.0 = none, 0.0..1.0 = normalized target) */
    _Atomic float seek_req;
    _Atomic float trim_start; /**< Normalized playback start trim 0.0 .. 0.98 */
    _Atomic float trim_end; /**< Normalized playback end trim 0.02 .. 1.0 */
    _Atomic int swap_mute; /**< 1 = smooth 2.5 s fade-out for Roll / Auto swap */

    /* Worker / RT -> UI telemetry */
    _Atomic float ui_pos_norm;   /**< Current playhead position 0.0 .. 1.0 */
    _Atomic float ui_drift_semi; /**< Active auto-drift offset in semitones */
    _Atomic float ui_swap_gain;  /**< Current swap fade envelope 0.0 .. 1.0 */
    _Atomic int ui_detected_pc;  /**< Detected root pitch class (0..11), or -1 if atonal/empty */
    _Atomic int ui_loaded;       /**< 1 if a valid audio file is loaded */
} PsLayerParams;

/** @brief Root lock-free parameter block shared across UI, worker, and RT callback. */
typedef struct {
    _Atomic int playing;          /**< 1 = playing, 0 = paused/stopped */
    _Atomic int win_idx;          /**< PsWinSize (0..1) */
    _Atomic int target_key;       /**< Target guitar key pitch class (0..11, 0=C, 9=A) */
    _Atomic int key_auto;         /**< 1 = auto-rotate Target Key over time */
    _Atomic int scale_mode;       /**< PsScaleMode (0..6) */
    _Atomic int mode_auto;        /**< 1 = auto-rotate Scale Mode over time */
    _Atomic int modal_sieve;      /**< 1 = boost in-scale FFT bins & attenuate out-of-scale bins */
    _Atomic int randomize;        /**< 1 = organic random drift intervals & swell timing, 0 = deterministic */
    _Atomic float balance;        /**< -1.0=Layer A only .. 0.0=Equal .. +1.0=Layer B only */
    _Atomic float breathe;        /**< Organic slow cross-breathing depth 0.0 .. 1.0 */
    _Atomic float tone_lfo;       /**< Slow LFO warmth filter sweep depth 0.0 .. 1.0 */
    _Atomic float swell_b;        /**< Layer B pre-FX bloom/gap swell depth 0.0 .. 1.0 */
    _Atomic float drift_hold_sec; /**< Hold duration per pitch-drift step (10.0 .. 60.0 s) */
    _Atomic float volume;         /**< Master output gain 0.0 .. 1.0 */

    /* Post-Cloud Stereo Hall Reverb & Ambient Ping-Pong Delay */
    _Atomic int fx_target;     /**< 0 = Off, 1 = Layer B only, 2 = Both (A + B) */
    _Atomic float rev_mix;     /**< Hall Reverb wet return 0.0 .. 1.0 */
    _Atomic float rev_decay;   /**< Hall Reverb tail length 0.0 .. 1.0 */
    _Atomic float dly_mix;     /**< Ping-Pong Delay wet return 0.0 .. 1.0 */
    _Atomic float dly_time_ms; /**< Ambient delay time 120.0 .. 1200.0 ms */
    _Atomic float dly_fb;      /**< Delay feedback 0.0 .. 0.82 */

    /* Layer C — Independent Atmospheric Beds (Unstretched) */
    /**< 1 = Soft Rain active */
    _Atomic int rain_on;       /**< 1 = Soft Rain active */
    _Atomic float rain_level;  /**< Soft Rain gain 0.0 .. 1.0 */
    _Atomic int waves_on;      /**< 1 = Ocean Waves active */
    _Atomic float waves_level; /**< Ocean Waves gain 0.0 .. 1.0 */
    _Atomic int creek_on;      /**< 1 = Running Creek active */
    _Atomic float creek_level; /**< Running Creek gain 0.0 .. 1.0 */

    /* Layer D1 — Melodic Accent (Distant Bell / Singing Bowl) */
    PsMelVoiceParams mel_voice[PS_MEL_VOICE_COUNT]; /**< Independent Layer D1 voices (Bell, Bowl, Sparkle, Thunder) */
    _Atomic float layer_d_dissolve; /**< Layer D -> Cloud Smear / Dissolve send 0.0 .. 1.0 */
    _Atomic float layer_d_tone_hz; /**< Layer D stereo 1-pole LP warmth 400 .. 14000 Hz */            /**< Layer D -> Cloud Smear / Dissolve send 0.0 .. 1.0 */

    /* Layer D2 — Custom Unstretched Sample (Accent or Loop) */
    PsCustomParams custom[PS_CUSTOM_SLOTS]; /**< Independent Layer D2 & D3 external sample slots */

    _Atomic uint32_t drift_change_seq; /**< Worker -> RT counter incremented on drift steps */
    _Atomic uint32_t stop_reset_seq; /**< UI -> Worker/RT counter incremented on Stop reset */

    PsLayerParams layer[PS_LAYER_COUNT];

    /* RT -> UI telemetry */
    _Atomic float ui_peak_l; /**< Output peak L 0.0 .. 1.0 */
    _Atomic float ui_peak_r; /**< Output peak R 0.0 .. 1.0 */
} PsParams;

/**
 * @brief Creates and starts the Dual-Layer PaulStretch engine and worker thread.
 * @param sample_rate Active JACK sample rate in Hz.
 * @return Newly allocated PsEngine, or NULL on failure.
 */
PsEngine *ps_engine_create(double sample_rate);

/**
 * @brief Stops the worker thread and frees all resources (call after stopping JACK).
 */
void ps_engine_destroy(PsEngine *eng);

/**
 * @brief Returns pointer to the lock-free PsParams block for UI binding.
 */
PsParams *ps_engine_params(PsEngine *eng);

/**
 * @brief Stops playback, resets Layer A/B playheads & drift steps to root, and resets
 *        Layer D accent timers while allowing Reverb/Delay tails to decay naturally.
 */
void ps_engine_stop_reset(PsEngine *eng);

/**
* @brief Loads an audio file (WAV/FLAC/MP3/OGG via libsndfile) into Layer A or B.
*        Safe to call from the UI thread while JACK is running (never locks RT thread).
* @return 0 on success, -1 on error.
*/
int ps_engine_load_file(PsEngine *eng, int layer_idx, const char *path, char *out_info, size_t info_sz);

/**
 * @brief Renders a built-in Layer D procedural seed (Layer A = Bronze Bell, Layer B = Sparkle)
 *        into the layer's spectral buffer for zero-sample first-run playback (UI thread only).
 * @return 0 on success, -1 on error.
 */
int ps_engine_load_builtin(PsEngine *eng, int layer_idx, char *out_info, size_t info_sz);

/**
 * @brief Unloads Layer A or B cleanly so it outputs silence (UI thread only).
 */
void ps_engine_clear_layer(PsEngine *eng, int layer_idx);

/**
 * @brief Returns the loaded source audio duration in seconds for Layer A or B, or 0.0 if empty.
 *        Safe to call from the UI thread (never touches the RT audio thread).
 */
double ps_engine_layer_duration(PsEngine *eng, int layer_idx);

/**
 * @brief Loads an unstretched custom audio file into Layer D2 (slot 0) or D3 (slot 1)
 *        (UI thread only, lock-free RT handshake).
 * @return 0 on success, -1 on error.
 */
int ps_engine_load_custom(PsEngine *eng, int slot, const char *path, char *out_info, size_t info_sz);

/**
 * @brief Unloads a Layer D custom sample slot cleanly (UI thread only, lock-free RT handshake).
 */
void ps_engine_clear_custom(PsEngine *eng, int slot);

/**
 * @brief RT-safe JACK audio callback entry point.
 *        Strictly zero locks, heap allocations, blocking, or I/O.
 */
void ps_engine_process(PsEngine *eng, float *out_l, float *out_r, uint32_t nframes, double sample_rate);

/**
 * @brief Renders a faster-than-realtime stereo track to 24-bit FLAC or WAV.
 *        Safe to call from a background GTask thread; never touches live RT DSP state.
 * @param eng          Engine instance (reads current PsParams and snapshots loaded audio).
 * @param out_path     Destination path (.wav writes 24-bit WAV; otherwise 24-bit FLAC).
 * @param duration_sec Target length in seconds (clamped to 15.0 .. 900.0).
 * @param song_fade    1 = 3 s cosine fade-in & fade-out (song); 0 = 4 s seamless loop crossfade.
 * @param progress     Optional atomic float updated with 0.0 .. 1.0 progress.
 * @param cancel_flag  Optional atomic int; set non-zero to abort and remove partial output.
 * @return 0 on success, 1 if cancelled, -2 if nothing active to export, -1 on I/O or memory error.
 */
int ps_engine_export_file(PsEngine *eng, const char *out_path, double duration_sec, int song_fade, _Atomic float *progress, _Atomic int *cancel_flag);

/**
 * @brief Starts lock-free live stereo recording to 24-bit FLAC or WAV (3 s auto fade-in & fade-out).
 * @param eng          Engine instance.
 * @param out_path     Destination path (.wav writes 24-bit WAV; otherwise 24-bit FLAC).
 * @param max_sec      Auto-stop duration in seconds, or <= 0.0 for unlimited until stopped manually.
 * @return 0 on success, -1 on error.
 */
int ps_engine_rec_start(PsEngine *eng, const char *out_path, double max_sec);

/**
 * @brief Stops live recording cleanly, applies 3 s fade-out to buffered tail, and closes file.
 * @return 0 on clean write, -1 on I/O error or if not recording.
 */
int ps_engine_rec_stop(PsEngine *eng);

/**
 * @brief Queries live recording telemetry (UI thread).
 * @param eng          Engine instance.
 * @param out_elapsed  Optional pointer receiving recorded duration in seconds.
 * @param out_auto_end Optional pointer set to 1 when max_sec was reached and file is ready to finalize.
 * @return 1 if recorder session is active, 0 if idle.
 */
int ps_engine_rec_status(PsEngine *eng, double *out_elapsed, int *out_auto_end);

/**
 * @brief Returns short note name ("C", "C#", ..., "B") for pitch class 0..11, or "--" if invalid.
 */
const char *ps_note_name(int pc);

#endif
