/**
 * @file ui_internal.h
 * @brief Shared UI state structs, inline Cairo helpers, and cross-module prototypes
 *        for the modular QScapes GTK4 host.
 */

#ifndef QS_UI_INTERNAL_H
#define QS_UI_INTERNAL_H

#include "engine.h"
#include <gtk/gtk.h>
#include <jack/jack.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define PS_PATH_MAX 1024

typedef struct LabApp LabApp;

typedef struct {
    LabApp *app;
    int idx;
    char file_path[PS_PATH_MAX];
    GtkWidget *load_btn;
    GtkWidget *prev_btn;
    GtkWidget *next_btn;
    GtkWidget *file_label;
    GtkWidget *pos_area;
    GtkWidget *drift_label;
    GtkWidget *mute_btn;
    GtkWidget *frz_btn;
    GtkWidget *pp_btn;
    GtkWidget *kl_btn;
    GtkWidget *dr_btn;
    GtkWidget *lvl_sc;
    GtkWidget *str_sc;
    GtkWidget *pit_sc;
    GtkWidget *ton_sc;
    GtkWidget *hpf_sc;
    GtkWidget *shm_sc;
    GtkWidget *fif_sc;
    GtkWidget *sub_sc;
    float vis_pos;
    int last_pitch_sig;
} LayerUI;

struct LabApp {
    jack_client_t *client;
    jack_port_t *out_l;
    jack_port_t *out_r;
    double sample_rate;
    _Atomic int jack_lost;
    _Atomic int jack_sr;
    PsEngine *eng;
    PsParams *p;

    int config_loading;
    int rec_ui_sync;
    int key_lead_sync;
    char custom_path[PS_CUSTOM_SLOTS][PS_PATH_MAX];
    char bank_dir_a[PS_PATH_MAX];
    char bank_dir_b[PS_PATH_MAX];
    char bank_dir_d[PS_CUSTOM_SLOTS][PS_PATH_MAX];
    char last_dir_a[PS_PATH_MAX];
    char last_dir_b[PS_PATH_MAX];
    char last_dir_d[PS_CUSTOM_SLOTS][PS_PATH_MAX];
    char last_dir_out[PS_PATH_MAX];
    char sessions_dir[PS_PATH_MAX];
    char bundle_tmp_dir[PS_PATH_MAX];
    char rec_path[PS_PATH_MAX];
    char session_name[256];
    char session_path[PS_PATH_MAX];
    uint64_t saved_session_hash;
    int pending_after_save;
    int force_close;

    GtkWidget *window;
    GtkWidget *help_win;
    GtkWidget *settings_win;
    GtkWidget *settings_lbl[6];
    GtkWidget *trash_win;
    GtkWidget *trash_list_box;
    GtkWidget *trash_empty_btn;
    GtkWidget *trash_btn;
    GtkWidget *playlist_win[PS_CUSTOM_SLOTS];
    GtkWidget *playlist_list[PS_CUSTOM_SLOTS];
    GtkWidget *playlist_hdr[PS_CUSTOM_SLOTS];
    GtkWidget *top_bar;
    GtkWidget *play_btn;
    GtkWidget *rec_btn;
    GtkWidget *sess_prev_btn;
    GtkWidget *sess_next_btn;
    GtkWidget *key_drop;
    GtkWidget *key_auto_chk;
    GtkWidget *mode_drop;
    GtkWidget *mode_auto_chk;
    GtkWidget *ref_a_btn;
    GtkWidget *ref_a_spin;
    GtkWidget *time_label;
    GtkWidget *meter_area;

    GtkWidget *rain_btn;
    GtkWidget *rain_sc;
    GtkWidget *waves_btn;
    GtkWidget *waves_sc;
    GtkWidget *creek_btn;
    GtkWidget *creek_sc;
    GtkWidget *cymbal_btn;
    GtkWidget *cymbal_sync_btn;
    GtkWidget *cymbal_nudge_rst;
    GtkWidget *cymbal_bank_lbl;
    GtkWidget *cymbal_bpm_lbl;
    GtkWidget *cymbal_sc;

