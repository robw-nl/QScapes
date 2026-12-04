/**
 * @file main.c
 * @brief GTK4 + JACK host for QScapes — standalone spectral ambient synthesizer
 *        with theme-safe shaded sections, technical tooltips, decoupled automation,
 *        Live Record, 3 s Song Export, and named Session Save/Load.
 */

#include "engine.h"
#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <gtk/gtk.h>
#include <jack/jack.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PS_PATH_MAX 1024

typedef struct LabApp LabApp;

typedef struct {
    LabApp *app;
    int idx;
    char file_path[PS_PATH_MAX];
    GtkWidget *load_btn;
    GtkWidget *clr_btn;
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

typedef struct {
    double l_lvl[PS_LAYER_COUNT];
    double l_ton[PS_LAYER_COUNT];
    double l_hpf[PS_LAYER_COUNT];
    double l_shm[PS_LAYER_COUNT];
    double l_fif[PS_LAYER_COUNT];
    double l_sub[PS_LAYER_COUNT];
    double rain_lvl;
    double waves_lvl;
    double creek_lvl;
    double d_dis;
    double d_ton;
    double bal;
    double brt;
    double tlfo;
    double swl;
    double rev_mix;
    double rev_dec;
    double dly_mix;
    double dly_fb;
} SceneState;

struct LabApp {
    jack_client_t *client;
    jack_port_t *out_l;
    jack_port_t *out_r;
    double sample_rate;
    PsEngine *eng;
    PsParams *p;

    int config_loading;
    int rec_ui_sync;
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

    GtkWidget *window;
    GtkWidget *help_win;
    GtkWidget *settings_win;
    GtkWidget *settings_lbl[6];
    GtkWidget *play_btn;
    GtkWidget *rec_btn;
    GtkWidget *win_btn;
    GtkWidget *key_drop;
    GtkWidget *key_auto_chk;
    GtkWidget *mode_drop;
    GtkWidget *mode_auto_chk;
    GtkWidget *meter_area;

    /* Layer C widgets */
    GtkWidget *rain_btn;
    GtkWidget *rain_sc;
    GtkWidget *waves_btn;
    GtkWidget *waves_sc;
    GtkWidget *creek_btn;
    GtkWidget *creek_sc;

    /* Layer D1 (Melodic) widgets */
    GtkWidget *mel_en_btn[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_test_btn[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_fx_btn[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_od_btn[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_rep_drop[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_lvl_sc[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_spc_sc[PS_MEL_VOICE_COUNT];
    GtkWidget *mel_spc_lbl[PS_MEL_VOICE_COUNT];

    /* Layer D2 (Custom Sample) widgets */
    GtkWidget *custom_load_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_clr_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_mute_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_file_label[PS_CUSTOM_SLOTS];
    GtkWidget *custom_test_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_loop_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_kl_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_fx_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_ondrift_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_rep_drop[PS_CUSTOM_SLOTS];
    GtkWidget *custom_auto_btn[PS_CUSTOM_SLOTS];
    GtkWidget *custom_lvl_sc[PS_CUSTOM_SLOTS];
    GtkWidget *custom_spacing_sc[PS_CUSTOM_SLOTS];
    GtkWidget *custom_spacing_lbl[PS_CUSTOM_SLOTS];
    GtkWidget *dis_sc;
    GtkWidget *d_tone_sc;

    /* Master & Post-Cloud Space widgets */
    GtkWidget *sieve_btn;
    GtkWidget *rnd_btn;
    GtkWidget *bal_sc;
    GtkWidget *brt_sc;
    GtkWidget *tlfo_sc;
    GtkWidget *swl_sc;
    GtkWidget *drh_sc;
    GtkWidget *vol_sc;

    GtkWidget *fxt_drop;
    GtkWidget *rev_mix_sc;
    GtkWidget *rev_dec_sc;
    GtkWidget *dly_mix_sc;
    GtkWidget *dly_ms_sc;
    GtkWidget *dly_fb_sc;
    GtkWidget *scene_a_btn;
    GtkWidget *scene_b_btn;
    GtkWidget *scene_sc;

    /* Sample Banks (A/B/D), Roll, Master Auto, Duration/Export & Sessions */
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
    int rain_mode;
    int waves_mode;
    int creek_mode;
    int mel_mode[PS_MEL_VOICE_COUNT];
    int custom_auto[PS_CUSTOM_SLOTS];
    int pending_roll[PS_LAYER_COUNT];
    int pending_roll_rnd[PS_LAYER_COUNT];
    int pending_roll_d[PS_CUSTOM_SLOTS];
    int last_mel_spc_sig[PS_MEL_VOICE_COUNT];
    int last_cust_spc_sig[PS_CUSTOM_SLOTS];
    _Atomic int export_active;
    _Atomic int export_thread_busy;
    _Atomic int export_cancel;
    _Atomic float export_progress;

    LayerUI layer_ui[PS_LAYER_COUNT];
    guint timer_id;
    GCancellable *mp3_cancellable;
    double key_auto_sec;
    double mode_auto_sec;
    double auto_a_sec;
    double auto_b_sec;
    double auto_d_sec[PS_CUSTOM_SLOTS];

    float vis_l;
    float vis_r;
    float peak_hold_l;
    float peak_hold_r;
    SceneState scene[2];
    int scene_has[2];
    int scene_morph_dir;
    int scene_ui_sync;
};

typedef struct {
    _Atomic float *target_f;
    GtkWidget *val_label;
    const char *fmt;
    float scale;
} SliderBind;

static void save_config(LabApp *a);
static void update_settings_labels(LabApp *a);
static void on_help_clicked(GtkButton *btn, gpointer data);
static void update_test_buttons(LabApp *a);

static const char *QSCAPES_CSS =
    "window.qs-window {"
    "  background-color: shade(@theme_bg_color, 0.91);"
    "}"
    "window.qs-window button,"
    "window.qs-window dropdown > button {"
    "  min-height: 26px;"
    "  padding-top: 2px;"
    "  padding-bottom: 2px;"
    "}"
    "window.qs-window scale {"
    "  min-height: 21px;"
    "  padding-top: 3px;"
    "  padding-bottom: 3px;"
    "}"
    "window.qs-window scale.qs-center-mark trough {"
    "  background-image: linear-gradient(to right, transparent 49%, alpha(currentColor, 0.68) 49%, alpha(currentColor, 0.68) 51%, transparent 51%);"
    "}"
    ".qs-card {"
    "  background-color: shade(@theme_bg_color, 1.12);"
    "  border: 1px solid alpha(currentColor, 0.14);"
    "  border-radius: 8px;"
    "  padding: 7px 11px;"
    "  box-shadow: 0 1px 2px alpha(#000000, 0.06);"
    "}"
    ".qs-subcard {"
    "  background-color: alpha(currentColor, 0.035);"
    "  border: 1px solid alpha(currentColor, 0.11);"
    "  border-radius: 6px;"
    "  padding: 5px 7px;"
    "}"
    ".qs-bar {"
    "  background-color: shade(@theme_bg_color, 1.12);"
    "  border: 1px solid alpha(currentColor, 0.14);"
    "  border-radius: 8px;"
    "  padding: 5px 10px;"
    "  box-shadow: 0 1px 2px alpha(#000000, 0.05);"
    "}"
    ".qs-bar-ready {"
    "  background-color: mix(shade(@theme_bg_color, 1.12), #1f8a5b, 0.18);"
    "  border-color: alpha(#1f8a5b, 0.65);"
    "}"
    ".qs-bar-rec {"
    "  background-color: alpha(#d63636, 0.14);"
    "  border-color: alpha(#d63636, 0.55);"
    "}"
    ".qs-bar-rec .qs-status-lbl {"
    "  font-weight: 700;"
    "}"
    ".qs-title {"
    "  font-weight: 700;"
    "  font-size: 0.92em;"
    "}"
    ".qs-sec-a { border-left: 3px solid #5a96d8; }"
    ".qs-sec-a scale trough highlight { background-image: none; background-color: alpha(#5a96d8, 0.68); }"
    ".qs-sec-b { border-left: 3px solid #9376dc; }"
    ".qs-sec-b scale trough highlight { background-image: none; background-color: alpha(#9376dc, 0.68); }"
    ".qs-sec-c { border-left: 3px solid #52a3a5; }"
    ".qs-sec-c scale trough highlight { background-image: none; background-color: alpha(#52a3a5, 0.68); }"
    ".qs-sec-d { border-left: 3px solid #dda048; }"
    ".qs-sec-d scale trough highlight { background-image: none; background-color: alpha(#dda048, 0.68); }"
    ".qs-sec-mix { border-left: 3px solid #8292a4; }"
    ".qs-sec-mix scale trough highlight { background-image: none; background-color: alpha(#8292a4, 0.68); }"
    "button.qs-play {"
    "  background-image: none;"
    "  background-color: alpha(#1f8a5b, 0.18);"
    "  border-color: alpha(#1f8a5b, 0.65);"
    "}"
    "button.qs-play:checked {"
    "  background-image: none;"
    "  background-color: #1f8a5b;"
    "  border-color: #166b45;"
    "}"
    "button.qs-play:checked label { color: #ffffff; }"
    "button.qs-rec {"
    "  background-image: none;"
    "  background-color: alpha(#d63636, 0.14);"
    "  border-color: alpha(#d63636, 0.65);"
    "}"
    "button.qs-rec:checked {"
    "  background-image: none;"
    "  background-color: #d63636;"
    "  border-color: #a82424;"
    "}"
    "button.qs-rec:checked label { color: #ffffff; }"
    "button.qs-drift {"
    "  background-image: none;"
    "  background-color: alpha(#3b8eea, 0.10);"
    "  border-color: alpha(#3b8eea, 0.45);"
    "}"
    "button.qs-drift:checked {"
    "  background-image: none;"
    "  background-color: alpha(#3b8eea, 0.30);"
    "  border-color: #2b7bd6;"
    "}"
    "button.qs-toggle {"
    "  background-image: none;"
    "}"
    "button.qs-toggle:checked,"
    "button.qs-toggle.qs-active {"
    "  background-image: none;"
    "  background-color: alpha(#64748b, 0.26);"
    "  border-color: alpha(#475569, 0.65);"
    "}"
    ".qs-help-tv, .qs-help-tv text {"
    "  background-color: transparent;"
    "  color: @theme_fg_color;"
    "}";

/** @brief Wraps a title in a high-contrast shaded card with role accent stripe. */
static GtkWidget *make_section_card(const char *title, const char *accent_css) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_add_css_class(card, "qs-card");
    if (accent_css && accent_css[0] != '\0') {
        gtk_widget_add_css_class(card, accent_css);
    }

    GtkWidget *hdr = gtk_label_new(title);
    gtk_widget_add_css_class(hdr, "qs-title");
    gtk_widget_set_halign(hdr, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(card), hdr);
    return card;
}

static int jack_process_cb(jack_nframes_t nframes, void *arg) {
    LabApp *a = (LabApp *)arg;
    if (!a->eng) {
        return 0;
    }
    float *ol = (float *)jack_port_get_buffer(a->out_l, nframes);
    float *or = (float *)jack_port_get_buffer(a->out_r, nframes);
    if (!ol || !or) {
        return 0;
    }
    ps_engine_process(a->eng, ol, or, (uint32_t)nframes, a->sample_rate);
    return 0;
}

static int jack_open_client(LabApp *a) {
    jack_status_t st = 0;
    a->client = jack_client_open("QScapes", JackNoStartServer, &st);
    if (!a->client) {
        return 0;
    }
    a->sample_rate = (double)jack_get_sample_rate(a->client);
    if (a->sample_rate <= 0.0) {
        a->sample_rate = 48000.0;
    }
    return 1;
}

static int jack_activate_client(LabApp *a) {
    if (!a->client) {
        return 0;
    }
    jack_set_process_callback(a->client, jack_process_cb, a);
    a->out_l = jack_port_register(a->client, "out_L", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    a->out_r = jack_port_register(a->client, "out_R", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    if (!a->out_l || !a->out_r || jack_activate(a->client) != 0) {
        jack_client_close(a->client);
        a->client = NULL;
        return 0;
    }
    const char **ports = jack_get_ports(a->client, NULL, NULL, JackPortIsPhysical | JackPortIsInput);
    if (ports) {
        if (ports[0]) {
            jack_connect(a->client, jack_port_name(a->out_l), ports[0]);
        }
        if (ports[1]) {
            jack_connect(a->client, jack_port_name(a->out_r), ports[1]);
        } else if (ports[0]) {
            jack_connect(a->client, jack_port_name(a->out_r), ports[0]);
        }
        jack_free(ports);
    }
    return 1;
}

static void on_slider_changed(GtkRange *range, gpointer data) {
    SliderBind *b = (SliderBind *)data;
    float v = (float)gtk_range_get_value(range);
    atomic_store_explicit(b->target_f, v, memory_order_relaxed);
    if (b->val_label && b->fmt) {
        char buf[32];
        snprintf(buf, sizeof(buf), b->fmt, v * b->scale);
        gtk_label_set_text(GTK_LABEL(b->val_label), buf);
    }
}

static void free_slider_bind(gpointer data, GClosure *closure) {
    (void)closure;
    g_free(data);
}

/** @brief Appends a labeled horizontal slider bound to an _Atomic float with optional tooltip on label and scale. */
static GtkWidget *add_slider_row(GtkWidget *grid, int row, const char *label, double lo, double hi, double step, double init_v, const char *fmt, float scale,
                                 _Atomic float *target, const char *tooltip) {
    GtkWidget *lbl = gtk_label_new(label);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    if (tooltip) {
        gtk_widget_set_tooltip_text(lbl, tooltip);
    }
    gtk_grid_attach(GTK_GRID(grid), lbl, 0, row, 1, 1);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, lo, hi, step);
    gtk_scale_set_draw_value(GTK_SCALE(sc), FALSE);
    gtk_range_set_value(GTK_RANGE(sc), init_v);
    gtk_widget_set_hexpand(sc, TRUE);
    if (tooltip) {
        gtk_widget_set_tooltip_text(sc, tooltip);
    }

    GtkWidget *vlbl = gtk_label_new("");
    gtk_widget_set_size_request(vlbl, 64, -1);
    gtk_widget_set_halign(vlbl, GTK_ALIGN_END);
    char buf[32];
    snprintf(buf, sizeof(buf), fmt, (float)init_v * scale);
    gtk_label_set_text(GTK_LABEL(vlbl), buf);

    SliderBind *b = (SliderBind *)g_malloc0(sizeof(SliderBind));
    b->target_f = target;
    b->val_label = vlbl;
    b->fmt = fmt;
    b->scale = scale;
    g_object_set_data(G_OBJECT(sc), "qs-val-label", vlbl);
    g_signal_connect_data(sc, "value-changed", G_CALLBACK(on_slider_changed), b, free_slider_bind, 0);

    gtk_box_append(GTK_BOX(box), sc);
    gtk_box_append(GTK_BOX(box), vlbl);
    gtk_grid_attach(GTK_GRID(grid), box, 1, row, 1, 1);
    return sc;
}

/** @brief Appends a compact horizontal slider row for 4-across mini-strips. */
static GtkWidget *add_mini_slider_row(GtkWidget *grid, int row, const char *label, double lo, double hi, double step, double init_v, const char *fmt,
                                      float scale, _Atomic float *target, const char *tooltip) {
    GtkWidget *lbl = gtk_label_new(label);
    gtk_widget_set_size_request(lbl, 26, -1);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    if (tooltip) {
        gtk_widget_set_tooltip_text(lbl, tooltip);
    }
    gtk_grid_attach(GTK_GRID(grid), lbl, 0, row, 1, 1);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, lo, hi, step);
    gtk_scale_set_draw_value(GTK_SCALE(sc), FALSE);
    gtk_range_set_value(GTK_RANGE(sc), init_v);
    gtk_widget_set_hexpand(sc, TRUE);
    if (tooltip) {
        gtk_widget_set_tooltip_text(sc, tooltip);
    }

    GtkWidget *vlbl = gtk_label_new("");
    gtk_widget_set_size_request(vlbl, 54, -1);
    gtk_widget_set_halign(vlbl, GTK_ALIGN_END);
    char buf[32];
    snprintf(buf, sizeof(buf), fmt, (float)init_v * scale);
    gtk_label_set_text(GTK_LABEL(vlbl), buf);

    SliderBind *b = (SliderBind *)g_malloc0(sizeof(SliderBind));
    b->target_f = target;
    b->val_label = vlbl;
    b->fmt = fmt;
    b->scale = scale;
    g_object_set_data(G_OBJECT(sc), "qs-val-label", vlbl);
    g_signal_connect_data(sc, "value-changed", G_CALLBACK(on_slider_changed), b, free_slider_bind, 0);

    gtk_box_append(GTK_BOX(box), sc);
    gtk_box_append(GTK_BOX(box), vlbl);
    gtk_grid_attach(GTK_GRID(grid), box, 1, row, 1, 1);
    return sc;
}

static void on_win_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int cloud = gtk_toggle_button_get_active(btn) ? 1 : 0;
    atomic_store_explicit(&a->p->win_idx, cloud ? PS_WIN_32768 : PS_WIN_16384, memory_order_relaxed);
    gtk_button_set_label(GTK_BUTTON(btn), cloud ? "0.68s Cloud" : "0.34s Classic");
}

static void on_target_key_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    atomic_store_explicit(&a->p->target_key, idx, memory_order_relaxed);
}

static void on_scale_mode_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    atomic_store_explicit(&a->p->scale_mode, idx, memory_order_relaxed);
}

static void on_key_auto_toggled(GtkCheckButton *chk, gpointer data) {
    LabApp *a = (LabApp *)data;
    atomic_store_explicit(&a->p->key_auto, gtk_check_button_get_active(chk) ? 1 : 0, memory_order_relaxed);
    a->key_auto_sec = 0.0;
}

static void on_mode_auto_toggled(GtkCheckButton *chk, gpointer data) {
    LabApp *a = (LabApp *)data;
    atomic_store_explicit(&a->p->mode_auto, gtk_check_button_get_active(chk) ? 1 : 0, memory_order_relaxed);
    a->mode_auto_sec = 0.0;
}

static void on_modal_sieve_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    atomic_store_explicit(&a->p->modal_sieve, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
}

static void on_randomize_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    atomic_store_explicit(&a->p->randomize, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
}

static void on_fx_target_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    atomic_store_explicit(&a->p->fx_target, idx, memory_order_relaxed);
}

static const char *const RAIN_LABELS[3] = {"Soft Rain", "Rain 1", "Rain 2"};
static const char *const WAVES_LABELS[3] = {"Ocean Waves", "Waves 1", "Waves 2"};
static const char *const CREEK_LABELS[3] = {"Running Creek", "Creek 1", "Creek 2"};
static const char *const MEL_VAR_LABELS[PS_MEL_VOICE_COUNT][4] = {{"Bell", "Bell 1", "Bell 2", "Bell 3"},
                                                                  {"Bowl", "Bowl 1", "Bowl 2", "Bowl 3"},
                                                                  {"Sparkle", "Sparkle 1", "Sparkle 2", "Sparkle 3"},
                                                                  {"Thunder", "Thunder 1", "Thunder 2", "Thunder 3"}};

/** @brief Updates a multi-state cycle button's label and active highlight class. */
static void apply_cycle_btn(GtkWidget *btn, const char *const *labels, int mode) {
    if (!btn) {
        return;
    }
    gtk_button_set_label(GTK_BUTTON(btn), labels[mode]);
    if (mode > 0) {
        gtk_widget_add_css_class(btn, "qs-active");
    } else {
        gtk_widget_remove_css_class(btn, "qs-active");
    }
}

static void set_rain_mode(LabApp *a, int mode) {
    mode = (mode < 0) ? 0 : ((mode > 2) ? 2 : mode);
    a->rain_mode = mode;
    atomic_store_explicit(&a->p->rain_on, mode, memory_order_relaxed);
    apply_cycle_btn(a->rain_btn, RAIN_LABELS, mode);
}

static void set_waves_mode(LabApp *a, int mode) {
    mode = (mode < 0) ? 0 : ((mode > 2) ? 2 : mode);
    a->waves_mode = mode;
    atomic_store_explicit(&a->p->waves_on, mode, memory_order_relaxed);
    apply_cycle_btn(a->waves_btn, WAVES_LABELS, mode);
}

static void set_creek_mode(LabApp *a, int mode) {
    mode = (mode < 0) ? 0 : ((mode > 2) ? 2 : mode);
    a->creek_mode = mode;
    atomic_store_explicit(&a->p->creek_on, mode, memory_order_relaxed);
    apply_cycle_btn(a->creek_btn, CREEK_LABELS, mode);
}

static void on_rain_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    set_rain_mode(a, (a->rain_mode + 1) % 3);
}

static void on_rain_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)g;
    (void)n;
    (void)x;
    (void)y;
    set_rain_mode((LabApp *)data, 0);
}

static void on_waves_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    set_waves_mode(a, (a->waves_mode + 1) % 3);
}

static void on_waves_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)g;
    (void)n;
    (void)x;
    (void)y;
    set_waves_mode((LabApp *)data, 0);
}

static void on_creek_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    set_creek_mode(a, (a->creek_mode + 1) % 3);
}

static void on_creek_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)g;
    (void)n;
    (void)x;
    (void)y;
    set_creek_mode((LabApp *)data, 0);
}

/** @brief Attaches a right-click gesture to jump a multi-state button straight to Off. */
static void attach_rclick_off(GtkWidget *btn, GCallback cb, gpointer data) {
    GtkGesture *rc = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rc), GDK_BUTTON_SECONDARY);
    g_signal_connect(rc, "pressed", cb, data);
    gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(rc));
}

/** @brief Updates Layer D2 & D3 Test button sensitivity based on loaded and Loop state. */
static void update_test_buttons(LabApp *a) {
    if (!a || !a->p) {
        return;
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        if (a->custom_test_btn[s]) {
            int loaded = atomic_load_explicit(&a->p->custom[s].loaded, memory_order_relaxed);
            int is_loop = atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed);
            gtk_widget_set_sensitive(a->custom_test_btn[s], loaded && !is_loop);
        }
    }
}

/** @brief Maps a Layer D custom-slot widget pointer to its slot index (0..1), or -1 if not found. */
static int find_cust_widget_idx(GtkWidget *const arr[PS_CUSTOM_SLOTS], GtkWidget *w) {
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        if (arr[s] == w) {
            return s;
        }
    }
    return -1;
}

/** @brief Maps a Layer D1 mini-strip widget pointer to its voice index (0..3), or -1 if not found. */
static int find_mel_widget_idx(GtkWidget *const arr[PS_MEL_VOICE_COUNT], GtkWidget *w) {
    for (int i = 0; i < PS_MEL_VOICE_COUNT; i++) {
        if (arr[i] == w) {
            return i;
        }
    }
    return -1;
}

static void set_mel_mode(LabApp *a, int v, int mode) {
    if (v < 0 || v >= PS_MEL_VOICE_COUNT) {
        return;
    }
    mode = (mode < 0) ? 0 : ((mode > 3) ? 3 : mode);
    a->mel_mode[v] = mode;
    atomic_store_explicit(&a->p->mel_voice[v].enabled, mode, memory_order_relaxed);
    apply_cycle_btn(a->mel_en_btn[v], MEL_VAR_LABELS[v], mode);
}

static void on_mel_en_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int v = find_mel_widget_idx(a->mel_en_btn, GTK_WIDGET(btn));
    if (v >= 0) {
        set_mel_mode(a, v, (a->mel_mode[v] + 1) % 4);
    }
}

static void on_mel_en_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)n;
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
    int v = find_mel_widget_idx(a->mel_en_btn, w);
    if (v >= 0) {
        set_mel_mode(a, v, 0);
    }
}

static void on_mel_test_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int v = find_mel_widget_idx(a->mel_test_btn, GTK_WIDGET(btn));
    if (v >= 0) {
        atomic_store_explicit(&a->p->mel_voice[v].trig, 1, memory_order_relaxed);
    }
}

static void on_mel_fx_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int v = find_mel_widget_idx(a->mel_fx_btn, GTK_WIDGET(btn));
    if (v >= 0) {
        atomic_store_explicit(&a->p->mel_voice[v].fx, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
    }
}

static void on_mel_ondrift_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int v = find_mel_widget_idx(a->mel_od_btn, GTK_WIDGET(btn));
    if (v >= 0) {
        atomic_store_explicit(&a->p->mel_voice[v].on_drift, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
    }
}

static void on_mel_repeats_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int v = find_mel_widget_idx(a->mel_rep_drop, GTK_WIDGET(obj));
    if (v >= 0) {
        int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
        atomic_store_explicit(&a->p->mel_voice[v].repeats, idx + 1, memory_order_relaxed);
    }
}

/** @brief Immediately triggers a Layer D2/D3 custom Accent strike to audition level and pitch. */
static void on_custom_test_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_test_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        atomic_store_explicit(&a->p->custom[s].trig, 1, memory_order_relaxed);
    }
}

/** @brief Mutes/unmutes a Layer D2/D3 custom sample slot while keeping loop phase aligned. */
static void on_custom_mute_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_mute_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        atomic_store_explicit(&a->p->custom[s].mute, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
    }
}

/** @brief Toggles a Layer D2/D3 slot between spaced Accent mode (off) and continuous Loop mode (on). */
static void on_custom_loop_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_loop_btn, GTK_WIDGET(btn));
    if (s < 0) {
        return;
    }
    int is_loop = gtk_toggle_button_get_active(btn) ? 1 : 0;
    atomic_store_explicit(&a->p->custom[s].loop, is_loop, memory_order_relaxed);
    gboolean acc = !is_loop;
    gtk_widget_set_sensitive(a->custom_ondrift_btn[s], acc);
    gtk_widget_set_sensitive(a->custom_rep_drop[s], acc);
    gtk_widget_set_sensitive(a->custom_spacing_sc[s], acc);
    update_test_buttons(a);
}

static void on_custom_keylock_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_kl_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        atomic_store_explicit(&a->p->custom[s].key_lock, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
    }
}

static void on_custom_fx_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_fx_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        atomic_store_explicit(&a->p->custom[s].fx, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
    }
}

static void on_custom_ondrift_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_ondrift_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        atomic_store_explicit(&a->p->custom[s].on_drift, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
    }
}

static void on_custom_repeats_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_rep_drop, GTK_WIDGET(obj));
    if (s >= 0) {
        int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
        atomic_store_explicit(&a->p->custom[s].repeats, idx + 1, memory_order_relaxed);
    }
}

static void on_custom_clear_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_clr_btn, GTK_WIDGET(btn));
    if (s < 0 || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    a->pending_roll_d[s] = 0;
    atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
    ps_engine_clear_custom(a->eng, s);
    a->custom_path[s][0] = '\0';
    gtk_label_set_text(GTK_LABEL(a->custom_file_label[s]), "Empty");
    update_test_buttons(a);
    save_config(a);
}

/** @brief Stores the parent directory of file_path into dest (PS_PATH_MAX). */
static void remember_parent_dir(char *dest, const char *file_path) {
    if (!dest || !file_path || file_path[0] == '\0') {
        return;
    }
    char *dir = g_path_get_dirname(file_path);
    if (dir && dir[0] != '\0' && strcmp(dir, ".") != 0) {
        g_strlcpy(dest, dir, PS_PATH_MAX);
    }
    g_free(dir);
}

/** @brief Sets gtk_file_dialog_set_initial_folder() if dir_path is an existing directory. */
static void set_dialog_initial_dir(GtkFileDialog *dlg, const char *dir_path) {
    if (!dlg || !dir_path || dir_path[0] == '\0' || !g_file_test(dir_path, G_FILE_TEST_IS_DIR)) {
        return;
    }
    GFile *init = g_file_new_for_path(dir_path);
    gtk_file_dialog_set_initial_folder(dlg, init);
    g_object_unref(init);
}

/** @brief Sets initial folder for Rec/Export dialogs, falling back to Music or Home when unset. */
static void set_dialog_initial_out_dir(GtkFileDialog *dlg, const char *dir_path) {
    if (dir_path && dir_path[0] != '\0' && g_file_test(dir_path, G_FILE_TEST_IS_DIR)) {
        set_dialog_initial_dir(dlg, dir_path);
        return;
    }
    const char *music = g_get_user_special_dir(G_USER_DIRECTORY_MUSIC);
    if (music && g_file_test(music, G_FILE_TEST_IS_DIR)) {
        set_dialog_initial_dir(dlg, music);
    } else {
        set_dialog_initial_dir(dlg, g_get_home_dir());
    }
}

