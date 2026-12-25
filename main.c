/**
 * @file main.c
 * @brief GTK4 + JACK host for QScapes — standalone spectral ambient synthesizer
 *        with theme-safe shaded sections, technical tooltips, decoupled automation,
 *        Live Record, 3 s Song Export, and named Session Save/Load.
 */

#include "ui_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/*
    Change "background-image: linear-gradient" values to change main window background gradient.
    Top (0.80 vs 0.86): darker
    Middle (0.70 vs 0.78): darker
    Bottom (0.66 vs 0.62): slightly lighter
*/

static const char *QSCAPES_CSS =
    "window.qs-window {"
    "  background-image: linear-gradient(to bottom, shade(@theme_bg_color, 0.94) 0%, shade(@theme_bg_color, 0.88) 60%, shade(@theme_bg_color, 0.68) 100%);"
    "}"
    "window.qs-window button,"
    "window.qs-window dropdown > button {"
    "  min-height: 24px;"
    "  padding-top: 1px;"
    "  padding-bottom: 1px;"
    "}"
    "window.qs-window scale {"
    "  min-height: 20px;"
    "  padding-top: 2px;"
    "  padding-bottom: 2px;"
    "}"
    "window.qs-window scale slider {"
    "  min-width: 14px;"
    "  min-height: 14px;"
    "  margin: -6px;"
    "}"
    "window.qs-window scrollbar slider {"
    "  min-width: 6px;"
    "  min-height: 6px;"
    "  margin: 0px;"
    "}"
    "window.qs-window scale.qs-center-mark trough {"
    "  background-image: linear-gradient(to right, transparent 49%, alpha(currentColor, 0.68) 49%, alpha(currentColor, 0.68) 51%, transparent 51%);"
    "}"
    ".qs-card {"
    "  background-color: shade(@theme_bg_color, 1.12);"
    "  background-clip: padding-box;"
    "  border: 1px solid alpha(currentColor, 0.14);"
    "  border-radius: 8px;"
    "  padding: 5px 10px;"
    "  box-shadow: 0 1px 2px alpha(#000000, 0.06);"
    "}"
    ".qs-subcard {"
    "  background-color: alpha(currentColor, 0.035);"
    "  background-clip: padding-box;"
    "  border: 1px solid alpha(currentColor, 0.11);"
    "  border-radius: 6px;"
    "  padding: 4px 7px;"
    "}"
    ".qs-bar {"
    "  background-color: shade(@theme_bg_color, 1.12);"
    "  background-clip: padding-box;"
    "  border: 1px solid alpha(currentColor, 0.14);"
    "  border-radius: 8px;"
    "  padding: 4px 10px;"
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
    ".qs-bar-err {"
    "  background-color: alpha(#d63636, 0.16);"
    "  border-color: alpha(#d63636, 0.65);"
    "}"
    ".qs-time-lbl {"
    "  font-family: monospace;"
    "  font-weight: 700;"
    "  font-size: 0.95em;"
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
    ".qs-brow-left {"
    "  border-top-right-radius: 0;"
    "  border-bottom-right-radius: 0;"
    "  border-right: none;"
    "}"
    ".qs-brow-right {"
    "  border-top-left-radius: 0;"
    "  border-bottom-left-radius: 0;"
    "  border-left: none;"
    "}"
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
    "button.qs-toggle {"
    "  background-image: none;"
    "}"
    "button.qs-toggle:checked,"
    "button.qs-toggle.qs-active {"
    "  background-image: none;"
    "  background-color: alpha(#64748b, 0.26);"
    "  border-color: alpha(#475569, 0.65);"
    "}"
    "button.qs-toggle.qs-grp-motion:checked,"
    "button.qs-toggle.qs-grp-motion.qs-active {"
    "  background-color: alpha(#3b8eea, 0.26);"
    "  border-color: #2b7bd6;"
    "}"
    "button.qs-toggle.qs-grp-motion.qs-motion-deep {"
    "  background-color: alpha(#3b8eea, 0.40);"
    "  border-color: #1f66bd;"
    "}"
    "button.qs-toggle.qs-grp-fx:checked,"
    "button.qs-toggle.qs-grp-fx.qs-active {"
    "  background-color: alpha(#8b6fd4, 0.22);"
    "  border-color: #7456c4;"
    "}"
    "button.qs-toggle.qs-grp-fx.qs-fx-deep {"
    "  background-color: alpha(#8b6fd4, 0.38);"
    "  border-color: #6242b8;"
    "}"
    "button.qs-toggle.qs-grp-key:checked,"
    "button.qs-toggle.qs-grp-key.qs-active {"
    "  background-color: alpha(#dda048, 0.22);"
    "  border-color: #c28528;"
    "}"
    "button.qs-toggle.qs-lead {"
    "  background-image: none;"
    "  background-color: alpha(#dda048, 0.40);"
    "  border-color: #b47418;"
    "}"
    "button.qs-toggle.qs-grp-bed:checked,"
    "button.qs-toggle.qs-grp-bed.qs-active {"
    "  background-color: alpha(#52a3a5, 0.24);"
    "  border-color: #3d898b;"
    "}"
    "button.qs-toggle.qs-cycle {"
    "  border-color: alpha(currentColor, 0.25);"
    "  box-shadow: inset 0 0 0 1px alpha(currentColor, 0.08);"
    "}"
    "button.qs-toggle.qs-cycle.qs-active {"
    "  border-color: alpha(#475569, 0.72);"
    "  box-shadow: inset 0 0 0 1px alpha(#334155, 0.20);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-motion.qs-active {"
    "  border-color: #2b7bd6;"
    "  box-shadow: inset 0 0 0 1px alpha(#1f66bd, 0.24);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-motion.qs-motion-deep {"
    "  border-color: #1f66bd;"
    "  box-shadow: inset 0 0 0 1px alpha(#154b8f, 0.34);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-motion.qs-drift-edge {"
    "  border-color: #2264b8;"
    "  box-shadow: inset 0 0 0 1px alpha(#154b8f, 0.38);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-fx.qs-active {"
    "  border-color: #7456c4;"
    "  box-shadow: inset 0 0 0 1px alpha(#5c3fa8, 0.22);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-fx.qs-fx-deep {"
    "  border-color: #6242b8;"
    "  box-shadow: inset 0 0 0 1px alpha(#472a94, 0.34);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-key.qs-active {"
    "  border-color: #c28528;"
    "  box-shadow: inset 0 0 0 1px alpha(#9e6815, 0.22);"
    "}"
    "button.qs-toggle.qs-cycle.qs-lead {"
    "  border-color: #b47418;"
    "  box-shadow: inset 0 0 0 1px alpha(#8a5409, 0.34);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-bed.qs-active {"
    "  border-color: #3d898b;"
    "  box-shadow: inset 0 0 0 1px alpha(#2a696b, 0.24);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-bed.qs-rhythm-split {"
    "  border-left: 3px solid alpha(#3d898b, 0.55);"
    "  border-right: 3px solid alpha(#c28528, 0.55);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-bed.qs-rhythm-split.qs-rhythm-dig {"
    "  border-left: 3px solid #2a7b7d;"
    "  border-right: 3px solid alpha(#c28528, 0.28);"
    "}"
    "button.qs-toggle.qs-cycle.qs-grp-bed.qs-rhythm-split.qs-rhythm-ana {"
    "  background-color: alpha(#dda048, 0.24);"
    "  border-color: #c28528;"
    "  border-left: 3px solid alpha(#3d898b, 0.28);"
    "  border-right: 3px solid #b47418;"
    "  box-shadow: inset 0 0 0 1px alpha(#9e6815, 0.22);"
    "}"
    "button.qs-toggle.qs-solo,"
    "button.qs-toggle.qs-solo:checked,"
    "button.qs-toggle.qs-solo:hover {"
    "  background-image: none;"
    "  background-color: #d97706;"
    "  border-color: #b45309;"
    "}"
    "button.qs-toggle.qs-solo label,"
    "button.qs-toggle.qs-solo:checked label { color: #ffffff; font-weight: 700; }"
    "button.qs-mini {"
    "  min-width: 0;"
    "  padding-left: 4px;"
    "  padding-right: 4px;"
    "}"
    "dropdown.qs-mini > button {"
    "  min-width: 0;"
    "  padding-left: 5px;"
    "  padding-right: 4px;"
    "}"
    ".qs-help-tv, .qs-help-tv text {"
    "  background-color: transparent;"
    "  color: @theme_fg_color;"
    "  font-size: 1.1em;"
    "}"
    "window.qs-window.qs-compact button,"
    "window.qs-window.qs-compact dropdown > button {"
    "  min-height: 20px;"
    "  padding-top: 0px;"
    "  padding-bottom: 0px;"
    "}"
    "window.qs-window.qs-compact scale {"
    "  min-height: 18px;"
    "  padding-top: 1px;"
    "  padding-bottom: 1px;"
    "}"
    "window.qs-window.qs-compact scale slider {"
    "  min-width: 12px;"
    "  min-height: 12px;"
    "  margin: -5px;"
    "}"
    "window.qs-window.qs-compact .qs-card {"
    "  padding: 3px 9px;"
    "}"
    "window.qs-window.qs-compact .qs-subcard {"
    "  padding: 2px 6px;"
    "}"
    "window.qs-window.qs-compact .qs-bar {"
    "  padding: 2px 8px;"
    "}"
    "window.qs-window.qs-compact .qs-title {"
    "  font-size: 0.86em;"
    "}"
    "window.qs-window scrolledwindow undershoot.top,"
    "window.qs-window scrolledwindow undershoot.bottom,"
    "window.qs-window scrolledwindow overshoot.top,"
    "window.qs-window scrolledwindow overshoot.bottom {"
    "  background-image: none;"
    "  border: none;"
    "  box-shadow: none;"
    "}"
    ".qs-playlist-list {"
    "  background-color: alpha(currentColor, 0.03);"
    "  border: 1px solid alpha(currentColor, 0.10);"
    "  border-radius: 6px;"
    "}"
    ".qs-playlist-list row {"
    "  padding: 4px 8px;"
    "  border-radius: 4px;"
    "}"
    ".qs-playlist-list row:selected {"
    "  background-color: alpha(#5a96d8, 0.24);"
    "}"
    ".qs-trash-list {"
    "  background-color: transparent;"
    "}"
    ".qs-trash-list row {"
    "  padding: 2px 2px;"
    "  border-radius: 6px;"
    "}"
    ".qs-trash-list row:selected {"
    "  background-color: alpha(#5a96d8, 0.22);"
    "}"
    ".qs-trash-date {"
    "  font-weight: 700;"
    "  font-size: 0.86em;"
    "  opacity: 0.78;"
    "  padding: 6px 4px 2px 4px;"
    "}"
    ".qs-trash-unrestored {"
    "  border-left: 4px solid #d63636;"
    "}"
    ".qs-trash-restored {"
    "  border-left: 4px solid #1f8a5b;"
    "}"
    "button.qs-trash-hit {"
    "  background-image: none;"
    "  background-color: alpha(#1f8a5b, 0.22);"
    "  border-color: #1f8a5b;"
    "  font-weight: 800;"
    "}"
    "button.qs-sess-nav {"
    "  background-image: none;"
    "  background-color: alpha(#52a3a5, 0.20);"
    "  border-color: alpha(#52a3a5, 0.62);"
    "  min-width: 18px;"
    "  padding-left: 4px;"
    "  padding-right: 4px;"
    "  font-weight: 700;"
    "}"
    "button.qs-sess-nav:hover {"
    "  background-color: alpha(#52a3a5, 0.46);"
    "  border-color: alpha(#52a3a5, 0.85);"
    "}"
    "button.qs-export {"
    "  background-image: none;"
    "  background-color: alpha(#3b8eea, 0.18);"
    "  border-color: alpha(#3b8eea, 0.65);"
    "  font-weight: 600;"
    "}"
    "button.qs-export:hover {"
    "  background-color: alpha(#3b8eea, 0.30);"
    "  border-color: #2b7bd6;"
    "}"
    "menubutton.qs-ref-a > button {"
    "  background-image: none;"
    "  min-width: 0;"
    "  padding-left: 6px;"
    "  padding-right: 6px;"
    "}"
    "menubutton.qs-ref-a.qs-active > button {"
    "  background-color: alpha(#dda048, 0.22);"
    "  border-color: #c28528;"
    "}";

/** @brief Wraps a title in a high-contrast shaded card with role accent stripe. */
GtkWidget *make_section_card(const char *title, const char *accent_css) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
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

/** @brief RT-safe JACK audio callback forwarding stereo buffers to PsEngine. */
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
    int cur_sr = atomic_load_explicit(&a->jack_sr, memory_order_relaxed);
    double sr = (cur_sr > 0) ? (double)cur_sr : a->sample_rate;
    ps_engine_process(a->eng, ol, or, (uint32_t)nframes, sr);
    return 0;
}

/** @brief Lock-free JACK shutdown callback flagging server disconnect for the UI thread. */
static void jack_shutdown_cb(void *arg) {
    LabApp *a = (LabApp *)arg;
    atomic_store_explicit(&a->jack_lost, 1, memory_order_release);
}

/** @brief Lock-free JACK sample-rate callback tracking mid-session graph rate changes. */
static int jack_sr_cb(jack_nframes_t nframes, void *arg) {
    LabApp *a = (LabApp *)arg;
    if (nframes > 0) {
        atomic_store_explicit(&a->jack_sr, (int)nframes, memory_order_relaxed);
    }
    return 0;
}

static int jack_open_client(LabApp *a) {
    jack_status_t st = 0;
    a->client = jack_client_open("QScapes", JackNoStartServer, &st);
    if (!a->client) {
        fprintf(stderr, "[QScapes] JACK client open failed (status=0x%x) — running offline\n", (unsigned)st);
        return 0;
    }
    a->sample_rate = (double)jack_get_sample_rate(a->client);
    if (a->sample_rate <= 0.0) {
        a->sample_rate = 48000.0;
    }
    atomic_store_explicit(&a->jack_sr, (int)a->sample_rate, memory_order_relaxed);
    atomic_store_explicit(&a->jack_lost, 0, memory_order_relaxed);
    fprintf(stderr, "[QScapes] v1.2.1 started (JACK sr=%.0f Hz, buf=%u frames)\n", a->sample_rate, (unsigned)jack_get_buffer_size(a->client));
    return 1;
}