    GtkWidget *mel_en_btn[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_test_btn[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_fx_btn[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_rep_drop[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_lvl_sc[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_spc_sc[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_spc_lbl[PS_MEL_VOICE_COUNT];

    GtkWidget *custom_load_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_prev_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_next_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_mute_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_file_label[PS_CUSTOM_SLOTS];
    GtkWidget *custom_test_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_loop_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_kl_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_fx_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_wide_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_rep_drop[PS_CUSTOM_SLOTS];
    GtkWidget *custom_lvl_sc[PS_CUSTOM_SLOTS];
    GtkWidget *custom_spc_title[PS_CUSTOM_SLOTS];
    GtkWidget *custom_spacing_sc[PS_CUSTOM_SLOTS];
    GtkWidget *custom_spacing_lbl[PS_CUSTOM_SLOTS];
    GtkWidget *dis_sc;
    GtkWidget *d_tone_sc;

    GtkWidget *sieve_btn;
    GtkWidget *rnd_btn;
    GtkWidget *brt_sc;
    GtkWidget *tlfo_sc;
    GtkWidget *swl_sc;
    GtkWidget *drh_sc;
    GtkWidget *vol_sc;
    GtkWidget *mood_sc;
    GtkWidget *mood_cloud_area;

    GtkWidget *fxt_drop;
    GtkWidget *rev_mix_sc;
    GtkWidget *rev_dec_sc;
    GtkWidget *dly_mix_sc;
    GtkWidget *dly_ms_sc;
    GtkWidget *dly_fb_sc;
    GtkWidget *space_tone_sc;

    GtkWidget *bank_a_btn;
    GtkWidget *bank_b_btn;
    GtkWidget *bank_d_btn[PS_CUSTOM_SLOTS];
    GtkWidget *roll_btn;
    GtkWidget *auto_btn;
    GtkWidget *dur_sc;
    GtkWidget *dur_val_lbl;
    GtkWidget *fade_btn;
    GtkWidget *exp_btn;
    GtkWidget *new_sess_btn;
    GtkWidget *load_sess_btn;
    GtkWidget *save_sess_btn;
    GtkWidget *status_bar;
    GtkWidget *status_label;

    int dur_min;
    int rec_dur_min;
    int song_fade;
    int master_auto;
    int solo_target;
    int randomize_mode;
    int rain_mode;
    int waves_mode;
    int creek_mode;
    int cymbal_mode;
    int cymbal_click_dir;
    int cymbal_nudge;
    int cymbal_sync_mode;
    int cymbal_sync_ratio;
    int last_cym_bpm_sig;
    int mel_mode[PS_MEL_VOICE_COUNT];
    int mel_fx_mode[PS_MEL_VOICE_COUNT];
    int custom_key_mode[PS_CUSTOM_SLOTS];
    int custom_fx_mode[PS_CUSTOM_SLOTS];
    int custom_loop_mode[PS_CUSTOM_SLOTS];
    int pending_roll[PS_LAYER_COUNT];
    int pending_roll_rnd[PS_LAYER_COUNT];
    int pending_roll_d[PS_CUSTOM_SLOTS];
    int custom_swap_phase[PS_CUSTOM_SLOTS];
    uint32_t custom_swap_wraps[PS_CUSTOM_SLOTS];
    double custom_swap_wait_sec[PS_CUSTOM_SLOTS];
    double custom_rest_target[PS_CUSTOM_SLOTS];
    uint32_t custom_rest_drift_seq[PS_CUSTOM_SLOTS];
    uint32_t last_cust_accent_done[PS_CUSTOM_SLOTS];
    char pending_path[PS_LAYER_COUNT][PS_PATH_MAX];
    char pending_path_d[PS_CUSTOM_SLOTS][PS_PATH_MAX];
    int last_mel_spc_sig[PS_MEL_VOICE_COUNT];
    int last_cust_spc_sig[PS_CUSTOM_SLOTS];
    int last_cust_key_sig[PS_CUSTOM_SLOTS];
    double custom_accent_spc[PS_CUSTOM_SLOTS];
    double custom_swap_sec[PS_CUSTOM_SLOTS];
    double custom_drift_len[PS_CUSTOM_SLOTS];
    int custom_spc_sync[PS_CUSTOM_SLOTS];
    GPtrArray *custom_pool[PS_CUSTOM_SLOTS];
    int custom_pool_idx[PS_CUSTOM_SLOTS];
    char custom_info_raw[PS_CUSTOM_SLOTS][256];
    _Atomic int export_active;
    _Atomic int export_thread_busy;
    _Atomic int export_cancel;
    _Atomic float export_progress;

    LayerUI layer_ui[PS_LAYER_COUNT];
    guint timer_id;
    guint lead_commit_timer_id;
    int lead_commit_slot;
    GCancellable *mp3_cancellable;
    double key_auto_sec;
    double mode_auto_sec;
    double swap_cooldown_sec;
    int pending_key_auto;
    int pending_mode_auto;
    double key_defer_sec;
    double mode_defer_sec;
    double auto_a_sec;
    double auto_b_sec;
    double auto_d_sec[PS_CUSTOM_SLOTS];

    float vis_l;
    float vis_r;
    float peak_hold_l;
    float peak_hold_r;
    gint64 peak_hold_time_l;
    gint64 peak_hold_time_r;
    double play_elapsed_sec;
    gint64 last_play_us;
    int last_time_sig;
    float vis_mood;
    float vis_cloud_pulse;
    float vis_beat;
};

typedef struct {
    _Atomic float *target_f;
    GtkWidget *val_label;
    const char *fmt;
    float scale;
} SliderBind;

/** @brief Appends a rounded rectangle path to a Cairo context. */
static inline void ui_cairo_rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    double rad = fmin(r, fmin(w * 0.5, h * 0.5));
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - rad, y + rad, rad, -M_PI * 0.5, 0.0);
    cairo_arc(cr, x + w - rad, y + h - rad, rad, 0.0, M_PI * 0.5);
    cairo_arc(cr, x + rad, y + h - rad, rad, M_PI * 0.5, M_PI);
    cairo_arc(cr, x + rad, y + rad, rad, M_PI, M_PI * 1.5);
    cairo_close_path(cr);
}

/** @brief Returns 1 if Layer A or Layer B is loaded, unmuted, and has Pitch Drift enabled. */
static inline int ui_any_ab_drift(const LabApp *a) {
    if (!a || !a->p) {
        return 0;
    }
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        if (atomic_load_explicit(&a->p->layer[l].ui_loaded, memory_order_relaxed) &&
            !atomic_load_explicit(&a->p->layer[l].mute, memory_order_relaxed) &&
            atomic_load_explicit(&a->p->layer[l].drift_on, memory_order_relaxed)) {
            return 1;
            }
    }
    return 0;
}

/** @brief Returns the natural ambient default BPM for Rhythm modes 1..10 (Digital + Analog). */
static inline double ui_rhythm_default_bpm(int mode) {
    static const double DEF_BPM[PS_RHYTHM_TOTAL_COUNT + 1] = {108.0, 108.0, 108.0, 80.0, 101.0, 110.0, 99.0, 101.0, 105.5, 140.0, 95.5};
    if (mode < 0 || mode > PS_RHYTHM_TOTAL_COUNT) {
        return 108.0;
    }
    return DEF_BPM[mode];
}

/** @brief Closes a transient popup window when Escape is pressed. */
gboolean on_help_key_pressed(GtkEventControllerKey *ctrl, guint keyval, guint keycode, GdkModifierType state, gpointer data);

/** @brief Opens (or focuses) the QScapes visual Help & Guide window (F1 / ? Help). */
void on_help_clicked(GtkButton *btn, gpointer data);

/** @brief Wraps a title in a high-contrast shaded card with role accent stripe. */
GtkWidget *make_section_card(const char *title, const char *accent_css);

/** @brief Sets gtk_file_dialog_set_initial_folder() if dir_path is an existing directory. */
void set_dialog_initial_dir(GtkFileDialog *dlg, const char *dir_path);

/** @brief Sets initial folder for Rec/Export dialogs, falling back to Music or Home when unset. */
void set_dialog_initial_out_dir(GtkFileDialog *dlg, const char *dir_path);

/** @brief Refreshes all Sample Bank button labels and counts. */
void update_bank_buttons(LabApp *a);

/** @brief Returns the configured or default Sessions directory path (creating it if needed). */
char *get_sessions_dir(LabApp *a);

/** @brief Persists the active QScapes configuration to disk. */
void save_config(LabApp *a);

/** @brief Refreshes path labels inside the Settings dialog if it is currently open. */
void update_settings_labels(LabApp *a);

/** @brief Opens the Folder Settings dialog (also shown automatically on fresh first start). */
void open_settings_dialog(LabApp *a, int first_run);

/** @brief Click handler for the bottom-bar Folder Settings button. */
void on_settings_clicked(GtkButton *btn, gpointer data);

/** @brief Displays an error message in the bottom status bar with red error highlighting. */
void set_status_err(LabApp *a, const char *msg);

/** @brief Sets the status bar label with a medium-bold topic prefix and Pango-escaped value. */
void set_status_kv(LabApp *a, const char *topic, const char *val);

/** @brief Updates the main window titlebar with the active session name or "Unsaved Session". */
void update_window_title(LabApp *a);

/** @brief Sets Concert Pitch Reference A (415.0 .. 466.0 Hz) and syncs the top-bar button and popover spinbutton. */
void set_ref_a_hz(LabApp *a, double hz);

/** @brief Updates Layer D2 & D3 Test button sensitivity based on loaded and Loop state. */
void update_test_buttons(LabApp *a);

/** @brief Clears Layer D slot s's curated playlist, optionally rescuing non-active bundled clips to Trash. */
void clear_custom_pool(LabApp *a, int s, int rescue_bundled);

/** @brief Clears Layer D slot s (audio + playlist), rescuing bundled clips to Trash and saving config. */
void clear_custom_slot(LabApp *a, int s);

/** @brief Appends one or more audio file paths to slot s's playlist (promoting a single clip if needed). */
void ui_playlist_append_paths(LabApp *a, int s, GPtrArray *paths);

/** @brief Appends a single audio file path to slot s's playlist (promoting a single clip to a playlist if needed). */
void ui_playlist_append_one(LabApp *a, int s, const char *path);

/** @brief Refreshes a Layer D slot's filename label (with [idx/N] prefix and full playlist tooltip when pooled). */
void update_custom_file_label(LabApp *a, int s);

/** @brief Opens (or focuses) the non-modal Playlist Manager window for Layer D1 (slot 0) or D2 (slot 1). */
void open_playlist_dialog(LabApp *a, int s);

/** @brief Rebuilds the Playlist Manager list rows if the dialog is currently open for slot s. */
void refresh_playlist_dialog(LabApp *a, int s);

/** @brief Updates the bottom-bar Session Trash button label and tooltip count. */
void update_trash_btn(LabApp *a);

/** @brief Copies a replaced or cleared bundled session clip (/tmp/qscapes_bundle_*) into managed trash. */
void trash_rescue_file(LabApp *a, const char *path, const char *slot_tag);

/** @brief Opens the in-app Session Audio Trash dialog for restoring rescued bundled clips. */
void on_trash_clicked(GtkButton *btn, gpointer data);

/** @brief Switches the bottom status bar between normal ready tint and red error tint. */
void set_status_bar_err(LabApp *a, int is_err);

/** @brief Attaches a single named glob filter list to a GtkFileDialog. */
void set_dialog_filter(GtkFileDialog *dlg, const char *name, const char *const *patterns);

/** @brief Maps a Layer D custom-slot widget pointer to its slot index (0..1), or -1 if not found. */
int find_cust_widget_idx(GtkWidget *const arr[PS_CUSTOM_SLOTS], GtkWidget *w);

/** @brief Returns 1 if path is currently a member of Layer D slot s's curated playlist. */
int path_in_custom_pool(LabApp *a, int s, const char *path);

/** @brief Verifies playlist files on disk, auto-healing moved files via Bank D1/D2 and pruning missing ones. */
int heal_custom_pool(LabApp *a, int s);

/** @brief Switches the Layer D right-hand slider between Accent Spc (1-60 s), Loop Swap (1-240 s / Hold), and Drift Len (4-60 s / Full). */
void sync_custom_timing_ui(LabApp *a, int s);

/** @brief Sets Layer C Rain / Waves / Creek / Rhythm mode, free-run tempo nudge, and synced ratio. */
void set_rain_mode(LabApp *a, int mode);
void set_waves_mode(LabApp *a, int mode);
void set_creek_mode(LabApp *a, int mode);
void set_cymbal_mode(LabApp *a, int mode);
/** @brief Sets Rhythm sync source (0 = Auto, 1 = D1, 2 = D2, 3 = Free). */
void set_cymbal_sync_mode(LabApp *a, int sync_mode);
void set_cymbal_nudge(LabApp *a, int nudge);
void set_cymbal_sync_ratio(LabApp *a, int ratio);

/** @brief Sets Layer D1 procedural voice variant (0..3). */
void set_mel_mode(LabApp *a, int v, int mode);

/** @brief Stops active recording or performs a full stop/reset when idle. */
void on_stop_clicked(GtkButton *btn, gpointer data);

/** @brief Returns 1 if filename has a supported audio extension (.wav/.flac/.mp3/.ogg). */
int is_audio_ext(const char *name);

/** @brief Bank folder button click handlers. */
void on_bank_a_clicked(GtkButton *btn, gpointer data);
void on_bank_b_clicked(GtkButton *btn, gpointer data);
void on_bank_d1_clicked(GtkButton *btn, gpointer data);
void on_bank_d2_clicked(GtkButton *btn, gpointer data);

/** @brief Bank/Playlist load, roll, step, and auto-rotation handlers. */
int load_bank_file_ab(LabApp *a, int layer_idx, const char *path, int randomize, int reset_tone);
int roll_layer_ab(LabApp *a, int layer_idx, int randomize, int reset_tone);
int load_bank_file_d(LabApp *a, int slot, const char *path, int audition);
int roll_layer_d(LabApp *a, int slot);
void on_layer_prev_clicked(GtkButton *btn, gpointer data);
void on_layer_next_clicked(GtkButton *btn, gpointer data);
void on_custom_prev_clicked(GtkButton *btn, gpointer data);
void on_custom_next_clicked(GtkButton *btn, gpointer data);
void on_roll_clicked(GtkButton *btn, gpointer data);
void on_master_auto_toggled(GtkToggleButton *btn, gpointer data);

/** @brief Config & session persistence, bundle temp cleanup, and session dialogs. */
char *get_config_path(void);
void cleanup_bundle_tmp_dir(LabApp *a);
void purge_stale_bundle_tmp_dirs(void);
int resolve_session_audio_path(const char *extract_dir, const char *raw_val, const char *bank_dir, char *out_path, size_t out_sz);
void on_new_session_clicked(GtkButton *btn, gpointer data);
int load_config_from_path(LabApp *a, const char *path, int is_session);
void load_config(LabApp *a);
void quick_save_session(LabApp *a);
void on_save_session_clicked(GtkButton *btn, gpointer data);
void on_load_session_clicked(GtkButton *btn, gpointer data);
void on_prev_session_clicked(GtkButton *btn, gpointer data);
void on_next_session_clicked(GtkButton *btn, gpointer data);
void mark_session_clean(LabApp *a);
int is_session_dirty(LabApp *a);
gboolean on_window_close_request(GtkWindow *win, gpointer data);

/** @brief Appends a labeled horizontal slider bound to an _Atomic float. */
GtkWidget *add_slider_row(GtkWidget *grid, int row, const char *label, double lo, double hi, double step, double init_v, const char *fmt, float scale,
                          _Atomic float *target, const char *tooltip);

/** @brief Stores the parent directory of file_path into dest (PS_PATH_MAX). */
void remember_parent_dir(char *dest, const char *file_path);

/** @brief Layer C, Layer D1/D2/D3, VU meter, Scene Morph, and Layer A/B panel callbacks. */
void attach_rclick_off(GtkWidget *btn, GCallback cb, gpointer data);
void set_randomize_mode(LabApp *a, int mode);
void on_randomize_clicked(GtkButton *btn, gpointer data);
void on_randomize_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data);
void on_cymbal_btn_pressed(GtkGestureClick *g, int n, double x, double y, gpointer data);
void on_bed_clicked(GtkButton *btn, gpointer data);
void on_bed_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data);
void on_cymbal_sync_clicked(GtkButton *btn, gpointer data);
void on_cymbal_sync_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data);
void on_cymbal_sync_clicked(GtkButton *btn, gpointer data);
void on_cymbal_sync_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data);
void on_cymbal_nudge_dec_clicked(GtkButton *btn, gpointer data);
void on_cymbal_nudge_rst_clicked(GtkButton *btn, gpointer data);
void on_cymbal_nudge_inc_clicked(GtkButton *btn, gpointer data);
void on_mel_en_clicked(GtkButton *btn, gpointer data);
void on_mel_en_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data);
void on_mel_test_clicked(GtkButton *btn, gpointer data);
void set_mel_fx_mode(LabApp *a, int v, int mode);
void on_mel_fx_clicked(GtkButton *btn, gpointer data);
void on_mel_fx_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data);
void on_mel_repeats_changed(GObject *obj, GParamSpec *pspec, gpointer data);
void on_custom_test_clicked(GtkButton *btn, gpointer data);
void on_custom_mute_toggled(GtkToggleButton *btn, gpointer data);
void set_solo_target(LabApp *a, int target);
void attach_mute_solo(LabApp *a, GtkWidget *btn, int target);
void on_custom_timing_changed(GtkRange *range, gpointer data);
void set_custom_loop_mode(LabApp *a, int s, int mode);
void on_custom_loop_clicked(GtkButton *btn, gpointer data);
void on_custom_loop_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data);
void cancel_custom_lead_commit(LabApp *a);
void set_custom_key_mode(LabApp *a, int s, int mode);
void apply_custom_key_lead(LabApp *a, int s);
int ui_load_custom_slot(LabApp *a, int s, const char *path, char *out_info, size_t info_sz);
void on_custom_keylock_clicked(GtkButton *btn, gpointer data);
void on_custom_keylock_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data);
void set_custom_fx_mode(LabApp *a, int s, int mode);
void on_custom_fx_clicked(GtkButton *btn, gpointer data);
void on_custom_fx_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data);
void on_custom_wide_toggled(GtkToggleButton *btn, gpointer data);
void on_custom_repeats_changed(GObject *obj, GParamSpec *pspec, gpointer data);
void on_custom_load_clicked(GtkButton *btn, gpointer data);
void on_meter_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data);
void on_mood_cloud_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data);
gboolean on_custom_drop(GtkDropTarget *target, const GValue *value, double x, double y, gpointer data);
GtkWidget *build_layer_panel(LabApp *a, int idx);

#endif