/** @brief Attaches a single named glob filter list to a GtkFileDialog. */
static void set_dialog_filter(GtkFileDialog *dlg, const char *name, const char *const *patterns) {
    GtkFileFilter *flt = gtk_file_filter_new();
    gtk_file_filter_set_name(flt, name);
    for (int i = 0; patterns[i] != NULL; i++) {
        gtk_file_filter_add_pattern(flt, patterns[i]);
    }
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, flt);
    gtk_file_dialog_set_filters(dlg, G_LIST_MODEL(filters));
    g_object_unref(flt);
    g_object_unref(filters);
}

typedef struct {
    LabApp *app;
    char mp3_path[PS_PATH_MAX];
} Mp3Job;

/** @brief Sets the status bar label with a medium-bold topic prefix and Pango-escaped value. */
static void set_status_kv(LabApp *a, const char *topic, const char *val) {
    if (!a || !a->status_label) {
        return;
    }
    char *esc = g_markup_escape_text(val ? val : "", -1);
    char *markup = g_strdup_printf("<span weight='600'>%s</span> %s", topic, esc);
    gtk_label_set_markup(GTK_LABEL(a->status_label), markup);
    g_free(markup);
    g_free(esc);
}

/** @brief Updates the status bar when background companion MP3 encoding completes. */
static void on_mp3_encode_done(GObject *src, GAsyncResult *res, gpointer data) {
    Mp3Job *job = (Mp3Job *)data;
    GSubprocess *proc = G_SUBPROCESS(src);
    GError *err = NULL;
    gboolean ok = g_subprocess_wait_check_finish(proc, res, &err);
    if (err) {
        int cancelled = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED);
        g_error_free(err);
        if (cancelled) {
            g_free(job);
            return;
        }
    }
    if (job->app && job->app->status_label && !atomic_load_explicit(&job->app->export_active, memory_order_acquire) &&
        !ps_engine_rec_status(job->app->eng, NULL, NULL)) {
        const char *base = strrchr(job->mp3_path, '/');
        base = base ? (base + 1) : job->mp3_path;
        if (ok) {
            set_status_kv(job->app, "Companion 320 kbps MP3 ready:", base);
        } else {
            gtk_label_set_text(GTK_LABEL(job->app->status_label), "FLAC saved (MP3 skipped — ffmpeg/libmp3lame unavailable)");
        }
    }
    g_free(job);
}

/** @brief Spawns non-blocking background ffmpeg to create a 320 kbps companion MP3 alongside a saved FLAC. */
static int spawn_companion_mp3(LabApp *a, const char *flac_path) {
    if (!a || !flac_path || flac_path[0] == '\0') {
        return 0;
    }
    const char *dot = strrchr(flac_path, '.');
    if (!dot || g_ascii_strcasecmp(dot, ".flac") != 0) {
        return 0;
    }
    size_t stem_len = (size_t)(dot - flac_path);
    if (stem_len + 5 >= PS_PATH_MAX) {
        return 0;
    }
    char mp3_path[PS_PATH_MAX];
    memcpy(mp3_path, flac_path, stem_len);
    memcpy(mp3_path + stem_len, ".mp3", 5);

    GError *err = NULL;
    GSubprocess *proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &err, "ffmpeg", "-y", "-v", "error", "-i",
                                         flac_path, "-vn", "-c:a", "libmp3lame", "-b:a", "320k", mp3_path, NULL);
    if (!proc) {
        if (err) {
            g_error_free(err);
        }
        return 0;
    }
    if (!a->mp3_cancellable) {
        a->mp3_cancellable = g_cancellable_new();
    }
    Mp3Job *job = (Mp3Job *)g_malloc0(sizeof(Mp3Job));
    job->app = a;
    g_strlcpy(job->mp3_path, mp3_path, sizeof(job->mp3_path));
    g_subprocess_wait_check_async(proc, a->mp3_cancellable, on_mp3_encode_done, job);
    g_object_unref(proc);
    return 1;
}

/** @brief Returns a newly allocated path guaranteed to end in .flac or .wav (defaults to .flac). */
static char *ensure_audio_ext(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *dot = strrchr(path, '.');
    if (dot && (!slash || dot > slash) && (g_ascii_strcasecmp(dot, ".flac") == 0 || g_ascii_strcasecmp(dot, ".wav") == 0)) {
        return g_strdup(path);
    }
    return g_strdup_printf("%s.flac", path);
}

typedef struct {
    LabApp *app;
    int slot;
} CustomPickCtx;

static void on_custom_open_finish(GObject *src, GAsyncResult *res, gpointer data) {
    CustomPickCtx *ctx = (CustomPickCtx *)data;
    LabApp *a = ctx->app;
    int s = ctx->slot;
    g_free(ctx);

    GError *err = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!file) {
        return;
    }

    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        g_free(path);
        return;
    }

    char info[256];
    if (ps_engine_load_custom(a->eng, s, path, info, sizeof(info)) == 0) {
        a->pending_roll_d[s] = 0;
        atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
        g_strlcpy(a->custom_path[s], path, sizeof(a->custom_path[s]));
        remember_parent_dir(a->last_dir_d[s], path);
        gtk_label_set_text(GTK_LABEL(a->custom_file_label[s]), info);
        update_test_buttons(a);
        save_config(a);
    } else {
        gtk_label_set_text(GTK_LABEL(a->custom_file_label[s]), "Failed to load audio file.");
    }
    g_free(path);
}

static void on_custom_load_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_load_btn, GTK_WIDGET(btn));
    if (s < 0 || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    static const char *const AUDIO_PATS[] = {"*.wav", "*.WAV", "*.flac", "*.FLAC", "*.mp3", "*.MP3", "*.ogg", "*.OGG", NULL};
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, (s == 0) ? "Load Layer D2 Sample (Left — Accent / Loop)" : "Load Layer D3 Sample (Right — Accent / Loop)");
    const char *init_d = (a->last_dir_d[s][0] != '\0') ? a->last_dir_d[s] : a->bank_dir_d[s];
    set_dialog_initial_dir(dlg, init_d);
    set_dialog_filter(dlg, "Audio Files (*.wav, *.flac, *.mp3, *.ogg)", AUDIO_PATS);
    CustomPickCtx *ctx = (CustomPickCtx *)g_malloc0(sizeof(CustomPickCtx));
    ctx->app = a;
    ctx->slot = s;
    gtk_file_dialog_open(dlg, GTK_WINDOW(a->window), NULL, on_custom_open_finish, ctx);
    g_object_unref(dlg);
}

static void on_key_lock_toggled(GtkToggleButton *btn, gpointer data) {
    LayerUI *lu = (LayerUI *)data;
    atomic_store_explicit(&lu->app->p->layer[lu->idx].key_lock, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
}

static void on_drift_toggled(GtkToggleButton *btn, gpointer data) {
    LayerUI *lu = (LayerUI *)data;
    atomic_store_explicit(&lu->app->p->layer[lu->idx].drift_on, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
}

static void on_play_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int act = gtk_toggle_button_get_active(btn) ? 1 : 0;
    atomic_store_explicit(&a->p->playing, act, memory_order_release);
    gtk_button_set_label(GTK_BUTTON(btn), act ? "⏸ Pause" : "▶ Play");
}

typedef struct {
    LabApp *app;
    char tmp_path[PS_PATH_MAX];
    char reason[64];
} RecSaveCtx;

/** @brief Moves the completed temp FLAC recording to the user-chosen path, or discards it on cancel. */
static void on_rec_save_finish(GObject *src, GAsyncResult *res, gpointer data) {
    RecSaveCtx *ctx = (RecSaveCtx *)data;
    LabApp *a = ctx->app;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
    }
    if (!file) {
        remove(ctx->tmp_path);
        gtk_label_set_text(GTK_LABEL(a->status_label), "Recording discarded.");
        g_free(ctx);
        return;
    }

    char *raw_path = g_file_get_path(file);
    g_object_unref(file);
    if (!raw_path) {
        remove(ctx->tmp_path);
        gtk_label_set_text(GTK_LABEL(a->status_label), "Recording discarded.");
        g_free(ctx);
        return;
    }

    const char *slash = strrchr(raw_path, '/');
    const char *dot = strrchr(raw_path, '.');
    char *dst_path = (dot && (!slash || dot > slash) && g_ascii_strcasecmp(dot, ".flac") == 0) ? g_strdup(raw_path) : g_strdup_printf("%s.flac", raw_path);
    g_free(raw_path);

    GFile *src_f = g_file_new_for_path(ctx->tmp_path);
    GFile *dst_f = g_file_new_for_path(dst_path);
    GError *merr = NULL;
    gboolean moved = g_file_move(src_f, dst_f, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, &merr);
    g_object_unref(src_f);
    g_object_unref(dst_f);

    const char *base = strrchr(dst_path, '/');
    base = base ? (base + 1) : dst_path;
    if (moved) {
        remember_parent_dir(a->last_dir_out, dst_path);
        save_config(a);
        int mp3 = spawn_companion_mp3(a, dst_path);
        char *esc_base = g_markup_escape_text(base, -1);
        char *markup = g_strdup_printf("<span weight='600'>Saved recording</span> (%s, 3s fade): %s%s", ctx->reason, esc_base,
                                       mp3 ? "  ·  Encoding 320k MP3..." : "");
        gtk_label_set_markup(GTK_LABEL(a->status_label), markup);
        g_free(markup);
        g_free(esc_base);
    } else {
        if (merr) {
            g_error_free(merr);
        }
        remove(ctx->tmp_path);
        set_status_kv(a, "Failed to save recording:", base);
    }

    g_free(dst_path);
    g_free(ctx);
}

/** @brief Finalizes live recording and prompts the user to save or discard the captured FLAC. */
static void finish_live_record(LabApp *a, const char *reason) {
    int rc = ps_engine_rec_stop(a->eng);
    a->rec_ui_sync = 1;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->rec_btn), FALSE);
    gtk_button_set_label(GTK_BUTTON(a->rec_btn), "● Rec");
    a->rec_ui_sync = 0;
    if (!atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        gtk_widget_set_sensitive(a->dur_sc, TRUE);
    }
    if (a->status_bar) {
        gtk_widget_remove_css_class(a->status_bar, "qs-bar-rec");
    }

    if (rc != 0) {
        if (a->rec_path[0] != '\0') {
            remove(a->rec_path);
            a->rec_path[0] = '\0';
        }
        gtk_label_set_text(GTK_LABEL(a->status_label), "Recording write error.");
        return;
    }

    RecSaveCtx *ctx = (RecSaveCtx *)g_malloc0(sizeof(RecSaveCtx));
    ctx->app = a;
    g_strlcpy(ctx->tmp_path, a->rec_path, sizeof(ctx->tmp_path));
    g_strlcpy(ctx->reason, reason ? reason : "stopped", sizeof(ctx->reason));
    a->rec_path[0] = '\0';

    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Save Live QScapes Recording (.flac)");
    set_dialog_initial_out_dir(dlg, a->last_dir_out);
    int key = atomic_load_explicit(&a->p->target_key, memory_order_relaxed);
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    char def_name[96];
    snprintf(def_name, sizeof(def_name), "QScapes_%s_%04d%02d%02d_%02d%02d.flac", ps_note_name(key), tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
             tm_now.tm_hour, tm_now.tm_min);
    gtk_file_dialog_set_initial_name(dlg, def_name);
    static const char *const OUT_PATS[] = {"*.flac", NULL};
    set_dialog_filter(dlg, "FLAC Audio (*.flac)", OUT_PATS);
    gtk_file_dialog_save(dlg, GTK_WINDOW(a->window), NULL, on_rec_save_finish, ctx);
    g_object_unref(dlg);
}

/** @brief Starts immediate live recording to a temp FLAC file, or stops and prompts to save. */
static void on_rec_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    if (a->rec_ui_sync) {
        return;
    }
    if (gtk_toggle_button_get_active(btn)) {
        if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
            a->rec_ui_sync = 1;
            gtk_toggle_button_set_active(btn, FALSE);
            a->rec_ui_sync = 0;
            gtk_label_set_text(GTK_LABEL(a->status_label), "Wait for offline export to finish before recording.");
            return;
        }
        char *tmp = g_strdup_printf("%s/qscapes_rec_%lld.flac", g_get_tmp_dir(), (long long)g_get_real_time());
        a->rec_dur_min = a->dur_min;
        double max_sec = (a->rec_dur_min > 0) ? ((double)a->rec_dur_min * 60.0) : 0.0;
        if (ps_engine_rec_start(a->eng, tmp, max_sec) == 0) {
            g_strlcpy(a->rec_path, tmp, sizeof(a->rec_path));
            gtk_button_set_label(GTK_BUTTON(a->rec_btn), "■ Rec");
            gtk_widget_set_sensitive(a->dur_sc, FALSE);
            if (a->status_bar) {
                gtk_widget_add_css_class(a->status_bar, "qs-bar-rec");
            }
            if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->play_btn))) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), TRUE);
            }
            gtk_label_set_text(GTK_LABEL(a->status_label), "● Recording live... 00:00");
        } else {
            a->rec_ui_sync = 1;
            gtk_toggle_button_set_active(btn, FALSE);
            gtk_button_set_label(GTK_BUTTON(a->rec_btn), "● Rec");
            a->rec_ui_sync = 0;
            gtk_label_set_text(GTK_LABEL(a->status_label), "Failed to start live recording.");
        }
        g_free(tmp);
    } else {
        if (ps_engine_rec_status(a->eng, NULL, NULL)) {
            finish_live_record(a, "manual stop");
        }
    }
}

/** @brief Stops active recording (pausing without resetting playheads), or performs a full stop/reset when idle. */
static void on_stop_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (ps_engine_rec_status(a->eng, NULL, NULL)) {
        finish_live_record(a, "stopped");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), FALSE);
        return;
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), FALSE);
    ps_engine_stop_reset(a->eng);
    a->auto_a_sec = 0.0;
    a->auto_b_sec = 0.0;
    a->pending_roll[PS_LAYER_A] = 0;
    a->pending_roll[PS_LAYER_B] = 0;
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        a->auto_d_sec[s] = 0.0;
        a->pending_roll_d[s] = 0;
    }
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        a->layer_ui[l].vis_pos = 0.0f;
        a->layer_ui[l].last_pitch_sig = -1;
        gtk_widget_queue_draw(a->layer_ui[l].pos_area);
    }
}

static void on_freeze_toggled(GtkToggleButton *btn, gpointer data) {
    LayerUI *lu = (LayerUI *)data;
    atomic_store_explicit(&lu->app->p->layer[lu->idx].freeze, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
}

/** @brief Mutes/unmutes Layer A or B while keeping both layers aligned. */
static void on_mute_toggled(GtkToggleButton *btn, gpointer data) {
    LayerUI *lu = (LayerUI *)data;
    atomic_store_explicit(&lu->app->p->layer[lu->idx].mute, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
}

static void on_pingpong_toggled(GtkToggleButton *btn, gpointer data) {
    LayerUI *lu = (LayerUI *)data;
    int pp = gtk_toggle_button_get_active(btn) ? 1 : 0;
    atomic_store_explicit(&lu->app->p->layer[lu->idx].ping_pong, pp, memory_order_relaxed);
    gtk_button_set_label(GTK_BUTTON(btn), pp ? "Ping-Pong" : "Wrap");
}

static void on_clear_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LayerUI *lu = (LayerUI *)data;
    lu->app->pending_roll[lu->idx] = 0;
    atomic_store_explicit(&lu->app->p->layer[lu->idx].swap_mute, 0, memory_order_relaxed);
    ps_engine_clear_layer(lu->app->eng, lu->idx);
    lu->file_path[0] = '\0';
    gtk_label_set_text(GTK_LABEL(lu->file_label), "Empty");
    gtk_label_set_text(GTK_LABEL(lu->drift_label), "--");
    lu->vis_pos = 0.0f;
    lu->last_pitch_sig = -1;
    gtk_widget_queue_draw(lu->pos_area);
    save_config(lu->app);
}

static void on_file_open_finish(GObject *src, GAsyncResult *res, gpointer data) {
    LayerUI *lu = (LayerUI *)data;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!file) {
        return;
    }

    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path) {
        return;
    }

    char info[256];
    if (ps_engine_load_file(lu->app->eng, lu->idx, path, info, sizeof(info)) == 0) {
        lu->app->pending_roll[lu->idx] = 0;
        atomic_store_explicit(&lu->app->p->layer[lu->idx].swap_mute, 0, memory_order_relaxed);
        g_strlcpy(lu->file_path, path, sizeof(lu->file_path));
        remember_parent_dir((lu->idx == PS_LAYER_A) ? lu->app->last_dir_a : lu->app->last_dir_b, path);
        gtk_label_set_text(GTK_LABEL(lu->file_label), info);
        lu->last_pitch_sig = -1;
        save_config(lu->app);
    } else {
        gtk_label_set_text(GTK_LABEL(lu->file_label), "Failed to load audio file.");
    }
    g_free(path);
}

static void on_load_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LayerUI *lu = (LayerUI *)data;
    static const char *const AUDIO_PATS[] = {"*.wav", "*.WAV", "*.flac", "*.FLAC", "*.mp3", "*.MP3", "*.ogg", "*.OGG", NULL};
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, (lu->idx == PS_LAYER_A) ? "Load Layer A (Base / Bed)" : "Load Layer B (Atmosphere / Top)");
    const char *last_d = (lu->idx == PS_LAYER_A) ? lu->app->last_dir_a : lu->app->last_dir_b;
    const char *bank_d = (lu->idx == PS_LAYER_A) ? lu->app->bank_dir_a : lu->app->bank_dir_b;
    set_dialog_initial_dir(dlg, (last_d[0] != '\0') ? last_d : bank_d);
    set_dialog_filter(dlg, "Audio Files (*.wav, *.flac, *.mp3, *.ogg)", AUDIO_PATS);
    gtk_file_dialog_open(dlg, GTK_WINDOW(lu->app->window), NULL, on_file_open_finish, lu);
    g_object_unref(dlg);
}

/** @brief Appends a rounded rectangle path to a Cairo context. */
static void cairo_rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    double rad = fmin(r, fmin(w * 0.5, h * 0.5));
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - rad, y + rad, rad, -M_PI * 0.5, 0.0);
    cairo_arc(cr, x + w - rad, y + h - rad, rad, 0.0, M_PI * 0.5);
    cairo_arc(cr, x + rad, y + h - rad, rad, M_PI * 0.5, M_PI);
    cairo_arc(cr, x + rad, y + rad, rad, M_PI, M_PI * 1.5);
    cairo_close_path(cr);
}

/** @brief Draws the Layer A/B spectral playhead bar with subtle luminance ramp and soft-glow cursor. */
static void on_pos_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data) {
    (void)area;
    LayerUI *lu = (LayerUI *)data;
    if (w <= 0 || h <= 0) {
        return;
    }

    cairo_save(cr);
    cairo_rounded_rect(cr, 0.0, 0.0, (double)w, (double)h, 3.0);
    cairo_clip(cr);

    cairo_set_source_rgba(cr, 0.45, 0.49, 0.54, 0.24);
    cairo_paint(cr);

    double x = (double)lu->vis_pos * (double)w;
    if (x > 0.5) {
        cairo_pattern_t *grad = cairo_pattern_create_linear(0.0, 0.0, x, 0.0);
        if (lu->idx == PS_LAYER_A) {
            cairo_pattern_add_color_stop_rgb(grad, 0.0, 0.18, 0.44, 0.72);
            cairo_pattern_add_color_stop_rgb(grad, 1.0, 0.36, 0.64, 0.92);
        } else {
            cairo_pattern_add_color_stop_rgb(grad, 0.0, 0.42, 0.31, 0.70);
            cairo_pattern_add_color_stop_rgb(grad, 1.0, 0.62, 0.50, 0.92);
        }
        cairo_set_source(cr, grad);
        cairo_rectangle(cr, 0.0, 0.0, x, (double)h);
        cairo_fill(cr);
        cairo_pattern_destroy(grad);

        cairo_pattern_t *sheen = cairo_pattern_create_linear(0.0, 0.0, 0.0, (double)h * 0.55);
        cairo_pattern_add_color_stop_rgba(sheen, 0.0, 1.0, 1.0, 1.0, 0.22);
        cairo_pattern_add_color_stop_rgba(sheen, 1.0, 1.0, 1.0, 1.0, 0.0);
        cairo_set_source(cr, sheen);
        cairo_rectangle(cr, 0.0, 0.0, x, (double)h * 0.55);
        cairo_fill(cr);
        cairo_pattern_destroy(sheen);
    }

    cairo_pattern_t *halo = cairo_pattern_create_linear(x - 6.0, 0.0, x + 6.0, 0.0);
    if (lu->idx == PS_LAYER_A) {
        cairo_pattern_add_color_stop_rgba(halo, 0.0, 0.45, 0.75, 1.0, 0.0);
        cairo_pattern_add_color_stop_rgba(halo, 0.5, 0.45, 0.75, 1.0, 0.60);
        cairo_pattern_add_color_stop_rgba(halo, 1.0, 0.45, 0.75, 1.0, 0.0);
    } else {
        cairo_pattern_add_color_stop_rgba(halo, 0.0, 0.72, 0.60, 1.0, 0.0);
        cairo_pattern_add_color_stop_rgba(halo, 0.5, 0.72, 0.60, 1.0, 0.60);
        cairo_pattern_add_color_stop_rgba(halo, 1.0, 0.72, 0.60, 1.0, 0.0);
    }
    cairo_set_source(cr, halo);
    cairo_rectangle(cr, x - 6.0, 0.0, 12.0, (double)h);
    cairo_fill(cr);
    cairo_pattern_destroy(halo);

    cairo_set_source_rgba(cr, 0.95, 0.98, 1.0, 0.92);
    cairo_rectangle(cr, fmax(0.0, x - 1.0), 0.0, 2.0, (double)h);
    cairo_fill(cr);

    float t_lo = atomic_load_explicit(&lu->app->p->layer[lu->idx].trim_start, memory_order_relaxed);
    float t_hi = atomic_load_explicit(&lu->app->p->layer[lu->idx].trim_end, memory_order_relaxed);
    double sx = (double)t_lo * (double)w;
    double ex = (double)t_hi * (double)w;
    if (t_lo > 0.001f) {
        cairo_set_source_rgba(cr, 0.08, 0.10, 0.14, 0.45);
        cairo_rectangle(cr, 0.0, 0.0, sx, (double)h);
        cairo_fill(cr);
        cairo_set_source_rgba(cr, 0.95, 0.78, 0.30, 0.95);
        cairo_rectangle(cr, fmax(0.0, sx - 1.5), 0.0, 2.5, (double)h);
        cairo_fill(cr);
    }
    if (t_hi < 0.999f) {
        cairo_set_source_rgba(cr, 0.08, 0.10, 0.14, 0.45);
        cairo_rectangle(cr, ex, 0.0, (double)w - ex, (double)h);
        cairo_fill(cr);
        cairo_set_source_rgba(cr, 0.95, 0.78, 0.30, 0.95);
        cairo_rectangle(cr, fmin((double)w - 2.5, ex - 1.0), 0.0, 2.5, (double)h);
        cairo_fill(cr);
    }

    cairo_restore(cr);
}

/** @brief Jumps the spectral playhead on left-click, clamped inside the active trim region. */
static void on_pos_clicked(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)g;
    (void)n;
    (void)y;
    LayerUI *lu = (LayerUI *)data;
    int w = gtk_widget_get_width(lu->pos_area);
    if (w <= 0) {
        return;
    }
    float t_lo = atomic_load_explicit(&lu->app->p->layer[lu->idx].trim_start, memory_order_relaxed);
    float t_hi = atomic_load_explicit(&lu->app->p->layer[lu->idx].trim_end, memory_order_relaxed);
    float norm = (float)(x / (double)w);
    if (norm < t_lo) {
        norm = t_lo;
    }
    if (norm > t_hi) {
        norm = t_hi;
    }
    atomic_store_explicit(&lu->app->p->layer[lu->idx].seek_req, norm, memory_order_relaxed);
    if (!atomic_load_explicit(&lu->app->p->playing, memory_order_relaxed) &&
        atomic_load_explicit(&lu->app->p->layer[lu->idx].ui_loaded, memory_order_relaxed)) {
        atomic_store_explicit(&lu->app->p->layer[lu->idx].ui_pos_norm, norm, memory_order_relaxed);
        lu->vis_pos = norm;
        gtk_widget_queue_draw(lu->pos_area);
    }
}

/** @brief Sets the nearer Start/End trim marker on right-click, or resets trim on Shift+Right-click. */
static void on_pos_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)n;
    (void)y;
    LayerUI *lu = (LayerUI *)data;
    int w = gtk_widget_get_width(lu->pos_area);
    if (w <= 0) {
        return;
    }
    PsLayerParams *lp = &lu->app->p->layer[lu->idx];
    GdkModifierType mods = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(g));
    if ((mods & GDK_SHIFT_MASK) != 0) {
        atomic_store_explicit(&lp->trim_start, 0.0f, memory_order_relaxed);
        atomic_store_explicit(&lp->trim_end, 1.0f, memory_order_relaxed);
        gtk_widget_queue_draw(lu->pos_area);
        return;
    }

    float norm = (float)(x / (double)w);
    if (norm < 0.0f) {
        norm = 0.0f;
    }
    if (norm > 1.0f) {
        norm = 1.0f;
    }
    float t_lo = atomic_load_explicit(&lp->trim_start, memory_order_relaxed);
    float t_hi = atomic_load_explicit(&lp->trim_end, memory_order_relaxed);
    if (fabsf(norm - t_lo) <= fabsf(norm - t_hi)) {
        t_lo = (norm > t_hi - 0.02f) ? (t_hi - 0.02f) : norm;
        if (t_lo < 0.0f) {
            t_lo = 0.0f;
        }
        atomic_store_explicit(&lp->trim_start, t_lo, memory_order_relaxed);
    } else {
        t_hi = (norm < t_lo + 0.02f) ? (t_lo + 0.02f) : norm;
        if (t_hi > 1.0f) {
            t_hi = 1.0f;
        }
        atomic_store_explicit(&lp->trim_end, t_hi, memory_order_relaxed);
    }
    if (lu->vis_pos < t_lo || lu->vis_pos > t_hi) {
        float clamped = (lu->vis_pos < t_lo) ? t_lo : t_hi;
        atomic_store_explicit(&lp->seek_req, clamped, memory_order_relaxed);
        if (!atomic_load_explicit(&lu->app->p->playing, memory_order_relaxed)) {
            atomic_store_explicit(&lp->ui_pos_norm, clamped, memory_order_relaxed);
            lu->vis_pos = clamped;
        }
    }
    gtk_widget_queue_draw(lu->pos_area);
}

/** @brief Draws the stereo VU meter with a continuous emerald-amber-coral gradient, sheen, and peak-hold pip. */
static void on_meter_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data) {
    (void)area;
    LabApp *a = (LabApp *)data;
    if (w <= 0 || h <= 0) {
        return;
    }
    double bar_h = ((double)h - 4.0) * 0.5;
    float lvls[2] = {a->vis_l, a->vis_r};
    float peaks[2] = {a->peak_hold_l, a->peak_hold_r};

    for (int c = 0; c < 2; c++) {
        double y = 1.0 + c * (bar_h + 2.0);
        cairo_save(cr);
        cairo_rounded_rect(cr, 0.0, y, (double)w, bar_h, 2.5);
        cairo_clip(cr);

        cairo_set_source_rgba(cr, 0.45, 0.49, 0.54, 0.26);
        cairo_paint(cr);

        double fill = fmin(1.0, (double)lvls[c]) * (double)w;
        if (fill > 0.5) {
            cairo_pattern_t *grad = cairo_pattern_create_linear(0.0, 0.0, (double)w, 0.0);
            cairo_pattern_add_color_stop_rgb(grad, 0.00, 0.14, 0.62, 0.36);
            cairo_pattern_add_color_stop_rgb(grad, 0.62, 0.24, 0.76, 0.46);
            cairo_pattern_add_color_stop_rgb(grad, 0.80, 0.90, 0.66, 0.16);
            cairo_pattern_add_color_stop_rgb(grad, 1.00, 0.88, 0.28, 0.20);
            cairo_set_source(cr, grad);
            cairo_rectangle(cr, 0.0, y, fill, bar_h);
            cairo_fill(cr);
            cairo_pattern_destroy(grad);

            cairo_pattern_t *sheen = cairo_pattern_create_linear(0.0, y, 0.0, y + bar_h * 0.55);
            cairo_pattern_add_color_stop_rgba(sheen, 0.0, 1.0, 1.0, 1.0, 0.24);
            cairo_pattern_add_color_stop_rgba(sheen, 1.0, 1.0, 1.0, 1.0, 0.0);
            cairo_set_source(cr, sheen);
            cairo_rectangle(cr, 0.0, y, fill, bar_h * 0.55);
            cairo_fill(cr);
            cairo_pattern_destroy(sheen);

            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.36);
            cairo_rectangle(cr, fmax(0.0, fill - 2.5), y, 2.5, bar_h);
            cairo_fill(cr);
        }

        if (peaks[c] > 0.02f && peaks[c] > lvls[c] + 0.01f) {
            double px = fmin(1.0, (double)peaks[c]) * (double)w;
            if (peaks[c] > 0.85f) {
                cairo_set_source_rgba(cr, 0.90, 0.26, 0.20, 0.88);
            } else if (peaks[c] > 0.65f) {
                cairo_set_source_rgba(cr, 0.90, 0.64, 0.14, 0.88);
            } else {
                cairo_set_source_rgba(cr, 0.16, 0.68, 0.40, 0.85);
            }
            cairo_rectangle(cr, fmax(0.0, px - 2.0), y, 2.0, bar_h);
            cairo_fill(cr);
        }

        cairo_restore(cr);
    }
}