static int jack_activate_client(LabApp *a) {
    if (!a->client) {
        return 0;
    }
    jack_set_process_callback(a->client, jack_process_cb, a);
    jack_on_shutdown(a->client, jack_shutdown_cb, a);
    jack_set_sample_rate_callback(a->client, jack_sr_cb, a);
    a->out_l = jack_port_register(a->client, "out_L", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    a->out_r = jack_port_register(a->client, "out_R", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    if (!a->out_l || !a->out_r || jack_activate(a->client) != 0) {
        fprintf(stderr, "[QScapes] JACK port registration or activation failed\n");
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

static GtkWidget *add_slider_row_impl(GtkWidget *grid, int row, const char *label, int lbl_w, int box_gap, int val_w, double lo, double hi, double step,
                                      double init_v, const char *fmt, float scale, _Atomic float *target, const char *tooltip) {
    GtkWidget *lbl = gtk_label_new(label);
    if (lbl_w > 0) {
        gtk_widget_set_size_request(lbl, lbl_w, -1);
    }
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    if (tooltip) {
        gtk_widget_set_tooltip_text(lbl, tooltip);
    }
    gtk_grid_attach(GTK_GRID(grid), lbl, 0, row, 1, 1);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, box_gap);
    GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, lo, hi, step);
    gtk_scale_set_draw_value(GTK_SCALE(sc), FALSE);
    gtk_range_set_value(GTK_RANGE(sc), init_v);
    gtk_widget_set_hexpand(sc, TRUE);
    if (tooltip) {
        gtk_widget_set_tooltip_text(sc, tooltip);
    }

    GtkWidget *vlbl = gtk_label_new("");
    gtk_widget_set_size_request(vlbl, val_w, -1);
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

/** @brief Appends a labeled horizontal slider bound to an _Atomic float with optional tooltip on label and scale. */
GtkWidget *add_slider_row(GtkWidget *grid, int row, const char *label, double lo, double hi, double step, double init_v, const char *fmt, float scale,
                          _Atomic float *target, const char *tooltip) {
    return add_slider_row_impl(grid, row, label, 0, 8, 64, lo, hi, step, init_v, fmt, scale, target, tooltip);
}

/** @brief Appends a compact horizontal slider row for 4-across mini-strips. */
static GtkWidget *add_mini_slider_row(GtkWidget *grid, int row, const char *label, double lo, double hi, double step, double init_v, const char *fmt,
                                      float scale, _Atomic float *target, const char *tooltip) {
    return add_slider_row_impl(grid, row, label, 26, 4, 54, lo, hi, step, init_v, fmt, scale, target, tooltip);
}

typedef struct {
    _Atomic float *target;
    GtkWidget *val_lbl;
} BedSliderBind;

static void on_bed_slider_changed(GtkRange *range, gpointer data) {
    BedSliderBind *b = (BedSliderBind *)data;
    double v = gtk_range_get_value(range);
    atomic_store_explicit(b->target, (float)v, memory_order_relaxed);
    char buf[16];
    snprintf(buf, sizeof(buf), "%.0f%%", v * 100.0);
    gtk_label_set_text(GTK_LABEL(b->val_lbl), buf);
}

/** @brief Appends a compact label-free slider + tight percentage readout for Layer C beds. */
static GtkWidget *add_bed_slider(GtkWidget *box, _Atomic float *target, const char *tooltip) {
    GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.0, 1.0, 0.01);
    gtk_scale_set_draw_value(GTK_SCALE(sc), FALSE);
    gtk_widget_set_hexpand(sc, TRUE);
    gtk_widget_set_size_request(sc, 48, -1);
    gtk_widget_set_tooltip_text(sc, tooltip);

    GtkWidget *val = gtk_label_new("35%");
    gtk_label_set_width_chars(GTK_LABEL(val), 4);
    gtk_label_set_xalign(GTK_LABEL(val), 1.0f);

    BedSliderBind *b = g_new(BedSliderBind, 1);
    b->target = target;
    b->val_lbl = val;
    g_object_set_data_full(G_OBJECT(sc), "qs-bed-bind", b, g_free);
    g_signal_connect(sc, "value-changed", G_CALLBACK(on_bed_slider_changed), b);
    gtk_range_set_value(GTK_RANGE(sc), 0.35);
    atomic_store_explicit(target, 0.35f, memory_order_relaxed);

    GtkWidget *sbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_set_hexpand(sbox, TRUE);
    gtk_box_append(GTK_BOX(sbox), sc);
    gtk_box_append(GTK_BOX(sbox), val);
    gtk_box_append(GTK_BOX(box), sbox);
    return sc;
}

static void on_target_key_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    atomic_store_explicit(&a->p->target_key, idx, memory_order_relaxed);
    if (!a->config_loading && !a->key_lead_sync) {
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            if (a->custom_key_mode[s] == 2) {
                set_custom_key_mode(a, s, 0);
                if (a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
                    set_status_kv(a, (s == 0) ? "Layer D1 Lead off:" : "Layer D2 Lead off:", "Manual key selected");
                }
            }
        }
    }
}

static void on_scale_mode_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    atomic_store_explicit(&a->p->scale_mode, idx, memory_order_relaxed);
}

static void on_key_auto_toggled(GtkCheckButton *chk, gpointer data) {
    LabApp *a = (LabApp *)data;
    int active = gtk_check_button_get_active(chk) ? 1 : 0;
    atomic_store_explicit(&a->p->key_auto, active, memory_order_relaxed);
    a->key_auto_sec = 0.0;
    if (active && !a->config_loading && !a->key_lead_sync) {
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            if (a->custom_key_mode[s] == 2) {
                set_custom_key_mode(a, s, 0);
                if (a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
                    set_status_kv(a, (s == 0) ? "Layer D1 Lead off:" : "Layer D2 Lead off:", "Key Auto enabled");
                }
            }
        }
    }
}

static void on_mode_auto_toggled(GtkCheckButton *chk, gpointer data) {
    LabApp *a = (LabApp *)data;
    atomic_store_explicit(&a->p->mode_auto, gtk_check_button_get_active(chk) ? 1 : 0, memory_order_relaxed);
    a->mode_auto_sec = 0.0;
}

/** @brief Sets Concert Pitch Reference A (415.0 .. 466.0 Hz) and syncs the top-bar button and popover spinbutton. */
void set_ref_a_hz(LabApp *a, double hz) {
    if (!a || !a->p) {
        return;
    }
    if (hz < 415.0) {
        hz = 415.0;
    } else if (hz > 466.0) {
        hz = 466.0;
    }
    hz = floor(hz * 10.0 + 0.5) * 0.1;
    atomic_store_explicit(&a->p->ref_a_hz, (float)hz, memory_order_relaxed);
    if (a->ref_a_spin && fabs(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->ref_a_spin)) - hz) > 0.01) {
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->ref_a_spin), hz);
    }
    if (a->ref_a_btn) {
        char lbl[24];
        if (fabs(hz - round(hz)) < 0.05) {
            snprintf(lbl, sizeof(lbl), "%.0f Hz", hz);
        } else {
            snprintf(lbl, sizeof(lbl), "%.1f Hz", hz);
        }
        gtk_menu_button_set_label(GTK_MENU_BUTTON(a->ref_a_btn), lbl);
        if (fabs(hz - 440.0) >= 0.05) {
            gtk_widget_add_css_class(a->ref_a_btn, "qs-active");
        } else {
            gtk_widget_remove_css_class(a->ref_a_btn, "qs-active");
        }
    }
}

static void on_ref_a_changed(GtkSpinButton *spin, gpointer data) {
    set_ref_a_hz((LabApp *)data, gtk_spin_button_get_value(spin));
}

static void on_ref_a_preset_clicked(GtkButton *btn, gpointer data) {
    int hz = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "qs-ref-hz"));
    set_ref_a_hz((LabApp *)data, (double)hz);
    GtkWidget *pop = GTK_WIDGET(g_object_get_data(G_OBJECT(btn), "qs-ref-pop"));
    if (pop) {
        gtk_popover_popdown(GTK_POPOVER(pop));
    }
}

static void on_ref_a_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)g;
    (void)n;
    (void)x;
    (void)y;
    set_ref_a_hz((LabApp *)data, 440.0);
}

static void on_modal_sieve_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    atomic_store_explicit(&a->p->modal_sieve, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
}

static void on_fx_target_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    atomic_store_explicit(&a->p->fx_target, idx, memory_order_relaxed);
}

/** @brief Stores the parent directory of file_path into dest (PS_PATH_MAX). */
void remember_parent_dir(char *dest, const char *file_path) {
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
void set_dialog_initial_dir(GtkFileDialog *dlg, const char *dir_path) {
    if (!dlg || !dir_path || dir_path[0] == '\0' || !g_file_test(dir_path, G_FILE_TEST_IS_DIR)) {
        return;
    }
    GFile *init = g_file_new_for_path(dir_path);
    gtk_file_dialog_set_initial_folder(dlg, init);
    g_object_unref(init);
}

/** @brief Sets initial folder for Rec/Export dialogs, falling back to Music or Home when unset. */
void set_dialog_initial_out_dir(GtkFileDialog *dlg, const char *dir_path) {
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
void set_dialog_filter(GtkFileDialog *dlg, const char *name, const char *const *patterns) {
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

/** @brief Switches the bottom status bar between normal ready tint and red error tint. */
void set_status_bar_err(LabApp *a, int is_err) {
    if (!a || !a->status_bar) {
        return;
    }
    if (is_err) {
        gtk_widget_remove_css_class(a->status_bar, "qs-bar-ready");
        gtk_widget_add_css_class(a->status_bar, "qs-bar-err");
    } else {
        gtk_widget_remove_css_class(a->status_bar, "qs-bar-err");
        gtk_widget_add_css_class(a->status_bar, "qs-bar-ready");
    }
}

/** @brief Displays an error message in the bottom status bar with red error highlighting. */
void set_status_err(LabApp *a, const char *msg) {
    if (!a || !a->status_label) {
        return;
    }
    set_status_bar_err(a, 1);
    gtk_label_set_text(GTK_LABEL(a->status_label), msg ? msg : "Error");
}

/** @brief Sets the status bar label with a medium-bold topic prefix and Pango-escaped value. */
void set_status_kv(LabApp *a, const char *topic, const char *val) {
    if (!a || !a->status_label) {
        return;
    }
    set_status_bar_err(a, 0);
    char *esc = g_markup_escape_text(val ? val : "", -1);
    char *markup = g_strdup_printf("<span weight='600'>%s</span> %s", topic, esc);
    gtk_label_set_markup(GTK_LABEL(a->status_label), markup);
    g_free(markup);
    g_free(esc);
}

/** @brief Updates the main window titlebar with the active session name (without .qscapes) or "Unsaved Session". */
void update_window_title(LabApp *a) {
    if (!a || !a->window) {
        return;
    }
    char name[256];
    if (a->session_name[0] != '\0') {
        g_strlcpy(name, a->session_name, sizeof(name));
        char *dot = strrchr(name, '.');
        if (dot && g_ascii_strcasecmp(dot, ".qscapes") == 0) {
            *dot = '\0';
        }
    } else {
        g_strlcpy(name, "Unsaved Session", sizeof(name));
    }
    char title[320];
    snprintf(title, sizeof(title), "QScapes — %s", name[0] ? name : "Unsaved Session");
    gtk_window_set_title(GTK_WINDOW(a->window), title);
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

/** @brief Extracts the active session title (without .qscapes), falling back to a path stem or "QScapes". */
static void get_export_title(LabApp *a, const char *fallback_path, char *out, size_t out_sz) {
    if (!out || out_sz == 0) {
        return;
    }
    out[0] = '\0';
    if (a && a->session_name[0] != '\0') {
        g_strlcpy(out, a->session_name, out_sz);
        char *dot = strrchr(out, '.');
        if (dot && g_ascii_strcasecmp(dot, ".qscapes") == 0) {
            *dot = '\0';
        }
    }
    if (out[0] == '\0' && fallback_path && fallback_path[0] != '\0') {
        const char *base = strrchr(fallback_path, '/');
        base = base ? (base + 1) : fallback_path;
        g_strlcpy(out, base, out_sz);
        char *dot = strrchr(out, '.');
        if (dot) {
            *dot = '\0';
        }
    }
    if (out[0] == '\0') {
        g_strlcpy(out, "QScapes", out_sz);
    }
}

/** @brief Embeds the bundled QScapes PNG logo into a saved FLAC file as Front Cover art. */
static void embed_qscapes_cover(const char *flac_path) {
    GBytes *bytes = g_resources_lookup_data("/nl/robw/qscapes/qscapes.png", G_RESOURCE_LOOKUP_FLAGS_NONE, NULL);
    if (!bytes) {
        return;
    }
    gsize len = 0;
    const uint8_t *data = (const uint8_t *)g_bytes_get_data(bytes, &len);
    if (data && len > 0) {
        (void)ps_flac_embed_png(flac_path, data, (size_t)len);
    }
    g_bytes_unref(bytes);
}

/** @brief Spawns non-blocking background ffmpeg to create a tagged 320 kbps companion MP3 alongside a saved FLAC. */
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

    char title[256];
    get_export_title(a, flac_path, title, sizeof(title));
    time_t now = time(NULL);
    struct tm tm_buf;
    char date_str[16] = "";
    if (localtime_r(&now, &tm_buf) != NULL) {
        strftime(date_str, sizeof(date_str), "%Y-%m-%d", &tm_buf);
    }
    char m_title[280];
    char m_date[32];
    snprintf(m_title, sizeof(m_title), "title=%s", title);
    snprintf(m_date, sizeof(m_date), "date=%s", date_str);

    GError *err = NULL;
    GSubprocess *proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &err, "ffmpeg", "-y", "-v", "error", "-i",
                                         flac_path, "-map", "0:a", "-map", "0:v?", "-c:a", "libmp3lame", "-b:a", "320k", "-c:v", "copy", "-id3v2_version", "3",
                                         "-metadata", m_title, "-metadata", m_date, "-metadata", "album=QScapes", "-metadata", "genre=Ambient", mp3_path, NULL);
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

static void on_play_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int act = gtk_toggle_button_get_active(btn) ? 1 : 0;
    atomic_store_explicit(&a->p->playing, act, memory_order_release);
    gtk_button_set_label(GTK_BUTTON(btn), act ? "⏸ Pause" : "▶ Play");
    a->last_play_us = act ? g_get_monotonic_time() : 0;
    if (a->top_bar) {
        if (act) {
            gtk_widget_add_css_class(a->top_bar, "qs-bar-ready");
        } else {
            gtk_widget_remove_css_class(a->top_bar, "qs-bar-ready");
        }
    }
    if (a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        set_status_bar_err(a, 0);
        gtk_label_set_text(GTK_LABEL(a->status_label), act ? "Playing" : "Paused");
    }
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
    if (!a || !a->eng || !a->status_label) {
        if (file) {
            g_object_unref(file);
        }
        remove(ctx->tmp_path);
        g_free(ctx);
        return;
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

    embed_qscapes_cover(ctx->tmp_path);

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
        uint64_t dropped = ps_engine_rec_dropped(a->eng);
        char *esc_base = g_markup_escape_text(base, -1);
        char *markup;
        if (dropped > 0) {
            markup = g_strdup_printf("<span weight='600'>Saved recording</span> (%s, %llu frames dropped): %s%s", ctx->reason, (unsigned long long)dropped,
                                     esc_base, mp3 ? "  ·  Encoding 320k MP3..." : "");
        } else {
            markup = g_strdup_printf("<span weight='600'>Saved recording</span> (%s, 3s fade): %s%s", ctx->reason, esc_base,
                                     mp3 ? "  ·  Encoding 320k MP3..." : "");
        }
        gtk_label_set_markup(GTK_LABEL(a->status_label), markup);
        set_status_bar_err(a, (dropped > 0) ? 1 : 0);
        g_free(markup);
        g_free(esc_base);
    } else {
        fprintf(stderr, "[QScapes] Failed to save recording to %s: %s (temp file preserved at %s)\n", dst_path, merr ? merr->message : "unknown error",
                ctx->tmp_path);
        if (merr) {
            g_error_free(merr);
        }
        char msg[PS_PATH_MAX + 96];
        snprintf(msg, sizeof(msg), "Save failed — recording preserved at %s", ctx->tmp_path);
        set_status_err(a, msg);
    }

    g_free(dst_path);
    g_free(ctx);
}

/** @brief Prefills a save dialog with "<session_stem>.flac" when a named session is active; leaves blank otherwise. */
static void set_dialog_session_audio_name(GtkFileDialog *dlg, LabApp *a) {
    if (!dlg || !a || a->session_name[0] == '\0') {
        return;
    }
    char stem[256];
    g_strlcpy(stem, a->session_name, sizeof(stem));
    char *dot = strrchr(stem, '.');
    if (dot && g_ascii_strcasecmp(dot, ".qscapes") == 0) {
        *dot = '\0';
    }
    if (stem[0] == '\0') {
        return;
    }
    char def_name[280];
    snprintf(def_name, sizeof(def_name), "%s.flac", stem);
    gtk_file_dialog_set_initial_name(dlg, def_name);
}

/** @brief Finalizes live recording, optionally keeps playback running, re-enables Play, and prompts to save or discard the captured FLAC. */
static void finish_live_record(LabApp *a, const char *reason, int keep_playing) {
    int rc = ps_engine_rec_stop(a->eng);
    int resume_play = (keep_playing && atomic_load_explicit(&a->p->playing, memory_order_relaxed)) ? 1 : 0;
    if (!resume_play) {
        atomic_store_explicit(&a->p->playing, 0, memory_order_release);
        a->last_play_us = 0;
    }
    a->rec_ui_sync = 1;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->rec_btn), FALSE);
    gtk_button_set_label(GTK_BUTTON(a->rec_btn), "● Rec");
    a->rec_ui_sync = 0;
    if (a->play_btn) {
        g_signal_handlers_block_by_func(a->play_btn, G_CALLBACK(on_play_toggled), a);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), resume_play ? TRUE : FALSE);
        gtk_button_set_label(GTK_BUTTON(a->play_btn), resume_play ? "⏸ Pause" : "▶ Play");
        g_signal_handlers_unblock_by_func(a->play_btn, G_CALLBACK(on_play_toggled), a);
        gtk_widget_set_sensitive(a->play_btn, TRUE);
    }
    if (!atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        gtk_widget_set_sensitive(a->dur_sc, TRUE);
    }
    if (a->top_bar) {
        gtk_widget_remove_css_class(a->top_bar, "qs-bar-rec");
        if (resume_play) {
            gtk_widget_add_css_class(a->top_bar, "qs-bar-ready");
        } else {
            gtk_widget_remove_css_class(a->top_bar, "qs-bar-ready");
        }
    }
    a->last_time_sig = -1;
    if (a->status_bar) {
        gtk_widget_remove_css_class(a->status_bar, "qs-bar-rec");
    }

    if (rc != 0) {
        if (a->rec_path[0] != '\0') {
            remove(a->rec_path);
            a->rec_path[0] = '\0';
        }
        set_status_err(a, "Recording write error.");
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
    set_dialog_session_audio_name(dlg, a);
    static const char *const OUT_PATS[] = {"*.flac", NULL};
    set_dialog_filter(dlg, "FLAC Audio (*.flac)", OUT_PATS);
    gtk_file_dialog_save(dlg, GTK_WINDOW(a->window), NULL, on_rec_save_finish, ctx);
    g_object_unref(dlg);
}