static gboolean on_key_pressed(GtkEventControllerKey *ctrl, guint keyval, guint keycode, GdkModifierType state, gpointer data) {
    (void)ctrl;
    (void)keycode;
    (void)state;
    LabApp *a = (LabApp *)data;
    if (keyval == GDK_KEY_space) {
        GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(a->window));
        if (focus && (GTK_IS_DROP_DOWN(focus) || GTK_IS_EDITABLE(focus))) {
            return FALSE;
        }
        gboolean act = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->play_btn));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), !act);
        return TRUE;
    }
    if (keyval == GDK_KEY_F1) {
        on_help_clicked(NULL, a);
        return TRUE;
    }
    return FALSE;
}

static void on_dur_changed(GtkRange *range, gpointer data) {
    LabApp *a = (LabApp *)data;
    a->dur_min = (int)llround(gtk_range_get_value(range));
    char buf[32];
    if (a->dur_min <= 0) {
        snprintf(buf, sizeof(buf), "Unlim");
    } else {
        snprintf(buf, sizeof(buf), "%d min", a->dur_min);
    }
    gtk_label_set_text(GTK_LABEL(a->dur_val_lbl), buf);
}

/** @brief Toggles offline export mode between 3 s Song Fade and Seamless Loop. */
static void on_song_fade_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    a->song_fade = gtk_toggle_button_get_active(btn) ? 1 : 0;
    gtk_button_set_label(GTK_BUTTON(btn), a->song_fade ? "3s Fade" : "Seamless");
}

static int is_audio_ext(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot) {
        return 0;
    }
    return (g_ascii_strcasecmp(dot, ".wav") == 0 || g_ascii_strcasecmp(dot, ".flac") == 0 || g_ascii_strcasecmp(dot, ".mp3") == 0 ||
            g_ascii_strcasecmp(dot, ".ogg") == 0);
}

static void scan_audio_dir(const char *dir_path, GPtrArray *out, int depth) {
    if (!dir_path || dir_path[0] == '\0' || depth > 2) {
        return;
    }
    GDir *d = g_dir_open(dir_path, 0, NULL);
    if (!d) {
        return;
    }
    const char *name = NULL;
    while ((name = g_dir_read_name(d)) != NULL) {
        if (name[0] == '.') {
            continue;
        }
        char *full = g_build_filename(dir_path, name, NULL);
        if (g_file_test(full, G_FILE_TEST_IS_DIR)) {
            scan_audio_dir(full, out, depth + 1);
            g_free(full);
        } else if (g_file_test(full, G_FILE_TEST_IS_REGULAR) && is_audio_ext(name)) {
            g_ptr_array_add(out, full);
        } else {
            g_free(full);
        }
    }
    g_dir_close(d);
}

/** @brief Computes duration-aware stretch targeting 180-260s (Layer A) or 240-360s (Layer B) per pass. */
static double calc_auto_stretch(double dur_sec, int layer_idx, int randomize) {
    if (dur_sec <= 0.05) {
        return (layer_idx == PS_LAYER_A) ? 16.0 : 22.0;
    }
    double target_sec;
    if (layer_idx == PS_LAYER_A) {
        target_sec = randomize ? g_random_double_range(180.0, 260.0) : 220.0;
    } else {
        target_sec = randomize ? g_random_double_range(240.0, 360.0) : 300.0;
    }
    double st = target_sec / dur_sec;
    if (st < 2.0) {
        st = 2.0;
    }
    if (st > 85.0) {
        st = 85.0;
    }
    return floor(st * 2.0 + 0.5) * 0.5;
}

static char *bank_dir_ptr(LabApp *a, int slot) {
    if (slot == 0) {
        return a->bank_dir_a;
    }
    if (slot == 1) {
        return a->bank_dir_b;
    }
    if (slot == 2) {
        return a->bank_dir_d[0];
    }
    return a->bank_dir_d[1];
}

static void update_one_bank_btn(GtkWidget *btn, const char *name, const char *dir_path) {
    if (!btn) {
        return;
    }
    if (!dir_path || dir_path[0] == '\0' || !g_file_test(dir_path, G_FILE_TEST_IS_DIR)) {
        char lbl[32];
        snprintf(lbl, sizeof(lbl), "📁 %s", name);
        gtk_button_set_label(GTK_BUTTON(btn), lbl);
        char tip[128];
        snprintf(tip, sizeof(tip), "Select Sample %s folder", name);
        gtk_widget_set_tooltip_text(btn, tip);
        return;
    }
    GPtrArray *all = g_ptr_array_new_with_free_func(g_free);
    scan_audio_dir(dir_path, all, 0);
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "📁 %s (%u)", name, all->len);
    gtk_button_set_label(GTK_BUTTON(btn), lbl);
    char tip[PS_PATH_MAX + 64];
    snprintf(tip, sizeof(tip), "%s: %s (%u audio files)", name, dir_path, all->len);
    gtk_widget_set_tooltip_text(btn, tip);
    g_ptr_array_unref(all);
}

static void update_bank_buttons(LabApp *a) {
    update_one_bank_btn(a->bank_a_btn, "Bank A", a->bank_dir_a);
    update_one_bank_btn(a->bank_b_btn, "Bank B", a->bank_dir_b);
    update_one_bank_btn(a->bank_d_btn[0], "Bank D1", a->bank_dir_d[0]);
    update_one_bank_btn(a->bank_d_btn[1], "Bank D2", a->bank_dir_d[1]);
    update_settings_labels(a);
}

typedef struct {
    LabApp *app;
    int slot;
} BankPickCtx;

static void on_bank_folder_finish(GObject *src, GAsyncResult *res, gpointer data) {
    BankPickCtx *ctx = (BankPickCtx *)data;
    LabApp *a = ctx->app;
    int slot = ctx->slot;
    g_free(ctx);

    GError *err = NULL;
    GFile *folder = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!folder) {
        return;
    }
    char *path = g_file_get_path(folder);
    g_object_unref(folder);
    if (path) {
        g_strlcpy(bank_dir_ptr(a, slot), path, PS_PATH_MAX);
        g_free(path);
        update_bank_buttons(a);
        save_config(a);
    }
}

static void open_bank_dialog(LabApp *a, int slot, const char *title) {
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, title);
    const char *cur = bank_dir_ptr(a, slot);
    if (cur[0] != '\0' && g_file_test(cur, G_FILE_TEST_IS_DIR)) {
        GFile *init = g_file_new_for_path(cur);
        gtk_file_dialog_set_initial_folder(dlg, init);
        g_object_unref(init);
    }
    BankPickCtx *ctx = (BankPickCtx *)g_malloc0(sizeof(BankPickCtx));
    ctx->app = a;
    ctx->slot = slot;
    gtk_file_dialog_select_folder(dlg, GTK_WINDOW(a->window), NULL, on_bank_folder_finish, ctx);
    g_object_unref(dlg);
}

static void on_bank_a_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_bank_dialog((LabApp *)data, 0, "Select Bank A Folder (Layer A — Base / Bed)");
}

static void on_bank_b_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_bank_dialog((LabApp *)data, 1, "Select Bank B Folder (Layer B — Atmosphere / Top)");
}

static void on_bank_d1_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_bank_dialog((LabApp *)data, 2, "Select Bank D1 Folder (Layer D2 Left — Accents / Loops)");
}

static void on_bank_d2_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_bank_dialog((LabApp *)data, 3, "Select Bank D2 Folder (Layer D3 Right — Accents / Loops)");
}

/** @brief Picks a random audio file from dir_path, avoiding exclude_path when >1 file exists. */
static char *pick_bank_file(const char *dir_path, const char *exclude_path) {
    if (!dir_path || dir_path[0] == '\0' || !g_file_test(dir_path, G_FILE_TEST_IS_DIR)) {
        return NULL;
    }
    GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
    scan_audio_dir(dir_path, files, 0);
    if (files->len == 0) {
        g_ptr_array_unref(files);
        return NULL;
    }
    guint idx = g_random_int_range(0, (gint)files->len);
    const char *chosen = (const char *)g_ptr_array_index(files, idx);
    if (files->len > 1 && exclude_path && exclude_path[0] != '\0' && strcmp(chosen, exclude_path) == 0) {
        idx = (idx + 1u) % files->len;
        chosen = (const char *)g_ptr_array_index(files, idx);
    }
    char *res = g_strdup(chosen);
    g_ptr_array_unref(files);
    return res;
}

/** @brief Loads a fresh sample from Bank A or B into Layer A/B with duration-aware Auto-Stretch (preserves Key Lock & mix). */
static int roll_layer_ab(LabApp *a, int layer_idx, int randomize, int reset_tone) {
    const char *dir = (layer_idx == PS_LAYER_A) ? a->bank_dir_a : ((a->bank_dir_b[0] != '\0') ? a->bank_dir_b : a->bank_dir_a);
    const char *excl = a->layer_ui[layer_idx].file_path;
    if (layer_idx == PS_LAYER_B && a->bank_dir_b[0] == '\0' && a->layer_ui[PS_LAYER_A].file_path[0] != '\0') {
        excl = a->layer_ui[PS_LAYER_A].file_path;
    }

    char *path = pick_bank_file(dir, excl);
    if (!path) {
        return 0;
    }

    char info[256];
    int ok = 0;
    if (ps_engine_load_file(a->eng, layer_idx, path, info, sizeof(info)) == 0) {
        LayerUI *lu = &a->layer_ui[layer_idx];
        g_strlcpy(lu->file_path, path, sizeof(lu->file_path));
        gtk_label_set_text(GTK_LABEL(lu->file_label), info);
        lu->last_pitch_sig = -1;

        double dur = ps_engine_layer_duration(a->eng, layer_idx);
        double st = calc_auto_stretch(dur, layer_idx, randomize);
        gtk_range_set_value(GTK_RANGE(lu->str_sc), st);
        if (dur > 0.0 && dur < 1.0) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->pp_btn), TRUE);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->win_btn), TRUE);
        }
        if (reset_tone) {
            if (layer_idx == PS_LAYER_A) {
                gtk_range_set_value(GTK_RANGE(lu->ton_sc), randomize ? g_random_double_range(2400.0, 4200.0) : 3200.0);
            } else {
                gtk_range_set_value(GTK_RANGE(lu->ton_sc), randomize ? g_random_double_range(5500.0, 9000.0) : 7200.0);
            }
        }
        ok = 1;
    }
    g_free(path);
    return ok;
}

/** @brief Loads a fresh sample from Bank D1 (slot 0) or Bank D2 (slot 1) into Layer D2/D3. */
static int roll_layer_d(LabApp *a, int slot) {
    if (slot < 0 || slot >= PS_CUSTOM_SLOTS) {
        return 0;
    }
    char *path = pick_bank_file(a->bank_dir_d[slot], a->custom_path[slot]);
    if (!path) {
        return 0;
    }
    char info[256];
    int ok = 0;
    if (ps_engine_load_custom(a->eng, slot, path, info, sizeof(info)) == 0) {
        g_strlcpy(a->custom_path[slot], path, sizeof(a->custom_path[slot]));
        gtk_label_set_text(GTK_LABEL(a->custom_file_label[slot]), info);
        update_test_buttons(a);
        ok = 1;
    }
    g_free(path);
    return ok;
}

static void on_roll_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    if (a->bank_dir_a[0] == '\0' && a->bank_dir_b[0] == '\0' && a->bank_dir_d[0][0] == '\0' && a->bank_dir_d[1][0] == '\0') {
        gtk_label_set_text(GTK_LABEL(a->status_label), "Select at least one Sample Bank folder (Bank A / B / D1 / D2) first.");
        return;
    }

    int playing = atomic_load_explicit(&a->p->playing, memory_order_relaxed);
    if (playing) {
        int started = 0;
        if (a->bank_dir_a[0] != '\0') {
            a->pending_roll[PS_LAYER_A] = 1;
            a->pending_roll_rnd[PS_LAYER_A] = 1;
            atomic_store_explicit(&a->p->layer[PS_LAYER_A].swap_mute, 1, memory_order_relaxed);
            started = 1;
        }
        if (a->bank_dir_b[0] != '\0' || a->bank_dir_a[0] != '\0') {
            a->pending_roll[PS_LAYER_B] = 1;
            a->pending_roll_rnd[PS_LAYER_B] = 1;
            atomic_store_explicit(&a->p->layer[PS_LAYER_B].swap_mute, 1, memory_order_relaxed);
            started = 1;
        }
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            if (a->bank_dir_d[s][0] != '\0') {
                if (atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed)) {
                    a->pending_roll_d[s] = 1;
                    atomic_store_explicit(&a->p->custom[s].swap_mute, 1, memory_order_relaxed);
                } else {
                    roll_layer_d(a, s);
                }
                started = 1;
            }
        }
        if (started) {
            gtk_label_set_text(GTK_LABEL(a->status_label), "Crossfading into fresh Roll (2.5 s)...");
        }
        return;
    }

    int rolled_a = roll_layer_ab(a, PS_LAYER_A, 1, 1);
    int rolled_b = roll_layer_ab(a, PS_LAYER_B, 1, 1);
    int rolled_d0 = roll_layer_d(a, 0);
    int rolled_d1 = roll_layer_d(a, 1);
    if (!rolled_a && !rolled_b && !rolled_d0 && !rolled_d1) {
        gtk_label_set_text(GTK_LABEL(a->status_label), "No audio files found in configured Sample Banks.");
        return;
    }

    save_config(a);
    gtk_label_set_text(GTK_LABEL(a->status_label), "Rolled soundscape with Auto-Stretch  ·  Press Play to audition");
}

/** @brief Master Auto: rotates Layer A (240s) and Layer B (150s) from Banks A/B; never alters Key/Mode/Layer D/Warmth. */
static void on_master_auto_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    a->master_auto = gtk_toggle_button_get_active(btn) ? 1 : 0;
    a->auto_a_sec = 0.0;
    a->auto_b_sec = 0.0;

    if (a->master_auto && !a->config_loading) {
        if (!atomic_load_explicit(&a->export_active, memory_order_acquire)) {
            int rnd = atomic_load_explicit(&a->p->randomize, memory_order_relaxed) ? 1 : 0;
            int loaded_any = 0;
            if (!atomic_load_explicit(&a->p->layer[PS_LAYER_A].ui_loaded, memory_order_relaxed)) {
                loaded_any |= roll_layer_ab(a, PS_LAYER_A, rnd, 0);
            }
            if (!atomic_load_explicit(&a->p->layer[PS_LAYER_B].ui_loaded, memory_order_relaxed)) {
                loaded_any |= roll_layer_ab(a, PS_LAYER_B, rnd, 0);
            }
            if (loaded_any) {
                save_config(a);
            }
        }
        gtk_label_set_text(GTK_LABEL(a->status_label), "Master Auto On  ·  Staggered Bank A/B rotation with Auto-Stretch");
    } else if (!a->config_loading) {
        gtk_label_set_text(GTK_LABEL(a->status_label), "Master Auto Off");
    }
}

/** @brief Independent Layer D2/D3 Rotate: rotates custom sample from Bank D1 (180s) or Bank D2 (210s) while playing. */
static void on_custom_auto_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_auto_btn, GTK_WIDGET(btn));
    if (s < 0) {
        return;
    }
    a->custom_auto[s] = gtk_toggle_button_get_active(btn) ? 1 : 0;
    a->auto_d_sec[s] = 0.0;

    if (a->custom_auto[s] && !a->config_loading) {
        if (!atomic_load_explicit(&a->export_active, memory_order_acquire) && !atomic_load_explicit(&a->p->custom[s].loaded, memory_order_relaxed)) {
            if (roll_layer_d(a, s)) {
                save_config(a);
            }
        }
        gtk_label_set_text(GTK_LABEL(a->status_label),
                           (s == 0) ? "Layer D2 Rotate On  ·  Rotating Bank D1 every 3.0 min" : "Layer D3 Rotate On  ·  Rotating Bank D2 every 3.5 min");
    } else if (!a->config_loading) {
        gtk_label_set_text(GTK_LABEL(a->status_label), (s == 0) ? "Layer D2 Rotate Off" : "Layer D3 Rotate Off");
    }
}

typedef struct {
    LabApp *app;
    char out_path[PS_PATH_MAX];
    double duration_sec;
    int song_fade;
} ExportJob;

static void export_task_thread(GTask *task, gpointer src, gpointer task_data, GCancellable *cancellable) {
    (void)src;
    (void)cancellable;
    ExportJob *job = (ExportJob *)task_data;
    int rc = ps_engine_export_file(job->app->eng, job->out_path, job->duration_sec, job->song_fade, &job->app->export_progress, &job->app->export_cancel);
    atomic_store_explicit(&job->app->export_thread_busy, 0, memory_order_release);
    g_task_return_int(task, rc);
}

static void set_io_widgets_sensitive(LabApp *a, gboolean sens) {
    gtk_widget_set_sensitive(a->rec_btn, sens);
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        if (a->layer_ui[l].load_btn) {
            gtk_widget_set_sensitive(a->layer_ui[l].load_btn, sens);
        }
        if (a->layer_ui[l].clr_btn) {
            gtk_widget_set_sensitive(a->layer_ui[l].clr_btn, sens);
        }
    }
    gtk_widget_set_sensitive(a->bank_a_btn, sens);
    gtk_widget_set_sensitive(a->bank_b_btn, sens);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        gtk_widget_set_sensitive(a->custom_load_btn[s], sens);
        gtk_widget_set_sensitive(a->custom_clr_btn[s], sens);
        gtk_widget_set_sensitive(a->bank_d_btn[s], sens);
        gtk_widget_set_sensitive(a->custom_auto_btn[s], sens);
    }
    gtk_widget_set_sensitive(a->roll_btn, sens);
    gtk_widget_set_sensitive(a->auto_btn, sens);
    gtk_widget_set_sensitive(a->dur_sc, sens);
    gtk_widget_set_sensitive(a->fade_btn, sens);
    gtk_widget_set_sensitive(a->new_sess_btn, sens);
    gtk_widget_set_sensitive(a->load_sess_btn, sens);
    gtk_widget_set_sensitive(a->save_sess_btn, sens);
}

static void on_export_task_done(GObject *src, GAsyncResult *res, gpointer data) {
    (void)src;
    LabApp *a = (LabApp *)data;
    ExportJob *job = (ExportJob *)g_task_get_task_data(G_TASK(res));
    int rc = (int)g_task_propagate_int(G_TASK(res), NULL);

    atomic_store_explicit(&a->export_active, 0, memory_order_release);
    gtk_button_set_label(GTK_BUTTON(a->exp_btn), "💾 Export...");
    set_io_widgets_sensitive(a, TRUE);

    char buf[320];
    if (rc == 0 && job) {
        const char *base = strrchr(job->out_path, '/');
        base = base ? (base + 1) : job->out_path;
        int mp3 = spawn_companion_mp3(a, job->out_path);
        char *esc_base = g_markup_escape_text(base, -1);
        char *markup = g_strdup_printf("<span weight='600'>Exported %s:</span> %s (%.0f min)%s", job->song_fade ? "song (3s fade)" : "seamless loop", esc_base,
                                       job->duration_sec / 60.0, mp3 ? "  ·  Encoding 320k MP3..." : "");
        gtk_label_set_markup(GTK_LABEL(a->status_label), markup);
        g_free(markup);
        g_free(esc_base);
        return;
    } else if (rc == 1) {
        snprintf(buf, sizeof(buf), "Export cancelled.");
    } else if (rc == -2) {
        snprintf(buf, sizeof(buf), "Nothing active to export (load a file or enable Layer C/D).");
    } else {
        snprintf(buf, sizeof(buf), "Export failed (check folder permissions or disk space).");
    }
    gtk_label_set_text(GTK_LABEL(a->status_label), buf);
}

static void on_export_save_finish(GObject *src, GAsyncResult *res, gpointer data) {
    LabApp *a = (LabApp *)data;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!file) {
        return;
    }
    char *raw_path = g_file_get_path(file);
    g_object_unref(file);
    if (!raw_path) {
        return;
    }
    char *path = ensure_audio_ext(raw_path);
    g_free(raw_path);

    int mins = (a->dur_min > 0) ? a->dur_min : 3;
    remember_parent_dir(a->last_dir_out, path);
    save_config(a);
    ExportJob *job = (ExportJob *)g_malloc0(sizeof(ExportJob));
    job->app = a;
    g_strlcpy(job->out_path, path, sizeof(job->out_path));
    job->duration_sec = (double)mins * 60.0;
    job->song_fade = a->song_fade;
    g_free(path);

    atomic_store_explicit(&a->export_cancel, 0, memory_order_release);
    atomic_store_explicit(&a->export_progress, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&a->export_active, 1, memory_order_release);
    atomic_store_explicit(&a->export_thread_busy, 1, memory_order_release);

    gtk_button_set_label(GTK_BUTTON(a->exp_btn), "✕ Cancel");
    set_io_widgets_sensitive(a, FALSE);
    gtk_label_set_text(GTK_LABEL(a->status_label), "Exporting audio... 0%");

    GTask *task = g_task_new(NULL, NULL, on_export_task_done, a);
    g_task_set_task_data(task, job, g_free);
    g_task_run_in_thread(task, export_task_thread);
    g_object_unref(task);
}

static void on_export_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        atomic_store_explicit(&a->export_cancel, 1, memory_order_release);
        gtk_label_set_text(GTK_LABEL(a->status_label), "Cancelling export...");
        return;
    }
    if (ps_engine_rec_status(a->eng, NULL, NULL)) {
        gtk_label_set_text(GTK_LABEL(a->status_label), "Stop live recording before starting an offline export.");
        return;
    }

    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Export QScapes Track (.flac or .wav)");
    set_dialog_initial_out_dir(dlg, a->last_dir_out);
    int key = atomic_load_explicit(&a->p->target_key, memory_order_relaxed);
    char def_name[64];
    snprintf(def_name, sizeof(def_name), "QScapes_%s.flac", ps_note_name(key));
    gtk_file_dialog_set_initial_name(dlg, def_name);
    static const char *const OUT_PATS[] = {"*.flac", "*.wav", NULL};
    set_dialog_filter(dlg, "FLAC / WAV Audio (*.flac, *.wav)", OUT_PATS);
    gtk_file_dialog_save(dlg, GTK_WINDOW(a->window), NULL, on_export_save_finish, a);
    g_object_unref(dlg);
}

/** @brief Updates a Layer D spacing label with either static interval or live count-up ("12/22 s" / "~12/28 s"). */
static void update_spacing_counter(GtkWidget *lbl, int live, int rnd_tick, int spc, float raw_elapsed, float raw_next, int *last_sig) {
    if (!lbl) {
        return;
    }
    int el = 0, nxt = spc, is_rnd = 0;
    if (live) {
        nxt = (int)llround((double)raw_next);
        if (nxt < 1) {
            nxt = spc;
        }
        el = 1 + (int)floor((double)raw_elapsed);
        if (el > nxt) {
            el = nxt;
        }
        is_rnd = (rnd_tick && nxt != spc) ? 1 : 0;
    }
    int sig = (live << 21) | (is_rnd << 20) | ((el & 0x3FF) << 10) | (nxt & 0x3FF);
    if (sig != *last_sig) {
        *last_sig = sig;
        char buf[32];
        if (live) {
            snprintf(buf, sizeof(buf), is_rnd ? "~%d/%d s" : "%d/%d s", el, nxt);
        } else {
            snprintf(buf, sizeof(buf), "%d s", spc);
        }
        gtk_label_set_text(GTK_LABEL(lbl), buf);
    }
}

/** @brief Captures current continuous mix, tone, and FX sliders into Scene A (0) or Scene B (1). */
static void capture_scene(LabApp *a, int idx) {
    if (!a || idx < 0 || idx > 1) {
        return;
    }
    SceneState *sc = &a->scene[idx];
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        sc->l_lvl[l] = gtk_range_get_value(GTK_RANGE(a->layer_ui[l].lvl_sc));
        sc->l_ton[l] = gtk_range_get_value(GTK_RANGE(a->layer_ui[l].ton_sc));
        sc->l_hpf[l] = gtk_range_get_value(GTK_RANGE(a->layer_ui[l].hpf_sc));
        sc->l_shm[l] = gtk_range_get_value(GTK_RANGE(a->layer_ui[l].shm_sc));
        sc->l_fif[l] = gtk_range_get_value(GTK_RANGE(a->layer_ui[l].fif_sc));
        sc->l_sub[l] = gtk_range_get_value(GTK_RANGE(a->layer_ui[l].sub_sc));
    }
    sc->rain_lvl = gtk_range_get_value(GTK_RANGE(a->rain_sc));
    sc->waves_lvl = gtk_range_get_value(GTK_RANGE(a->waves_sc));
    sc->creek_lvl = gtk_range_get_value(GTK_RANGE(a->creek_sc));
    sc->d_dis = gtk_range_get_value(GTK_RANGE(a->dis_sc));
    sc->d_ton = gtk_range_get_value(GTK_RANGE(a->d_tone_sc));
    sc->bal = gtk_range_get_value(GTK_RANGE(a->bal_sc));
    sc->brt = gtk_range_get_value(GTK_RANGE(a->brt_sc));
    sc->tlfo = gtk_range_get_value(GTK_RANGE(a->tlfo_sc));
    sc->swl = gtk_range_get_value(GTK_RANGE(a->swl_sc));
    sc->rev_mix = gtk_range_get_value(GTK_RANGE(a->rev_mix_sc));
    sc->rev_dec = gtk_range_get_value(GTK_RANGE(a->rev_dec_sc));
    sc->dly_mix = gtk_range_get_value(GTK_RANGE(a->dly_mix_sc));
    sc->dly_fb = gtk_range_get_value(GTK_RANGE(a->dly_fb_sc));

    a->scene_has[idx] = 1;
    a->scene_morph_dir = 0;
    gtk_widget_add_css_class((idx == 0) ? a->scene_a_btn : a->scene_b_btn, "qs-active");
    if (a->scene_has[0] && a->scene_has[1]) {
        gtk_widget_set_sensitive(a->scene_sc, TRUE);
        a->scene_ui_sync = 1;
        gtk_range_set_value(GTK_RANGE(a->scene_sc), (idx == 0) ? 0.0 : 1.0);
        a->scene_ui_sync = 0;
    }
    set_status_kv(a, "Scene saved:", (idx == 0) ? "Scene A  ·  Right-click A/B to update" : "Scene B  ·  Drag slider or click A/B to morph");
}

/** @brief Linearly interpolates all captured continuous sliders between Scene A (t=0) and Scene B (t=1). */
static void apply_scene_morph(LabApp *a, double t) {
    if (!a || !a->scene_has[0] || !a->scene_has[1]) {
        return;
    }
    if (t < 0.0) {
        t = 0.0;
    }
    if (t > 1.0) {
        t = 1.0;
    }
    const SceneState *s0 = &a->scene[0];
    const SceneState *s1 = &a->scene[1];
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        gtk_range_set_value(GTK_RANGE(a->layer_ui[l].lvl_sc), s0->l_lvl[l] + (s1->l_lvl[l] - s0->l_lvl[l]) * t);
        gtk_range_set_value(GTK_RANGE(a->layer_ui[l].ton_sc), s0->l_ton[l] + (s1->l_ton[l] - s0->l_ton[l]) * t);
        gtk_range_set_value(GTK_RANGE(a->layer_ui[l].hpf_sc), s0->l_hpf[l] + (s1->l_hpf[l] - s0->l_hpf[l]) * t);
        gtk_range_set_value(GTK_RANGE(a->layer_ui[l].shm_sc), s0->l_shm[l] + (s1->l_shm[l] - s0->l_shm[l]) * t);
        gtk_range_set_value(GTK_RANGE(a->layer_ui[l].fif_sc), s0->l_fif[l] + (s1->l_fif[l] - s0->l_fif[l]) * t);
        gtk_range_set_value(GTK_RANGE(a->layer_ui[l].sub_sc), s0->l_sub[l] + (s1->l_sub[l] - s0->l_sub[l]) * t);
    }
    gtk_range_set_value(GTK_RANGE(a->rain_sc), s0->rain_lvl + (s1->rain_lvl - s0->rain_lvl) * t);
    gtk_range_set_value(GTK_RANGE(a->waves_sc), s0->waves_lvl + (s1->waves_lvl - s0->waves_lvl) * t);
    gtk_range_set_value(GTK_RANGE(a->creek_sc), s0->creek_lvl + (s1->creek_lvl - s0->creek_lvl) * t);
    gtk_range_set_value(GTK_RANGE(a->dis_sc), s0->d_dis + (s1->d_dis - s0->d_dis) * t);
    gtk_range_set_value(GTK_RANGE(a->d_tone_sc), s0->d_ton + (s1->d_ton - s0->d_ton) * t);
    gtk_range_set_value(GTK_RANGE(a->bal_sc), s0->bal + (s1->bal - s0->bal) * t);
    gtk_range_set_value(GTK_RANGE(a->brt_sc), s0->brt + (s1->brt - s0->brt) * t);
    gtk_range_set_value(GTK_RANGE(a->tlfo_sc), s0->tlfo + (s1->tlfo - s0->tlfo) * t);
    gtk_range_set_value(GTK_RANGE(a->swl_sc), s0->swl + (s1->swl - s0->swl) * t);
    gtk_range_set_value(GTK_RANGE(a->rev_mix_sc), s0->rev_mix + (s1->rev_mix - s0->rev_mix) * t);
    gtk_range_set_value(GTK_RANGE(a->rev_dec_sc), s0->rev_dec + (s1->rev_dec - s0->rev_dec) * t);
    gtk_range_set_value(GTK_RANGE(a->dly_mix_sc), s0->dly_mix + (s1->dly_mix - s0->dly_mix) * t);
    gtk_range_set_value(GTK_RANGE(a->dly_fb_sc), s0->dly_fb + (s1->dly_fb - s0->dly_fb) * t);
}

static void on_scene_btn_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int idx = (GTK_WIDGET(btn) == a->scene_b_btn) ? 1 : 0;
    if (!a->scene_has[idx]) {
        capture_scene(a, idx);
        return;
    }
    if (a->scene_has[0] && a->scene_has[1]) {
        a->scene_morph_dir = (idx == 0) ? -1 : 1;
        set_status_kv(a, "Morphing:", (idx == 0) ? "Gliding to Scene A (6 s)..." : "Gliding to Scene B (6 s)...");
    } else {
        capture_scene(a, idx);
    }
}

static void on_scene_btn_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)n;
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
    capture_scene(a, (w == a->scene_b_btn) ? 1 : 0);
}

static void on_scene_morph_changed(GtkRange *range, gpointer data) {
    LabApp *a = (LabApp *)data;
    if (a->scene_ui_sync) {
        return;
    }
    a->scene_morph_dir = 0;
    apply_scene_morph(a, gtk_range_get_value(range));
}

static gboolean on_ui_tick(gpointer data) {
    LabApp *a = (LabApp *)data;
    int tgt = atomic_load_explicit(&a->p->target_key, memory_order_relaxed);

    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        LayerUI *lu = &a->layer_ui[l];
        PsLayerParams *lp = &a->p->layer[l];
        float pos = atomic_load_explicit(&lp->ui_pos_norm, memory_order_relaxed);
        if (fabsf(pos - lu->vis_pos) > 0.001f) {
            lu->vis_pos = pos;
            gtk_widget_queue_draw(lu->pos_area);
        }

        int loaded = atomic_load_explicit(&lp->ui_loaded, memory_order_relaxed);
        int det_pc = atomic_load_explicit(&lp->ui_detected_pc, memory_order_relaxed);
        int klock = atomic_load_explicit(&lp->key_lock, memory_order_relaxed);
        int ds = (int)llround((double)atomic_load_explicit(&lp->ui_drift_semi, memory_order_relaxed));
        int ps = (int)llround((double)atomic_load_explicit(&lp->pitch_semi, memory_order_relaxed));
        int ks = 0;
        if (loaded && det_pc >= 0 && klock) {
            ks = tgt - det_pc;
            while (ks > 5) {
                ks -= 12;
            }
            while (ks < -6) {
                ks += 12;
            }
        }
        int tot = ks + ds + ps;
        int sig = !loaded ? 0 : ((det_pc < 0 ? 1 : 2) << 20) | (((det_pc + 1) & 0xF) << 12) | ((tot + 64) & 0xFF);

        if (sig != lu->last_pitch_sig) {
            lu->last_pitch_sig = sig;
            char buf[32];
            if (!loaded) {
                snprintf(buf, sizeof(buf), "--");
            } else if (det_pc < 0) {
                if (tot != 0) {
                    snprintf(buf, sizeof(buf), "At %+dst", tot);
                } else {
                    snprintf(buf, sizeof(buf), "Atonal");
                }
            } else {
                snprintf(buf, sizeof(buf), "%s %+dst", ps_note_name(det_pc), tot);
            }
            gtk_label_set_text(GTK_LABEL(lu->drift_label), buf);
        }
    }

    float pl = atomic_load_explicit(&a->p->ui_peak_l, memory_order_relaxed);
    float pr = atomic_load_explicit(&a->p->ui_peak_r, memory_order_relaxed);
    int meter_dirty = (fabsf(pl - a->vis_l) > 0.005f || fabsf(pr - a->vis_r) > 0.005f);
    if (pl >= a->peak_hold_l) {
        a->peak_hold_l = pl;
    } else if (a->peak_hold_l > 0.002f) {
        a->peak_hold_l *= 0.94f;
        meter_dirty = 1;
    } else {
        a->peak_hold_l = 0.0f;
    }
    if (pr >= a->peak_hold_r) {
        a->peak_hold_r = pr;
    } else if (a->peak_hold_r > 0.002f) {
        a->peak_hold_r *= 0.94f;
        meter_dirty = 1;
    } else {
        a->peak_hold_r = 0.0f;
    }
    if (meter_dirty) {
        a->vis_l = pl;
        a->vis_r = pr;
        gtk_widget_queue_draw(a->meter_area);
    }

    int playing_tick = atomic_load_explicit(&a->p->playing, memory_order_relaxed);
    int rnd_tick = atomic_load_explicit(&a->p->randomize, memory_order_relaxed) ? 1 : 0;
    int any_drift_tick = (atomic_load_explicit(&a->p->layer[PS_LAYER_A].ui_loaded, memory_order_relaxed) &&
                          atomic_load_explicit(&a->p->layer[PS_LAYER_A].drift_on, memory_order_relaxed)) ||
                         (atomic_load_explicit(&a->p->layer[PS_LAYER_B].ui_loaded, memory_order_relaxed) &&
                          atomic_load_explicit(&a->p->layer[PS_LAYER_B].drift_on, memory_order_relaxed));

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        int en = atomic_load_explicit(&a->p->mel_voice[v].enabled, memory_order_relaxed);
        int drift_only = (atomic_load_explicit(&a->p->mel_voice[v].on_drift, memory_order_relaxed) && any_drift_tick) ? 1 : 0;
        int spc = (int)llround((double)atomic_load_explicit(&a->p->mel_voice[v].spacing, memory_order_relaxed));
        update_spacing_counter(a->mel_spc_lbl[v], playing_tick && en && !drift_only, rnd_tick, spc,
                               atomic_load_explicit(&a->p->mel_voice[v].ui_elapsed, memory_order_relaxed),
                               atomic_load_explicit(&a->p->mel_voice[v].ui_next, memory_order_relaxed), &a->last_mel_spc_sig[v]);
    }

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        int cust_loaded = atomic_load_explicit(&a->p->custom[s].loaded, memory_order_relaxed);
        int cust_loop = atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed);
        int cust_drift_only = (atomic_load_explicit(&a->p->custom[s].on_drift, memory_order_relaxed) && any_drift_tick) ? 1 : 0;
        int cust_spc = (int)llround((double)atomic_load_explicit(&a->p->custom[s].spacing, memory_order_relaxed));
        update_spacing_counter(a->custom_spacing_lbl[s], playing_tick && cust_loaded && !cust_loop && !cust_drift_only, rnd_tick, cust_spc,
                               atomic_load_explicit(&a->p->custom[s].ui_elapsed, memory_order_relaxed),
                               atomic_load_explicit(&a->p->custom[s].ui_next, memory_order_relaxed), &a->last_cust_spc_sig[s]);
    }

    if (playing_tick) {
        int rnd = rnd_tick;
        if (atomic_load_explicit(&a->p->key_auto, memory_order_relaxed)) {
            a->key_auto_sec += 0.033;
            if (a->key_auto_sec >= 90.0) {
                a->key_auto_sec = 0.0;
                guint cur = gtk_drop_down_get_selected(GTK_DROP_DOWN(a->key_drop));
                guint nxt = rnd ? (guint)g_random_int_range(0, 12) : ((cur + 7u) % 12u);
                if (nxt == cur) {
                    nxt = (nxt + 7u) % 12u;
                }
                gtk_drop_down_set_selected(GTK_DROP_DOWN(a->key_drop), nxt);
            }
        }
        if (atomic_load_explicit(&a->p->mode_auto, memory_order_relaxed)) {
            a->mode_auto_sec += 0.033;
            if (a->mode_auto_sec >= 60.0) {
                a->mode_auto_sec = 0.0;
                guint cur = gtk_drop_down_get_selected(GTK_DROP_DOWN(a->mode_drop));
                guint nxt = rnd ? (guint)g_random_int_range(0, PS_SCALE_COUNT) : ((cur + 1u) % (guint)PS_SCALE_COUNT);
                if (nxt == cur) {
                    nxt = (nxt + 1u) % (guint)PS_SCALE_COUNT;
                }
                gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mode_drop), nxt);
            }
        }

        if (!atomic_load_explicit(&a->export_active, memory_order_acquire)) {
            int rotated = 0;
            if (a->master_auto) {
                a->auto_a_sec += 0.033;
                a->auto_b_sec += 0.033;
                if (a->auto_b_sec >= 150.0 && !a->pending_roll[PS_LAYER_B]) {
                    a->auto_b_sec = 0.0;
                    if (a->bank_dir_b[0] != '\0' || a->bank_dir_a[0] != '\0') {
                        a->pending_roll[PS_LAYER_B] = 1;
                        a->pending_roll_rnd[PS_LAYER_B] = rnd;
                        atomic_store_explicit(&a->p->layer[PS_LAYER_B].swap_mute, 1, memory_order_relaxed);
                        gtk_label_set_text(GTK_LABEL(a->status_label), "Master Auto: Fading Layer B...");
                        rotated = 1;
                    }
                } else if (a->auto_a_sec >= 240.0 && !a->pending_roll[PS_LAYER_A]) {
                    a->auto_a_sec = 0.0;
                    if (a->bank_dir_a[0] != '\0') {
                        a->pending_roll[PS_LAYER_A] = 1;
                        a->pending_roll_rnd[PS_LAYER_A] = rnd;
                        atomic_store_explicit(&a->p->layer[PS_LAYER_A].swap_mute, 1, memory_order_relaxed);
                        gtk_label_set_text(GTK_LABEL(a->status_label), "Master Auto: Fading Layer A...");
                        rotated = 1;
                    }
                }
            }
            static const double AUTO_D_INT[PS_CUSTOM_SLOTS] = {180.0, 210.0};
            for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
                if (a->custom_auto[s] && !rotated && !a->pending_roll_d[s]) {
                    a->auto_d_sec[s] += 0.033;
                    if (a->auto_d_sec[s] >= AUTO_D_INT[s] && a->bank_dir_d[s][0] != '\0') {
                        a->auto_d_sec[s] = 0.0;
                        if (atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed)) {
                            a->pending_roll_d[s] = 1;
                            atomic_store_explicit(&a->p->custom[s].swap_mute, 1, memory_order_relaxed);
                            gtk_label_set_text(GTK_LABEL(a->status_label),
                                               (s == 0) ? "Layer D2 Rotate: Fading Bank D1..." : "Layer D3 Rotate: Fading Bank D2...");
                        } else if (roll_layer_d(a, s)) {
                            save_config(a);
                            gtk_label_set_text(GTK_LABEL(a->status_label),
                                               (s == 0) ? "Layer D2 Rotate: Loaded Bank D1 sample" : "Layer D3 Rotate: Loaded Bank D2 sample");
                        }
                        rotated = 1;
                    }
                }
            }
        }
    }

    if (!atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        int did_swap = 0;
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            if (a->pending_roll[l]) {
                float sg = atomic_load_explicit(&a->p->layer[l].ui_swap_gain, memory_order_relaxed);
                if (!playing_tick || sg <= 0.002f) {
                    a->pending_roll[l] = 0;
                    if (roll_layer_ab(a, l, a->pending_roll_rnd[l], 0)) {
                        did_swap = 1;
                    }
                    atomic_store_explicit(&a->p->layer[l].swap_mute, 0, memory_order_relaxed);
                }
            }
        }
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            if (a->pending_roll_d[s]) {
                float csg = atomic_load_explicit(&a->p->custom[s].ui_swap_gain, memory_order_relaxed);
                if (!playing_tick || csg <= 0.002f) {
                    a->pending_roll_d[s] = 0;
                    if (roll_layer_d(a, s)) {
                        did_swap = 1;
                    }
                    atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
                }
            }
        }
        if (did_swap) {
            save_config(a);
            gtk_label_set_text(GTK_LABEL(a->status_label), "Smooth transition complete  ·  Blooming in");
        }
    }

    double elapsed = 0.0;
    int auto_end = 0;
    int rec_active = ps_engine_rec_status(a->eng, &elapsed, &auto_end);
    if (rec_active && auto_end) {
        finish_live_record(a, "limit reached");
        rec_active = 0;
    }
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        float pct = atomic_load_explicit(&a->export_progress, memory_order_relaxed) * 100.0f;
        char buf[96];
        snprintf(buf, sizeof(buf), "Exporting audio... %.0f%%", pct);
        gtk_label_set_text(GTK_LABEL(a->status_label), buf);
    }
    if (a->scene_morph_dir != 0 && a->scene_has[0] && a->scene_has[1]) {
        double cur = gtk_range_get_value(GTK_RANGE(a->scene_sc));
        double nxt = cur + (double)a->scene_morph_dir * (0.033 / 6.0);
        if (nxt <= 0.0) {
            nxt = 0.0;
            a->scene_morph_dir = 0;
        } else if (nxt >= 1.0) {
            nxt = 1.0;
            a->scene_morph_dir = 0;
        }
        a->scene_ui_sync = 1;
        gtk_range_set_value(GTK_RANGE(a->scene_sc), nxt);
        a->scene_ui_sync = 0;
        apply_scene_morph(a, nxt);
    }
    return G_SOURCE_CONTINUE;
}

static char *get_config_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "qscapes", NULL);
    g_mkdir_with_parents(dir, 0755);
    char *path = g_build_filename(dir, "config", NULL);
    g_free(dir);
    return path;
}

static char *get_sessions_dir(LabApp *a) {
    char *dir = (a && a->sessions_dir[0] != '\0') ? g_strdup(a->sessions_dir) : g_build_filename(g_get_user_config_dir(), "qscapes", "sessions", NULL);
    g_mkdir_with_parents(dir, 0755);
    return dir;
}

static void write_cfg_double(FILE *f, const char *key, const char *fmt, double val) {
    char buf[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(buf, sizeof(buf), fmt, val);
    fprintf(f, "%s=%s\n", key, buf);
}

/** @brief Parses a config double resilient to both '.' and ',' decimal separators. */
static double parse_cfg_double(const char *v) {
    if (!v || v[0] == '\0') {
        return 0.0;
    }
    char buf[64];
    g_strlcpy(buf, v, sizeof(buf));
    for (char *c = buf; *c != '\0'; c++) {
        if (*c == ',') {
            *c = '.';
        }
    }
    return g_ascii_strtod(buf, NULL);
}

/** @brief Removes the previously extracted session bundle temp directory if active. */
static void cleanup_bundle_tmp_dir(LabApp *a) {
    if (!a || a->bundle_tmp_dir[0] == '\0') {
        return;
    }
    if (g_str_has_prefix(a->bundle_tmp_dir, "/tmp/qscapes_bundle_")) {
        char *cmd = g_strdup_printf("rm -rf '%s'", a->bundle_tmp_dir);
        (void)system(cmd);
        g_free(cmd);
    }
    a->bundle_tmp_dir[0] = '\0';
}

/** @brief Removes orphaned /tmp/qscapes_bundle_<pid>_* directories left by crashed processes. */
static void purge_stale_bundle_tmp_dirs(void) {
    GDir *dir = g_dir_open("/tmp", 0, NULL);
    if (!dir) {
        return;
    }
    const char *ent;
    while ((ent = g_dir_read_name(dir)) != NULL) {
        if (!g_str_has_prefix(ent, "qscapes_bundle_")) {
            continue;
        }
        const char *p = ent + strlen("qscapes_bundle_");
        char *end = NULL;
        long pid = strtol(p, &end, 10);
        if (pid > 0 && end && *end == '_') {
            if (kill((pid_t)pid, 0) == -1 && errno == ESRCH) {
                char *cmd = g_strdup_printf("rm -rf '/tmp/%s'", ent);
                (void)system(cmd);
                g_free(cmd);
            }
        }
    }
    g_dir_close(dir);
}

static const char *const MEL_CFG_NAMES[PS_MEL_VOICE_COUNT] = {"bell", "bowl", "sparkle", "thunder"};

/** @brief Appends an in-memory buffer as a regular file entry into an open libarchive writer. */
static int bundle_write_mem_entry(struct archive *aw, const char *entry_name, const char *data, size_t len) {
    struct archive_entry *entry = archive_entry_new();
    if (!entry) {
        return -1;
    }
    archive_entry_set_pathname(entry, entry_name);
    archive_entry_set_size(entry, (la_int64_t)len);
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0644);
    if (archive_write_header(aw, entry) != ARCHIVE_OK) {
        archive_entry_free(entry);
        return -1;
    }
    if (len > 0) {
        la_ssize_t written = archive_write_data(aw, data, len);
        if (written < 0 || (size_t)written != len) {
            archive_entry_free(entry);
            return -1;
        }
    }
    archive_entry_free(entry);
    return 0;
}

/** @brief Appends an on-disk file as an entry into an open libarchive writer. */
static int bundle_write_file_entry(struct archive *aw, const char *entry_name, const char *src_path) {
    struct stat st;
    if (!src_path || src_path[0] == '\0' || stat(src_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    FILE *fp = fopen(src_path, "rb");
    if (!fp) {
        return -1;
    }

    struct archive_entry *entry = archive_entry_new();
    if (!entry) {
        fclose(fp);
        return -1;
    }
    archive_entry_set_pathname(entry, entry_name);
    archive_entry_set_size(entry, st.st_size);
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0644);
    if (archive_write_header(aw, entry) != ARCHIVE_OK) {
        archive_entry_free(entry);
        fclose(fp);
        return -1;
    }

    char buf[65536];
    size_t n;
    int err = 0;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        la_ssize_t w = archive_write_data(aw, buf, n);
        if (w < 0 || (size_t)w != n) {
            err = -1;
            break;
        }
    }
    if (ferror(fp)) {
        err = -1;
    }

    archive_entry_free(entry);
    fclose(fp);
    return err;
}

/** @brief Resolves a session audio path (extracted bundle file, existing path, or Bank folder fallback). */
static int resolve_session_audio_path(const char *extract_dir, const char *raw_val, const char *bank_dir, char *out_path, size_t out_sz) {
    out_path[0] = '\0';
    if (!raw_val || raw_val[0] == '\0') {
        return 0;
    }

    if (extract_dir && extract_dir[0] != '\0') {
        char *cand = g_build_filename(extract_dir, raw_val, NULL);
        if (g_file_test(cand, G_FILE_TEST_IS_REGULAR)) {
            g_strlcpy(out_path, cand, out_sz);
            g_free(cand);
            return 1;
        }
        g_free(cand);
    }

    if (g_file_test(raw_val, G_FILE_TEST_IS_REGULAR)) {
        g_strlcpy(out_path, raw_val, out_sz);
        return 1;
    }

    if (bank_dir && bank_dir[0] != '\0' && g_file_test(bank_dir, G_FILE_TEST_IS_DIR)) {
        char *want_base = g_path_get_basename(raw_val);
        const char *want_stripped = NULL;
        if (g_str_has_prefix(want_base, "A_") || g_str_has_prefix(want_base, "B_")) {
            want_stripped = want_base + 2;
        } else if (g_str_has_prefix(want_base, "D2_") || g_str_has_prefix(want_base, "D3_")) {
            want_stripped = want_base + 3;
        }
        GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
        scan_audio_dir(bank_dir, files, 0);
        int found = 0;
        for (guint i = 0; i < files->len; i++) {
            const char *fp = (const char *)g_ptr_array_index(files, i);
            const char *fb = strrchr(fp, '/');
            fb = fb ? (fb + 1) : fp;
            if (strcmp(fb, want_base) == 0 || (want_stripped && want_stripped[0] != '\0' && strcmp(fb, want_stripped) == 0)) {
                g_strlcpy(out_path, fp, out_sz);
                found = 1;
                break;
            }
        }
        g_ptr_array_unref(files);
        g_free(want_base);
        if (found) {
            return 1;
        }
    }
    return 0;
}