/** @brief Starts live recording (disabling Play), or toggles Pause/Resume while a recording is active. */
static void on_rec_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    if (a->rec_ui_sync) {
        return;
    }
    int active = gtk_toggle_button_get_active(btn) ? 1 : 0;
    if (ps_engine_rec_status(a->eng, NULL, NULL)) {
        atomic_store_explicit(&a->p->playing, active, memory_order_release);
        a->last_play_us = active ? g_get_monotonic_time() : 0;
        gtk_button_set_label(GTK_BUTTON(btn), active ? "⏸ Pause" : "● Rec");
        set_status_bar_err(a, 0);
        gtk_label_set_text(GTK_LABEL(a->status_label),
                           active ? "● Live recording active (3 s auto fade-in/out)" : "● Live recording paused — Rec to resume, Stop to save");
        return;
    }

    if (!active) {
        return;
    }
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        a->rec_ui_sync = 1;
        gtk_toggle_button_set_active(btn, FALSE);
        a->rec_ui_sync = 0;
        gtk_label_set_text(GTK_LABEL(a->status_label), "Wait for offline export to finish before recording.");
        return;
    }
    char *tmp = g_strdup_printf("%s/qscapes_rec_%ld_%lld.flac", g_get_tmp_dir(), (long)getpid(), (long long)g_get_real_time());
    a->rec_dur_min = a->dur_min;
    double max_sec = (a->rec_dur_min > 0) ? ((double)a->rec_dur_min * 60.0) : 0.0;
    char rec_title[256];
    get_export_title(a, NULL, rec_title, sizeof(rec_title));
    if (ps_engine_rec_start(a->eng, tmp, rec_title, max_sec) == 0) {
        g_strlcpy(a->rec_path, tmp, sizeof(a->rec_path));
        gtk_button_set_label(GTK_BUTTON(a->rec_btn), "⏸ Pause");
        if (a->play_btn) {
            g_signal_handlers_block_by_func(a->play_btn, G_CALLBACK(on_play_toggled), a);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), FALSE);
            gtk_button_set_label(GTK_BUTTON(a->play_btn), "▶ Play");
            g_signal_handlers_unblock_by_func(a->play_btn, G_CALLBACK(on_play_toggled), a);
            gtk_widget_set_sensitive(a->play_btn, FALSE);
        }
        gtk_widget_set_sensitive(a->dur_sc, FALSE);
        if (a->top_bar) {
            gtk_widget_remove_css_class(a->top_bar, "qs-bar-ready");
            gtk_widget_add_css_class(a->top_bar, "qs-bar-rec");
        }
        a->last_time_sig = -1;
        atomic_store_explicit(&a->p->playing, 1, memory_order_release);
        a->last_play_us = g_get_monotonic_time();
        set_status_bar_err(a, 0);
        gtk_label_set_text(GTK_LABEL(a->status_label), "● Live recording active (3 s auto fade-in/out)");
    } else {
        a->rec_ui_sync = 1;
        gtk_toggle_button_set_active(btn, FALSE);
        gtk_button_set_label(GTK_BUTTON(a->rec_btn), "● Rec");
        a->rec_ui_sync = 0;
        set_status_err(a, "Failed to start live recording.");
    }
    g_free(tmp);
}

/** @brief Stops active recording (continuing playback), halts in place on 1st Stop, or rewinds & resets on 2nd Stop. */
static void ui_stop_action(LabApp *a, int allow_in_place) {
    if (ps_engine_rec_status(a->eng, NULL, NULL)) {
        finish_live_record(a, "stopped", 1);
        return;
    }
    if (allow_in_place && atomic_load_explicit(&a->p->playing, memory_order_relaxed)) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), FALSE);
        if (a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
            set_status_bar_err(a, 0);
            gtk_label_set_text(GTK_LABEL(a->status_label), "Stopped  ·  Click Stop again to rewind");
        }
        return;
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), FALSE);
    ps_engine_stop_reset(a->eng);
    a->play_elapsed_sec = 0.0;
    a->last_play_us = 0;
    a->last_time_sig = -1;
    a->key_auto_sec = 0.0;
    a->mode_auto_sec = 0.0;
    a->swap_cooldown_sec = 0.0;
    a->pending_key_auto = 0;
    a->pending_mode_auto = 0;
    a->key_defer_sec = 0.0;
    a->mode_defer_sec = 0.0;
    a->auto_a_sec = 0.0;
    a->auto_b_sec = 0.0;
    a->pending_roll[PS_LAYER_A] = 0;
    a->pending_roll[PS_LAYER_B] = 0;
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        a->auto_d_sec[s] = 0.0;
        a->pending_roll_d[s] = 0;
        a->custom_swap_phase[s] = 0;
        a->last_cust_accent_done[s] = 0u;
    }
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        float t_lo = atomic_load_explicit(&a->p->layer[l].trim_start, memory_order_relaxed);
        a->layer_ui[l].vis_pos = t_lo;
        a->layer_ui[l].last_pitch_sig = -1;
        gtk_widget_queue_draw(a->layer_ui[l].pos_area);
    }
    if (a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        set_status_bar_err(a, 0);
        gtk_label_set_text(GTK_LABEL(a->status_label), "Stopped & Rewound");
    }
}

/** @brief Stops active recording, halts playback in place (when clicked), or performs a full stop/reset. */
void on_stop_clicked(GtkButton *btn, gpointer data) {
    ui_stop_action((LabApp *)data, btn != NULL);
}

/** @brief Handles global window shortcuts (Space/P: Play/Pause, S: Stop, R: Rec, Ctrl+S: Quick Save, F1: Help). */
static gboolean on_key_pressed(GtkEventControllerKey *ctrl, guint keyval, guint keycode, GdkModifierType state, gpointer data) {
    (void)ctrl;
    (void)keycode;
    LabApp *a = (LabApp *)data;
    if ((state & GDK_CONTROL_MASK) != 0 && (keyval == GDK_KEY_s || keyval == GDK_KEY_S)) {
        quick_save_session(a);
        return TRUE;
    }
    if (keyval == GDK_KEY_F1) {
        on_help_clicked(NULL, a);
        return TRUE;
    }

    if ((state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) == 0) {
        GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(a->window));
        if (focus && (GTK_IS_DROP_DOWN(focus) || GTK_IS_EDITABLE(focus))) {
            return FALSE;
        }
        if (keyval == GDK_KEY_Escape) {
            if (ps_engine_rec_status(a->eng, NULL, NULL) || atomic_load_explicit(&a->p->playing, memory_order_relaxed)) {
                ui_stop_action(a, 1);
                return TRUE;
            }
            return FALSE;
        }
        if (keyval == GDK_KEY_space || keyval == GDK_KEY_p || keyval == GDK_KEY_P) {
            if (a->play_btn && gtk_widget_get_sensitive(a->play_btn)) {
                gboolean act = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->play_btn));
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), !act);
            }
            return TRUE;
        }
        if (keyval == GDK_KEY_s || keyval == GDK_KEY_S) {
            ui_stop_action(a, 1);
            return TRUE;
        }
        if (keyval == GDK_KEY_r || keyval == GDK_KEY_R) {
            if (a->rec_btn && gtk_widget_get_sensitive(a->rec_btn)) {
                gboolean act = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->rec_btn));
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->rec_btn), !act);
            }
            return TRUE;
        }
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

typedef struct {
    LabApp *app;
    char out_path[PS_PATH_MAX];
    char title[256];
    double duration_sec;
    int song_fade;
    char **custom_paths[PS_CUSTOM_SLOTS];
    PsExportCfg cfg;
} ExportJob;

static void free_export_job(gpointer data) {
    ExportJob *job = (ExportJob *)data;
    if (!job) {
        return;
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        if (job->custom_paths[s]) {
            for (int i = 0; i < job->cfg.custom_count[s]; i++) {
                g_free(job->custom_paths[s][i]);
            }
            g_free(job->custom_paths[s]);
        }
    }
    g_free(job);
}

static void export_task_thread(GTask *task, gpointer src, gpointer task_data, GCancellable *cancellable) {
    (void)src;
    (void)cancellable;
    ExportJob *job = (ExportJob *)task_data;
    int rc = ps_engine_export_file(job->app->eng, job->out_path, job->title, job->duration_sec, job->song_fade, &job->cfg, &job->app->export_progress,
                                   &job->app->export_cancel);
    if (rc == 0) {
        embed_qscapes_cover(job->out_path);
    }
    atomic_store_explicit(&job->app->export_thread_busy, 0, memory_order_release);
    g_task_return_int(task, rc);
}

static void set_io_widgets_sensitive(LabApp *a, gboolean sens) {
    gtk_widget_set_sensitive(a->rec_btn, sens);
    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        if (a->layer_ui[l].load_btn) {
            gtk_widget_set_sensitive(a->layer_ui[l].load_btn, sens);
        }
        if (a->layer_ui[l].prev_btn) {
            gtk_widget_set_sensitive(a->layer_ui[l].prev_btn, sens);
        }
        if (a->layer_ui[l].next_btn) {
            gtk_widget_set_sensitive(a->layer_ui[l].next_btn, sens);
        }
    }
    gtk_widget_set_sensitive(a->bank_a_btn, sens);
    gtk_widget_set_sensitive(a->bank_b_btn, sens);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        gtk_widget_set_sensitive(a->custom_load_btn[s], sens);
        gtk_widget_set_sensitive(a->custom_prev_btn[s], sens);
        gtk_widget_set_sensitive(a->custom_next_btn[s], sens);
        gtk_widget_set_sensitive(a->bank_d_btn[s], sens);
    }
    gtk_widget_set_sensitive(a->roll_btn, sens);
    gtk_widget_set_sensitive(a->auto_btn, sens);
    gtk_widget_set_sensitive(a->dur_sc, sens);
    gtk_widget_set_sensitive(a->fade_btn, sens);
    gtk_widget_set_sensitive(a->sess_prev_btn, sens);
    gtk_widget_set_sensitive(a->sess_next_btn, sens);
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
    gtk_button_set_label(GTK_BUTTON(a->exp_btn), "Export...");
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
        set_status_bar_err(a, 0);
        g_free(markup);
        g_free(esc_base);
        return;
    } else if (rc == 1) {
        set_status_bar_err(a, 0);
        snprintf(buf, sizeof(buf), "Export cancelled.");
    } else if (rc == -2) {
        set_status_bar_err(a, 1);
        snprintf(buf, sizeof(buf), "Nothing active to export (load a file or enable Layer C/D/E).");
    } else {
        set_status_bar_err(a, 1);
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
    get_export_title(a, path, job->title, sizeof(job->title));
    job->duration_sec = (double)mins * 60.0;
    job->song_fade = a->song_fade;
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        job->cfg.custom_swap_sec[s] = a->custom_swap_sec[s];
        job->cfg.custom_key_mode[s] = a->custom_key_mode[s];
        if (a->custom_pool[s] && a->custom_pool[s]->len > 1) {
            int n = (int)a->custom_pool[s]->len;
            job->custom_paths[s] = (char **)g_malloc0((size_t)n * sizeof(char *));
            for (int i = 0; i < n; i++) {
                const char *p = (const char *)g_ptr_array_index(a->custom_pool[s], (guint)i);
                job->custom_paths[s][i] = g_strdup(p ? p : "");
            }
            job->cfg.custom_paths[s] = (const char *const *)job->custom_paths[s];
            job->cfg.custom_count[s] = n;
            int idx = a->custom_pool_idx[s];
            if (idx < 0 || idx >= n) {
                idx = 0;
            }
            job->cfg.custom_start_idx[s] = idx;
        }
    }
    g_free(path);

    atomic_store_explicit(&a->export_cancel, 0, memory_order_release);
    atomic_store_explicit(&a->export_progress, 0.0f, memory_order_relaxed);
    atomic_store_explicit(&a->export_active, 1, memory_order_release);
    atomic_store_explicit(&a->export_thread_busy, 1, memory_order_release);

    gtk_button_set_label(GTK_BUTTON(a->exp_btn), "✕ Cancel");
    set_io_widgets_sensitive(a, FALSE);
    gtk_label_set_text(GTK_LABEL(a->status_label), "Exporting audio... 0%");

    GTask *task = g_task_new(NULL, NULL, on_export_task_done, a);
    g_task_set_task_data(task, job, free_export_job);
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
    set_dialog_session_audio_name(dlg, a);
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

/** @brief Formats non-negative seconds as MM:SS (or H:MM:SS at >= 1 hour). */
static void format_clock_sec(int sec, char *buf, size_t sz) {
    if (sec < 0) {
        sec = 0;
    }
    int h = sec / 3600;
    int m = (sec % 3600) / 60;
    int s = sec % 60;
    if (h > 0) {
        snprintf(buf, sz, "%d:%02d:%02d", h, m, s);
    } else {
        snprintf(buf, sz, "%02d:%02d", m, s);
    }
}