/** @brief Atomically writes full QScapes session state to path (optionally including global Bank A/B/D paths). */
static int save_config_to_path(LabApp *a, const char *path, int include_banks) {
    if (!a || !a->p || !path || path[0] == '\0') {
        return -1;
    }

    char *cfg_mem = NULL;
    size_t cfg_len = 0;
    FILE *f = open_memstream(&cfg_mem, &cfg_len);
    if (!f) {
        return -1;
    }

    PsParams *p = a->p;
    fprintf(f, "# QScapes configuration\n");
    fprintf(f, "version=1\n");
    if (include_banks) {
        fprintf(f, "bank_a=%s\n", a->bank_dir_a);
        fprintf(f, "bank_b=%s\n", a->bank_dir_b);
        fprintf(f, "bank_d1=%s\n", a->bank_dir_d[0]);
        fprintf(f, "bank_d2=%s\n", a->bank_dir_d[1]);
        fprintf(f, "sessions_dir=%s\n", a->sessions_dir);
        fprintf(f, "last_dir_out=%s\n", a->last_dir_out);
        fprintf(f, "last_session=%s\n", a->session_name);
    }

    char layer_ref[PS_LAYER_COUNT][PS_PATH_MAX];
    char custom_ref[PS_CUSTOM_SLOTS][PS_PATH_MAX];
    memset(layer_ref, 0, sizeof(layer_ref));
    memset(custom_ref, 0, sizeof(custom_ref));

    const char *slot_paths[4] = {a->layer_ui[0].file_path, a->layer_ui[1].file_path, a->custom_path[0], a->custom_path[1]};
    const char *slot_tags[4] = {"A", "B", "D2", "D3"};
    char *slot_refs[4] = {layer_ref[0], layer_ref[1], custom_ref[0], custom_ref[1]};

    for (int i = 0; i < 4; i++) {
        if (!slot_paths[i] || slot_paths[i][0] == '\0' || !g_file_test(slot_paths[i], G_FILE_TEST_IS_REGULAR)) {
            continue;
        }
        if (!include_banks) {
            int dup_idx = -1;
            for (int j = 0; j < i; j++) {
                if (slot_paths[j] && strcmp(slot_paths[j], slot_paths[i]) == 0 && slot_refs[j][0] != '\0') {
                    dup_idx = j;
                    break;
                }
            }
            if (dup_idx >= 0) {
                g_strlcpy(slot_refs[i], slot_refs[dup_idx], PS_PATH_MAX);
            } else {
                char *base = g_path_get_basename(slot_paths[i]);
                char pfx[16];
                snprintf(pfx, sizeof(pfx), "%s_", slot_tags[i]);
                if (g_str_has_prefix(base, pfx)) {
                    snprintf(slot_refs[i], PS_PATH_MAX, "audio/%s", base);
                } else {
                    snprintf(slot_refs[i], PS_PATH_MAX, "audio/%s_%s", slot_tags[i], base);
                }
                g_free(base);
            }
        } else if (g_str_has_prefix(slot_paths[i], "/tmp/qscapes_bundle_")) {
            slot_refs[i][0] = '\0';
        } else {
            g_strlcpy(slot_refs[i], slot_paths[i], PS_PATH_MAX);
        }
    }

    fprintf(f, "win_idx=%d\n", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->win_btn)) ? 1 : 0);
    fprintf(f, "win_idx=%d\n", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->win_btn)) ? 1 : 0);
    fprintf(f, "target_key=%d\n", atomic_load_explicit(&p->target_key, memory_order_relaxed));
    fprintf(f, "key_auto=%d\n", atomic_load_explicit(&p->key_auto, memory_order_relaxed));
    fprintf(f, "scale_mode=%d\n", atomic_load_explicit(&p->scale_mode, memory_order_relaxed));
    fprintf(f, "mode_auto=%d\n", atomic_load_explicit(&p->mode_auto, memory_order_relaxed));
    fprintf(f, "modal_sieve=%d\n", atomic_load_explicit(&p->modal_sieve, memory_order_relaxed));
    fprintf(f, "randomize=%d\n", atomic_load_explicit(&p->randomize, memory_order_relaxed));
    write_cfg_double(f, "balance", "%.4f", atomic_load_explicit(&p->balance, memory_order_relaxed));
    write_cfg_double(f, "breathe", "%.4f", atomic_load_explicit(&p->breathe, memory_order_relaxed));
    write_cfg_double(f, "tone_lfo", "%.4f", atomic_load_explicit(&p->tone_lfo, memory_order_relaxed));
    write_cfg_double(f, "swell_b", "%.4f", atomic_load_explicit(&p->swell_b, memory_order_relaxed));
    write_cfg_double(f, "drift_hold_sec", "%.2f", atomic_load_explicit(&p->drift_hold_sec, memory_order_relaxed));
    write_cfg_double(f, "volume", "%.4f", atomic_load_explicit(&p->volume, memory_order_relaxed));
    fprintf(f, "fx_target=%d\n", atomic_load_explicit(&p->fx_target, memory_order_relaxed));
    write_cfg_double(f, "rev_mix", "%.4f", atomic_load_explicit(&p->rev_mix, memory_order_relaxed));
    write_cfg_double(f, "rev_decay", "%.4f", atomic_load_explicit(&p->rev_decay, memory_order_relaxed));
    write_cfg_double(f, "dly_mix", "%.4f", atomic_load_explicit(&p->dly_mix, memory_order_relaxed));
    write_cfg_double(f, "dly_time_ms", "%.2f", atomic_load_explicit(&p->dly_time_ms, memory_order_relaxed));
    write_cfg_double(f, "dly_fb", "%.4f", atomic_load_explicit(&p->dly_fb, memory_order_relaxed));

    fprintf(f, "rain_on=%d\n", a->rain_mode);
    write_cfg_double(f, "rain_level", "%.4f", atomic_load_explicit(&p->rain_level, memory_order_relaxed));
    fprintf(f, "waves_on=%d\n", a->waves_mode);
    write_cfg_double(f, "waves_level", "%.4f", atomic_load_explicit(&p->waves_level, memory_order_relaxed));
    fprintf(f, "creek_on=%d\n", a->creek_mode);
    write_cfg_double(f, "creek_level", "%.4f", atomic_load_explicit(&p->creek_level, memory_order_relaxed));

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        PsMelVoiceParams *vc = &p->mel_voice[v];
        const char *n = MEL_CFG_NAMES[v];
        char key[64];
        fprintf(f, "mel_%s_en=%d\n", n, a->mel_mode[v]);
        fprintf(f, "mel_%s_fx=%d\n", n, atomic_load_explicit(&vc->fx, memory_order_relaxed));
        fprintf(f, "mel_%s_od=%d\n", n, atomic_load_explicit(&vc->on_drift, memory_order_relaxed));
        fprintf(f, "mel_%s_rep=%d\n", n, atomic_load_explicit(&vc->repeats, memory_order_relaxed));
        snprintf(key, sizeof(key), "mel_%s_lvl", n);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&vc->level, memory_order_relaxed));
        snprintf(key, sizeof(key), "mel_%s_spc", n);
        write_cfg_double(f, key, "%.2f", atomic_load_explicit(&vc->spacing, memory_order_relaxed));
    }
    write_cfg_double(f, "layer_d_dissolve", "%.4f", atomic_load_explicit(&p->layer_d_dissolve, memory_order_relaxed));
    write_cfg_double(f, "layer_d_tone_hz", "%.2f", atomic_load_explicit(&p->layer_d_tone_hz, memory_order_relaxed));

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        const char *pfx = (s == 0) ? "custom1" : "custom2";
        PsCustomParams *cp = &p->custom[s];
        char key[64];
        fprintf(f, "%s_path=%s\n", pfx, custom_ref[s]);
        fprintf(f, "%s_mute=%d\n", pfx, atomic_load_explicit(&cp->mute, memory_order_relaxed));
        fprintf(f, "%s_loop=%d\n", pfx, atomic_load_explicit(&cp->loop, memory_order_relaxed));
        fprintf(f, "%s_key_lock=%d\n", pfx, atomic_load_explicit(&cp->key_lock, memory_order_relaxed));
        fprintf(f, "%s_fx=%d\n", pfx, atomic_load_explicit(&cp->fx, memory_order_relaxed));
        fprintf(f, "%s_on_drift=%d\n", pfx, atomic_load_explicit(&cp->on_drift, memory_order_relaxed));
        fprintf(f, "%s_repeats=%d\n", pfx, atomic_load_explicit(&cp->repeats, memory_order_relaxed));
        fprintf(f, "%s_auto=%d\n", pfx, a->custom_auto[s]);
        snprintf(key, sizeof(key), "%s_lvl", pfx);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&cp->level, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_spc", pfx);
        write_cfg_double(f, key, "%.2f", atomic_load_explicit(&cp->spacing, memory_order_relaxed));
    }

    fprintf(f, "master_auto=%d\n", a->master_auto);
    fprintf(f, "dur_min=%d\n", a->dur_min);
    fprintf(f, "song_fade=%d\n", a->song_fade);

    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        const char *pfx = (l == PS_LAYER_A) ? "layer_a" : "layer_b";
        PsLayerParams *lp = &p->layer[l];
        char key[64];
        fprintf(f, "%s_path=%s\n", pfx, layer_ref[l]);
        fprintf(f, "%s_mute=%d\n", pfx, atomic_load_explicit(&lp->mute, memory_order_relaxed));
        fprintf(f, "%s_freeze=%d\n", pfx, atomic_load_explicit(&lp->freeze, memory_order_relaxed));
        fprintf(f, "%s_ping_pong=%d\n", pfx, atomic_load_explicit(&lp->ping_pong, memory_order_relaxed));
        fprintf(f, "%s_key_lock=%d\n", pfx, atomic_load_explicit(&lp->key_lock, memory_order_relaxed));
        fprintf(f, "%s_drift_on=%d\n", pfx, atomic_load_explicit(&lp->drift_on, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_level", pfx);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&lp->level, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_stretch", pfx);
        write_cfg_double(f, key, "%.2f", atomic_load_explicit(&lp->stretch, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_pitch", pfx);
        write_cfg_double(f, key, "%.2f", atomic_load_explicit(&lp->pitch_semi, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_tone", pfx);
        write_cfg_double(f, key, "%.2f", atomic_load_explicit(&lp->tone_hz, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_hpf", pfx);
        write_cfg_double(f, key, "%.2f", atomic_load_explicit(&lp->hpf_hz, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_shimmer", pfx);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&lp->shimmer, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_fifth", pfx);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&lp->fifth, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_sub", pfx);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&lp->sub_oct, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_trim_start", pfx);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&lp->trim_start, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_trim_end", pfx);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&lp->trim_end, memory_order_relaxed));
    }

    fflush(f);
    fclose(f);

    if (!cfg_mem) {
        return -1;
    }

    if (include_banks) {
        char tmp[PS_PATH_MAX];
        snprintf(tmp, sizeof(tmp), "%s.tmp.%d", path, (int)getpid());
        FILE *out = fopen(tmp, "wb");
        if (!out) {
            free(cfg_mem);
            return -1;
        }
        size_t w = fwrite(cfg_mem, 1, cfg_len, out);
        fclose(out);
        free(cfg_mem);
        if (w != cfg_len || rename(tmp, path) != 0) {
            unlink(tmp);
            return -1;
        }
        return 0;
    }

    char tmp_arc[PS_PATH_MAX];
    snprintf(tmp_arc, sizeof(tmp_arc), "%s.tmp.%d", path, (int)getpid());
    struct archive *aw = archive_write_new();
    archive_write_set_format_pax_restricted(aw);
    archive_write_add_filter_none(aw);
    if (archive_write_open_filename(aw, tmp_arc) != ARCHIVE_OK) {
        archive_write_free(aw);
        free(cfg_mem);
        unlink(tmp_arc);
        return -1;
    }

    int arc_err = bundle_write_mem_entry(aw, "session.cfg", cfg_mem, cfg_len);
    free(cfg_mem);

    for (int i = 0; i < 4 && arc_err == 0; i++) {
        if (slot_refs[i][0] == '\0') {
            continue;
        }
        int already_added = 0;
        for (int j = 0; j < i; j++) {
            if (strcmp(slot_refs[j], slot_refs[i]) == 0) {
                already_added = 1;
                break;
            }
        }
        if (!already_added) {
            arc_err = bundle_write_file_entry(aw, slot_refs[i], slot_paths[i]);
        }
    }

    if (archive_write_close(aw) != ARCHIVE_OK) {
        arc_err = -1;
    }
    archive_write_free(aw);

    if (arc_err != 0 || rename(tmp_arc, path) != 0) {
        unlink(tmp_arc);
        return -1;
    }
    return 0;
}

static void save_config(LabApp *a) {
    if (!a || !a->p || a->config_loading) {
        return;
    }
    char *path = get_config_path();
    save_config_to_path(a, path, 1);
    g_free(path);
}

/** @brief Clears all audio layers/slots and resets UI & DSP controls to defaults while preserving global Banks. */
static void reset_to_defaults(LabApp *a) {
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        LayerUI *lu = &a->layer_ui[l];
        a->pending_roll[l] = 0;
        atomic_store_explicit(&a->p->layer[l].swap_mute, 0, memory_order_relaxed);
        ps_engine_clear_layer(a->eng, l);
        lu->file_path[0] = '\0';
        gtk_label_set_text(GTK_LABEL(lu->file_label), "Empty");
        gtk_label_set_text(GTK_LABEL(lu->drift_label), "--");
        lu->vis_pos = 0.0f;
        lu->last_pitch_sig = -1;
        gtk_widget_queue_draw(lu->pos_area);

        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->mute_btn), FALSE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->frz_btn), FALSE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->pp_btn), TRUE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->kl_btn), TRUE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->dr_btn), FALSE);
        gtk_range_set_value(GTK_RANGE(lu->lvl_sc), 1.0);
        gtk_range_set_value(GTK_RANGE(lu->str_sc), (l == PS_LAYER_A) ? 16.0 : 22.0);
        gtk_range_set_value(GTK_RANGE(lu->pit_sc), 0.0);
        gtk_range_set_value(GTK_RANGE(lu->ton_sc), (l == PS_LAYER_A) ? 3200.0 : 7200.0);
        gtk_range_set_value(GTK_RANGE(lu->hpf_sc), (l == PS_LAYER_A) ? 20.0 : 220.0);
        gtk_range_set_value(GTK_RANGE(lu->shm_sc), (l == PS_LAYER_A) ? 0.0 : 0.20);
        gtk_range_set_value(GTK_RANGE(lu->fif_sc), 0.35);
        gtk_range_set_value(GTK_RANGE(lu->sub_sc), (l == PS_LAYER_A) ? 0.15 : 0.0);
    }

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->win_btn), TRUE);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->key_drop), 9);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(a->key_auto_chk), FALSE);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mode_drop), PS_SCALE_MINOR);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(a->mode_auto_chk), FALSE);

    set_rain_mode(a, 0);
    gtk_range_set_value(GTK_RANGE(a->rain_sc), 0.35);
    set_waves_mode(a, 0);
    gtk_range_set_value(GTK_RANGE(a->waves_sc), 0.35);
    set_creek_mode(a, 0);
    gtk_range_set_value(GTK_RANGE(a->creek_sc), 0.35);

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        set_mel_mode(a, v, 0);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mel_fx_btn[v]), TRUE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mel_od_btn[v]), FALSE);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mel_rep_drop[v]), 0);
        gtk_range_set_value(GTK_RANGE(a->mel_lvl_sc[v]), 0.45);
        gtk_range_set_value(GTK_RANGE(a->mel_spc_sc[v]), 22.0);
    }
    gtk_range_set_value(GTK_RANGE(a->dis_sc), 0.35);
    gtk_range_set_value(GTK_RANGE(a->d_tone_sc), 14000.0);

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        a->pending_roll_d[s] = 0;
        atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
        ps_engine_clear_custom(a->eng, s);
        a->custom_path[s][0] = '\0';
        gtk_label_set_text(GTK_LABEL(a->custom_file_label[s]), "Empty");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_mute_btn[s]), FALSE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_loop_btn[s]), FALSE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_kl_btn[s]), TRUE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_fx_btn[s]), TRUE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_ondrift_btn[s]), FALSE);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(a->custom_rep_drop[s]), 0);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_auto_btn[s]), FALSE);
        gtk_range_set_value(GTK_RANGE(a->custom_lvl_sc[s]), 0.50);
        gtk_range_set_value(GTK_RANGE(a->custom_spacing_sc[s]), 22.0);
    }

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->sieve_btn), FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->rnd_btn), FALSE);
    gtk_range_set_value(GTK_RANGE(a->bal_sc), 0.0);
    gtk_range_set_value(GTK_RANGE(a->brt_sc), 0.35);
    gtk_range_set_value(GTK_RANGE(a->tlfo_sc), 0.30);
    gtk_range_set_value(GTK_RANGE(a->swl_sc), 0.85);
    gtk_range_set_value(GTK_RANGE(a->drh_sc), 24.0);
    gtk_range_set_value(GTK_RANGE(a->vol_sc), 0.80);

    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->fxt_drop), 1);
    gtk_range_set_value(GTK_RANGE(a->rev_mix_sc), 0.48);
    gtk_range_set_value(GTK_RANGE(a->rev_dec_sc), 0.82);
    gtk_range_set_value(GTK_RANGE(a->dly_mix_sc), 0.36);
    gtk_range_set_value(GTK_RANGE(a->dly_ms_sc), 480.0);
    gtk_range_set_value(GTK_RANGE(a->dly_fb_sc), 0.55);

    a->scene_has[0] = 0;
    a->scene_has[1] = 0;
    a->scene_morph_dir = 0;
    if (a->scene_a_btn) {
        gtk_widget_remove_css_class(a->scene_a_btn, "qs-active");
    }
    if (a->scene_b_btn) {
        gtk_widget_remove_css_class(a->scene_b_btn, "qs-active");
    }
    if (a->scene_sc) {
        a->scene_ui_sync = 1;
        gtk_range_set_value(GTK_RANGE(a->scene_sc), 0.0);
        a->scene_ui_sync = 0;
        gtk_widget_set_sensitive(a->scene_sc, FALSE);
    }

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->auto_btn), FALSE);
}

/** @brief One-click handler to unload the current session and reset all controls to defaults. */
static void on_new_session_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    on_stop_clicked(NULL, a);
    cleanup_bundle_tmp_dir(a);
    a->config_loading = 1;
    reset_to_defaults(a);
    a->session_name[0] = '\0';
    a->session_path[0] = '\0';
    a->config_loading = 0;
    update_test_buttons(a);
    save_config(a);
    if (a->client) {
        gtk_label_set_markup(GTK_LABEL(a->status_label), "<span weight='600'>QScapes Ready</span>  ·  Session cleared to defaults");
    } else {
        gtk_label_set_text(GTK_LABEL(a->status_label), "JACK Offline");
    }
}

/** @brief Loads config or single-file bundled session from path; unpacks bundles to /tmp and cleans up immediately.
 *  @return 0 on success, -1 on failure. */
static int load_config_from_path(LabApp *a, const char *path, int is_session) {
    if (!a || !a->p || !path || path[0] == '\0') {
        return -1;
    }

    char extract_dir[PS_PATH_MAX];
    extract_dir[0] = '\0';
    char cfg_file[PS_PATH_MAX];
    g_strlcpy(cfg_file, path, sizeof(cfg_file));

    struct archive *ar = archive_read_new();
    archive_read_support_format_all(ar);
    archive_read_support_filter_all(ar);
    if (archive_read_open_filename(ar, path, 65536) == ARCHIVE_OK) {
        struct archive_entry *entry = NULL;
        int r = archive_read_next_header(ar, &entry);
        if (r == ARCHIVE_OK && entry) {
            char tmpl[PS_PATH_MAX];
            snprintf(tmpl, sizeof(tmpl), "/tmp/qscapes_bundle_%ld_XXXXXX", (long)getpid());
            char *tmp_root = mkdtemp(tmpl);
            if (tmp_root) {
                g_strlcpy(extract_dir, tmp_root, sizeof(extract_dir));
                for (; r == ARCHIVE_OK; r = archive_read_next_header(ar, &entry)) {
                    const char *epath = archive_entry_pathname(entry);
                    if (!epath || strstr(epath, "..") != NULL || epath[0] == '/') {
                        continue;
                    }
                    char *out_p = g_build_filename(extract_dir, epath, NULL);
                    char *out_d = g_path_get_dirname(out_p);
                    g_mkdir_with_parents(out_d, 0755);
                    g_free(out_d);

                    if (archive_entry_filetype(entry) == AE_IFREG) {
                        FILE *ef = fopen(out_p, "wb");
                        if (ef) {
                            const void *buff = NULL;
                            size_t size = 0;
                            la_int64_t offset = 0;
                            while (archive_read_data_block(ar, &buff, &size, &offset) == ARCHIVE_OK) {
                                fwrite(buff, 1, size, ef);
                            }
                            fclose(ef);
                        }
                    }
                    g_free(out_p);
                }
                char *extracted_cfg = g_build_filename(extract_dir, "session.cfg", NULL);
                if (g_file_test(extracted_cfg, G_FILE_TEST_IS_REGULAR)) {
                    g_strlcpy(cfg_file, extracted_cfg, sizeof(cfg_file));
                }
                g_free(extracted_cfg);
            }
        }
    }
    archive_read_close(ar);
    archive_read_free(ar);

    FILE *f = fopen(cfg_file, "r");
    if (!f) {
        if (extract_dir[0] != '\0') {
            char *cmd = g_strdup_printf("rm -rf '%s'", extract_dir);
            (void)system(cmd);
            g_free(cmd);
        }
        return -1;
    }

    a->config_loading = 1;
    if (is_session) {
        reset_to_defaults(a);
    }

    int got_master_vol = 0;
    int got_fifth[PS_LAYER_COUNT] = {0, 0};
    char line[PS_PATH_MAX + 256];
    while (fgets(line, sizeof(line), f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) {
            *nl = '\0';
        }
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) {
            continue;
        }
        *eq = '\0';
        const char *k = line;
        const char *v = eq + 1;

        if (!is_session && strcmp(k, "bank_a") == 0) {
            g_strlcpy(a->bank_dir_a, v, sizeof(a->bank_dir_a));
            update_one_bank_btn(a->bank_a_btn, "Bank A", a->bank_dir_a);
        } else if (!is_session && strcmp(k, "bank_b") == 0) {
            g_strlcpy(a->bank_dir_b, v, sizeof(a->bank_dir_b));
            update_one_bank_btn(a->bank_b_btn, "Bank B", a->bank_dir_b);
        } else if (!is_session && strcmp(k, "bank_d1") == 0) {
            g_strlcpy(a->bank_dir_d[0], v, sizeof(a->bank_dir_d[0]));
            update_one_bank_btn(a->bank_d_btn[0], "Bank D1", a->bank_dir_d[0]);
        } else if (!is_session && strcmp(k, "bank_d2") == 0) {
            g_strlcpy(a->bank_dir_d[1], v, sizeof(a->bank_dir_d[1]));
            update_one_bank_btn(a->bank_d_btn[1], "Bank D2", a->bank_dir_d[1]);
        } else if (!is_session && strcmp(k, "last_session") == 0) {
            g_strlcpy(a->session_name, v, sizeof(a->session_name));
        } else if (!is_session && strcmp(k, "sessions_dir") == 0) {
            g_strlcpy(a->sessions_dir, v, sizeof(a->sessions_dir));
        } else if (!is_session && strcmp(k, "last_dir_out") == 0) {
            g_strlcpy(a->last_dir_out, v, sizeof(a->last_dir_out));
        } else if (strcmp(k, "win_idx") == 0) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->win_btn), atoi(v) != 0);
        } else if (strcmp(k, "volume") == 0 || strcmp(k, "master_vol") == 0) {
            double mv = parse_cfg_double(v);
            gtk_range_set_value(GTK_RANGE(a->vol_sc), (mv <= 0.001) ? 1.0 : mv);
            got_master_vol = 1;
        } else if (strcmp(k, "target_key") == 0) {
            int tk = atoi(v);
            if (tk >= 0 && tk < 12) {
                gtk_drop_down_set_selected(GTK_DROP_DOWN(a->key_drop), (guint)tk);
            }
        } else if (strcmp(k, "key_auto") == 0) {
            gtk_check_button_set_active(GTK_CHECK_BUTTON(a->key_auto_chk), atoi(v) != 0);
        } else if (strcmp(k, "scale_mode") == 0 || strcmp(k, "scale_id") == 0) {
            int sc = atoi(v);
            if (sc >= 0 && sc < PS_SCALE_COUNT) {
                gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mode_drop), (guint)sc);
            }
        } else if (strcmp(k, "mode_auto") == 0) {
            gtk_check_button_set_active(GTK_CHECK_BUTTON(a->mode_auto_chk), atoi(v) != 0);
        } else if (strcmp(k, "modal_sieve") == 0) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->sieve_btn), atoi(v) != 0);
        } else if (strcmp(k, "randomize") == 0) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->rnd_btn), atoi(v) != 0);
        } else if (strcmp(k, "fx_target") == 0 || strcmp(k, "route_mode") == 0) {
            int rm = atoi(v);
            if (rm >= 0 && rm <= 2) {
                gtk_drop_down_set_selected(GTK_DROP_DOWN(a->fxt_drop), (guint)rm);
            }
        } else if (strcmp(k, "balance") == 0 || strcmp(k, "blend") == 0) {
            gtk_range_set_value(GTK_RANGE(a->bal_sc), parse_cfg_double(v));
        } else if (strcmp(k, "breathe") == 0 || strcmp(k, "bright") == 0) {
            gtk_range_set_value(GTK_RANGE(a->brt_sc), parse_cfg_double(v));
        } else if (strcmp(k, "tone_lfo") == 0) {
            gtk_range_set_value(GTK_RANGE(a->tlfo_sc), parse_cfg_double(v));
        } else if (strcmp(k, "swell_b") == 0 || strcmp(k, "swell") == 0) {
            gtk_range_set_value(GTK_RANGE(a->swl_sc), parse_cfg_double(v));
        } else if (strcmp(k, "drift_hold_sec") == 0 || strcmp(k, "drift_hold") == 0) {
            gtk_range_set_value(GTK_RANGE(a->drh_sc), parse_cfg_double(v));
        } else if (strcmp(k, "master_auto") == 0 || strcmp(k, "auto_rotate") == 0) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->auto_btn), atoi(v) != 0);
        } else if (strcmp(k, "dur_min") == 0) {
            gtk_range_set_value(GTK_RANGE(a->dur_sc), parse_cfg_double(v));
        } else if (strcmp(k, "song_fade") == 0 || strcmp(k, "fade_enabled") == 0) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fade_btn), atoi(v) != 0);
        } else if (strcmp(k, "rain_on") == 0) {
            set_rain_mode(a, atoi(v));
        } else if (strcmp(k, "rain_level") == 0) {
            gtk_range_set_value(GTK_RANGE(a->rain_sc), parse_cfg_double(v));
        } else if (strcmp(k, "waves_on") == 0) {
            set_waves_mode(a, atoi(v));
        } else if (strcmp(k, "waves_level") == 0) {
            gtk_range_set_value(GTK_RANGE(a->waves_sc), parse_cfg_double(v));
        } else if (strcmp(k, "creek_on") == 0) {
            set_creek_mode(a, atoi(v));
        } else if (strcmp(k, "creek_level") == 0) {
            gtk_range_set_value(GTK_RANGE(a->creek_sc), parse_cfg_double(v));
        } else if (strcmp(k, "layer_d_dissolve") == 0 || strcmp(k, "drone_dissonance") == 0) {
            gtk_range_set_value(GTK_RANGE(a->dis_sc), parse_cfg_double(v));
        } else if (strcmp(k, "layer_d_tone_hz") == 0 || strcmp(k, "drone_tone") == 0) {
            gtk_range_set_value(GTK_RANGE(a->d_tone_sc), parse_cfg_double(v));
        } else if (strcmp(k, "rev_mix") == 0) {
            gtk_range_set_value(GTK_RANGE(a->rev_mix_sc), parse_cfg_double(v));
        } else if (strcmp(k, "rev_decay") == 0) {
            gtk_range_set_value(GTK_RANGE(a->rev_dec_sc), parse_cfg_double(v));
        } else if (strcmp(k, "dly_mix") == 0) {
            gtk_range_set_value(GTK_RANGE(a->dly_mix_sc), parse_cfg_double(v));
        } else if (strcmp(k, "dly_time_ms") == 0 || strcmp(k, "dly_ms") == 0) {
            gtk_range_set_value(GTK_RANGE(a->dly_ms_sc), parse_cfg_double(v));
        } else if (strcmp(k, "dly_fb") == 0) {
            gtk_range_set_value(GTK_RANGE(a->dly_fb_sc), parse_cfg_double(v));
        } else if (strcmp(k, "mel_mode") == 0) {
            int mm = atoi(v);
            if (mm >= 1 && mm <= PS_MEL_VOICE_COUNT) {
                set_mel_mode(a, mm - 1, 1);
            }
        } else if (strcmp(k, "mel_fx") == 0) {
            gboolean b = atoi(v) != 0;
            for (int mv = 0; mv < PS_MEL_VOICE_COUNT; mv++) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mel_fx_btn[mv]), b);
            }
        } else if (strcmp(k, "mel_on_drift") == 0) {
            gboolean b = atoi(v) != 0;
            for (int mv = 0; mv < PS_MEL_VOICE_COUNT; mv++) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mel_od_btn[mv]), b);
            }
        } else if (strcmp(k, "mel_repeats") == 0) {
            int rep = atoi(v) - 1;
            if (rep >= 0 && rep < 3) {
                for (int mv = 0; mv < PS_MEL_VOICE_COUNT; mv++) {
                    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mel_rep_drop[mv]), (guint)rep);
                }
            }
        } else if (strcmp(k, "mel_level") == 0) {
            double lv = parse_cfg_double(v);
            for (int mv = 0; mv < PS_MEL_VOICE_COUNT; mv++) {
                gtk_range_set_value(GTK_RANGE(a->mel_lvl_sc[mv]), lv);
            }
        } else if (strcmp(k, "mel_spacing") == 0) {
            double sp = parse_cfg_double(v);
            for (int mv = 0; mv < PS_MEL_VOICE_COUNT; mv++) {
                gtk_range_set_value(GTK_RANGE(a->mel_spc_sc[mv]), sp);
            }
        } else if (strncmp(k, "mel_", 4) == 0) {
            for (int mv = 0; mv < PS_MEL_VOICE_COUNT; mv++) {
                char pfx[32];
                snprintf(pfx, sizeof(pfx), "mel_%s_", MEL_CFG_NAMES[mv]);
                size_t plen = strlen(pfx);
                if (strncmp(k, pfx, plen) == 0) {
                    const char *sub = k + plen;
                    if (strcmp(sub, "en") == 0 || strcmp(sub, "on") == 0) {
                        set_mel_mode(a, mv, atoi(v));
                    } else if (strcmp(sub, "fx") == 0) {
                        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mel_fx_btn[mv]), atoi(v) != 0);
                    } else if (strcmp(sub, "od") == 0 || strcmp(sub, "on_drift") == 0) {
                        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mel_od_btn[mv]), atoi(v) != 0);
                    } else if (strcmp(sub, "rep") == 0 || strcmp(sub, "repeats") == 0) {
                        int rep = atoi(v) - 1;
                        if (rep >= 0 && rep < 3) {
                            gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mel_rep_drop[mv]), (guint)rep);
                        }
                    } else if (strcmp(sub, "lvl") == 0 || strcmp(sub, "level") == 0) {
                        gtk_range_set_value(GTK_RANGE(a->mel_lvl_sc[mv]), parse_cfg_double(v));
                    } else if (strcmp(sub, "spc") == 0 || strcmp(sub, "spacing") == 0) {
                        gtk_range_set_value(GTK_RANGE(a->mel_spc_sc[mv]), parse_cfg_double(v));
                    }
                    break;
                }
            }
        } else if (strncmp(k, "custom_", 7) == 0 || strncmp(k, "custom1_", 8) == 0 || strncmp(k, "custom2_", 8) == 0) {
            int s = (strncmp(k, "custom2_", 8) == 0) ? 1 : 0;
            const char *sub = (strncmp(k, "custom_", 7) == 0) ? (k + 7) : (k + 8);
            if (strcmp(sub, "path") == 0) {
                char resolved[PS_PATH_MAX];
                if (resolve_session_audio_path(extract_dir, v, a->bank_dir_d[s], resolved, sizeof(resolved))) {
                    char info[256];
                    if (ps_engine_load_custom(a->eng, s, resolved, info, sizeof(info)) == 0) {
                        g_strlcpy(a->custom_path[s], resolved, sizeof(a->custom_path[s]));
                        gtk_label_set_text(GTK_LABEL(a->custom_file_label[s]), info);
                    }
                }
            } else if (strcmp(sub, "mute") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_mute_btn[s]), atoi(v) != 0);
            } else if (strcmp(sub, "loop") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_loop_btn[s]), atoi(v) != 0);
            } else if (strcmp(sub, "key_lock") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_kl_btn[s]), atoi(v) != 0);
            } else if (strcmp(sub, "fx") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_fx_btn[s]), atoi(v) != 0);
            } else if (strcmp(sub, "on_drift") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_ondrift_btn[s]), atoi(v) != 0);
            } else if (strcmp(sub, "repeats") == 0) {
                int rep = atoi(v) - 1;
                if (rep >= 0 && rep < 3) {
                    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->custom_rep_drop[s]), (guint)rep);
                }
            } else if (strcmp(sub, "auto") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_auto_btn[s]), atoi(v) != 0);
            } else if (strcmp(sub, "lvl") == 0 || strcmp(sub, "level") == 0) {
                gtk_range_set_value(GTK_RANGE(a->custom_lvl_sc[s]), parse_cfg_double(v));
            } else if (strcmp(sub, "spc") == 0 || strcmp(sub, "spacing") == 0) {
                gtk_range_set_value(GTK_RANGE(a->custom_spacing_sc[s]), parse_cfg_double(v));
            }
        } else if (strncmp(k, "layer_a_", 8) == 0 || strncmp(k, "layer_b_", 8) == 0) {
            int idx = (strncmp(k, "layer_b_", 8) == 0) ? PS_LAYER_B : PS_LAYER_A;
            LayerUI *lu = &a->layer_ui[idx];
            const char *sub = k + 8;
            if (strcmp(sub, "path") == 0) {
                char resolved[PS_PATH_MAX];
                const char *bdir = (idx == PS_LAYER_A) ? a->bank_dir_a : a->bank_dir_b;
                if (resolve_session_audio_path(extract_dir, v, bdir, resolved, sizeof(resolved))) {
                    char info[256];
                    if (ps_engine_load_file(a->eng, idx, resolved, info, sizeof(info)) == 0) {
                        g_strlcpy(lu->file_path, resolved, sizeof(lu->file_path));
                        gtk_label_set_text(GTK_LABEL(lu->file_label), info);
                        lu->last_pitch_sig = -1;
                    }
                }
            } else if (strcmp(sub, "mute") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->mute_btn), atoi(v) != 0);
            } else if (strcmp(sub, "keylock") == 0 || strcmp(sub, "key_lock") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->kl_btn), atoi(v) != 0);
            } else if (strcmp(sub, "freeze") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->frz_btn), atoi(v) != 0);
            } else if (strcmp(sub, "pingpong") == 0 || strcmp(sub, "ping_pong") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->pp_btn), atoi(v) != 0);
            } else if (strcmp(sub, "drift") == 0 || strcmp(sub, "drift_on") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->dr_btn), atoi(v) != 0);
            } else if (strcmp(sub, "lvl") == 0 || strcmp(sub, "level") == 0) {
                gtk_range_set_value(GTK_RANGE(lu->lvl_sc), parse_cfg_double(v));
            } else if (strcmp(sub, "str") == 0 || strcmp(sub, "stretch") == 0) {
                gtk_range_set_value(GTK_RANGE(lu->str_sc), parse_cfg_double(v));
            } else if (strcmp(sub, "pit") == 0 || strcmp(sub, "pitch") == 0) {
                gtk_range_set_value(GTK_RANGE(lu->pit_sc), parse_cfg_double(v));
            } else if (strcmp(sub, "ton") == 0 || strcmp(sub, "tone") == 0) {
                gtk_range_set_value(GTK_RANGE(lu->ton_sc), parse_cfg_double(v));
            } else if (strcmp(sub, "hpf") == 0) {
                gtk_range_set_value(GTK_RANGE(lu->hpf_sc), parse_cfg_double(v));
            } else if (strcmp(sub, "shm") == 0 || strcmp(sub, "shimmer") == 0) {
                gtk_range_set_value(GTK_RANGE(lu->shm_sc), parse_cfg_double(v));
            } else if (strcmp(sub, "fif") == 0 || strcmp(sub, "fifth") == 0) {
                gtk_range_set_value(GTK_RANGE(lu->fif_sc), parse_cfg_double(v));
                got_fifth[idx] = 1;
            } else if (strcmp(sub, "sub") == 0) {
                gtk_range_set_value(GTK_RANGE(lu->sub_sc), parse_cfg_double(v));
            } else if (strcmp(sub, "trim_start") == 0) {
                float tv = (float)parse_cfg_double(v);
                if (tv < 0.0f) {
                    tv = 0.0f;
                }
                if (tv > 0.98f) {
                    tv = 0.98f;
                }
                atomic_store_explicit(&a->p->layer[idx].trim_start, tv, memory_order_relaxed);
                gtk_widget_queue_draw(lu->pos_area);
            } else if (strcmp(sub, "trim_end") == 0) {
                float tv = (float)parse_cfg_double(v);
                if (tv < 0.02f) {
                    tv = 0.02f;
                }
                if (tv > 1.0f) {
                    tv = 1.0f;
                }
                atomic_store_explicit(&a->p->layer[idx].trim_end, tv, memory_order_relaxed);
                gtk_widget_queue_draw(lu->pos_area);
            }
        }
    }

    if (!got_master_vol || gtk_range_get_value(GTK_RANGE(a->vol_sc)) <= 0.001) {
        gtk_range_set_value(GTK_RANGE(a->vol_sc), 1.0);
    }
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        if (!got_fifth[l]) {
            gtk_range_set_value(GTK_RANGE(a->layer_ui[l].fif_sc), 0.35);
        }
    }

    fclose(f);
    a->config_loading = 0;
    update_test_buttons(a);

    cleanup_bundle_tmp_dir(a);
    if (extract_dir[0] != '\0') {
        g_strlcpy(a->bundle_tmp_dir, extract_dir, sizeof(a->bundle_tmp_dir));
    }
    return 0;
}

static void load_config(LabApp *a) {
    char *path = get_config_path();
    load_config_from_path(a, path, 0);
    g_free(path);
}

/** @brief Saves the active QScapes session to the chosen .qscapes file and persists its name. */
static void on_save_session_finish(GObject *src, GAsyncResult *res, gpointer data) {
    LabApp *a = (LabApp *)data;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!file) {
        return;
    }
    char *raw_path = g_file_get_path(file);
    g_object_unref(file);
    if (!raw_path) {
        return;
    }

    const char *slash = strrchr(raw_path, '/');
    const char *dot = strrchr(raw_path, '.');
    char *path = (dot && (!slash || dot > slash) && g_ascii_strcasecmp(dot, ".qscapes") == 0) ? g_strdup(raw_path) : g_strdup_printf("%s.qscapes", raw_path);
    g_free(raw_path);

    const char *base = strrchr(path, '/');
    base = base ? (base + 1) : path;
    if (save_config_to_path(a, path, 0) == 0) {
        g_strlcpy(a->session_name, base, sizeof(a->session_name));
        g_strlcpy(a->session_path, path, sizeof(a->session_path));
        save_config(a);
        set_status_kv(a, "Saved session:", base);
    } else {
        set_status_kv(a, "Failed to save session:", base);
    }
    g_free(path);
}

/** @brief Opens the Save Session file chooser dialog (Save As flow). */
static void open_save_session_dialog(LabApp *a) {
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Save QScapes Session (.qscapes)");
    char *sdir = get_sessions_dir(a);
    GFile *init = g_file_new_for_path(sdir);
    gtk_file_dialog_set_initial_folder(dlg, init);
    g_object_unref(init);
    g_free(sdir);

    if (a->session_name[0] != '\0') {
        gtk_file_dialog_set_initial_name(dlg, a->session_name);
    } else {
        int key = atomic_load_explicit(&a->p->target_key, memory_order_relaxed);
        char def_name[64];
        snprintf(def_name, sizeof(def_name), "Session_%s.qscapes", ps_note_name(key));
        gtk_file_dialog_set_initial_name(dlg, def_name);
    }
    static const char *const SESS_PATS[] = {"*.qscapes", NULL};
    set_dialog_filter(dlg, "QScapes Sessions (*.qscapes)", SESS_PATS);
    gtk_file_dialog_save(dlg, GTK_WINDOW(a->window), NULL, on_save_session_finish, a);
    g_object_unref(dlg);
}

/** @brief Handles Save / Save As... / Cancel response when overwriting an existing session. */
static void on_save_session_prompt_finish(GObject *src, GAsyncResult *res, gpointer data) {
    LabApp *a = (LabApp *)data;
    GError *err = NULL;
    int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (choice == 0) {
        if (save_config_to_path(a, a->session_path, 0) == 0) {
            save_config(a);
            set_status_kv(a, "Saved session:", a->session_name);
        } else {
            set_status_kv(a, "Failed to save session:", a->session_name);
        }
    } else if (choice == 1) {
        open_save_session_dialog(a);
    }
}

/** @brief Prompts to overwrite an active session (Save / Save As... / Cancel), or opens Save As directly. */
static void on_save_session_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }

    if (a->session_name[0] != '\0' && a->session_path[0] != '\0' && g_file_test(a->session_path, G_FILE_TEST_IS_REGULAR)) {
        GtkAlertDialog *dlg = gtk_alert_dialog_new("Save Session");
        char *detail = g_strdup_printf("Overwrite existing session '%s', or save as a new session file?", a->session_name);
        gtk_alert_dialog_set_detail(dlg, detail);
        g_free(detail);
        const char *const btns[] = {"Save", "Save As...", "Cancel", NULL};
        gtk_alert_dialog_set_buttons(dlg, btns);
        gtk_alert_dialog_set_default_button(dlg, 0);
        gtk_alert_dialog_set_cancel_button(dlg, 2);
        gtk_alert_dialog_set_modal(dlg, TRUE);
        gtk_alert_dialog_choose(dlg, GTK_WINDOW(a->window), NULL, on_save_session_prompt_finish, a);
        g_object_unref(dlg);
        return;
    }

    open_save_session_dialog(a);
}

static void on_load_session_finish(GObject *src, GAsyncResult *res, gpointer data) {
    LabApp *a = (LabApp *)data;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!file) {
        return;
    }
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path) {
        return;
    }

    on_stop_clicked(NULL, a);

    const char *base = strrchr(path, '/');
    base = base ? (base + 1) : path;
    char buf[320];
    if (load_config_from_path(a, path, 1) == 0) {
        g_strlcpy(a->session_name, base, sizeof(a->session_name));
        g_strlcpy(a->session_path, path, sizeof(a->session_path));
        save_config(a);
        snprintf(buf, sizeof(buf), "Loaded session: %s  ·  Press Play to audition", base);
    } else {
        snprintf(buf, sizeof(buf), "Failed to load session: %s", base);
    }
    gtk_label_set_text(GTK_LABEL(a->status_label), buf);
    g_free(path);
}

static void on_load_session_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }

    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Load QScapes Session (.qscapes)");
    char *sdir = get_sessions_dir(a);
    GFile *init = g_file_new_for_path(sdir);
    gtk_file_dialog_set_initial_folder(dlg, init);
    g_object_unref(init);
    g_free(sdir);

    static const char *const SESS_PATS[] = {"*.qscapes", NULL};
    set_dialog_filter(dlg, "QScapes Sessions (*.qscapes)", SESS_PATS);
    gtk_file_dialog_open(dlg, GTK_WINDOW(a->window), NULL, on_load_session_finish, a);
    g_object_unref(dlg);
}

static gboolean on_help_key_pressed(GtkEventControllerKey *ctrl, guint keyval, guint keycode, GdkModifierType state, gpointer data) {
    (void)ctrl;
    (void)keycode;
    (void)state;
    if (keyval == GDK_KEY_Escape) {
        gtk_window_destroy(GTK_WINDOW(data));
        return TRUE;
    }
    return FALSE;
}

static void on_help_destroyed(GtkWidget *w, gpointer data) {
    (void)w;
    LabApp *a = (LabApp *)data;
    a->help_win = NULL;
}

/** @brief Returns the LabApp path buffer for Settings dialog row idx (0..5). */
static char *settings_dir_ptr(LabApp *a, int idx) {
    switch (idx) {
    case 0:
        return a->sessions_dir;
    case 1:
        return a->last_dir_out;
    case 2:
        return a->bank_dir_a;
    case 3:
        return a->bank_dir_b;
    case 4:
        return a->bank_dir_d[0];
    default:
        return a->bank_dir_d[1];
    }
}

/** @brief Refreshes path labels inside the Settings dialog if it is currently open. */
static void update_settings_labels(LabApp *a) {
    if (!a || !a->settings_win) {
        return;
    }
    for (int i = 0; i < 6; i++) {
        if (!a->settings_lbl[i]) {
            continue;
        }
        const char *p = settings_dir_ptr(a, i);
        if (p && p[0] != '\0') {
            gtk_label_set_text(GTK_LABEL(a->settings_lbl[i]), p);
            gtk_widget_set_tooltip_text(a->settings_lbl[i], p);
        } else if (i == 0) {
            char *def = get_sessions_dir(a);
            gtk_label_set_text(GTK_LABEL(a->settings_lbl[i]), def);
            gtk_widget_set_tooltip_text(a->settings_lbl[i], def);
            g_free(def);
        } else {
            gtk_label_set_text(GTK_LABEL(a->settings_lbl[i]), "(Not set — optional)");
            gtk_widget_set_tooltip_text(a->settings_lbl[i], NULL);
        }
    }
}

typedef struct {
    LabApp *app;
    int idx;
} SettingsPickCtx;

static void on_settings_folder_finish(GObject *src, GAsyncResult *res, gpointer data) {
    SettingsPickCtx *ctx = (SettingsPickCtx *)data;
    LabApp *a = ctx->app;
    int idx = ctx->idx;
    g_free(ctx);

    GError *err = NULL;
    GFile *folder = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!folder) {
        return;
    }
    char *path = g_file_get_path(folder);
    g_object_unref(folder);
    if (path) {
        g_strlcpy(settings_dir_ptr(a, idx), path, PS_PATH_MAX);
        g_free(path);
        if (idx >= 2) {
            update_bank_buttons(a);
        } else {
            update_settings_labels(a);
        }
        save_config(a);
    }
}

static void on_settings_browse_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "qs-set-idx"));
    static const char *const TITLES[6] = {"Select Sessions Folder",         "Select Recordings & Exports Folder", "Select Bank A Folder (Layer A)",
                                          "Select Bank B Folder (Layer B)", "Select Bank D1 Folder (Layer D2)",   "Select Bank D2 Folder (Layer D3)"};
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, TITLES[idx]);
    const char *cur = settings_dir_ptr(a, idx);
    if (cur && cur[0] != '\0' && g_file_test(cur, G_FILE_TEST_IS_DIR)) {
        set_dialog_initial_dir(dlg, cur);
    } else {
        set_dialog_initial_out_dir(dlg, NULL);
    }
    SettingsPickCtx *ctx = (SettingsPickCtx *)g_malloc0(sizeof(SettingsPickCtx));
    ctx->app = a;
    ctx->idx = idx;
    gtk_file_dialog_select_folder(dlg, GTK_WINDOW(a->settings_win ? a->settings_win : a->window), NULL, on_settings_folder_finish, ctx);
    g_object_unref(dlg);
}

static void on_settings_destroyed(GtkWidget *w, gpointer data) {
    (void)w;
    LabApp *a = (LabApp *)data;
    a->settings_win = NULL;
    for (int i = 0; i < 6; i++) {
        a->settings_lbl[i] = NULL;
    }
    save_config(a);
}

/** @brief Opens the Folder Settings dialog (also shown automatically on fresh first start). */
static void open_settings_dialog(LabApp *a, int first_run) {
    if (a->settings_win) {
        gtk_window_present(GTK_WINDOW(a->settings_win));
        return;
    }

    GtkWidget *win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), first_run ? "QScapes — Welcome & Folder Setup" : "QScapes — Folder Settings");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(a->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), 620, -1);
    gtk_widget_add_css_class(win, "qs-window");
    a->settings_win = win;
    g_signal_connect(win, "destroy", G_CALLBACK(on_settings_destroyed), a);

    GtkEventController *kc = gtk_event_controller_key_new();
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_help_key_pressed), win);
    gtk_widget_add_controller(win, kc);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(vbox, 12);
    gtk_widget_set_margin_bottom(vbox, 12);
    gtk_widget_set_margin_start(vbox, 14);
    gtk_widget_set_margin_end(vbox, 14);
    gtk_window_set_child(GTK_WINDOW(win), vbox);

    if (first_run) {
        GtkWidget *intro = gtk_label_new("Choose where QScapes saves your shareable sessions and recordings.\n"
                                         "Sample Banks are optional — click Done and press Play to hear the built-in Bell & Sparkle soundscape right away.");
        gtk_label_set_wrap(GTK_LABEL(intro), TRUE);
        gtk_label_set_xalign(GTK_LABEL(intro), 0.0f);
        gtk_box_append(GTK_BOX(vbox), intro);
    }

    GtkWidget *card = make_section_card("Folders & Sample Banks", "qs-sec-mix");
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_box_append(GTK_BOX(card), grid);

    static const char *const LABELS[6] = {"Sessions",         "Recordings / Exports", "Bank A (Layer A)",
                                          "Bank B (Layer B)", "Bank D1 (Layer D2)",   "Bank D2 (Layer D3)"};
    for (int i = 0; i < 6; i++) {
        GtkWidget *lbl = gtk_label_new(LABELS[i]);
        gtk_widget_set_halign(lbl, GTK_ALIGN_START);
        gtk_grid_attach(GTK_GRID(grid), lbl, 0, i, 1, 1);

        a->settings_lbl[i] = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(a->settings_lbl[i]), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(a->settings_lbl[i]), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_hexpand(a->settings_lbl[i], TRUE);
        gtk_grid_attach(GTK_GRID(grid), a->settings_lbl[i], 1, i, 1, 1);

        GtkWidget *btn = gtk_button_new_with_label("Browse...");
        g_object_set_data(G_OBJECT(btn), "qs-set-idx", GINT_TO_POINTER(i));
        g_signal_connect(btn, "clicked", G_CALLBACK(on_settings_browse_clicked), a);
        gtk_grid_attach(GTK_GRID(grid), btn, 2, i, 1, 1);
    }
    gtk_box_append(GTK_BOX(vbox), card);

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(sp, TRUE);
    GtkWidget *done_btn = gtk_button_new_with_label("Done");
    gtk_widget_set_size_request(done_btn, 84, -1);
    g_signal_connect_swapped(done_btn, "clicked", G_CALLBACK(gtk_window_destroy), win);
    gtk_box_append(GTK_BOX(brow), sp);
    gtk_box_append(GTK_BOX(brow), done_btn);
    gtk_box_append(GTK_BOX(vbox), brow);

    update_settings_labels(a);
    gtk_window_present(GTK_WINDOW(win));
}

static void on_settings_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_settings_dialog((LabApp *)data, 0);
}

/** @brief Appends text to a GtkTextBuffer with an optional named Pango style tag. */
static void help_append(GtkTextBuffer *buf, const char *tag, const char *text) {
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buf, &end);
    if (tag) {
        gtk_text_buffer_insert_with_tags_by_name(buf, &end, text, -1, tag, NULL);
    } else {
        gtk_text_buffer_insert(buf, &end, text, -1);
    }
}

/** @brief Opens (or focuses) the QScapes Quick Guide & Help popup window (F1 / ? Help). */
static void on_help_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (a->help_win) {
        gtk_window_present(GTK_WINDOW(a->help_win));
        return;
    }

    GtkWidget *win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), "QScapes — Help");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(a->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), 760, 640);
    gtk_widget_add_css_class(win, "qs-window");
    a->help_win = win;
    g_signal_connect(win, "destroy", G_CALLBACK(on_help_destroyed), a);

    GtkEventController *kc = gtk_event_controller_key_new();
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_help_key_pressed), win);
    gtk_widget_add_controller(win, kc);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(vbox, 12);
    gtk_widget_set_margin_bottom(vbox, 12);
    gtk_widget_set_margin_start(vbox, 14);
    gtk_widget_set_margin_end(vbox, 14);
    gtk_window_set_child(GTK_WINDOW(win), vbox);

    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(card, "qs-card");
    gtk_widget_set_hexpand(card, TRUE);
    gtk_widget_set_vexpand(card, TRUE);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_hexpand(scroll, TRUE);
    gtk_widget_set_vexpand(scroll, TRUE);

    GtkWidget *tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 10);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 10);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_widget_add_css_class(tv, "qs-help-tv");
    gtk_widget_set_hexpand(tv, TRUE);
    gtk_widget_set_vexpand(tv, TRUE);

    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_create_tag(buf, "title", "weight", PANGO_WEIGHT_BOLD, "scale", 1.25, NULL);
    gtk_text_buffer_create_tag(buf, "h", "weight", PANGO_WEIGHT_BOLD, "scale", 1.05, NULL);
    gtk_text_buffer_create_tag(buf, "b", "weight", PANGO_WEIGHT_BOLD, NULL);
    gtk_text_buffer_create_tag(buf, "i", "style", PANGO_STYLE_ITALIC, NULL);
    gtk_text_buffer_create_tag(buf, "mono", "family", "monospace", "scale", 0.92, NULL);

    help_append(buf, "title", "QScapes — Quick Guide\n");
    help_append(buf, NULL, "A real-time spectral soundscape synthesizer for ambient pads, evolving textures, and guitar practice.\n\n");

    help_append(buf, "h", "1. The Four Sound Layers\n");
    help_append(buf, "b", "• Layer A (Base / Bed): ");
    help_append(buf, NULL, "Spectrally stretched foundation. Keep Warmth moderate and HPF low for body.\n");
    help_append(buf, "b", "• Layer B (Atmosphere / Top): ");
    help_append(buf, NULL, "Spectrally stretched upper texture with ");
    help_append(buf, "i", "Layer B Swell");
    help_append(buf, NULL, " (pre-FX bloom & silent pockets so Reverb/Delay echoes breathe).\n");
    help_append(buf, "b", "• Layer C (Atmospheric Beds): ");
    help_append(buf, NULL, "Continuous, unstretched procedural Soft Rain, Ocean Waves, and Running Creek.\n");
    help_append(buf, "b", "• Layer D (Accents & Effects — Unstretched & Clash-Guarded):\n");
    help_append(buf, "b", "   – D1 (Synth): ");
    help_append(buf, NULL, "Toggle any combination of Bell, Bowl, Sparkle, and Thunder in parallel (rotates or randomizes across enabled pills). Use ");
    help_append(buf, "b", "🔔 Test");
    help_append(buf, NULL, " to dial in level immediately.\n");
    help_append(buf, "b", "   – D2 (Custom): ");
    help_append(buf, NULL, "Unstretched sample in ");
    help_append(buf, "i", "Accent");
    help_append(buf, NULL, " mode (12 s cap, spaced/repeats) or continuous crossfaded ");
    help_append(buf, "i", "Loop");
    help_append(buf, NULL, " mode.\n");
    help_append(buf, "b", "   – Dissolve Send: ");
    help_append(buf, NULL, "Smears Layer D accents into a long, soft ambient cloud bed.\n\n");

    help_append(buf, "h", "2. Key Friction Points & Tips\n");
    help_append(buf, "b", "• Playhead Start/End Trim: ");
    help_append(buf, NULL, "Left-click a Layer A/B playhead bar to jump. ");
    help_append(buf, "b", "Right-click");
    help_append(buf, NULL, " to set the nearer Start or End trim bracket (skip quiet intros/tails); ");
    help_append(buf, "b", "Shift + Right-click");
    help_append(buf, NULL, " resets to full file.\n");
    help_append(buf, "b", "• Harmonic Spectral Layers: ");
    help_append(buf, NULL, "Blend ");
    help_append(buf, "i", "Shimmer (+Oct)");
    help_append(buf, NULL, ", ");
    help_append(buf, "i", "Fifth (+5th / 3:2)");
    help_append(buf, NULL, ", and ");
    help_append(buf, "i", "Sub (-Oct)");
    help_append(buf, NULL, " independently on Layers A & B for organ/choir richness.\n");
    help_append(buf, "b", "• Scene Morph (A ↔ B Snapshots): ");
    help_append(buf, NULL, "Click ");
    help_append(buf, "b", "A");
    help_append(buf, NULL, " to store your current slider mix, adjust sliders for a second variant and click ");
    help_append(buf, "b", "B");
    help_append(buf, NULL, ". Click A/B to glide smoothly over 6 s, drag the slider manually, or ");
    help_append(buf, "b", "Right-click");
    help_append(buf, NULL, " A/B to overwrite.\n");
    help_append(buf, "b", "• Key Lock & Atonal Files: ");
    help_append(
        buf, NULL,
        "Loaded files are analyzed for root pitch and auto-transposed to Target Key using cubic Hermite interpolation. Percussive or noise files show ");
    help_append(buf, "i", "Atonal");
    help_append(buf, NULL, " and remain unpitched.\n");
    help_append(buf, "b", "• Keeping Space for Guitar / Bass: ");
    help_append(buf, NULL, "Raise Layer B's ");
    help_append(buf, "b", "HPF Pocket");
    help_append(buf, NULL, " (250–400 Hz) and set Post-Cloud Space Route to ");
    help_append(buf, "i", "Layer B Only");
    help_append(buf, NULL, " so Layer A stays clean and focused.\n");
    help_append(buf, "b", "• Smooth Roll & Auto Transitions: ");
    help_append(buf, NULL, "Clicking ");
    help_append(buf, "b", "↻ Roll");
    help_append(buf, NULL, " or triggering ");
    help_append(buf, "b", "Auto");
    help_append(buf, NULL,
                " while playing fades out over 2.5 s, flushes the spectral ring, and blooms the new sample in over 2.5 s. When paused or stopped, swaps are "
                "instant.\n");
    help_append(buf, "b", "• Live ● Rec vs 💾 Export...:\n");
    help_append(buf, "b", "   – ● Rec: ");
    help_append(buf, NULL,
                "Captures live JACK output with automatic 3 s fade-in & fade-out (via a lookahead tail buffer). Setting Length = 0 (Unlim) records until you "
                "click Stop or close QScapes.\n");
    help_append(buf, "b", "   – 💾 Export...: ");
    help_append(buf, NULL, "Renders faster-than-realtime (1–15 min; 0 defaults to 3 min) as either a ");
    help_append(buf, "i", "3s Song Fade");
    help_append(buf, NULL, " or a ");
    help_append(buf, "i", "4s Seamless Loop");
    help_append(buf, "b", "• Sessions & Single-File Bundles: ");
    help_append(buf, NULL,
                "Your last state always reopens on restart (fresh installs auto-seed Built-in Bell & Sparkle so you can hit Play immediately). Saving a ");
    help_append(buf, "mono", ".qscapes");
    help_append(buf, NULL, " session packs its settings and audio files into a single shareable ");
    help_append(buf, "mono", ".qscapes");
    help_append(buf, NULL, " archive; loading extracts into RAM via ");
    help_append(buf, "mono", "/tmp");
    help_append(buf, NULL, " and cleans up right away, with Sample Bank filename fallback for legacy sessions.\n\n");

    help_append(buf, "h", "3. Auto-Rotation Timers & Behavior\n");
    help_append(buf, NULL, "All five timers run independently while playing with staggered intervals (two file swaps never fire on the same tick):\n");
    help_append(buf, "mono",
                "• Mode Auto       (Scale / Mode)      60 s (1.0 min)  Cycles modes (or random if Randomize is on)\n"
                "• Key Auto        (Target Key)        90 s (1.5 min)  Steps by fifths +7 st (or random if Randomize is on)\n"
                "• Master Auto     (Layer B / Bank B) 150 s (2.5 min)  2.5 s fade-out -> swap + Auto-Stretch -> 2.5 s fade-in\n"
                "• Layer D2 Rotate (Bank D)           180 s (3.0 min)  2.0 s fade in Loop mode; direct swap in Accent mode\n"
                "• Master Auto     (Layer A / Bank A) 240 s (4.0 min)  2.5 s fade-out -> swap + Auto-Stretch -> 2.5 s fade-in\n");
    help_append(buf, "i", "Note: Master Auto rotates only Banks A & B — it never overrides Key Auto, Mode Auto, or Layer D1/D2.\n\n");

    help_append(buf, "h", "4. Shortcuts\n");
    help_append(buf, "mono", "• Space");
    help_append(buf, NULL, ": Play / Pause   ·   ");
    help_append(buf, "mono", "F1");
    help_append(buf, NULL, ": Open Help   ·   ");
    help_append(buf, "mono", "Esc");
    help_append(buf, NULL, ": Close Help\n");
    help_append(buf, NULL, "• Hover over any slider or label for a quick technical explanation.");

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), tv);
    gtk_box_append(GTK_BOX(card), scroll);
    gtk_box_append(GTK_BOX(vbox), card);

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *credit = gtk_label_new("QScapes © 2026 Rob Wijhenke  ·  Spectral stretching inspired by PaulStretch");
    gtk_widget_set_halign(credit, GTK_ALIGN_START);
    gtk_widget_set_hexpand(credit, TRUE);
    gtk_widget_set_opacity(credit, 0.72);

    GtkWidget *close_btn = gtk_button_new_with_label("Close");
    gtk_widget_set_size_request(close_btn, 84, -1);
    g_signal_connect_swapped(close_btn, "clicked", G_CALLBACK(gtk_window_destroy), win);

    gtk_box_append(GTK_BOX(brow), credit);
    gtk_box_append(GTK_BOX(brow), close_btn);
    gtk_box_append(GTK_BOX(vbox), brow);

    gtk_window_present(GTK_WINDOW(win));
}

/** @brief Loads exactly 1 dropped audio file into Layer A or Layer B. */
static gboolean on_layer_ab_drop(GtkDropTarget *target, const GValue *value, double x, double y, gpointer data) {
    (void)target;
    (void)x;
    (void)y;
    LayerUI *lu = (LayerUI *)data;
    if (!lu || !lu->app || atomic_load_explicit(&lu->app->export_active, memory_order_acquire)) {
        return FALSE;
    }
    GdkFileList *fl = (GdkFileList *)g_value_get_boxed(value);
    if (!fl) {
        return FALSE;
    }
    GSList *files = gdk_file_list_get_files(fl);
    if (g_slist_length(files) != 1) {
        g_slist_free(files);
        return FALSE;
    }
    char *path = g_file_get_path(G_FILE(files->data));
    g_slist_free(files);
    if (!path || !g_file_test(path, G_FILE_TEST_IS_REGULAR) || !is_audio_ext(path)) {
        g_free(path);
        return FALSE;
    }

    char info[256];
    if (ps_engine_load_file(lu->app->eng, lu->idx, path, info, sizeof(info)) == 0) {
        lu->app->pending_roll[lu->idx] = 0;
        atomic_store_explicit(&lu->app->p->layer[lu->idx].swap_mute, 0, memory_order_relaxed);
        g_strlcpy(lu->file_path, path, sizeof(lu->file_path));
        remember_parent_dir((lu->idx == PS_LAYER_A) ? lu->app->last_dir_a : lu->app->last_dir_b, path);
        gtk_label_set_text(GTK_LABEL(lu->file_label), info);
        lu->last_pitch_sig = -1;
        save_config(lu->app);
    } else {
        gtk_label_set_text(GTK_LABEL(lu->file_label), "Failed to load audio file.");
    }
    g_free(path);
    return TRUE;
}