static gboolean on_ui_tick(gpointer data) {
    LabApp *a = (LabApp *)data;

    int jlost = atomic_load_explicit(&a->jack_lost, memory_order_acquire);
    if (jlost == 1) {
        atomic_store_explicit(&a->jack_lost, 2, memory_order_release);
        fprintf(stderr, "[QScapes] JACK server disconnected mid-session\n");
        if (ps_engine_rec_status(a->eng, NULL, NULL)) {
            finish_live_record(a, "JACK disconnected", 0);
        } else if (a->play_btn && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->play_btn))) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), FALSE);
        }
        set_status_err(a, "JACK Disconnected — restart QScapes after audio server recovers");
    }
    int cur_sr = atomic_load_explicit(&a->jack_sr, memory_order_relaxed);
    if (cur_sr > 0 && fabs((double)cur_sr - a->sample_rate) > 1.0) {
        a->sample_rate = (double)cur_sr;
        fprintf(stderr, "[QScapes] JACK sample rate changed to %d Hz\n", cur_sr);
    }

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
        int ps = (int)llround((double)ps_effective_layer_pitch(atomic_load_explicit(&lp->pitch_semi, memory_order_relaxed), klock));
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
        int base_shift = ks + ps;
        int base_pc = (det_pc >= 0) ? (((det_pc + base_shift) % 12 + 12) % 12) : -1;
        int drift_pc = (det_pc >= 0) ? (((det_pc + base_shift + ds) % 12 + 12) % 12) : -1;
        int sig = !loaded ? 0 : ((1 << 20) | (((det_pc + 1) & 0xF) << 14) | (((base_shift + 32) & 0x3F) << 7) | ((ds + 32) & 0x3F));

        if (sig != lu->last_pitch_sig) {
            lu->last_pitch_sig = sig;
            char buf[40];
            if (!loaded) {
                snprintf(buf, sizeof(buf), "--");
            } else if (det_pc < 0) {
                if (base_shift != 0 && ds != 0) {
                    snprintf(buf, sizeof(buf), "At %+d ~%+d", base_shift, ds);
                } else if (ds != 0) {
                    snprintf(buf, sizeof(buf), "At ~%+d", ds);
                } else if (base_shift != 0) {
                    snprintf(buf, sizeof(buf), "At %+dst", base_shift);
                } else {
                    snprintf(buf, sizeof(buf), "Atonal");
                }
            } else if (ds != 0) {
                if (base_shift != 0) {
                    snprintf(buf, sizeof(buf), "%s → %s ~ %s (%+d)", ps_note_name(det_pc), ps_note_name(base_pc), ps_note_name(drift_pc), ds);
                } else {
                    snprintf(buf, sizeof(buf), "%s ~ %s (%+d)", ps_note_name(det_pc), ps_note_name(drift_pc), ds);
                }
            } else if (base_shift != 0) {
                snprintf(buf, sizeof(buf), "%s → %s (%+d)", ps_note_name(det_pc), ps_note_name(base_pc), base_shift);
            } else {
                snprintf(buf, sizeof(buf), "%s", ps_note_name(det_pc));
            }
            gtk_label_set_text(GTK_LABEL(lu->drift_label), buf);
        }
    }

    float pl = atomic_load_explicit(&a->p->ui_peak_l, memory_order_relaxed);
    float pr = atomic_load_explicit(&a->p->ui_peak_r, memory_order_relaxed);
    float rl = atomic_load_explicit(&a->p->ui_rms_l, memory_order_relaxed);
    float rr = atomic_load_explicit(&a->p->ui_rms_r, memory_order_relaxed);
    gint64 now_meter = g_get_monotonic_time();
    int meter_dirty = (fabsf(rl - a->vis_l) > 0.003f || fabsf(rr - a->vis_r) > 0.003f);
    if (pl >= a->peak_hold_l) {
        if (fabsf(pl - a->peak_hold_l) > 0.003f) {
            meter_dirty = 1;
        }
        a->peak_hold_l = pl;
        a->peak_hold_time_l = now_meter;
    } else if (now_meter - a->peak_hold_time_l > 600000) {
        if (a->peak_hold_l > 0.001f) {
            a->peak_hold_l *= 0.94f;
            meter_dirty = 1;
        } else {
            a->peak_hold_l = 0.0f;
        }
    }
    if (pr >= a->peak_hold_r) {
        if (fabsf(pr - a->peak_hold_r) > 0.003f) {
            meter_dirty = 1;
        }
        a->peak_hold_r = pr;
        a->peak_hold_time_r = now_meter;
    } else if (now_meter - a->peak_hold_time_r > 600000) {
        if (a->peak_hold_r > 0.001f) {
            a->peak_hold_r *= 0.94f;
            meter_dirty = 1;
        } else {
            a->peak_hold_r = 0.0f;
        }
    }
    if (meter_dirty) {
        a->vis_l = rl;
        a->vis_r = rr;
        gtk_widget_queue_draw(a->meter_area);
    }

    int playing_tick = atomic_load_explicit(&a->p->playing, memory_order_relaxed);
    int rnd_tick = atomic_load_explicit(&a->p->randomize, memory_order_relaxed) ? 1 : 0;
    int any_drift_tick = ui_any_ab_drift(a);

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        int en = atomic_load_explicit(&a->p->mel_voice[v].enabled, memory_order_relaxed);
        int spc = (int)llround((double)atomic_load_explicit(&a->p->mel_voice[v].spacing, memory_order_relaxed));
        update_spacing_counter(a->mel_spc_lbl[v], playing_tick && en, rnd_tick, spc, atomic_load_explicit(&a->p->mel_voice[v].ui_elapsed, memory_order_relaxed),
                               atomic_load_explicit(&a->p->mel_voice[v].ui_next, memory_order_relaxed), &a->last_mel_spc_sig[v]);
    }

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        int cust_loaded = atomic_load_explicit(&a->p->custom[s].loaded, memory_order_relaxed);
        int cust_det = atomic_load_explicit(&a->p->custom[s].detected_pc, memory_order_relaxed);
        int cust_kl = atomic_load_explicit(&a->p->custom[s].key_lock, memory_order_relaxed) ? 1 : 0;
        int ksig = !cust_loaded ? 0 : ((1 << 16) | (((cust_det + 1) & 0xF) << 8) | (cust_kl << 4) | (tgt & 0xF));
        if (ksig != a->last_cust_key_sig[s]) {
            a->last_cust_key_sig[s] = ksig;
            update_custom_file_label(a, s);
        }
        int cust_mute = atomic_load_explicit(&a->p->custom[s].mute, memory_order_relaxed);
        int cust_loop = atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed);
        int cust_od = atomic_load_explicit(&a->p->custom[s].on_drift, memory_order_relaxed);
        int has_pool = (a->custom_pool[s] && a->custom_pool[s]->len > 1);
        int wait_ab = (!cust_loop && cust_od && !any_drift_tick) ? 1 : 0;
        gboolean want_sens = !wait_ab;
        if (a->custom_spacing_sc[s] && gtk_widget_get_sensitive(a->custom_spacing_sc[s]) != want_sens) {
            gtk_widget_set_sensitive(a->custom_spacing_sc[s], want_sens);
        }
        if (cust_loop && a->custom_swap_phase[s] == 3) {
            int rest_sig = (1 << 25);
            if (a->last_cust_spc_sig[s] != rest_sig) {
                a->last_cust_spc_sig[s] = rest_sig;
                gtk_label_set_text(GTK_LABEL(a->custom_spacing_lbl[s]), "Rest");
                gtk_widget_set_tooltip_text(a->custom_spacing_lbl[s], NULL);
            }
        } else if (wait_ab) {
            int wsig = (1 << 27);
            if (a->last_cust_spc_sig[s] != wsig) {
                a->last_cust_spc_sig[s] = wsig;
                gtk_label_set_text(GTK_LABEL(a->custom_spacing_lbl[s]), "Wait A/B");
                gtk_widget_set_tooltip_text(a->custom_spacing_lbl[s], "Drift Sync is waiting — enable Drift on Layer A or Layer B to trigger");
            }
        } else if (!cust_loop && cust_od) {
            int dl = (int)llround(a->custom_drift_len[s]);
            int dsig = (1 << 24) | ((dl > 60 ? 61 : dl) & 0xFF);
            if (a->last_cust_spc_sig[s] != dsig) {
                a->last_cust_spc_sig[s] = dsig;
                if (dl > 60) {
                    gtk_label_set_text(GTK_LABEL(a->custom_spacing_lbl[s]), "Full");
                } else {
                    char buf[16];
                    snprintf(buf, sizeof(buf), "%d s", dl);
                    gtk_label_set_text(GTK_LABEL(a->custom_spacing_lbl[s]), buf);
                }
                gtk_widget_set_tooltip_text(a->custom_spacing_lbl[s], NULL);
            }
        } else if (cust_loop) {
            if (a->custom_swap_sec[s] > 240.0) {
                int hold_sig = (1 << 26);
                if (a->last_cust_spc_sig[s] != hold_sig) {
                    a->last_cust_spc_sig[s] = hold_sig;
                    gtk_label_set_text(GTK_LABEL(a->custom_spacing_lbl[s]), "Hold");
                }
            } else {
                int swap_s = (int)llround((a->custom_swap_sec[s] >= 1.0) ? a->custom_swap_sec[s] : 60.0);
                update_spacing_counter(a->custom_spacing_lbl[s], playing_tick && cust_loaded && !cust_mute && has_pool, 0, swap_s, (float)a->auto_d_sec[s],
                                       (float)swap_s, &a->last_cust_spc_sig[s]);
            }
        } else {
            int cust_spc = (int)llround((double)atomic_load_explicit(&a->p->custom[s].spacing, memory_order_relaxed));
            update_spacing_counter(a->custom_spacing_lbl[s], playing_tick && cust_loaded && !cust_mute, rnd_tick, cust_spc,
                                   atomic_load_explicit(&a->p->custom[s].ui_elapsed, memory_order_relaxed),
                                   atomic_load_explicit(&a->p->custom[s].ui_next, memory_order_relaxed), &a->last_cust_spc_sig[s]);
        }
    }

    if (playing_tick) {
        int rnd = rnd_tick;
        double tick_dt = 0.033;
        gint64 now_tick_us = g_get_monotonic_time();
        if (a->last_play_us > 0 && now_tick_us > a->last_play_us) {
            double d = (double)(now_tick_us - a->last_play_us) * 1e-6;
            if (d > 0.0 && d < 0.5) {
                tick_dt = d;
            }
        }
        if (a->swap_cooldown_sec > 0.0) {
            a->swap_cooldown_sec -= tick_dt;
            if (a->swap_cooldown_sec < 0.0) {
                a->swap_cooldown_sec = 0.0;
            }
        }

        int d_pitched_loop = 0;
        int d_in_rest = 0;
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            int cl = atomic_load_explicit(&a->p->custom[s].loaded, memory_order_relaxed);
            int cm = atomic_load_explicit(&a->p->custom[s].mute, memory_order_relaxed);
            int loop = atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed);
            int kl = atomic_load_explicit(&a->p->custom[s].key_lock, memory_order_relaxed);
            int det = atomic_load_explicit(&a->p->custom[s].detected_pc, memory_order_relaxed);
            int has_pool = (a->custom_pool[s] && a->custom_pool[s]->len > 1);
            if (cl && !cm && loop && kl && det >= 0 && has_pool && a->custom_swap_sec[s] >= 10.0 && a->custom_swap_sec[s] <= 240.0) {
                d_pitched_loop = 1;
                if (a->custom_swap_phase[s] == 3) {
                    d_in_rest = 1;
                }
            }
        }

        if (atomic_load_explicit(&a->p->key_auto, memory_order_relaxed)) {
            if (!a->pending_key_auto) {
                a->key_auto_sec += tick_dt;
                if (a->key_auto_sec >= 90.0) {
                    a->key_auto_sec = 0.0;
                    a->pending_key_auto = 1;
                    a->key_defer_sec = 0.0;
                }
            }
            if (a->pending_key_auto) {
                a->key_defer_sec += tick_dt;
                if (!d_pitched_loop || d_in_rest || a->key_defer_sec >= 45.0) {
                    a->pending_key_auto = 0;
                    a->key_defer_sec = 0.0;
                    guint cur = gtk_drop_down_get_selected(GTK_DROP_DOWN(a->key_drop));
                    guint nxt = rnd ? (guint)g_random_int_range(0, 12) : ((cur + 7u) % 12u);
                    if (nxt == cur) {
                        nxt = (nxt + 7u) % 12u;
                    }
                    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->key_drop), nxt);
                }
            }
        } else {
            a->pending_key_auto = 0;
            a->key_defer_sec = 0.0;
        }

        if (atomic_load_explicit(&a->p->mode_auto, memory_order_relaxed)) {
            if (!a->pending_mode_auto) {
                a->mode_auto_sec += tick_dt;
                if (a->mode_auto_sec >= 60.0) {
                    a->mode_auto_sec = 0.0;
                    a->pending_mode_auto = 1;
                    a->mode_defer_sec = 0.0;
                }
            }
            if (a->pending_mode_auto) {
                a->mode_defer_sec += tick_dt;
                if (!d_pitched_loop || d_in_rest || a->mode_defer_sec >= 45.0) {
                    a->pending_mode_auto = 0;
                    a->mode_defer_sec = 0.0;
                    guint cur = gtk_drop_down_get_selected(GTK_DROP_DOWN(a->mode_drop));
                    guint nxt = rnd ? (guint)g_random_int_range(0, PS_SCALE_COUNT) : ((cur + 1u) % (guint)PS_SCALE_COUNT);
                    if (nxt == cur) {
                        nxt = (nxt + 1u) % (guint)PS_SCALE_COUNT;
                    }
                    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mode_drop), nxt);
                }
            }
        } else {
            a->pending_mode_auto = 0;
            a->mode_defer_sec = 0.0;
        }

        if (!atomic_load_explicit(&a->export_active, memory_order_acquire)) {
            int rotated = 0;
            int any_fade_busy = (a->pending_roll[PS_LAYER_A] || a->pending_roll[PS_LAYER_B] || a->pending_roll_d[0] || a->pending_roll_d[1] ||
                                 a->custom_swap_phase[0] != 0 || a->custom_swap_phase[1] != 0);
            if (a->master_auto) {
                a->auto_a_sec += tick_dt;
                a->auto_b_sec += tick_dt;
                if (a->auto_b_sec >= 150.0 && !any_fade_busy && a->swap_cooldown_sec <= 0.0) {
                    a->auto_b_sec = 0.0;
                    if (a->bank_dir_b[0] != '\0' || a->bank_dir_a[0] != '\0') {
                        a->pending_path[PS_LAYER_B][0] = '\0';
                        a->pending_roll[PS_LAYER_B] = 1;
                        a->pending_roll_rnd[PS_LAYER_B] = rnd;
                        a->swap_cooldown_sec = 18.0;
                        atomic_store_explicit(&a->p->layer[PS_LAYER_B].swap_mute, 1, memory_order_relaxed);
                        gtk_label_set_text(GTK_LABEL(a->status_label), "Master Auto: Fading Layer B...");
                        rotated = 1;
                        any_fade_busy = 1;
                    }
                } else if (a->auto_a_sec >= 240.0 && !any_fade_busy && a->swap_cooldown_sec <= 0.0) {
                    a->auto_a_sec = 0.0;
                    if (a->bank_dir_a[0] != '\0') {
                        a->pending_path[PS_LAYER_A][0] = '\0';
                        a->pending_roll[PS_LAYER_A] = 1;
                        a->pending_roll_rnd[PS_LAYER_A] = rnd;
                        a->swap_cooldown_sec = 18.0;
                        atomic_store_explicit(&a->p->layer[PS_LAYER_A].swap_mute, 1, memory_order_relaxed);
                        gtk_label_set_text(GTK_LABEL(a->status_label), "Master Auto: Fading Layer A...");
                        rotated = 1;
                        any_fade_busy = 1;
                    }
                }
            }
            for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
                int has_pool = (a->custom_pool[s] && a->custom_pool[s]->len > 1);
                int cmute = atomic_load_explicit(&a->p->custom[s].mute, memory_order_relaxed) ? 1 : 0;
                if (has_pool && !cmute && !a->pending_roll_d[s]) {
                    int is_loop = atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed) ? 1 : 0;
                    if (!is_loop) {
                        a->custom_swap_phase[s] = 0;
                        uint32_t done = atomic_load_explicit(&a->p->custom[s].ui_accent_done, memory_order_relaxed);
                        if (done != a->last_cust_accent_done[s]) {
                            int advance = (done > a->last_cust_accent_done[s]);
                            a->last_cust_accent_done[s] = done;
                            if (advance && roll_layer_d(a, s)) {
                                save_config(a);
                                gtk_label_set_text(GTK_LABEL(a->status_label),
                                                   (s == 0) ? "Layer D1 Playlist: Queued next clip" : "Layer D2 Playlist: Queued next clip");
                            }
                        }
                    } else if (a->custom_swap_sec[s] > 240.0) {
                        a->auto_d_sec[s] = 0.0;
                        a->custom_swap_phase[s] = 0;
                    } else if (a->custom_swap_phase[s] == 0) {
                        double target_int = (a->custom_swap_sec[s] >= 1.0) ? a->custom_swap_sec[s] : 60.0;
                        int ab_busy = (a->pending_roll[PS_LAYER_A] || a->pending_roll[PS_LAYER_B]);
                        int cool_ok = (target_int < 20.0) ? 1 : (a->swap_cooldown_sec <= 0.0);
                        a->auto_d_sec[s] += tick_dt;
                        if (!rotated && !ab_busy && cool_ok && a->auto_d_sec[s] >= target_int) {
                            a->auto_d_sec[s] = 0.0;
                            if (target_int >= 20.0) {
                                a->swap_cooldown_sec = 18.0;
                            }
                            double dur = ps_engine_custom_duration(a->eng, s);
                            if (dur > 0.1 && dur <= 12.0) {
                                a->custom_swap_wraps[s] = atomic_load_explicit(&a->p->custom[s].ui_loop_wraps, memory_order_relaxed);
                                a->custom_swap_wait_sec[s] = 0.0;
                                a->custom_swap_phase[s] = 1;
                            } else {
                                a->custom_swap_phase[s] = 2;
                                atomic_store_explicit(&a->p->custom[s].swap_mute, 1, memory_order_relaxed);
                                gtk_label_set_text(GTK_LABEL(a->status_label),
                                                   (s == 0) ? "Layer D1 Playlist: Fading out..." : "Layer D2 Playlist: Fading out...");
                            }
                            rotated = 1;
                        }
                    } else if (a->custom_swap_phase[s] == 1) {
                        a->custom_swap_wait_sec[s] += tick_dt;
                        uint32_t cur_w = atomic_load_explicit(&a->p->custom[s].ui_loop_wraps, memory_order_relaxed);
                        float rem = atomic_load_explicit(&a->p->custom[s].ui_loop_rem, memory_order_relaxed);
                        double dur = ps_engine_custom_duration(a->eng, s);
                        int fade_now = (dur <= 2.5) ? (cur_w != a->custom_swap_wraps[s]) : (rem <= 2.05f && rem >= 1.60f);
                        if (fade_now || a->custom_swap_wait_sec[s] >= (dur + 2.5)) {
                            a->custom_swap_phase[s] = 2;
                            atomic_store_explicit(&a->p->custom[s].swap_mute, 1, memory_order_relaxed);
                            gtk_label_set_text(GTK_LABEL(a->status_label), (s == 0) ? "Layer D1 Playlist: Fading out..." : "Layer D2 Playlist: Fading out...");
                        }
                    } else if (a->custom_swap_phase[s] == 2) {
                        float csg = atomic_load_explicit(&a->p->custom[s].ui_swap_gain, memory_order_relaxed);
                        if (csg <= 0.002f) {
                            double target_int = (a->custom_swap_sec[s] >= 1.0) ? a->custom_swap_sec[s] : 60.0;
                            double dur = ps_engine_custom_duration(a->eng, s);
                            float crest = atomic_load_explicit(&a->p->custom[s].ui_crest, memory_order_relaxed);
                            double rest = ps_calc_loop_rest_sec(target_int, dur, crest);
                            if (roll_layer_d(a, s)) {
                                save_config(a);
                            }
                            if (rest > 0.5) {
                                a->custom_swap_phase[s] = 3;
                                a->custom_swap_wait_sec[s] = 0.0;
                                a->custom_rest_target[s] = rest;
                                a->custom_rest_drift_seq[s] = atomic_load_explicit(&a->p->drift_change_seq, memory_order_relaxed);
                                gtk_label_set_text(GTK_LABEL(a->status_label),
                                                   (s == 0) ? "Layer D1 Playlist: Ambient breakdown..." : "Layer D2 Playlist: Ambient breakdown...");
                            } else {
                                a->custom_swap_phase[s] = 0;
                                atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
                                gtk_label_set_text(GTK_LABEL(a->status_label), (s == 0) ? "Layer D1 Playlist: Blooming in" : "Layer D2 Playlist: Blooming in");
                            }
                        }
                    } else if (a->custom_swap_phase[s] == 3) {
                        a->custom_swap_wait_sec[s] += tick_dt;
                        int ready = 0;
                        if (a->custom_swap_wait_sec[s] >= a->custom_rest_target[s]) {
                            if (any_drift_tick) {
                                uint32_t dseq = atomic_load_explicit(&a->p->drift_change_seq, memory_order_relaxed);
                                if (dseq != a->custom_rest_drift_seq[s] || a->custom_swap_wait_sec[s] >= (a->custom_rest_target[s] + 12.0)) {
                                    ready = 1;
                                }
                            } else {
                                ready = 1;
                            }
                        }
                        if (ready) {
                            a->custom_swap_phase[s] = 0;
                            a->auto_d_sec[s] = 0.0;
                            atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
                            gtk_label_set_text(GTK_LABEL(a->status_label),
                                               (s == 0) ? "Layer D1 Playlist: Next clip blooming in" : "Layer D2 Playlist: Next clip blooming in");
                        }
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
                    if (a->pending_path[l][0] != '\0') {
                        if (load_bank_file_ab(a, l, a->pending_path[l], 0, 0)) {
                            did_swap = 1;
                        }
                        a->pending_path[l][0] = '\0';
                    } else if (roll_layer_ab(a, l, a->pending_roll_rnd[l], 0)) {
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
                    if (a->pending_path_d[s][0] != '\0') {
                        if (load_bank_file_d(a, s, a->pending_path_d[s], 0)) {
                            did_swap = 1;
                        }
                        a->pending_path_d[s][0] = '\0';
                    } else if (roll_layer_d(a, s)) {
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
        finish_live_record(a, "limit reached", 1);
        rec_active = 0;
    }
    if (playing_tick) {
        gint64 now_us = g_get_monotonic_time();
        if (a->last_play_us > 0 && now_us > a->last_play_us) {
            double dt = (double)(now_us - a->last_play_us) * 1e-6;
            if (dt > 0.0 && dt < 2.0) {
                a->play_elapsed_sec += dt;
            }
        }
        a->last_play_us = now_us;
    } else {
        a->last_play_us = 0;
    }
    if (a->time_label) {
        if (rec_active) {
            int rsec = (int)floor(elapsed);
            int lim_sec = (a->rec_dur_min > 0) ? (a->rec_dur_min * 60) : 0;
            int tsig = (1 << 28) | ((lim_sec & 0x3FFF) << 14) | (rsec & 0x3FFF);
            if (tsig != a->last_time_sig) {
                a->last_time_sig = tsig;
                char cur_s[24], tot_s[24], buf[64];
                format_clock_sec(rsec, cur_s, sizeof(cur_s));
                if (lim_sec > 0) {
                    format_clock_sec(lim_sec, tot_s, sizeof(tot_s));
                    snprintf(buf, sizeof(buf), "● %s / %s", cur_s, tot_s);
                } else {
                    snprintf(buf, sizeof(buf), "● %s", cur_s);
                }
                gtk_label_set_text(GTK_LABEL(a->time_label), buf);
            }
        } else {
            int psec = (int)floor(a->play_elapsed_sec);
            int tsig = psec & 0xFFFFFF;
            if (tsig != a->last_time_sig) {
                a->last_time_sig = tsig;
                char buf[24];
                format_clock_sec(psec, buf, sizeof(buf));
                gtk_label_set_text(GTK_LABEL(a->time_label), buf);
            }
        }
    }
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        float pct = atomic_load_explicit(&a->export_progress, memory_order_relaxed) * 100.0f;
        char buf[96];
        snprintf(buf, sizeof(buf), "Exporting audio... %.0f%%", pct);
        gtk_label_set_text(GTK_LABEL(a->status_label), buf);
    }
    float mood = atomic_load_explicit(&a->p->ui_mood, memory_order_relaxed);
    float target_pulse = fminf(1.0f, fmaxf(0.0f, fmaxf(pl, pr) * 1.45f));
    float p_alpha = (target_pulse > a->vis_cloud_pulse) ? 0.24f : 0.08f;
    float next_pulse = a->vis_cloud_pulse + p_alpha * (target_pulse - a->vis_cloud_pulse);
    float raw_beat = atomic_load_explicit(&a->p->ui_beat_pulse, memory_order_relaxed);
    float b_alpha = (raw_beat > a->vis_beat) ? 0.38f : 0.12f;
    float next_beat = a->vis_beat + b_alpha * (raw_beat - a->vis_beat);
    if (next_beat < 0.002f) {
        next_beat = 0.0f;
    }
    if (a->mood_cloud_area &&
        (playing_tick || fabsf(mood - a->vis_mood) > 0.002f || fabsf(next_pulse - a->vis_cloud_pulse) > 0.004f || fabsf(next_beat - a->vis_beat) > 0.004f)) {
        a->vis_mood = mood;
        a->vis_cloud_pulse = next_pulse;
        a->vis_beat = next_beat;
        gtk_widget_queue_draw(a->mood_cloud_area);
    }
    if (a->cymbal_bpm_lbl) {
        int on = (a->cymbal_mode > 0) ? 1 : 0;
        int src = 0;
        int ratio = 0;
        double bpm = 0.0;
        if (on) {
            if (playing_tick) {
                bpm = (double)atomic_load_explicit(&a->p->ui_cymbal_bpm, memory_order_relaxed);
                src = atomic_load_explicit(&a->p->ui_cymbal_src, memory_order_relaxed);
                ratio = atomic_load_explicit(&a->p->ui_cymbal_ratio, memory_order_relaxed);
            } else {
                double def_bpm = ui_rhythm_default_bpm(a->cymbal_mode);
                bpm = def_bpm * pow(1.05, (double)a->cymbal_nudge);
                if (bpm < 30.0) {
                    bpm = 30.0;
                } else if (bpm > 240.0) {
                    bpm = 240.0;
                }
            }
        }
        int lit = (src == 1 || src == 2) ? (ratio != 0) : (a->cymbal_nudge != 0);
        int ibpm = on ? (int)llround(bpm) : 0;
        int sig = on | ((src & 3) << 1) | (((ratio + 1) & 3) << 3) | ((lit & 1) << 5) | ((ibpm & 0x3FF) << 6);
        if (sig != a->last_cym_bpm_sig) {
            a->last_cym_bpm_sig = sig;
            char bbuf[28];
            if (!on) {
                snprintf(bbuf, sizeof(bbuf), "— BPM");
            } else if (src == 1 || src == 2) {
                if (ratio < 0) {
                    snprintf(bbuf, sizeof(bbuf), "%d·D%d ½×", ibpm, src);
                } else if (ratio > 0) {
                    snprintf(bbuf, sizeof(bbuf), "%d·D%d 2×", ibpm, src);
                } else {
                    snprintf(bbuf, sizeof(bbuf), "%d·D%d", ibpm, src);
                }
            } else {
                snprintf(bbuf, sizeof(bbuf), "%d BPM", ibpm);
            }
            gtk_label_set_text(GTK_LABEL(a->cymbal_bpm_lbl), bbuf);
            gtk_widget_set_opacity(a->cymbal_bpm_lbl, on ? 0.90 : 0.45);
            if (a->cymbal_nudge_rst) {
                if (lit) {
                    gtk_widget_add_css_class(a->cymbal_nudge_rst, "qs-active");
                } else {
                    gtk_widget_remove_css_class(a->cymbal_nudge_rst, "qs-active");
                }
            }
        }
    }
    if (a->window) {
        int compact = 0;
        GdkSurface *surf = gtk_native_get_surface(GTK_NATIVE(a->window));
        GdkDisplay *disp = gtk_widget_get_display(a->window);
        if (surf && disp) {
            GdkMonitor *mon = gdk_display_get_monitor_at_surface(disp, surf);
            if (mon) {
                GdkRectangle geo;
                gdk_monitor_get_geometry(mon, &geo);
                if (geo.height > 0 && geo.height <= 1080) {
                    compact = 1;
                }
            }
        }
        int win_h = gtk_widget_get_height(a->window);
        if (win_h > 0 && win_h < 820) {
            compact = 1;
        }
        gboolean is_compact = gtk_widget_has_css_class(a->window, "qs-compact");
        if (compact && !is_compact) {
            gtk_widget_add_css_class(a->window, "qs-compact");
        } else if (!compact && is_compact && (win_h <= 0 || win_h > 860)) {
            gtk_widget_remove_css_class(a->window, "qs-compact");
        }
    }
    return G_SOURCE_CONTINUE;
}

gboolean on_help_key_pressed(GtkEventControllerKey *ctrl, guint keyval, guint keycode, GdkModifierType state, gpointer data) {
    (void)ctrl;
    (void)keycode;
    (void)state;
    if (keyval == GDK_KEY_Escape) {
        gtk_window_destroy(GTK_WINDOW(data));
        return TRUE;
    }
    return FALSE;
}

static void on_activate(GtkApplication *gtk_app, gpointer data) {
    LabApp *a = (LabApp *)data;

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css, QSCAPES_CSS);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    gtk_window_set_default_icon_name("qscapes");
    a->window = gtk_application_window_new(gtk_app);
    gtk_widget_add_css_class(a->window, "qs-window");
    gtk_window_set_title(GTK_WINDOW(a->window), "QScapes — Unsaved Session");
    gtk_window_set_default_size(GTK_WINDOW(a->window), 1080, -1); // QScapes main window width
    gtk_window_set_resizable(GTK_WINDOW(a->window), TRUE);
    g_signal_connect(a->window, "close-request", G_CALLBACK(on_window_close_request), a);

    GtkEventController *kc = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(kc, GTK_PHASE_CAPTURE);
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_key_pressed), a);
    gtk_widget_add_controller(a->window, kc);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(root, 6);
    gtk_widget_set_margin_bottom(root, 6);
    gtk_widget_set_margin_start(root, 14);
    gtk_widget_set_margin_end(root, 14);
    gtk_window_set_child(GTK_WINDOW(a->window), root);

    /* Top Bar: Transport (Play/Pause, Stop, Live Rec) + Window + Key + Mode + Meter */
    GtkWidget *trow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(trow, "qs-bar");
    a->top_bar = trow;

    a->play_btn = gtk_toggle_button_new_with_label("▶ Play");
    gtk_widget_add_css_class(a->play_btn, "qs-play");
    gtk_widget_set_size_request(a->play_btn, 90, -1);
    gtk_widget_set_tooltip_text(a->play_btn, "Play / Pause playback (Space or P)");
    g_signal_connect(a->play_btn, "toggled", G_CALLBACK(on_play_toggled), a);

    GtkWidget *stop_btn = gtk_button_new_with_label("■ Stop");
    gtk_widget_set_size_request(stop_btn, 72, -1);
    gtk_widget_set_tooltip_text(stop_btn, "Stop in place; click again while stopped to rewind playheads & reset timers (S)");
    g_signal_connect(stop_btn, "clicked", G_CALLBACK(on_stop_clicked), a);

    a->rec_btn = gtk_toggle_button_new_with_label("● Rec");
    gtk_widget_add_css_class(a->rec_btn, "qs-rec");
    gtk_widget_set_size_request(a->rec_btn, 86, -1);
    gtk_widget_set_tooltip_text(a->rec_btn, "Record live output to 24-bit FLAC with 3 s auto fade-in & fade-out (R to start/pause)");
    g_signal_connect(a->rec_btn, "toggled", G_CALLBACK(on_rec_toggled), a);

    GtkWidget *sess_nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    a->sess_prev_btn = gtk_button_new_with_label("<");
    gtk_widget_add_css_class(a->sess_prev_btn, "qs-sess-nav");
    gtk_widget_set_tooltip_text(a->sess_prev_btn, "Load previous session in Sessions folder (wraps)");
    g_signal_connect(a->sess_prev_btn, "clicked", G_CALLBACK(on_prev_session_clicked), a);

    a->sess_next_btn = gtk_button_new_with_label(">");
    gtk_widget_add_css_class(a->sess_next_btn, "qs-sess-nav");
    gtk_widget_set_tooltip_text(a->sess_next_btn, "Load next session in Sessions folder (wraps)");
    g_signal_connect(a->sess_next_btn, "clicked", G_CALLBACK(on_next_session_clicked), a);

    gtk_box_append(GTK_BOX(sess_nav), a->sess_prev_btn);
    gtk_box_append(GTK_BOX(sess_nav), a->sess_next_btn);

    GtkWidget *key_grp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    const char *keys[] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B", NULL};
    a->key_drop = gtk_drop_down_new_from_strings(keys);
    gtk_widget_set_size_request(a->key_drop, 60, -1);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->key_drop), 9);
    gtk_widget_set_tooltip_text(a->key_drop, "Target musical key for Key Lock, Scale Filter, and Layer E tuning");
    g_signal_connect(a->key_drop, "notify::selected", G_CALLBACK(on_target_key_changed), a);

    a->key_auto_chk = gtk_check_button_new_with_label("Auto");
    gtk_widget_set_tooltip_text(a->key_auto_chk, "Auto-rotate Target Key every 90 s while playing (independent of Master Auto)");
    g_signal_connect(a->key_auto_chk, "toggled", G_CALLBACK(on_key_auto_toggled), a);
    gtk_box_append(GTK_BOX(key_grp), a->key_drop);
    gtk_box_append(GTK_BOX(key_grp), a->key_auto_chk);

    GtkWidget *mode_grp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    const char *modes[] = {"Natural Minor", "Major", "Dorian", "Lydian", "Phrygian", "Phrygian Dom", "Harmonic Minor", NULL};
    a->mode_drop = gtk_drop_down_new_from_strings(modes);
    gtk_widget_set_size_request(a->mode_drop, 132, -1);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mode_drop), PS_SCALE_MINOR);
    gtk_widget_set_tooltip_text(a->mode_drop, "Active musical scale/mode driving Pitch Drift, Scale Filter, and Layer E notes");
    g_signal_connect(a->mode_drop, "notify::selected", G_CALLBACK(on_scale_mode_changed), a);

    a->mode_auto_chk = gtk_check_button_new_with_label("Auto");
    gtk_widget_set_tooltip_text(a->mode_auto_chk, "Auto-rotate Scale Mode every 60 s while playing (independent of Master Auto)");
    g_signal_connect(a->mode_auto_chk, "toggled", G_CALLBACK(on_mode_auto_toggled), a);
    gtk_box_append(GTK_BOX(mode_grp), a->mode_drop);
    gtk_box_append(GTK_BOX(mode_grp), a->mode_auto_chk);

    a->ref_a_btn = gtk_menu_button_new();
    gtk_menu_button_set_label(GTK_MENU_BUTTON(a->ref_a_btn), "440 Hz");
    gtk_menu_button_set_always_show_arrow(GTK_MENU_BUTTON(a->ref_a_btn), FALSE);
    gtk_widget_add_css_class(a->ref_a_btn, "qs-ref-a");
    gtk_widget_set_size_request(a->ref_a_btn, 72, -1);
    gtk_widget_set_tooltip_text(a->ref_a_btn,
                                "Concert pitch reference A4 for Layer E voices, Scale Filter & key detection (saved per session)  ·  Right-click: 440 Hz");
    attach_rclick_off(a->ref_a_btn, G_CALLBACK(on_ref_a_rclick), a);

    GtkWidget *ref_pop = gtk_popover_new();
    GtkWidget *ref_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(ref_box, 6);
    gtk_widget_set_margin_bottom(ref_box, 6);
    gtk_widget_set_margin_start(ref_box, 8);
    gtk_widget_set_margin_end(ref_box, 8);

    GtkWidget *ref_hdr = gtk_label_new("Reference A (Hz)");
    gtk_widget_add_css_class(ref_hdr, "qs-title");
    gtk_widget_set_halign(ref_hdr, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(ref_box), ref_hdr);

    a->ref_a_spin = gtk_spin_button_new_with_range(415.0, 466.0, 0.1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(a->ref_a_spin), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->ref_a_spin), 440.0);
    g_signal_connect(a->ref_a_spin, "value-changed", G_CALLBACK(on_ref_a_changed), a);
    gtk_box_append(GTK_BOX(ref_box), a->ref_a_spin);

    GtkWidget *ref_prow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_set_homogeneous(GTK_BOX(ref_prow), TRUE);
    static const int REF_PRESETS[3] = {432, 440, 444};
    for (int i = 0; i < 3; i++) {
        char plbl[16];
        snprintf(plbl, sizeof(plbl), "%d", REF_PRESETS[i]);
        GtkWidget *pbtn = gtk_button_new_with_label(plbl);
        gtk_widget_add_css_class(pbtn, "qs-mini");
        g_object_set_data(G_OBJECT(pbtn), "qs-ref-hz", GINT_TO_POINTER(REF_PRESETS[i]));
        g_object_set_data(G_OBJECT(pbtn), "qs-ref-pop", ref_pop);
        g_signal_connect(pbtn, "clicked", G_CALLBACK(on_ref_a_preset_clicked), a);
        gtk_box_append(GTK_BOX(ref_prow), pbtn);
    }
    gtk_box_append(GTK_BOX(ref_box), ref_prow);
    gtk_popover_set_child(GTK_POPOVER(ref_pop), ref_box);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(a->ref_a_btn), ref_pop);

    a->time_label = gtk_label_new("00:00");
    gtk_widget_add_css_class(a->time_label, "qs-time-lbl");
    gtk_widget_set_size_request(a->time_label, 52, -1);
    gtk_label_set_xalign(GTK_LABEL(a->time_label), 1.0f);
    gtk_widget_set_margin_start(a->time_label, 0);
    gtk_widget_set_margin_end(a->time_label, 4);
    gtk_widget_set_tooltip_text(a->time_label, "Elapsed playback time (switches to live recording elapsed / total while recording)");
    a->last_time_sig = -1;

    a->meter_area = gtk_drawing_area_new();
    gtk_widget_set_hexpand(a->meter_area, TRUE);
    gtk_widget_set_size_request(a->meter_area, 76, 30);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(a->meter_area), on_meter_draw, a, NULL);

    gtk_box_append(GTK_BOX(trow), a->play_btn);
    gtk_box_append(GTK_BOX(trow), stop_btn);
    gtk_box_append(GTK_BOX(trow), a->rec_btn);
    gtk_box_append(GTK_BOX(trow), sess_nav);
    gtk_box_append(GTK_BOX(trow), key_grp);
    gtk_box_append(GTK_BOX(trow), mode_grp);
    gtk_box_append(GTK_BOX(trow), a->ref_a_btn);
    gtk_box_append(GTK_BOX(trow), a->time_label);
    gtk_box_append(GTK_BOX(trow), a->meter_area);
    gtk_box_append(GTK_BOX(root), trow);

    GtkWidget *deck_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(deck_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(deck_scroll), TRUE);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(deck_scroll), 240);
    gtk_widget_set_hexpand(deck_scroll, TRUE);
    gtk_widget_set_vexpand(deck_scroll, TRUE);

    GtkWidget *deck = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(deck_scroll), deck);
    gtk_box_append(GTK_BOX(root), deck_scroll);

    /* Section 1 & 2: Layer A (Base) + Layer B (Atmosphere) */
    GtkWidget *lrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_set_homogeneous(GTK_BOX(lrow), TRUE);
    gtk_box_append(GTK_BOX(lrow), build_layer_panel(a, PS_LAYER_A));
    gtk_box_append(GTK_BOX(lrow), build_layer_panel(a, PS_LAYER_B));
    gtk_box_append(GTK_BOX(deck), lrow);

    /* Section 3: Layer C — Atmospheric Beds (Unstretched) */
    GtkWidget *ccard = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(ccard, "qs-card");
    gtk_widget_add_css_class(ccard, "qs-sec-c");

    GtkWidget *cgrid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(cgrid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(cgrid), 6);

    GtkWidget *chdr = gtk_label_new("Layer C — Atmospheric Beds (Unstretched)");
    gtk_widget_add_css_class(chdr, "qs-title");
    gtk_widget_set_halign(chdr, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(cgrid), chdr, 0, 0, 3, 1);

    a->cymbal_bank_lbl = gtk_label_new("—");
    gtk_widget_set_size_request(a->cymbal_bank_lbl, 88, -1);
    gtk_widget_set_halign(a->cymbal_bank_lbl, GTK_ALIGN_START);
    gtk_widget_set_valign(a->cymbal_bank_lbl, GTK_ALIGN_CENTER);
    gtk_label_set_xalign(GTK_LABEL(a->cymbal_bank_lbl), 0.5f);
    gtk_widget_set_opacity(a->cymbal_bank_lbl, 0.45);
    gtk_widget_set_tooltip_text(a->cymbal_bank_lbl, "Active Rhythm bank and slot position (Dig = Digital 1–5, Ana = Analog 1–5)");
    gtk_grid_attach(GTK_GRID(cgrid), a->cymbal_bank_lbl, 3, 0, 1, 1);

    a->cymbal_bpm_lbl = gtk_label_new("— BPM");
    gtk_label_set_width_chars(GTK_LABEL(a->cymbal_bpm_lbl), 9);
    gtk_widget_set_halign(a->cymbal_bpm_lbl, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(a->cymbal_bpm_lbl, GTK_ALIGN_CENTER);
    gtk_widget_set_opacity(a->cymbal_bpm_lbl, 0.45);
    gtk_widget_set_tooltip_text(a->cymbal_bpm_lbl, "Active Rhythm tempo (·D1/·D2 = locked to Layer D loop; ½× / 2× = active synced ratio)");
    gtk_grid_attach(GTK_GRID(cgrid), a->cymbal_bpm_lbl, 4, 0, 1, 1);
    a->last_cym_bpm_sig = -1;
    a->cymbal_click_dir = 0;

    static const char *const BED_NAMES[4] = {"Rain", "Waves", "Creek", "Rhythm"};
    static const int BED_WIDTHS[4] = {68, 72, 72, 88};
    static const char *const BED_BTN_TIPS[4] = {
        "Click to cycle: Rain 1 (Drizzle) / Rain 2 (Roof) / Off  ·  Right-click: Off",
        "Click to cycle: Waves 1 (Surf) / Waves 2 (Deep Swell) / Off  ·  Right-click: Off",
        "Click to cycle: Creek 1 (Forest) / Creek 2 (Mountain Brook) / Off  ·  Right-click: Off",
        ("Click left half (Digital): Ride / Hi-Hat / Shaker / Groove / Pulse / Off  ·  Click right half (Analog): Tribal / Space / Jazz / Swing / Brushes / "
         "Off  ·  Right-click: Off")};
    static const char *const BED_SLIDER_TIPS[4] = {"Volume of the Rain atmospheric bed", "Volume of the Waves atmospheric bed",
                                                   "Volume of the Creek atmospheric bed", "Volume of the tempo-synced Rhythm bed"};
    GtkWidget **bed_btns[4] = {&a->rain_btn, &a->waves_btn, &a->creek_btn, &a->cymbal_btn};
    GtkWidget **bed_scs[4] = {&a->rain_sc, &a->waves_sc, &a->creek_sc, &a->cymbal_sc};
    _Atomic float *bed_lvls[4] = {&a->p->rain_level, &a->p->waves_level, &a->p->creek_level, &a->p->cymbal_level};

    for (int b = 0; b < 4; b++) {
        GtkWidget *btn = gtk_button_new_with_label(BED_NAMES[b]);
        gtk_widget_add_css_class(btn, "qs-toggle");
        gtk_widget_add_css_class(btn, "qs-grp-bed");
        gtk_widget_add_css_class(btn, "qs-cycle");
        gtk_widget_set_size_request(btn, BED_WIDTHS[b], -1);
        gtk_widget_set_tooltip_text(btn, BED_BTN_TIPS[b]);
        if (b == 3) {
            gtk_widget_add_css_class(btn, "qs-rhythm-split");
            GtkGesture *lclick = gtk_gesture_click_new();
            gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(lclick), GDK_BUTTON_PRIMARY);
            gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(lclick), GTK_PHASE_CAPTURE);
            g_signal_connect(lclick, "pressed", G_CALLBACK(on_cymbal_btn_pressed), a);
            gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(lclick));
        }
        g_signal_connect(btn, "clicked", G_CALLBACK(on_bed_clicked), a);
        attach_rclick_off(btn, G_CALLBACK(on_bed_rclick), a);
        *bed_btns[b] = btn;

        if (b < 3) {
            GtkWidget *bbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
            gtk_widget_set_hexpand(bbox, TRUE);
            gtk_widget_set_margin_end(bbox, 4);
            gtk_box_append(GTK_BOX(bbox), btn);
            *bed_scs[b] = add_bed_slider(bbox, bed_lvls[b], BED_SLIDER_TIPS[b]);
            gtk_grid_attach(GTK_GRID(cgrid), bbox, b, 1, 1, 1);
        } else {
            GtkWidget *rctrl = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
            gtk_box_append(GTK_BOX(rctrl), btn);

            a->cymbal_sync_btn = gtk_button_new_with_label("Auto");
            gtk_widget_add_css_class(a->cymbal_sync_btn, "qs-toggle");
            gtk_widget_add_css_class(a->cymbal_sync_btn, "qs-grp-bed");
            gtk_widget_add_css_class(a->cymbal_sync_btn, "qs-mini");
            gtk_widget_set_size_request(a->cymbal_sync_btn, 46, -1);
            gtk_widget_set_tooltip_text(a->cymbal_sync_btn,
                                        "Rhythm tempo sync: Auto (D1/D2 loops) / D1 / D2 / Free (own steady internal tempo, 5% < > nudge)  ·  "
                                        "Right-click: Auto");
            g_signal_connect(a->cymbal_sync_btn, "clicked", G_CALLBACK(on_cymbal_sync_clicked), a);
            attach_rclick_off(a->cymbal_sync_btn, G_CALLBACK(on_cymbal_sync_rclick), a);
            gtk_box_append(GTK_BOX(rctrl), a->cymbal_sync_btn);
            gtk_grid_attach(GTK_GRID(cgrid), rctrl, 3, 1, 1, 1);

            GtkWidget *nbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
            GtkWidget *ndec = gtk_button_new_with_label("<");
            gtk_widget_add_css_class(ndec, "qs-mini");
            gtk_widget_add_css_class(ndec, "qs-mini");
            gtk_widget_set_tooltip_text(ndec, "Nudge Rhythm tempo slower (-5%, or ½× when synced to Layer D)");
            g_signal_connect(ndec, "clicked", G_CALLBACK(on_cymbal_nudge_dec_clicked), a);

            a->cymbal_nudge_rst = gtk_button_new_with_label("|");
            gtk_widget_add_css_class(a->cymbal_nudge_rst, "qs-toggle");
            gtk_widget_add_css_class(a->cymbal_nudge_rst, "qs-grp-bed");
            gtk_widget_add_css_class(a->cymbal_nudge_rst, "qs-mini");
            gtk_widget_set_tooltip_text(a->cymbal_nudge_rst, "Reset Rhythm tempo nudge to default");
            g_signal_connect(a->cymbal_nudge_rst, "clicked", G_CALLBACK(on_cymbal_nudge_rst_clicked), a);

            GtkWidget *ninc = gtk_button_new_with_label(">");
            gtk_widget_add_css_class(ninc, "qs-mini");
            gtk_widget_set_tooltip_text(ninc, "Nudge Rhythm tempo faster (+5%, or 2× when synced to Layer D)");
            g_signal_connect(ninc, "clicked", G_CALLBACK(on_cymbal_nudge_inc_clicked), a);

            gtk_box_append(GTK_BOX(nbox), ndec);
            gtk_box_append(GTK_BOX(nbox), a->cymbal_nudge_rst);
            gtk_box_append(GTK_BOX(nbox), ninc);
            gtk_grid_attach(GTK_GRID(cgrid), nbox, 4, 1, 1, 1);

            GtkWidget *rbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
            gtk_widget_set_hexpand(rbox, TRUE);
            *bed_scs[b] = add_bed_slider(rbox, bed_lvls[b], BED_SLIDER_TIPS[b]);
            gtk_grid_attach(GTK_GRID(cgrid), rbox, 5, 1, 1, 1);
        }
    }

    gtk_box_append(GTK_BOX(ccard), cgrid);
    gtk_box_append(GTK_BOX(deck), ccard);

    GtkWidget *dcard = make_section_card("Layers D & E — Custom Samples (D1/D2) & Built-in Accents (E1–E4)", "qs-sec-d");
    GtkWidget *dgrid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(dgrid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(dgrid), 6);
    gtk_box_append(GTK_BOX(dcard), dgrid);

    const char *c_reps[] = {"1x", "2x", "3x", NULL};

    static const char *const MEL_LABELS[PS_MEL_VOICE_COUNT] = {"Bell", "Bowl", "Sparkle", "Thunder"};
    static const char *const MEL_TIPS[PS_MEL_VOICE_COUNT] = {
        "Click to cycle (low to high): Bell 1 (Temple) / Bell 2 (Bronze) / Bell 3 (Glass) / Off  ·  Right-click: Off",
        "Click to cycle (low to high): Bowl 1 (Deep Tibetan) / Bowl 2 (Singing) / Bowl 3 (Crystal) / Off  ·  Right-click: Off",
        "Click to cycle (low to high): Sparkle 1 (Twinkle) / Sparkle 2 (Dewdrops) / Sparkle 3 (Wind Chimes) / Off  ·  Right-click: Off",
        "Click to cycle: Thunder 1 (Distant) / Thunder 2 (Deep Sub) / Thunder 3 (Storm Crack) / Off  ·  Right-click: Off"};

    GtkWidget *mel_strips = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_set_homogeneous(GTK_BOX(mel_strips), TRUE);
    gtk_widget_set_hexpand(mel_strips, TRUE);
    GtkSizeGroup *de_right_sg = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        GtkWidget *strip = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
        gtk_widget_add_css_class(strip, "qs-subcard");

        GtkWidget *r1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        a->mel_en_btn[v] = gtk_button_new_with_label(MEL_LABELS[v]);
        gtk_widget_add_css_class(a->mel_en_btn[v], "qs-toggle");
        gtk_widget_add_css_class(a->mel_en_btn[v], "qs-cycle");
        gtk_widget_set_hexpand(a->mel_en_btn[v], TRUE);
        gtk_widget_set_tooltip_text(a->mel_en_btn[v], MEL_TIPS[v]);
        g_signal_connect(a->mel_en_btn[v], "clicked", G_CALLBACK(on_mel_en_clicked), a);
        attach_rclick_off(a->mel_en_btn[v], G_CALLBACK(on_mel_en_rclick), a);

        a->mel_test_btn[v] = gtk_button_new_with_label("♪ Test");
        gtk_widget_set_tooltip_text(a->mel_test_btn[v], "Trigger this voice immediately to calibrate level");
        g_signal_connect(a->mel_test_btn[v], "clicked", G_CALLBACK(on_mel_test_clicked), a);
        gtk_size_group_add_widget(de_right_sg, a->mel_test_btn[v]);

        gtk_box_append(GTK_BOX(r1), a->mel_en_btn[v]);
        gtk_box_append(GTK_BOX(r1), a->mel_test_btn[v]);
        gtk_box_append(GTK_BOX(strip), r1);

        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        a->mel_fx_btn[v] = gtk_button_new_with_label("FX");
        gtk_widget_add_css_class(a->mel_fx_btn[v], "qs-toggle");
        gtk_widget_add_css_class(a->mel_fx_btn[v], "qs-grp-fx");
        gtk_widget_add_css_class(a->mel_fx_btn[v], "qs-cycle");
        gtk_widget_add_css_class(a->mel_fx_btn[v], "qs-mini");
        gtk_widget_set_hexpand(a->mel_fx_btn[v], TRUE);
        gtk_widget_set_tooltip_text(a->mel_fx_btn[v],
                                    "Click to cycle: Off (dry) / Rev (Hall Reverb) / R+D (Hall Reverb + Ping-Pong Delay)  ·  Right-click: Off");
        g_signal_connect(a->mel_fx_btn[v], "clicked", G_CALLBACK(on_mel_fx_clicked), a);
        attach_rclick_off(a->mel_fx_btn[v], G_CALLBACK(on_mel_fx_rclick), a);
        set_mel_fx_mode(a, v, 1);

        a->mel_rep_drop[v] = gtk_drop_down_new_from_strings(c_reps);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mel_rep_drop[v]), 0);
        if (v == PS_MEL_VOICE_THUNDER) {
            gtk_widget_set_sensitive(a->mel_rep_drop[v], FALSE);
            gtk_widget_set_tooltip_text(a->mel_rep_drop[v], "Thunder plays a single rolling rumble per trigger");
        } else {
            gtk_widget_set_tooltip_text(a->mel_rep_drop[v], "Number of decaying strikes per trigger");
        }
        g_signal_connect(a->mel_rep_drop[v], "notify::selected", G_CALLBACK(on_mel_repeats_changed), a);
        gtk_size_group_add_widget(de_right_sg, a->mel_rep_drop[v]);

        gtk_box_append(GTK_BOX(r2), a->mel_fx_btn[v]);
        gtk_box_append(GTK_BOX(r2), a->mel_rep_drop[v]);
        gtk_box_append(GTK_BOX(strip), r2);

        GtkWidget *sgrid = gtk_grid_new();
        gtk_grid_set_row_spacing(GTK_GRID(sgrid), 4);
        gtk_grid_set_column_spacing(GTK_GRID(sgrid), 4);
        a->mel_lvl_sc[v] = add_mini_slider_row(sgrid, 0, "Lvl", 0.0, 1.0, 0.01, 0.45, "%.0f%%", 100.0f, &a->p->mel_voice[v].level,
                                               "Output volume for this Layer E voice");
        a->mel_spc_sc[v] = add_mini_slider_row(sgrid, 1, "Spc", 1.0, 60.0, 1.0, 22.0, "%.0f s", 1.0f, &a->p->mel_voice[v].spacing,
                                               "Average interval in seconds between automatic triggers");
        a->mel_spc_lbl[v] = GTK_WIDGET(g_object_get_data(G_OBJECT(a->mel_spc_sc[v]), "qs-val-label"));
        a->last_mel_spc_sig[v] = -1;
        gtk_box_append(GTK_BOX(strip), sgrid);

        gtk_box_append(GTK_BOX(mel_strips), strip);
    }

    gtk_grid_attach(GTK_GRID(dgrid), mel_strips, 0, 3, 7, 2);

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
        a->custom_load_btn[s] = gtk_button_new_with_label("Playlist");
        gtk_widget_set_tooltip_text(a->custom_load_btn[s], (s == 0) ? "Open Layer D1 Playlist Manager (add, reorder, remove & audition clips)"
                                                                    : "Open Layer D2 Playlist Manager (add, reorder, remove & audition clips)");
        g_signal_connect(a->custom_load_btn[s], "clicked", G_CALLBACK(on_custom_load_clicked), a);

        a->custom_prev_btn[s] = gtk_button_new_with_label("<");
        gtk_widget_set_tooltip_text(a->custom_prev_btn[s], (s == 0) ? "Previous sample in playlist or Bank D1" : "Previous sample in playlist or Bank D2");
        g_signal_connect(a->custom_prev_btn[s], "clicked", G_CALLBACK(on_custom_prev_clicked), a);

        a->custom_next_btn[s] = gtk_button_new_with_label(">");
        gtk_widget_set_tooltip_text(a->custom_next_btn[s], (s == 0) ? "Next sample in playlist or Bank D1" : "Next sample in playlist or Bank D2");
        g_signal_connect(a->custom_next_btn[s], "clicked", G_CALLBACK(on_custom_next_clicked), a);

        a->custom_file_label[s] = gtk_label_new("Empty");
        gtk_label_set_xalign(GTK_LABEL(a->custom_file_label[s]), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(a->custom_file_label[s]), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_hexpand(a->custom_file_label[s], TRUE);

        a->custom_test_btn[s] = gtk_button_new_with_label("♪ Test");
        gtk_widget_set_tooltip_text(a->custom_test_btn[s], "Trigger loaded custom sample immediately to calibrate level (Accent mode)");
        g_signal_connect(a->custom_test_btn[s], "clicked", G_CALLBACK(on_custom_test_clicked), a);
        gtk_size_group_add_widget(de_right_sg, a->custom_test_btn[s]);

        gtk_box_append(GTK_BOX(r1), a->custom_load_btn[s]);
        gtk_box_append(GTK_BOX(r1), a->custom_prev_btn[s]);
        gtk_box_append(GTK_BOX(r1), a->custom_next_btn[s]);
        gtk_box_append(GTK_BOX(r1), a->custom_file_label[s]);
        gtk_box_append(GTK_BOX(r1), a->custom_test_btn[s]);
        gtk_box_append(GTK_BOX(pane), r1);

        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        GtkWidget *d_btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
        gtk_box_set_homogeneous(GTK_BOX(d_btns), TRUE);
        gtk_widget_set_hexpand(d_btns, TRUE);

        a->custom_mute_btn[s] = gtk_toggle_button_new_with_label("Mute");
        gtk_widget_add_css_class(a->custom_mute_btn[s], "qs-toggle");
        gtk_widget_add_css_class(a->custom_mute_btn[s], "qs-mini");
        gtk_widget_set_tooltip_text(a->custom_mute_btn[s], "Mute this sample slot while keeping loop phase aligned  ·  Ctrl+Click: Solo");
        g_signal_connect(a->custom_mute_btn[s], "toggled", G_CALLBACK(on_custom_mute_toggled), a);
        attach_mute_solo(a, a->custom_mute_btn[s], 3 + s);

        a->custom_kl_btn[s] = gtk_button_new_with_label("Key");
        gtk_widget_add_css_class(a->custom_kl_btn[s], "qs-toggle");
        gtk_widget_add_css_class(a->custom_kl_btn[s], "qs-grp-key");
        gtk_widget_add_css_class(a->custom_kl_btn[s], "qs-cycle");
        gtk_widget_add_css_class(a->custom_kl_btn[s], "qs-mini");
        gtk_widget_set_tooltip_text(
            a->custom_kl_btn[s], "Click to cycle: Off / Key (follow Target Key) / Lead (pitched clips >= 3 s drive Target Key unshifted)  ·  Right-click: Off");
        g_signal_connect(a->custom_kl_btn[s], "clicked", G_CALLBACK(on_custom_keylock_clicked), a);
        attach_rclick_off(a->custom_kl_btn[s], G_CALLBACK(on_custom_keylock_rclick), a);
        set_custom_key_mode(a, s, 1);

        a->custom_fx_btn[s] = gtk_button_new_with_label("FX");
        gtk_widget_add_css_class(a->custom_fx_btn[s], "qs-toggle");
        gtk_widget_add_css_class(a->custom_fx_btn[s], "qs-grp-fx");
        gtk_widget_add_css_class(a->custom_fx_btn[s], "qs-cycle");
        gtk_widget_add_css_class(a->custom_fx_btn[s], "qs-mini");
        gtk_widget_set_tooltip_text(a->custom_fx_btn[s],
                                    "Click to cycle: Off (dry) / Rev (subtle Hall Reverb glue) / R+D (Hall Reverb + Ping-Pong Delay)  ·  Right-click: Off");
        g_signal_connect(a->custom_fx_btn[s], "clicked", G_CALLBACK(on_custom_fx_clicked), a);
        attach_rclick_off(a->custom_fx_btn[s], G_CALLBACK(on_custom_fx_rclick), a);
        set_custom_fx_mode(a, s, 1);

        a->custom_wide_btn[s] = gtk_toggle_button_new_with_label("Wide");
        gtk_widget_add_css_class(a->custom_wide_btn[s], "qs-toggle");
        gtk_widget_add_css_class(a->custom_wide_btn[s], "qs-grp-fx");
        gtk_widget_add_css_class(a->custom_wide_btn[s], "qs-mini");
        gtk_widget_set_tooltip_text(a->custom_wide_btn[s],
                                    "Mid-Side stereo expander (keeps bass mono below ~130 Hz while widening highs to leave a center pocket for guitar)");
        g_signal_connect(a->custom_wide_btn[s], "toggled", G_CALLBACK(on_custom_wide_toggled), a);

        a->custom_loop_btn[s] = gtk_button_new_with_label("Loop/Sync");
        gtk_widget_add_css_class(a->custom_loop_btn[s], "qs-toggle");
        gtk_widget_add_css_class(a->custom_loop_btn[s], "qs-grp-motion");
        gtk_widget_add_css_class(a->custom_loop_btn[s], "qs-cycle");
        gtk_widget_add_css_class(a->custom_loop_btn[s], "qs-mini");
        gtk_widget_set_tooltip_text(a->custom_loop_btn[s], "Click to cycle: Off (spaced One-Shot) / Loop (continuous crossfade) / Drift Sync (syncs One-Shot "
                                                           "triggers to Layer A/B Drift midpoint)  ·  Right-click: Off");
        g_signal_connect(a->custom_loop_btn[s], "clicked", G_CALLBACK(on_custom_loop_clicked), a);
        attach_rclick_off(a->custom_loop_btn[s], G_CALLBACK(on_custom_loop_rclick), a);
        set_custom_loop_mode(a, s, 0);

        a->custom_rep_drop[s] = gtk_drop_down_new_from_strings(c_reps);
        gtk_widget_add_css_class(a->custom_rep_drop[s], "qs-mini");
        gtk_drop_down_set_selected(GTK_DROP_DOWN(a->custom_rep_drop[s]), 0);
        gtk_widget_set_tooltip_text(a->custom_rep_drop[s], "Number of decaying plays per trigger (Accent mode)");
        g_signal_connect(a->custom_rep_drop[s], "notify::selected", G_CALLBACK(on_custom_repeats_changed), a);
        gtk_size_group_add_widget(de_right_sg, a->custom_rep_drop[s]);

        gtk_box_append(GTK_BOX(d_btns), a->custom_mute_btn[s]);
        gtk_box_append(GTK_BOX(d_btns), a->custom_kl_btn[s]);
        gtk_box_append(GTK_BOX(d_btns), a->custom_fx_btn[s]);
        gtk_box_append(GTK_BOX(d_btns), a->custom_wide_btn[s]);
        gtk_box_append(GTK_BOX(d_btns), a->custom_loop_btn[s]);
        gtk_box_append(GTK_BOX(r2), d_btns);
        gtk_box_append(GTK_BOX(r2), a->custom_rep_drop[s]);
        gtk_box_append(GTK_BOX(pane), r2);

        GtkWidget *cus_sl = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_box_set_homogeneous(GTK_BOX(cus_sl), TRUE);
        GtkWidget *cus_g1 = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(cus_g1), 4);
        a->custom_lvl_sc[s] = add_mini_slider_row(cus_g1, 0, "Lvl", 0.0, 1.0, 0.01, 0.50, "%.0f%%", 100.0f, &a->p->custom[s].level,
                                                  "Output volume for this custom sample slot");

        GtkWidget *cus_g2 = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(cus_g2), 4);
        a->custom_accent_spc[s] = 22.0;
        a->custom_swap_sec[s] = 60.0;
        a->custom_drift_len[s] = 61.0;
        a->custom_spc_title[s] = gtk_label_new("Spc");
        gtk_widget_set_size_request(a->custom_spc_title[s], 34, -1);
        gtk_widget_set_halign(a->custom_spc_title[s], GTK_ALIGN_START);
        gtk_grid_attach(GTK_GRID(cus_g2), a->custom_spc_title[s], 0, 0, 1, 1);

        GtkWidget *spc_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        a->custom_spacing_sc[s] = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 1.0, 60.0, 1.0);
        gtk_scale_set_draw_value(GTK_SCALE(a->custom_spacing_sc[s]), FALSE);
        gtk_range_set_value(GTK_RANGE(a->custom_spacing_sc[s]), 22.0);
        gtk_widget_set_hexpand(a->custom_spacing_sc[s], TRUE);
        g_signal_connect(a->custom_spacing_sc[s], "value-changed", G_CALLBACK(on_custom_timing_changed), a);

        a->custom_spacing_lbl[s] = gtk_label_new("22 s");
        gtk_widget_set_size_request(a->custom_spacing_lbl[s], 54, -1);
        gtk_widget_set_halign(a->custom_spacing_lbl[s], GTK_ALIGN_END);
        gtk_box_append(GTK_BOX(spc_box), a->custom_spacing_sc[s]);
        gtk_box_append(GTK_BOX(spc_box), a->custom_spacing_lbl[s]);
        gtk_grid_attach(GTK_GRID(cus_g2), spc_box, 1, 0, 1, 1);
        a->last_cust_spc_sig[s] = -1;
        a->last_cust_key_sig[s] = -1;
        sync_custom_timing_ui(a, s);

        gtk_box_append(GTK_BOX(cus_sl), cus_g1);
        gtk_box_append(GTK_BOX(cus_sl), cus_g2);
        gtk_box_append(GTK_BOX(pane), cus_sl);

        gtk_box_append(GTK_BOX(cus_panes), pane);
    }
    g_object_unref(de_right_sg);
    gtk_grid_attach(GTK_GRID(dgrid), cus_panes, 0, 0, 7, 2);

    GtkWidget *d_bot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_box_set_homogeneous(GTK_BOX(d_bot), TRUE);
    GtkWidget *dis_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(dis_grid), 10);
    a->dis_sc = add_slider_row(dis_grid, 0, "Dissolve Send", 0.0, 1.0, 0.01, 0.35, "%.0f%%", 100.0f, &a->p->layer_d_dissolve,
                               "Smears Layer E built-in accents into a long, heavily diffused ambient cloud bed so they melt away");
    GtkWidget *dtone_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(dtone_grid), 10);
    a->d_tone_sc = add_slider_row(dtone_grid, 0, "Warmth / Tone", 400.0, 14000.0, 100.0, 14000.0, "%.0f Hz", 1.0f, &a->p->layer_d_tone_hz,
                                  "Shared stereo low-pass warmth filter across all Layer D & E samples and voices (14000 Hz = open)");
    gtk_box_append(GTK_BOX(d_bot), dis_grid);
    gtk_box_append(GTK_BOX(d_bot), dtone_grid);
    gtk_grid_attach(GTK_GRID(dgrid), d_bot, 0, 5, 7, 1);
    gtk_box_append(GTK_BOX(deck), dcard);

    /* Blend & Post-Cloud Space Row */
    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_set_homogeneous(GTK_BOX(brow), FALSE);
    gtk_box_append(GTK_BOX(deck), brow);

    GtkWidget *mcard = make_section_card("Master Blend & Evolution", "qs-sec-mix");
    gtk_widget_add_css_class(mcard, "qs-brow-left");
    gtk_widget_set_hexpand(mcard, TRUE);
    GtkWidget *mgrid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(mgrid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(mgrid), 10);
    gtk_box_append(GTK_BOX(mcard), mgrid);

    int r = 0;
    GtkWidget *opt_lbl = gtk_label_new("Shaping");
    gtk_widget_set_halign(opt_lbl, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(mgrid), opt_lbl, 0, r, 1, 1);

    GtkWidget *opt_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    a->sieve_btn = gtk_toggle_button_new_with_label("Scale Filter");
    gtk_widget_add_css_class(a->sieve_btn, "qs-toggle");
    gtk_widget_add_css_class(a->sieve_btn, "qs-grp-key");
    gtk_widget_set_hexpand(a->sieve_btn, TRUE);
    gtk_widget_set_tooltip_text(a->sieve_btn, "Spectral filter that boosts in-scale notes and attenuates out-of-scale frequencies");
    g_signal_connect(a->sieve_btn, "toggled", G_CALLBACK(on_modal_sieve_toggled), a);

    a->rnd_btn = gtk_button_new_with_label("Randomize");
    gtk_widget_add_css_class(a->rnd_btn, "qs-toggle");
    gtk_widget_add_css_class(a->rnd_btn, "qs-grp-motion");
    gtk_widget_add_css_class(a->rnd_btn, "qs-cycle");
    gtk_widget_set_hexpand(a->rnd_btn, TRUE);
    gtk_widget_set_tooltip_text(
        a->rnd_btn, "Click to cycle: Off / Randomize (drift, swells, accent timing) / Rnd + List (+ shuffle Layer D playlists)  ·  Right-click: Off");
    g_signal_connect(a->rnd_btn, "clicked", G_CALLBACK(on_randomize_clicked), a);
    attach_rclick_off(a->rnd_btn, G_CALLBACK(on_randomize_rclick), a);

    gtk_box_append(GTK_BOX(opt_box), a->sieve_btn);
    gtk_box_append(GTK_BOX(opt_box), a->rnd_btn);
    gtk_grid_attach(GTK_GRID(mgrid), opt_box, 1, r++, 1, 1);

    a->brt_sc = add_slider_row(mgrid, r++, "Breathing", 0.0, 1.0, 0.01, 0.35, "%.0f%%", 100.0f, &a->p->breathe,
                               "Slow asynchronous volume ebb-and-flow between Layer A and Layer B");
    a->tlfo_sc = add_slider_row(mgrid, r++, "Tone LFO", 0.0, 1.0, 0.01, 0.30, "%.0f%%", 100.0f, &a->p->tone_lfo,
                                "Slowly sweeps Layer A and B Warmth cutoffs over ~30-40 s for living tonal motion");
    a->swl_sc = add_slider_row(mgrid, r++, "Layer B Swell", 0.0, 1.0, 0.01, 0.85, "%.0f%%", 100.0f, &a->p->swell_b,
                               "Pre-FX bloom and quiet pocket on Layer B so Reverb and Delay echoes drift clearly");
    a->drh_sc = add_slider_row(mgrid, r++, "Drift Hold", 10.0, 60.0, 1.0, 24.0, "%.0f s", 1.0f, &a->p->drift_hold_sec,
                               "Seconds to hold each harmonic pitch-drift interval before stepping to the next");
    a->vol_sc = add_slider_row(mgrid, r++, "Master Vol", 0.0, 2.0, 0.02, 1.0, "%.0f%%", 100.0f, &a->p->volume,
                               "Final master output volume (100% = unity; soft-limited above 100% to prevent clipping)");
    gtk_widget_add_css_class(a->vol_sc, "qs-center-mark");
    a->mood_sc = add_slider_row(mgrid, r++, "Mood Follow", 0.0, 1.0, 0.01, 0.35, "%.0f%%", 100.0f, &a->p->mood_follow,
                                "Modulates Layer A/B Warmth & Shimmer, Reverb/Delay Mix, and Space Tone based on live spectral brightness");
    gtk_box_append(GTK_BOX(brow), mcard);

    a->mood_cloud_area = gtk_drawing_area_new();
    gtk_widget_set_hexpand(a->mood_cloud_area, FALSE);
    gtk_widget_set_vexpand(a->mood_cloud_area, TRUE);
    gtk_widget_set_size_request(a->mood_cloud_area, 168, -1);
    gtk_widget_set_tooltip_text(a->mood_cloud_area,
                                "Live spectral mood (cool indigo = dark, warm amber/red = bright); color & swirl driven by Mood Follow, pulse by Layers D & E");
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(a->mood_cloud_area), on_mood_cloud_draw, a, NULL);
    a->vis_mood = 0.5f;
    g_signal_connect_swapped(a->mood_sc, "value-changed", G_CALLBACK(gtk_widget_queue_draw), a->mood_cloud_area);
    gtk_box_append(GTK_BOX(brow), a->mood_cloud_area);

    GtkWidget *fxcard = make_section_card("Post-Cloud Space (Reverb & Ambient Delay)", "qs-sec-mix");
    gtk_widget_add_css_class(fxcard, "qs-brow-right");
    gtk_widget_set_hexpand(fxcard, TRUE);
    GtkWidget *fxgrid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(fxgrid), 4);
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
    a->space_tone_sc = add_slider_row(fxgrid, fr++, "Space Tone", 0.0, 1.0, 0.01, 0.60, "%.0f%%", 100.0f, &a->p->space_tone,
                                      "Damping brightness of the Hall Reverb and Ping-Pong Delay tails (0% = dark, 100% = bright)");
    gtk_box_append(GTK_BOX(brow), fxcard);

    GtkSizeGroup *brow_sg = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
    gtk_size_group_add_widget(brow_sg, mcard);
    gtk_size_group_add_widget(brow_sg, fxcard);
    g_object_unref(brow_sg);

    GtkWidget *util_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(util_row, "qs-bar");

    a->bank_a_btn = gtk_button_new_with_label("Bank A");
    gtk_widget_set_size_request(a->bank_a_btn, 92, -1);
    g_signal_connect(a->bank_a_btn, "clicked", G_CALLBACK(on_bank_a_clicked), a);

    a->bank_b_btn = gtk_button_new_with_label("Bank B");
    gtk_widget_set_size_request(a->bank_b_btn, 92, -1);
    g_signal_connect(a->bank_b_btn, "clicked", G_CALLBACK(on_bank_b_clicked), a);

    a->bank_d_btn[0] = gtk_button_new_with_label("Bank D1");
    gtk_widget_set_size_request(a->bank_d_btn[0], 96, -1);
    g_signal_connect(a->bank_d_btn[0], "clicked", G_CALLBACK(on_bank_d1_clicked), a);

    a->bank_d_btn[1] = gtk_button_new_with_label("Bank D2");
    gtk_widget_set_size_request(a->bank_d_btn[1], 96, -1);
    g_signal_connect(a->bank_d_btn[1], "clicked", G_CALLBACK(on_bank_d2_clicked), a);

    a->roll_btn = gtk_button_new_with_label("↻ Roll");
    gtk_widget_set_tooltip_text(a->roll_btn, "Roll fresh samples from Banks A/B/D1/D2 with duration-aware Auto-Stretch");
    g_signal_connect(a->roll_btn, "clicked", G_CALLBACK(on_roll_clicked), a);

    a->auto_btn = gtk_toggle_button_new_with_label("Auto Roll");
    gtk_widget_add_css_class(a->auto_btn, "qs-toggle");
    gtk_widget_add_css_class(a->auto_btn, "qs-grp-motion");
    gtk_widget_set_tooltip_text(a->auto_btn, "Auto Roll: rotates Layer A & Layer B from Banks A/B with Auto-Stretch (does not alter Key/Mode/Layers D & E)");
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

    a->exp_btn = gtk_button_new_with_label("Export...");
    gtk_widget_add_css_class(a->exp_btn, "qs-export");
    gtk_widget_set_size_request(a->exp_btn, 94, -1);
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
    gtk_box_append(GTK_BOX(deck), util_row);

    /* Status & Session Row */
    GtkWidget *status_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(status_row, "qs-bar");
    gtk_widget_add_css_class(status_row, "qs-bar-ready");
    a->status_bar = status_row;
    a->status_label = gtk_label_new(NULL);
    if (a->client) {
        gtk_label_set_markup(GTK_LABEL(a->status_label), "<span weight='600'>QScapes Ready</span>");
    } else {
        set_status_err(a, "JACK Offline");
    }
    gtk_widget_add_css_class(a->status_label, "qs-status-lbl");
    gtk_widget_set_halign(a->status_label, GTK_ALIGN_START);
    gtk_widget_set_hexpand(a->status_label, TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(a->status_label), PANGO_ELLIPSIZE_END);

    a->new_sess_btn = gtk_button_new_with_label("↺ New");
    gtk_widget_set_tooltip_text(a->new_sess_btn, "Unload current session and reset all layers and controls to defaults (preserves Sample Banks)");
    g_signal_connect(a->new_sess_btn, "clicked", G_CALLBACK(on_new_session_clicked), a);

    a->load_sess_btn = gtk_button_new_with_label("Load Session");
    g_signal_connect(a->load_sess_btn, "clicked", G_CALLBACK(on_load_session_clicked), a);

    a->save_sess_btn = gtk_button_new_with_label("Save Session");
    g_signal_connect(a->save_sess_btn, "clicked", G_CALLBACK(on_save_session_clicked), a);

    GtkWidget *help_btn = gtk_button_new_with_label("? Help");
    gtk_widget_set_tooltip_text(help_btn, "Open Quick Guide & Help (F1)");
    g_signal_connect(help_btn, "clicked", G_CALLBACK(on_help_clicked), a);

    GtkWidget *settings_btn = gtk_button_new_with_label("Settings");
    gtk_widget_set_tooltip_text(settings_btn, "Folder Settings (Sessions, Recordings & Sample Banks)");
    g_signal_connect(settings_btn, "clicked", G_CALLBACK(on_settings_clicked), a);

    a->trash_btn = gtk_button_new_with_label("🗑");
    gtk_widget_set_size_request(a->trash_btn, 48, -1);
    g_signal_connect(a->trash_btn, "clicked", G_CALLBACK(on_trash_clicked), a);
    update_trash_btn(a);

    gtk_box_append(GTK_BOX(status_row), a->status_label);
    gtk_box_append(GTK_BOX(status_row), a->new_sess_btn);
    gtk_box_append(GTK_BOX(status_row), a->load_sess_btn);
    gtk_box_append(GTK_BOX(status_row), a->save_sess_btn);
    gtk_box_append(GTK_BOX(status_row), a->trash_btn);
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
    if (a->session_path[0] != '\0' || a->session_name[0] != '\0') {
        int restored = 0;
        if (a->session_path[0] != '\0' && g_file_test(a->session_path, G_FILE_TEST_IS_REGULAR)) {
            if (load_config_from_path(a, a->session_path, 1) == 0) {
                restored = 1;
                if (a->session_name[0] == '\0') {
                    const char *base = strrchr(a->session_path, '/');
                    g_strlcpy(a->session_name, base ? (base + 1) : a->session_path, sizeof(a->session_name));
                }
            }
        }
        if (!restored && a->session_name[0] != '\0') {
            char *sdir = get_sessions_dir(a);
            char *spath = g_build_filename(sdir, a->session_name, NULL);
            if (g_file_test(spath, G_FILE_TEST_IS_REGULAR) && load_config_from_path(a, spath, 1) == 0) {
                g_strlcpy(a->session_path, spath, sizeof(a->session_path));
                restored = 1;
            }
            g_free(spath);
            g_free(sdir);
        }
        if (!restored) {
            a->session_name[0] = '\0';
            a->session_path[0] = '\0';
        }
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
    update_window_title(a);
    update_test_buttons(a);
    mark_session_clean(a);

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
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        clear_custom_pool(a, s, 0);
    }
    cleanup_bundle_tmp_dir(a);
    cancel_custom_lead_commit(a);
    if (a->timer_id > 0) {
        g_source_remove(a->timer_id);
        a->timer_id = 0;
    }
    if (a->client) {
        if (atomic_load_explicit(&a->jack_lost, memory_order_acquire) == 0) {
            jack_deactivate(a->client);
        }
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