/** @brief Loads exactly 1 dropped audio file into Layer D2 (slot 0) or Layer D3 (slot 1). */
static gboolean on_custom_drop(GtkDropTarget *target, const GValue *value, double x, double y, gpointer data) {
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(target), "qs-drop-slot"));
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return FALSE;
    }
    GdkFileList *fl = (GdkFileList *)g_value_get_boxed(value);
    if (!fl) {
        return FALSE;
    }
    GSList *files = gdk_file_list_get_files(fl);
    if (g_slist_length(files) != 1) {
        g_slist_free(files);
        return FALSE;
    }
    char *path = g_file_get_path(G_FILE(files->data));
    g_slist_free(files);
    if (!path || !g_file_test(path, G_FILE_TEST_IS_REGULAR) || !is_audio_ext(path)) {
        g_free(path);
        return FALSE;
    }

    char info[256];
    if (ps_engine_load_custom(a->eng, s, path, info, sizeof(info)) == 0) {
        a->pending_roll_d[s] = 0;
        atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
        g_strlcpy(a->custom_path[s], path, sizeof(a->custom_path[s]));
        remember_parent_dir(a->last_dir_d[s], path);
        gtk_label_set_text(GTK_LABEL(a->custom_file_label[s]), info);
        update_test_buttons(a);
        save_config(a);
    } else {
        gtk_label_set_text(GTK_LABEL(a->custom_file_label[s]), "Failed to load audio file.");
    }
    g_free(path);
    return TRUE;
}

static GtkWidget *build_layer_panel(LabApp *a, int idx) {
    LayerUI *lu = &a->layer_ui[idx];
    lu->app = a;
    lu->idx = idx;
    lu->last_pitch_sig = -1;

    PsLayerParams *lp = &a->p->layer[idx];
    const char *title = (idx == PS_LAYER_A) ? "Layer A — Base / Bed" : "Layer B — Atmosphere / Top";
    const char *accent = (idx == PS_LAYER_A) ? "qs-sec-a" : "qs-sec-b";
    GtkWidget *vbox = make_section_card(title, accent);
    gtk_widget_set_hexpand(vbox, TRUE);

    GtkDropTarget *drop = gtk_drop_target_new(GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
    g_signal_connect(drop, "drop", G_CALLBACK(on_layer_ab_drop), lu);
    gtk_widget_add_controller(vbox, GTK_EVENT_CONTROLLER(drop));

    GtkWidget *frow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    lu->load_btn = gtk_button_new_with_label("Load...");
    g_signal_connect(lu->load_btn, "clicked", G_CALLBACK(on_load_clicked), lu);

    lu->clr_btn = gtk_button_new_with_label("✕");
    gtk_widget_set_tooltip_text(lu->clr_btn, "Unload layer");
    g_signal_connect(lu->clr_btn, "clicked", G_CALLBACK(on_clear_clicked), lu);

    lu->file_label = gtk_label_new("Empty");
    gtk_label_set_xalign(GTK_LABEL(lu->file_label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(lu->file_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(lu->file_label, TRUE);

    gtk_box_append(GTK_BOX(frow), lu->load_btn);
    gtk_box_append(GTK_BOX(frow), lu->clr_btn);
    gtk_box_append(GTK_BOX(frow), lu->file_label);
    gtk_box_append(GTK_BOX(vbox), frow);

    lu->pos_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(lu->pos_area, -1, 14);
    gtk_widget_set_tooltip_text(lu->pos_area, "Left-click: jump playhead  ·  Right-click: set Start/End trim  ·  Shift+Right-click: reset trim");
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(lu->pos_area), on_pos_draw, lu, NULL);
    GtkGesture *click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
    g_signal_connect(click, "pressed", G_CALLBACK(on_pos_clicked), lu);
    gtk_widget_add_controller(lu->pos_area, GTK_EVENT_CONTROLLER(click));
    GtkGesture *rclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
    g_signal_connect(rclick, "pressed", G_CALLBACK(on_pos_rclick), lu);
    gtk_widget_add_controller(lu->pos_area, GTK_EVENT_CONTROLLER(rclick));
    gtk_box_append(GTK_BOX(vbox), lu->pos_area);

    GtkWidget *mrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    lu->mute_btn = gtk_toggle_button_new_with_label("Mute");
    gtk_widget_add_css_class(lu->mute_btn, "qs-toggle");
    gtk_widget_set_tooltip_text(lu->mute_btn, "Mute this layer while keeping its playhead aligned with the other layer");
    g_signal_connect(lu->mute_btn, "toggled", G_CALLBACK(on_mute_toggled), lu);

    lu->frz_btn = gtk_toggle_button_new_with_label("❄ Freeze");
    gtk_widget_add_css_class(lu->frz_btn, "qs-toggle");
    gtk_widget_set_tooltip_text(lu->frz_btn, "Lock the playhead in place to sustain a single endless spectral chord");
    g_signal_connect(lu->frz_btn, "toggled", G_CALLBACK(on_freeze_toggled), lu);

    lu->pp_btn = gtk_toggle_button_new_with_label("Ping-Pong");
    gtk_widget_add_css_class(lu->pp_btn, "qs-toggle");
    gtk_widget_set_size_request(lu->pp_btn, 92, -1);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->pp_btn), TRUE);
    gtk_widget_set_tooltip_text(lu->pp_btn, "Playback edge mode: Ping-Pong reverses smoothly at ends; Wrap loops back to start");
    g_signal_connect(lu->pp_btn, "toggled", G_CALLBACK(on_pingpong_toggled), lu);

    lu->kl_btn = gtk_toggle_button_new_with_label("Key Lock");
    gtk_widget_add_css_class(lu->kl_btn, "qs-toggle");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->kl_btn), TRUE);
    gtk_widget_set_tooltip_text(lu->kl_btn, "Auto-transpose the detected sample root pitch to match the Target Key");
    g_signal_connect(lu->kl_btn, "toggled", G_CALLBACK(on_key_lock_toggled), lu);

    lu->dr_btn = gtk_toggle_button_new_with_label("Drift");
    gtk_widget_add_css_class(lu->dr_btn, "qs-drift");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->dr_btn), atomic_load_explicit(&lp->drift_on, memory_order_relaxed) ? TRUE : FALSE);
    gtk_widget_set_tooltip_text(lu->dr_btn, "Slow mode-aware harmonic pitch drift stepping through intervals of the active Scale Mode");
    g_signal_connect(lu->dr_btn, "toggled", G_CALLBACK(on_drift_toggled), lu);

    lu->drift_label = gtk_label_new("--");
    gtk_widget_set_hexpand(lu->drift_label, TRUE);
    gtk_widget_set_halign(lu->drift_label, GTK_ALIGN_END);
    gtk_widget_set_tooltip_text(lu->drift_label, "Detected sample root key and active total transposition in semitones");

    gtk_box_append(GTK_BOX(mrow), lu->mute_btn);
    gtk_box_append(GTK_BOX(mrow), lu->frz_btn);
    gtk_box_append(GTK_BOX(mrow), lu->pp_btn);
    gtk_box_append(GTK_BOX(mrow), lu->kl_btn);
    gtk_box_append(GTK_BOX(mrow), lu->dr_btn);
    gtk_box_append(GTK_BOX(mrow), lu->drift_label);
    gtk_box_append(GTK_BOX(vbox), mrow);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_box_append(GTK_BOX(vbox), grid);

    int r = 0;
    lu->lvl_sc = add_slider_row(grid, r++, "Level", 0.0, 2.0, 0.02, (double)atomic_load_explicit(&lp->level, memory_order_relaxed), "%.0f%%", 100.0f,
                                &lp->level, "Independent output gain for this layer (100% = unity)");
    gtk_widget_add_css_class(lu->lvl_sc, "qs-center-mark");
    lu->str_sc = add_slider_row(grid, r++, "Stretch", 1.0, 100.0, 0.5, (double)atomic_load_explicit(&lp->stretch, memory_order_relaxed), "%.1fx", 1.0f,
                                &lp->stretch, "Spectral time-stretch factor (1x = original speed, 100x = glacial cloud)");
    lu->pit_sc = add_slider_row(grid, r++, "Pitch", -12.0, 12.0, 1.0, 0.0, "%+.0f st", 1.0f, &lp->pitch_semi,
                                "Manual pitch transposition in semitones (stacks with Key Lock and Drift)");
    gtk_widget_add_css_class(lu->pit_sc, "qs-center-mark");
    lu->ton_sc = add_slider_row(grid, r++, "Warmth", 400.0, 14000.0, 100.0, (double)atomic_load_explicit(&lp->tone_hz, memory_order_relaxed), "%.0f Hz", 1.0f,
                                &lp->tone_hz, "Spectral low-pass cutoff — lower values yield a darker, warmer pad");
    lu->hpf_sc = add_slider_row(grid, r++, "HPF Pocket", 20.0, 1200.0, 10.0, (double)atomic_load_explicit(&lp->hpf_hz, memory_order_relaxed), "%.0f Hz", 1.0f,
                                &lp->hpf_hz, "Spectral high-pass cutoff — carves out low end to leave space for bass or guitar");
    lu->shm_sc = add_slider_row(grid, r++, "Shimmer", 0.0, 1.0, 0.01, (double)atomic_load_explicit(&lp->shimmer, memory_order_relaxed), "%.0f%%", 100.0f,
                                &lp->shimmer, "Blends an octave-up (+1 Oct) crystalline spectral halo into the cloud");
    lu->fif_sc = add_slider_row(grid, r++, "Fifth (+5th)", 0.0, 1.0, 0.01, (double)atomic_load_explicit(&lp->fifth, memory_order_relaxed), "%.0f%%", 100.0f,
                                &lp->fifth, "Blends a pure fifth (+7 st / 3:2) harmonic shimmer into the cloud for organ/choir richness");
    lu->sub_sc = add_slider_row(grid, r++, "Sub (-Oct)", 0.0, 1.0, 0.01, (double)atomic_load_explicit(&lp->sub_oct, memory_order_relaxed), "%.0f%%", 100.0f,
                                &lp->sub_oct, "Blends an octave-down (-1 Oct) deep sub-harmonic weight into the cloud");

    return vbox;
}

static void on_activate(GtkApplication *gtk_app, gpointer data) {
    LabApp *a = (LabApp *)data;

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css, QSCAPES_CSS);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    a->window = gtk_application_window_new(gtk_app);
    gtk_widget_add_css_class(a->window, "qs-window");
    gtk_window_set_title(GTK_WINDOW(a->window), "QScapes v1.1 — Ambient Soundscape Synthesizer & Spectral Drone Engine");
    gtk_window_set_default_size(GTK_WINDOW(a->window), 1080, -1);
    gtk_window_set_resizable(GTK_WINDOW(a->window), TRUE);

    GtkEventController *kc = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(kc, GTK_PHASE_CAPTURE);
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_key_pressed), a);
    gtk_widget_add_controller(a->window, kc);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 9);
    gtk_widget_set_margin_top(root, 9);
    gtk_widget_set_margin_bottom(root, 9);
    gtk_widget_set_margin_start(root, 14);
    gtk_widget_set_margin_end(root, 14);
    gtk_window_set_child(GTK_WINDOW(a->window), root);

    /* Top Bar: Transport (Play/Pause, Stop, Live Rec) + Window + Key + Mode + Meter */
    GtkWidget *trow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(trow, "qs-bar");

    a->play_btn = gtk_toggle_button_new_with_label("▶ Play");
    gtk_widget_add_css_class(a->play_btn, "qs-play");
    gtk_widget_set_size_request(a->play_btn, 90, -1);
    g_signal_connect(a->play_btn, "toggled", G_CALLBACK(on_play_toggled), a);

    GtkWidget *stop_btn = gtk_button_new_with_label("■ Stop");
    gtk_widget_set_size_request(stop_btn, 72, -1);
    gtk_widget_set_tooltip_text(stop_btn, "Stop & reset playheads, drift steps, and accent timers (FX tails ring out)");
    g_signal_connect(stop_btn, "clicked", G_CALLBACK(on_stop_clicked), a);

    a->rec_btn = gtk_toggle_button_new_with_label("● Rec");
    gtk_widget_add_css_class(a->rec_btn, "qs-rec");
    gtk_widget_set_size_request(a->rec_btn, 74, -1);
    gtk_widget_set_tooltip_text(a->rec_btn, "Record live output to FLAC/WAV with 3 s auto fade-in & fade-out (uses Length slider)");
    g_signal_connect(a->rec_btn, "toggled", G_CALLBACK(on_rec_toggled), a);

    a->win_btn = gtk_toggle_button_new_with_label("0.68s Cloud");
    gtk_widget_add_css_class(a->win_btn, "qs-toggle");
    gtk_widget_set_size_request(a->win_btn, 118, -1);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->win_btn), TRUE);
    gtk_widget_set_tooltip_text(a->win_btn, "FFT spectral window size: 0.68s Cloud (ultra-smooth) vs 0.34s Classic (more transient detail)");
    g_signal_connect(a->win_btn, "toggled", G_CALLBACK(on_win_toggled), a);

    GtkWidget *k_lbl = gtk_label_new("Key");
    const char *keys[] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B", NULL};
    a->key_drop = gtk_drop_down_new_from_strings(keys);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->key_drop), 9);
    gtk_widget_set_tooltip_text(a->key_drop, "Target musical key for Key Lock, Modal Sieve, and Layer D1 tuning");
    g_signal_connect(a->key_drop, "notify::selected", G_CALLBACK(on_target_key_changed), a);

    a->key_auto_chk = gtk_check_button_new_with_label("Auto");
    gtk_widget_set_tooltip_text(a->key_auto_chk, "Auto-rotate Target Key every 90 s while playing (independent of Master Auto)");
    g_signal_connect(a->key_auto_chk, "toggled", G_CALLBACK(on_key_auto_toggled), a);

    GtkWidget *m_lbl = gtk_label_new("Mode");
    const char *modes[] = {"Natural Minor", "Major", "Dorian", "Lydian", "Phrygian", "Phrygian Dom (Arabian)", "Harmonic Minor", NULL};
    a->mode_drop = gtk_drop_down_new_from_strings(modes);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mode_drop), PS_SCALE_MINOR);
    gtk_widget_set_tooltip_text(a->mode_drop, "Active musical scale/mode driving Pitch Drift, Modal Sieve, and Layer D1 notes");
    g_signal_connect(a->mode_drop, "notify::selected", G_CALLBACK(on_scale_mode_changed), a);

    a->mode_auto_chk = gtk_check_button_new_with_label("Auto");
    gtk_widget_set_tooltip_text(a->mode_auto_chk, "Auto-rotate Scale Mode every 60 s while playing (independent of Master Auto)");
    g_signal_connect(a->mode_auto_chk, "toggled", G_CALLBACK(on_mode_auto_toggled), a);

    a->meter_area = gtk_drawing_area_new();
    gtk_widget_set_hexpand(a->meter_area, TRUE);
    gtk_widget_set_size_request(a->meter_area, 72, 20);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(a->meter_area), on_meter_draw, a, NULL);

    gtk_box_append(GTK_BOX(trow), a->play_btn);
    gtk_box_append(GTK_BOX(trow), stop_btn);
    gtk_box_append(GTK_BOX(trow), a->rec_btn);
    gtk_box_append(GTK_BOX(trow), a->win_btn);
    gtk_box_append(GTK_BOX(trow), k_lbl);
    gtk_box_append(GTK_BOX(trow), a->key_drop);
    gtk_box_append(GTK_BOX(trow), a->key_auto_chk);
    gtk_box_append(GTK_BOX(trow), m_lbl);
    gtk_box_append(GTK_BOX(trow), a->mode_drop);
    gtk_box_append(GTK_BOX(trow), a->mode_auto_chk);
    gtk_box_append(GTK_BOX(trow), a->meter_area);
    gtk_box_append(GTK_BOX(root), trow);

    GtkWidget *deck_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(deck_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(deck_scroll), TRUE);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(deck_scroll), 240);
    gtk_widget_set_hexpand(deck_scroll, TRUE);
    gtk_widget_set_vexpand(deck_scroll, TRUE);

    GtkWidget *deck = gtk_box_new(GTK_ORIENTATION_VERTICAL, 9);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(deck_scroll), deck);
    gtk_box_append(GTK_BOX(root), deck_scroll);

    /* Section 1 & 2: Layer A (Base) + Layer B (Atmosphere) */
    GtkWidget *lrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_set_homogeneous(GTK_BOX(lrow), TRUE);
    gtk_box_append(GTK_BOX(lrow), build_layer_panel(a, PS_LAYER_A));
    gtk_box_append(GTK_BOX(lrow), build_layer_panel(a, PS_LAYER_B));
    gtk_box_append(GTK_BOX(deck), lrow);

    /* Section 3: Layer C — Atmospheric Beds (Unstretched) */
    GtkWidget *ccard = make_section_card("Layer C — Atmospheric Beds (Unstretched)", "qs-sec-c");
    GtkWidget *beds_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_box_set_homogeneous(GTK_BOX(beds_row), TRUE);

    GtkWidget *rain_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    a->rain_btn = gtk_button_new_with_label("Soft Rain");
    gtk_widget_add_css_class(a->rain_btn, "qs-toggle");
    gtk_widget_set_size_request(a->rain_btn, 108, -1);
    gtk_widget_set_tooltip_text(a->rain_btn, "Click to cycle: Rain 1 (Drizzle) / Rain 2 (Roof) / Off  ·  Right-click: Off");
    g_signal_connect(a->rain_btn, "clicked", G_CALLBACK(on_rain_clicked), a);
    attach_rclick_off(a->rain_btn, G_CALLBACK(on_rain_rclick), a);
    GtkWidget *rain_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(rain_grid), 8);
    gtk_widget_set_hexpand(rain_grid, TRUE);
    a->rain_sc = add_slider_row(rain_grid, 0, "Level", 0.0, 1.0, 0.01, 0.35, "%.0f%%", 100.0f, &a->p->rain_level, "Volume of the Soft Rain atmospheric bed");
    gtk_box_append(GTK_BOX(rain_box), a->rain_btn);
    gtk_box_append(GTK_BOX(rain_box), rain_grid);

    GtkWidget *waves_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    a->waves_btn = gtk_button_new_with_label("Ocean Waves");
    gtk_widget_add_css_class(a->waves_btn, "qs-toggle");
    gtk_widget_set_size_request(a->waves_btn, 108, -1);
    gtk_widget_set_tooltip_text(a->waves_btn, "Click to cycle: Waves 1 (Surf) / Waves 2 (Deep Swell) / Off  ·  Right-click: Off");
    g_signal_connect(a->waves_btn, "clicked", G_CALLBACK(on_waves_clicked), a);
    attach_rclick_off(a->waves_btn, G_CALLBACK(on_waves_rclick), a);
    GtkWidget *waves_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(waves_grid), 8);
    gtk_widget_set_hexpand(waves_grid, TRUE);
    a->waves_sc = add_slider_row(waves_grid, 0, "Level", 0.0, 1.0, 0.01, 0.35, "%.0f%%", 100.0f, &a->p->waves_level,
                                 "Volume of the Ocean Waves atmospheric bed");
    gtk_box_append(GTK_BOX(waves_box), a->waves_btn);
    gtk_box_append(GTK_BOX(waves_box), waves_grid);

    GtkWidget *creek_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    a->creek_btn = gtk_button_new_with_label("Running Creek");
    gtk_widget_add_css_class(a->creek_btn, "qs-toggle");
    gtk_widget_set_size_request(a->creek_btn, 114, -1);
    gtk_widget_set_tooltip_text(a->creek_btn, "Click to cycle: Creek 1 (Forest) / Creek 2 (Mountain Brook) / Off  ·  Right-click: Off");
    g_signal_connect(a->creek_btn, "clicked", G_CALLBACK(on_creek_clicked), a);
    attach_rclick_off(a->creek_btn, G_CALLBACK(on_creek_rclick), a);
    GtkWidget *creek_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(creek_grid), 8);
    gtk_widget_set_hexpand(creek_grid, TRUE);
    a->creek_sc = add_slider_row(creek_grid, 0, "Level", 0.0, 1.0, 0.01, 0.35, "%.0f%%", 100.0f, &a->p->creek_level,
                                 "Volume of the Running Creek atmospheric bed");
    gtk_box_append(GTK_BOX(creek_box), a->creek_btn);
    gtk_box_append(GTK_BOX(creek_box), creek_grid);

    gtk_box_append(GTK_BOX(beds_row), rain_box);
    gtk_box_append(GTK_BOX(beds_row), waves_box);
    gtk_box_append(GTK_BOX(beds_row), creek_box);
    gtk_box_append(GTK_BOX(ccard), beds_row);
    gtk_box_append(GTK_BOX(deck), ccard);

    GtkWidget *dcard = make_section_card("Layer D — Accents & Effects (Unstretched and Clash-Guarded)", "qs-sec-d");
    GtkWidget *dgrid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(dgrid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(dgrid), 6);
    gtk_box_append(GTK_BOX(dcard), dgrid);

    const char *c_reps[] = {"1x", "2x", "3x", NULL};

    static const char *const MEL_LABELS[PS_MEL_VOICE_COUNT] = {"Bell", "Bowl", "Sparkle", "Thunder"};
    static const char *const MEL_TIPS[PS_MEL_VOICE_COUNT] = {
        "Click to cycle: Bell 1 (Bronze) / Bell 2 (Temple) / Bell 3 (Glass) / Off  ·  Right-click: Off",
        "Click to cycle: Bowl 1 (Singing) / Bowl 2 (Crystal) / Bowl 3 (Deep Tibetan) / Off  ·  Right-click: Off",
        "Click to cycle: Sparkle 1 (Twinkle) / Sparkle 2 (Wind Chimes) / Sparkle 3 (Dewdrops) / Off  ·  Right-click: Off",
        "Click to cycle: Thunder 1 (Distant) / Thunder 2 (Deep Sub) / Thunder 3 (Storm Crack) / Off  ·  Right-click: Off"};

    GtkWidget *mel_strips = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_set_homogeneous(GTK_BOX(mel_strips), TRUE);
    gtk_widget_set_hexpand(mel_strips, TRUE);

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        GtkWidget *strip = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
        gtk_widget_add_css_class(strip, "qs-subcard");

        GtkWidget *r1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        a->mel_en_btn[v] = gtk_button_new_with_label(MEL_LABELS[v]);
        gtk_widget_add_css_class(a->mel_en_btn[v], "qs-toggle");
        gtk_widget_set_hexpand(a->mel_en_btn[v], TRUE);
        gtk_widget_set_tooltip_text(a->mel_en_btn[v], MEL_TIPS[v]);
        g_signal_connect(a->mel_en_btn[v], "clicked", G_CALLBACK(on_mel_en_clicked), a);
        attach_rclick_off(a->mel_en_btn[v], G_CALLBACK(on_mel_en_rclick), a);

        a->mel_test_btn[v] = gtk_button_new_with_label("🔔 Test");
        gtk_widget_set_tooltip_text(a->mel_test_btn[v], "Trigger this voice immediately to calibrate level");
        g_signal_connect(a->mel_test_btn[v], "clicked", G_CALLBACK(on_mel_test_clicked), a);

        gtk_box_append(GTK_BOX(r1), a->mel_en_btn[v]);
        gtk_box_append(GTK_BOX(r1), a->mel_test_btn[v]);
        gtk_box_append(GTK_BOX(strip), r1);

        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        a->mel_fx_btn[v] = gtk_toggle_button_new_with_label("FX");
        gtk_widget_add_css_class(a->mel_fx_btn[v], "qs-toggle");
        gtk_widget_set_hexpand(a->mel_fx_btn[v], TRUE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mel_fx_btn[v]), TRUE);
        gtk_widget_set_tooltip_text(a->mel_fx_btn[v], "Send this voice to Post-Cloud Reverb & Ping-Pong Delay");
        g_signal_connect(a->mel_fx_btn[v], "toggled", G_CALLBACK(on_mel_fx_toggled), a);

        a->mel_od_btn[v] = gtk_toggle_button_new_with_label("Drift");
        gtk_widget_add_css_class(a->mel_od_btn[v], "qs-drift");
        gtk_widget_set_hexpand(a->mel_od_btn[v], TRUE);
        gtk_widget_set_tooltip_text(a->mel_od_btn[v], "Trigger this voice on Layer A/B pitch-drift shifts");
        g_signal_connect(a->mel_od_btn[v], "toggled", G_CALLBACK(on_mel_ondrift_toggled), a);

        a->mel_rep_drop[v] = gtk_drop_down_new_from_strings(c_reps);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mel_rep_drop[v]), 0);
        if (v == PS_MEL_VOICE_THUNDER) {
            gtk_widget_set_sensitive(a->mel_rep_drop[v], FALSE);
            gtk_widget_set_tooltip_text(a->mel_rep_drop[v], "Thunder plays a single rolling rumble per trigger");
        } else {
            gtk_widget_set_tooltip_text(a->mel_rep_drop[v], "Number of decaying strikes per trigger");
        }
        g_signal_connect(a->mel_rep_drop[v], "notify::selected", G_CALLBACK(on_mel_repeats_changed), a);

        gtk_box_append(GTK_BOX(r2), a->mel_fx_btn[v]);
        gtk_box_append(GTK_BOX(r2), a->mel_od_btn[v]);
        gtk_box_append(GTK_BOX(r2), a->mel_rep_drop[v]);
        gtk_box_append(GTK_BOX(strip), r2);

        GtkWidget *sgrid = gtk_grid_new();
        gtk_grid_set_row_spacing(GTK_GRID(sgrid), 4);
        gtk_grid_set_column_spacing(GTK_GRID(sgrid), 4);
        a->mel_lvl_sc[v] = add_mini_slider_row(sgrid, 0, "Lvl", 0.0, 1.0, 0.01, 0.45, "%.0f%%", 100.0f, &a->p->mel_voice[v].level,
                                               "Output volume for this Layer D1 voice");
        a->mel_spc_sc[v] = add_mini_slider_row(sgrid, 1, "Spc", 1.0, 60.0, 1.0, 22.0, "%.0f s", 1.0f, &a->p->mel_voice[v].spacing,
                                               "Average interval in seconds between automatic triggers");
        a->mel_spc_lbl[v] = GTK_WIDGET(g_object_get_data(G_OBJECT(a->mel_spc_sc[v]), "qs-val-label"));
        a->last_mel_spc_sig[v] = -1;
        gtk_box_append(GTK_BOX(strip), sgrid);

        gtk_box_append(GTK_BOX(mel_strips), strip);
    }

    gtk_grid_attach(GTK_GRID(dgrid), mel_strips, 0, 0, 7, 2);

    gtk_grid_attach(GTK_GRID(dgrid), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), 0, 2, 7, 1);

    GtkWidget *cus_panes = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_set_homogeneous(GTK_BOX(cus_panes), TRUE);
    gtk_widget_set_hexpand(cus_panes, TRUE);

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        GtkWidget *pane = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
        gtk_widget_add_css_class(pane, "qs-subcard");

        GtkDropTarget *cdrop = gtk_drop_target_new(GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
        g_object_set_data(G_OBJECT(cdrop), "qs-drop-slot", GINT_TO_POINTER(s));
        g_signal_connect(cdrop, "drop", G_CALLBACK(on_custom_drop), a);
        gtk_widget_add_controller(pane, GTK_EVENT_CONTROLLER(cdrop));

        GtkWidget *r1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        a->custom_load_btn[s] = gtk_button_new_with_label("Load...");
        gtk_widget_set_tooltip_text(a->custom_load_btn[s], (s == 0) ? "Load Layer D2 custom sample (Left pane)" : "Load Layer D3 custom sample (Right pane)");
        g_signal_connect(a->custom_load_btn[s], "clicked", G_CALLBACK(on_custom_load_clicked), a);

        a->custom_clr_btn[s] = gtk_button_new_with_label("✕");
        gtk_widget_set_tooltip_text(a->custom_clr_btn[s], "Unload custom sample");
        g_signal_connect(a->custom_clr_btn[s], "clicked", G_CALLBACK(on_custom_clear_clicked), a);

        a->custom_mute_btn[s] = gtk_toggle_button_new_with_label("⏸");
        gtk_widget_add_css_class(a->custom_mute_btn[s], "qs-toggle");
        gtk_widget_set_tooltip_text(a->custom_mute_btn[s], "Mute / pause this sample slot (keeps loop phase-aligned)");
        g_signal_connect(a->custom_mute_btn[s], "toggled", G_CALLBACK(on_custom_mute_toggled), a);

        a->custom_file_label[s] = gtk_label_new("Empty");
        gtk_label_set_xalign(GTK_LABEL(a->custom_file_label[s]), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(a->custom_file_label[s]), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_hexpand(a->custom_file_label[s], TRUE);

        a->custom_test_btn[s] = gtk_button_new_with_label("🔔 Test");
        gtk_widget_set_tooltip_text(a->custom_test_btn[s], "Trigger loaded custom sample immediately to calibrate level (Accent mode)");
        g_signal_connect(a->custom_test_btn[s], "clicked", G_CALLBACK(on_custom_test_clicked), a);

        gtk_box_append(GTK_BOX(r1), a->custom_load_btn[s]);
        gtk_box_append(GTK_BOX(r1), a->custom_clr_btn[s]);
        gtk_box_append(GTK_BOX(r1), a->custom_mute_btn[s]);
        gtk_box_append(GTK_BOX(r1), a->custom_file_label[s]);
        gtk_box_append(GTK_BOX(r1), a->custom_test_btn[s]);
        gtk_box_append(GTK_BOX(pane), r1);

        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        a->custom_loop_btn[s] = gtk_toggle_button_new_with_label("Loop");
        gtk_widget_add_css_class(a->custom_loop_btn[s], "qs-toggle");
        gtk_widget_set_hexpand(a->custom_loop_btn[s], TRUE);
        gtk_widget_set_tooltip_text(a->custom_loop_btn[s], "Continuous crossfaded loop when active; spaced one-shot Accent (capped at 12 s) when off");
        g_signal_connect(a->custom_loop_btn[s], "toggled", G_CALLBACK(on_custom_loop_toggled), a);

        a->custom_kl_btn[s] = gtk_toggle_button_new_with_label("Key Lock");
        gtk_widget_add_css_class(a->custom_kl_btn[s], "qs-toggle");
        gtk_widget_set_hexpand(a->custom_kl_btn[s], TRUE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_kl_btn[s]), TRUE);
        gtk_widget_set_tooltip_text(a->custom_kl_btn[s], "Auto-transpose pitched custom sample to match the Target Key");
        g_signal_connect(a->custom_kl_btn[s], "toggled", G_CALLBACK(on_custom_keylock_toggled), a);

        a->custom_fx_btn[s] = gtk_toggle_button_new_with_label("FX");
        gtk_widget_add_css_class(a->custom_fx_btn[s], "qs-toggle");
        gtk_widget_set_hexpand(a->custom_fx_btn[s], TRUE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_fx_btn[s]), TRUE);
        gtk_widget_set_tooltip_text(a->custom_fx_btn[s], "Send custom sample to Post-Cloud Space (Delay + Reverb in Accent; Reverb glue in Loop)");
        g_signal_connect(a->custom_fx_btn[s], "toggled", G_CALLBACK(on_custom_fx_toggled), a);

        a->custom_ondrift_btn[s] = gtk_toggle_button_new_with_label("Drift");
        gtk_widget_add_css_class(a->custom_ondrift_btn[s], "qs-drift");
        gtk_widget_set_hexpand(a->custom_ondrift_btn[s], TRUE);
        gtk_widget_set_tooltip_text(a->custom_ondrift_btn[s], "Trigger custom Accent on Layer A/B pitch-drift shifts");
        g_signal_connect(a->custom_ondrift_btn[s], "toggled", G_CALLBACK(on_custom_ondrift_toggled), a);

        a->custom_rep_drop[s] = gtk_drop_down_new_from_strings(c_reps);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(a->custom_rep_drop[s]), 0);
        gtk_widget_set_tooltip_text(a->custom_rep_drop[s], "Number of decaying plays per trigger (Accent mode)");
        g_signal_connect(a->custom_rep_drop[s], "notify::selected", G_CALLBACK(on_custom_repeats_changed), a);

        a->custom_auto_btn[s] = gtk_toggle_button_new_with_label("Rotate");
        gtk_widget_add_css_class(a->custom_auto_btn[s], "qs-toggle");
        gtk_widget_set_hexpand(a->custom_auto_btn[s], TRUE);
        gtk_widget_set_tooltip_text(a->custom_auto_btn[s], (s == 0) ? "Auto-rotate Layer D2 sample from Bank D1 every 3.0 min while playing"
                                                                    : "Auto-rotate Layer D3 sample from Bank D2 every 3.5 min while playing");
        g_signal_connect(a->custom_auto_btn[s], "toggled", G_CALLBACK(on_custom_auto_toggled), a);

        gtk_box_append(GTK_BOX(r2), a->custom_loop_btn[s]);
        gtk_box_append(GTK_BOX(r2), a->custom_kl_btn[s]);
        gtk_box_append(GTK_BOX(r2), a->custom_fx_btn[s]);
        gtk_box_append(GTK_BOX(r2), a->custom_ondrift_btn[s]);
        gtk_box_append(GTK_BOX(r2), a->custom_rep_drop[s]);
        gtk_box_append(GTK_BOX(r2), a->custom_auto_btn[s]);
        gtk_box_append(GTK_BOX(pane), r2);

        GtkWidget *cus_sl = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_box_set_homogeneous(GTK_BOX(cus_sl), TRUE);
        GtkWidget *cus_g1 = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(cus_g1), 4);
        a->custom_lvl_sc[s] = add_mini_slider_row(cus_g1, 0, "Lvl", 0.0, 1.0, 0.01, 0.50, "%.0f%%", 100.0f, &a->p->custom[s].level,
                                                  "Output volume for this custom sample slot");
        GtkWidget *cus_g2 = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(cus_g2), 4);
        a->custom_spacing_sc[s] = add_mini_slider_row(cus_g2, 0, "Spc", 1.0, 60.0, 1.0, 22.0, "%.0f s", 1.0f, &a->p->custom[s].spacing,
                                                      "Average interval in seconds between automatic Accent triggers");
        a->custom_spacing_lbl[s] = GTK_WIDGET(g_object_get_data(G_OBJECT(a->custom_spacing_sc[s]), "qs-val-label"));
        a->last_cust_spc_sig[s] = -1;
        gtk_box_append(GTK_BOX(cus_sl), cus_g1);
        gtk_box_append(GTK_BOX(cus_sl), cus_g2);
        gtk_box_append(GTK_BOX(pane), cus_sl);

        gtk_box_append(GTK_BOX(cus_panes), pane);
    }
    gtk_grid_attach(GTK_GRID(dgrid), cus_panes, 0, 3, 7, 2);

    GtkWidget *d_bot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_box_set_homogeneous(GTK_BOX(d_bot), TRUE);
    GtkWidget *dis_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(dis_grid), 10);
    a->dis_sc = add_slider_row(dis_grid, 0, "Dissolve Send", 0.0, 1.0, 0.01, 0.35, "%.0f%%", 100.0f, &a->p->layer_d_dissolve,
                               "Smears Layer D accents into a long, heavily diffused ambient cloud bed so they melt away");
    GtkWidget *dtone_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(dtone_grid), 10);
    a->d_tone_sc = add_slider_row(dtone_grid, 0, "Warmth / Tone", 400.0, 14000.0, 100.0, 14000.0, "%.0f Hz", 1.0f, &a->p->layer_d_tone_hz,
                                  "Shared stereo low-pass warmth filter across all Layer D voices and samples (14000 Hz = open)");
    gtk_box_append(GTK_BOX(d_bot), dis_grid);
    gtk_box_append(GTK_BOX(d_bot), dtone_grid);
    gtk_grid_attach(GTK_GRID(dgrid), d_bot, 0, 5, 7, 1);
    gtk_box_append(GTK_BOX(deck), dcard);

    /* Blend & Post-Cloud Space Row */
    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_set_homogeneous(GTK_BOX(brow), TRUE);
    gtk_box_append(GTK_BOX(deck), brow);

    GtkWidget *mcard = make_section_card("Master Blend & Evolution", "qs-sec-mix");
    GtkWidget *mgrid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(mgrid), 5);
    gtk_grid_set_column_spacing(GTK_GRID(mgrid), 10);
    gtk_box_append(GTK_BOX(mcard), mgrid);

    int r = 0;
    GtkWidget *opt_lbl = gtk_label_new("Shaping");
    gtk_widget_set_halign(opt_lbl, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(mgrid), opt_lbl, 0, r, 1, 1);

    GtkWidget *opt_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    a->sieve_btn = gtk_toggle_button_new_with_label("Modal Sieve");
    gtk_widget_add_css_class(a->sieve_btn, "qs-toggle");
    gtk_widget_set_hexpand(a->sieve_btn, TRUE);
    gtk_widget_set_tooltip_text(a->sieve_btn, "Spectral filter that boosts in-scale notes and attenuates out-of-scale frequencies");
    g_signal_connect(a->sieve_btn, "toggled", G_CALLBACK(on_modal_sieve_toggled), a);

    a->rnd_btn = gtk_toggle_button_new_with_label("Randomize");
    gtk_widget_add_css_class(a->rnd_btn, "qs-toggle");
    gtk_widget_set_hexpand(a->rnd_btn, TRUE);
    gtk_widget_set_tooltip_text(a->rnd_btn, "Adds organic randomness to pitch-drift steps, hold times, swell gaps, and accent timing");
    g_signal_connect(a->rnd_btn, "toggled", G_CALLBACK(on_randomize_toggled), a);

    gtk_box_append(GTK_BOX(opt_box), a->sieve_btn);
    gtk_box_append(GTK_BOX(opt_box), a->rnd_btn);
    gtk_grid_attach(GTK_GRID(mgrid), opt_box, 1, r++, 1, 1);

    a->bal_sc = add_slider_row(mgrid, r++, "A ↔ B Blend", -1.0, 1.0, 0.02, 0.0, "%+.0f%%", 100.0f, &a->p->balance,
                               "Crossfade between Layer A only (-100%), equal mix (0%), and Layer B only (+100%)");
    gtk_widget_add_css_class(a->bal_sc, "qs-center-mark");
    a->brt_sc = add_slider_row(mgrid, r++, "Breathing", 0.0, 1.0, 0.01, 0.35, "%.0f%%", 100.0f, &a->p->breathe,
                               "Slow asynchronous volume ebb-and-flow between Layer A and Layer B");
    a->tlfo_sc = add_slider_row(mgrid, r++, "Tone LFO", 0.0, 1.0, 0.01, 0.30, "%.0f%%", 100.0f, &a->p->tone_lfo,
                                "Slowly sweeps Layer A and B Warmth cutoffs over ~30-40 s for living tonal motion");
    a->swl_sc = add_slider_row(mgrid, r++, "Layer B Swell", 0.0, 1.0, 0.01, 0.85, "%.0f%%", 100.0f, &a->p->swell_b,
                               "Pre-FX bloom and quiet pocket on Layer B so Reverb and Delay echoes drift clearly");
    a->drh_sc = add_slider_row(mgrid, r++, "Drift Hold", 10.0, 60.0, 1.0, 24.0, "%.0f s", 1.0f, &a->p->drift_hold_sec,
                               "Seconds to hold each harmonic pitch-drift interval before stepping to the next");
    a->vol_sc = add_slider_row(mgrid, r++, "Master Vol", 0.0, 1.0, 0.01, 0.80, "%.0f%%", 100.0f, &a->p->volume,
                               "Final master output volume (soft-limited to prevent clipping)");
    gtk_box_append(GTK_BOX(brow), mcard);

    GtkWidget *fxcard = make_section_card("Post-Cloud Space (Reverb & Ambient Delay)", "qs-sec-mix");
    GtkWidget *fxgrid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(fxgrid), 5);
    gtk_grid_set_column_spacing(GTK_GRID(fxgrid), 10);
    gtk_box_append(GTK_BOX(fxcard), fxgrid);

    int fr = 0;
    GtkWidget *fxt_lbl = gtk_label_new("Route");
    gtk_widget_set_halign(fxt_lbl, GTK_ALIGN_START);
    gtk_widget_set_tooltip_text(fxt_lbl, "Choose which stretched layers feed into Post-Cloud Reverb and Ping-Pong Delay");
    gtk_grid_attach(GTK_GRID(fxgrid), fxt_lbl, 0, fr, 1, 1);
    const char *fx_targets[] = {"Off", "Layer B Only (Keep Bed Clean)", "Both Layers (A + B Wash)", NULL};
    a->fxt_drop = gtk_drop_down_new_from_strings(fx_targets);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->fxt_drop), 1);
    gtk_widget_set_hexpand(a->fxt_drop, TRUE);
    gtk_widget_set_tooltip_text(a->fxt_drop, "Choose which stretched layers feed into Post-Cloud Reverb and Ping-Pong Delay");
    g_signal_connect(a->fxt_drop, "notify::selected", G_CALLBACK(on_fx_target_changed), a);
    gtk_grid_attach(GTK_GRID(fxgrid), a->fxt_drop, 1, fr++, 1, 1);

    a->rev_mix_sc = add_slider_row(fxgrid, fr++, "Reverb Mix", 0.0, 1.0, 0.01, 0.48, "%.0f%%", 100.0f, &a->p->rev_mix,
                                   "Wet return level of the stereo Hall Reverb");
    a->rev_dec_sc = add_slider_row(fxgrid, fr++, "Reverb Tail", 0.0, 1.0, 0.01, 0.82, "%.0f%%", 100.0f, &a->p->rev_decay,
                                   "Decay duration of the stereo Hall Reverb tail");
    a->dly_mix_sc = add_slider_row(fxgrid, fr++, "Delay Mix", 0.0, 1.0, 0.01, 0.36, "%.0f%%", 100.0f, &a->p->dly_mix,
                                   "Wet return level of the modulated stereo Ping-Pong Delay");
    a->dly_ms_sc = add_slider_row(fxgrid, fr++, "Delay Time", 120.0, 1200.0, 10.0, 480.0, "%.0f ms", 1.0f, &a->p->dly_time_ms,
                                  "Echo spacing in milliseconds for the stereo Ping-Pong Delay");
    a->dly_fb_sc = add_slider_row(fxgrid, fr++, "Delay Fdbk", 0.0, 0.82, 0.01, 0.55, "%.0f%%", 100.0f, &a->p->dly_fb,
                                  "Feedback amount controlling how many times echoes repeat");

    GtkWidget *sc_lbl = gtk_label_new("Scene Morph");
    gtk_widget_set_halign(sc_lbl, GTK_ALIGN_START);
    gtk_widget_set_tooltip_text(sc_lbl, "Store two slider snapshots (A & B) and morph smoothly between them");
    gtk_grid_attach(GTK_GRID(fxgrid), sc_lbl, 0, fr, 1, 1);

    GtkWidget *sc_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    a->scene_a_btn = gtk_button_new_with_label("A");
    gtk_widget_add_css_class(a->scene_a_btn, "qs-toggle");
    gtk_widget_set_size_request(a->scene_a_btn, 36, -1);
    gtk_widget_set_tooltip_text(a->scene_a_btn, "Left-click: store Scene A (or morph to A over 6 s)  ·  Right-click: overwrite Scene A");
    g_signal_connect(a->scene_a_btn, "clicked", G_CALLBACK(on_scene_btn_clicked), a);
    attach_rclick_off(a->scene_a_btn, G_CALLBACK(on_scene_btn_rclick), a);

    a->scene_sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.0, 1.0, 0.01);
    gtk_scale_set_draw_value(GTK_SCALE(a->scene_sc), FALSE);
    gtk_range_set_value(GTK_RANGE(a->scene_sc), 0.0);
    gtk_widget_set_hexpand(a->scene_sc, TRUE);
    gtk_widget_set_sensitive(a->scene_sc, FALSE);
    gtk_widget_set_tooltip_text(a->scene_sc, "Morph continuously between Scene A (left) and Scene B (right)");
    g_signal_connect(a->scene_sc, "value-changed", G_CALLBACK(on_scene_morph_changed), a);

    a->scene_b_btn = gtk_button_new_with_label("B");
    gtk_widget_add_css_class(a->scene_b_btn, "qs-toggle");
    gtk_widget_set_size_request(a->scene_b_btn, 36, -1);
    gtk_widget_set_tooltip_text(a->scene_b_btn, "Left-click: store Scene B (or morph to B over 6 s)  ·  Right-click: overwrite Scene B");
    g_signal_connect(a->scene_b_btn, "clicked", G_CALLBACK(on_scene_btn_clicked), a);
    attach_rclick_off(a->scene_b_btn, G_CALLBACK(on_scene_btn_rclick), a);

    gtk_box_append(GTK_BOX(sc_box), a->scene_a_btn);
    gtk_box_append(GTK_BOX(sc_box), a->scene_sc);
    gtk_box_append(GTK_BOX(sc_box), a->scene_b_btn);
    gtk_grid_attach(GTK_GRID(fxgrid), sc_box, 1, fr++, 1, 1);
    gtk_box_append(GTK_BOX(brow), fxcard);

    /* Bottom Bar: 3 Sample Banks + Roll + Master Auto + Duration Slider (0..15 min) + 3s Song Fade + Export */
    GtkWidget *util_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(util_row, "qs-bar");

    a->bank_a_btn = gtk_button_new_with_label("📁 Bank A");
    gtk_widget_set_size_request(a->bank_a_btn, 102, -1);
    g_signal_connect(a->bank_a_btn, "clicked", G_CALLBACK(on_bank_a_clicked), a);

    a->bank_b_btn = gtk_button_new_with_label("📁 Bank B");
    gtk_widget_set_size_request(a->bank_b_btn, 102, -1);
    g_signal_connect(a->bank_b_btn, "clicked", G_CALLBACK(on_bank_b_clicked), a);

    a->bank_d_btn[0] = gtk_button_new_with_label("📁 Bank D1");
    gtk_widget_set_size_request(a->bank_d_btn[0], 102, -1);
    g_signal_connect(a->bank_d_btn[0], "clicked", G_CALLBACK(on_bank_d1_clicked), a);

    a->bank_d_btn[1] = gtk_button_new_with_label("📁 Bank D2");
    gtk_widget_set_size_request(a->bank_d_btn[1], 102, -1);
    g_signal_connect(a->bank_d_btn[1], "clicked", G_CALLBACK(on_bank_d2_clicked), a);

    a->roll_btn = gtk_button_new_with_label("↻ Roll");
    gtk_widget_set_tooltip_text(a->roll_btn, "Roll fresh samples from Banks A/B/D1/D2 with duration-aware Auto-Stretch");
    g_signal_connect(a->roll_btn, "clicked", G_CALLBACK(on_roll_clicked), a);

    a->auto_btn = gtk_toggle_button_new_with_label("Auto");
    gtk_widget_add_css_class(a->auto_btn, "qs-toggle");
    gtk_widget_set_tooltip_text(a->auto_btn, "Master Auto: rotates Layer A & Layer B from Banks A/B with Auto-Stretch (does not alter Key/Mode/Layer D)");
    g_signal_connect(a->auto_btn, "toggled", G_CALLBACK(on_master_auto_toggled), a);

    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);

    GtkWidget *dur_lbl = gtk_label_new("Length");
    gtk_widget_set_tooltip_text(dur_lbl, "Target duration for Live Rec (0 = Unlimited) and Offline Export (1–15 min)");
    a->dur_min = 3;
    a->dur_sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.0, 15.0, 1.0);
    gtk_scale_set_draw_value(GTK_SCALE(a->dur_sc), FALSE);
    gtk_range_set_value(GTK_RANGE(a->dur_sc), 3.0);
    gtk_widget_set_size_request(a->dur_sc, 76, -1);
    gtk_widget_set_tooltip_text(a->dur_sc, "Target duration for Live Rec (0 = Unlimited) and Offline Export (1–15 min)");
    g_signal_connect(a->dur_sc, "value-changed", G_CALLBACK(on_dur_changed), a);

    a->dur_val_lbl = gtk_label_new("3 min");
    gtk_widget_set_size_request(a->dur_val_lbl, 44, -1);
    gtk_widget_set_halign(a->dur_val_lbl, GTK_ALIGN_END);

    a->song_fade = 1;
    a->fade_btn = gtk_toggle_button_new_with_label("3s Fade");
    gtk_widget_add_css_class(a->fade_btn, "qs-toggle");
    gtk_widget_set_size_request(a->fade_btn, 90, -1);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fade_btn), TRUE);
    gtk_widget_set_tooltip_text(a->fade_btn, "Offline export mode: 3 s fade-in/out (Song) vs 4 s crossfaded Seamless Loop");
    g_signal_connect(a->fade_btn, "toggled", G_CALLBACK(on_song_fade_toggled), a);

    a->exp_btn = gtk_button_new_with_label("💾 Export...");
    gtk_widget_set_size_request(a->exp_btn, 108, -1);
    gtk_widget_set_tooltip_text(a->exp_btn, "Faster-than-realtime 24-bit FLAC or WAV offline export");
    g_signal_connect(a->exp_btn, "clicked", G_CALLBACK(on_export_clicked), a);

    gtk_box_append(GTK_BOX(util_row), a->bank_a_btn);
    gtk_box_append(GTK_BOX(util_row), a->bank_b_btn);
    gtk_box_append(GTK_BOX(util_row), a->bank_d_btn[0]);
    gtk_box_append(GTK_BOX(util_row), a->bank_d_btn[1]);
    gtk_box_append(GTK_BOX(util_row), a->roll_btn);
    gtk_box_append(GTK_BOX(util_row), a->auto_btn);
    gtk_box_append(GTK_BOX(util_row), spacer);
    gtk_box_append(GTK_BOX(util_row), dur_lbl);
    gtk_box_append(GTK_BOX(util_row), a->dur_sc);
    gtk_box_append(GTK_BOX(util_row), a->dur_val_lbl);
    gtk_box_append(GTK_BOX(util_row), a->fade_btn);
    gtk_box_append(GTK_BOX(util_row), a->exp_btn);
    gtk_box_append(GTK_BOX(root), util_row);

    /* Status & Session Row */
    GtkWidget *status_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(status_row, "qs-bar");
    gtk_widget_add_css_class(status_row, "qs-bar-ready");
    a->status_bar = status_row;
    a->status_label = gtk_label_new(NULL);
    if (a->client) {
        gtk_label_set_markup(GTK_LABEL(a->status_label), "<span weight='600'>QScapes Ready</span>  ·  <span weight='600'>Space:</span> Play/Pause  ·  "
                                                         "<span weight='600'>Listening Mode:</span> Unlimited");
    } else {
        gtk_label_set_text(GTK_LABEL(a->status_label), "JACK Offline");
    }
    gtk_widget_add_css_class(a->status_label, "qs-status-lbl");
    gtk_widget_set_halign(a->status_label, GTK_ALIGN_START);
    gtk_widget_set_hexpand(a->status_label, TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(a->status_label), PANGO_ELLIPSIZE_END);

    a->new_sess_btn = gtk_button_new_with_label("↺ New");
    gtk_widget_set_tooltip_text(a->new_sess_btn, "Unload current session and reset all layers and controls to defaults (preserves Sample Banks)");
    g_signal_connect(a->new_sess_btn, "clicked", G_CALLBACK(on_new_session_clicked), a);

    a->load_sess_btn = gtk_button_new_with_label("📂 Load Session");
    g_signal_connect(a->load_sess_btn, "clicked", G_CALLBACK(on_load_session_clicked), a);

    a->save_sess_btn = gtk_button_new_with_label("💾 Save Session");
    g_signal_connect(a->save_sess_btn, "clicked", G_CALLBACK(on_save_session_clicked), a);

    GtkWidget *help_btn = gtk_button_new_with_label("? Help");
    gtk_widget_set_tooltip_text(help_btn, "Open Quick Guide & Help (F1)");
    g_signal_connect(help_btn, "clicked", G_CALLBACK(on_help_clicked), a);

    GtkWidget *settings_btn = gtk_button_new_with_label("⚙");
    gtk_widget_set_tooltip_text(settings_btn, "Folder Settings (Sessions, Recordings & Sample Banks)");
    g_signal_connect(settings_btn, "clicked", G_CALLBACK(on_settings_clicked), a);

    gtk_box_append(GTK_BOX(status_row), a->status_label);
    gtk_box_append(GTK_BOX(status_row), a->new_sess_btn);
    gtk_box_append(GTK_BOX(status_row), a->load_sess_btn);
    gtk_box_append(GTK_BOX(status_row), a->save_sess_btn);
    gtk_box_append(GTK_BOX(status_row), settings_btn);
    gtk_box_append(GTK_BOX(status_row), help_btn);
    gtk_box_append(GTK_BOX(root), status_row);

    char *cfg_chk = get_config_path();
    int first_run = !g_file_test(cfg_chk, G_FILE_TEST_IS_REGULAR);
    g_free(cfg_chk);
    if (first_run) {
        const char *music = g_get_user_special_dir(G_USER_DIRECTORY_MUSIC);
        const char *base = (music && g_file_test(music, G_FILE_TEST_IS_DIR)) ? music : g_get_home_dir();
        char *def_sess = g_build_filename(base, "QScapes", "Sessions", NULL);
        char *def_rec = g_build_filename(base, "QScapes", "Recordings", NULL);
        g_strlcpy(a->sessions_dir, def_sess, sizeof(a->sessions_dir));
        g_strlcpy(a->last_dir_out, def_rec, sizeof(a->last_dir_out));
        g_free(def_sess);
        g_free(def_rec);
    }
    purge_stale_bundle_tmp_dirs();
    load_config(a);
    if (a->session_name[0] != '\0') {
        char *sdir = get_sessions_dir(a);
        char *spath = g_build_filename(sdir, a->session_name, NULL);
        if (g_file_test(spath, G_FILE_TEST_IS_REGULAR)) {
            if (load_config_from_path(a, spath, 1) == 0) {
                g_strlcpy(a->session_path, spath, sizeof(a->session_path));
            }
        }
        g_free(spath);
        g_free(sdir);
    }
    if (!atomic_load_explicit(&a->p->layer[PS_LAYER_A].ui_loaded, memory_order_relaxed) &&
        !atomic_load_explicit(&a->p->layer[PS_LAYER_B].ui_loaded, memory_order_relaxed) && a->session_name[0] == '\0') {
        char info[256];
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            if (ps_engine_load_builtin(a->eng, l, info, sizeof(info)) == 0) {
                a->layer_ui[l].file_path[0] = '\0';
                gtk_label_set_text(GTK_LABEL(a->layer_ui[l].file_label), info);
                a->layer_ui[l].last_pitch_sig = -1;
            }
        }
    }
    if (a->client && a->session_name[0] != '\0') {
        char *esc = g_markup_escape_text(a->session_name, -1);
        char *markup = g_strdup_printf(
            "<span weight='600'>Session:</span> %s  ·  <span weight='600'>Space:</span> Play/Pause  ·  <span weight='600'>Listening Mode:</span> Unlimited",
            esc);
        gtk_label_set_markup(GTK_LABEL(a->status_label), markup);
        g_free(markup);
        g_free(esc);
    }
    update_test_buttons(a);

    a->timer_id = g_timeout_add(33, on_ui_tick, a);
    gtk_window_present(GTK_WINDOW(a->window));
    if (first_run) {
        open_settings_dialog(a, 1);
    }
}

static void on_shutdown(GApplication *gapp, gpointer data) {
    (void)gapp;
    LabApp *a = (LabApp *)data;
    a->status_bar = NULL;
    a->status_label = NULL;
    if (a->mp3_cancellable) {
        g_cancellable_cancel(a->mp3_cancellable);
        g_clear_object(&a->mp3_cancellable);
    }
    atomic_store_explicit(&a->export_cancel, 1, memory_order_release);
    while (atomic_load_explicit(&a->export_thread_busy, memory_order_acquire) != 0) {
        g_usleep(5000);
    }
    if (ps_engine_rec_status(a->eng, NULL, NULL)) {
        ps_engine_rec_stop(a->eng);
        if (a->rec_path[0] != '\0') {
            remove(a->rec_path);
            a->rec_path[0] = '\0';
        }
    }
    save_config(a);
    cleanup_bundle_tmp_dir(a);
    if (a->timer_id > 0) {
        g_source_remove(a->timer_id);
        a->timer_id = 0;
    }
    if (a->client) {
        jack_deactivate(a->client);
        jack_client_close(a->client);
        a->client = NULL;
    }
    ps_engine_destroy(a->eng);
    a->eng = NULL;
}

int main(int argc, char **argv) {
    LabApp app;
    memset(&app, 0, sizeof(app));
    app.sample_rate = 48000.0;

    jack_open_client(&app);
    app.eng = ps_engine_create(app.sample_rate);
    if (!app.eng) {
        if (app.client) {
            jack_client_close(app.client);
        }
        fprintf(stderr, "Failed to create QScapes engine.\n");
        return 1;
    }
    app.p = ps_engine_params(app.eng);
    jack_activate_client(&app);

    GtkApplication *gtk_app = gtk_application_new("nl.robw.qscapes", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(gtk_app, "activate", G_CALLBACK(on_activate), &app);
    g_signal_connect(gtk_app, "shutdown", G_CALLBACK(on_shutdown), &app);

    int status = g_application_run(G_APPLICATION(gtk_app), argc, argv);
    g_object_unref(gtk_app);
    return status;
}
