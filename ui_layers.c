/**
 * @file ui_layers.c
 * @brief Layer A/B/C/D widget builders, callbacks, curated playlists,
 *        Cairo playhead/VU drawing, drag-and-drop, and Scene Morph for QScapes.
 */

#include "ui_internal.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *const BED_LABELS[4][PS_RHYTHM_TOTAL_COUNT + 1] = {{"Rain", "Rain 1", "Rain 2", "", "", "", "", "", "", "", ""},
                                                                     {"Waves", "Waves 1", "Waves 2", "", "", "", "", "", "", "", ""},
                                                                     {"Creek", "Creek 1", "Creek 2", "", "", "", "", "", "", "", ""},
                                                                     {"Rhythm", "Ride", "Hi-Hat", "Shaker", "Groove", "Pulse", "Tribal", "Space", "Jazz",
                                                                      "Swing", "Brushes"}};
static const char *const CYM_SYNC_LABELS[4] = {"Auto", "D1", "D2", "Free"};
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

static const char *const RND_LABELS[3] = {"Randomize", "Randomize", "Rnd + List"};

/** @brief Sets 3-state Randomize mode (0 = Off, 1 = Motion/FX only, 2 = Motion/FX + Playlists). */
void set_randomize_mode(LabApp *a, int mode) {
    if (!a || !a->p) {
        return;
    }
    mode = (mode < 0) ? 0 : ((mode > 2) ? 2 : mode);
    a->randomize_mode = mode;
    atomic_store_explicit(&a->p->randomize, mode, memory_order_relaxed);
    apply_cycle_btn(a->rnd_btn, RND_LABELS, mode);
    if (a->rnd_btn) {
        if (mode == 2) {
            gtk_widget_add_css_class(a->rnd_btn, "qs-motion-deep");
        } else {
            gtk_widget_remove_css_class(a->rnd_btn, "qs-motion-deep");
        }
    }
}

void on_randomize_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    set_randomize_mode(a, (a->randomize_mode + 1) % 3);
}

void on_randomize_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)g;
    (void)n;
    (void)x;
    (void)y;
    set_randomize_mode((LabApp *)data, 0);
}

static int find_bed_widget_idx(LabApp *a, GtkWidget *w) {
    if (w == a->rain_btn) {
        return 0;
    }
    if (w == a->waves_btn) {
        return 1;
    }
    if (w == a->creek_btn) {
        return 2;
    }
    if (w == a->cymbal_btn) {
        return 3;
    }
    return -1;
}

static int rhythm_eff_src(LabApp *a) {
    if (!a || !a->p || a->cymbal_sync_mode == 3) {
        return 0;
    }
    int src = atomic_load_explicit(&a->p->ui_cymbal_src, memory_order_relaxed);
    if (a->cymbal_sync_mode == 1 && src != 1) {
        return 0;
    }
    if (a->cymbal_sync_mode == 2 && src != 2) {
        return 0;
    }
    return src;
}

static double rhythm_ref_bpm(LabApp *a, int mode) {
    if (a->cymbal_sync_mode != 3) {
        double base = (double)atomic_load_explicit(&a->p->ui_cymbal_base_bpm, memory_order_relaxed);
        if (base > 0.0) {
            return (mode != 3 && base < 68.0) ? (base * 2.0) : base;
        }
    }
    return ui_rhythm_default_bpm(mode);
}

static void update_rhythm_rst_style(LabApp *a) {
    if (!a || !a->p || !a->cymbal_nudge_rst) {
        return;
    }
    int src = rhythm_eff_src(a);
    int lit = 0;
    if (src == 1 || src == 2) {
        double ref = rhythm_ref_bpm(a, (a->cymbal_mode > 0) ? a->cymbal_mode : 1);
        lit = ((a->cymbal_sync_ratio < 0 && ref * 0.5 >= 30.0) || (a->cymbal_sync_ratio > 0 && ref * 2.0 <= 240.0)) ? 1 : 0;
    } else {
        lit = (a->cymbal_nudge != 0) ? 1 : 0;
    }
    if (lit) {
        gtk_widget_add_css_class(a->cymbal_nudge_rst, "qs-active");
    } else {
        gtk_widget_remove_css_class(a->cymbal_nudge_rst, "qs-active");
    }
}

static void update_rhythm_status(LabApp *a) {
    if (!a || !a->p || a->cymbal_mode <= 0 || a->config_loading || !a->status_label || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    int mode = a->cymbal_mode;
    int src = rhythm_eff_src(a);
    double ref = rhythm_ref_bpm(a, mode);
    char msg[96];
    if (src == 1 || src == 2) {
        const char *slot = (src == 1) ? "D1" : "D2";
        int r = a->cymbal_sync_ratio;
        double bpm = ref;
        const char *rstr = "1×";
        if (r < 0 && ref * 0.5 >= 30.0) {
            bpm = ref * 0.5;
            rstr = "½×";
        } else if (r > 0 && ref * 2.0 <= 240.0) {
            bpm = ref * 2.0;
            rstr = "2×";
        }
        snprintf(msg, sizeof(msg), "%s  ·  %.0f BPM (%s synced to %s)", BED_LABELS[3][mode], bpm, rstr, slot);
    } else {
        int nudge = a->cymbal_nudge;
        double mult = pow(1.05, (double)nudge);
        double bpm = ref * mult;
        if (bpm < 30.0) {
            bpm = 30.0;
        } else if (bpm > 240.0) {
            bpm = 240.0;
        }
        if (nudge == 0) {
            const char *tag = (a->cymbal_sync_mode == 3) ? "free" : "ambient feel";
            snprintf(msg, sizeof(msg), "%s  ·  %.0f BPM (%s)", BED_LABELS[3][mode], bpm, tag);
        } else {
            long pct = lround((mult - 1.0) * 100.0);
            snprintf(msg, sizeof(msg), "%s  ·  %.0f BPM (%+ld%%)", BED_LABELS[3][mode], bpm, pct);
        }
    }
    set_status_kv(a, "Rhythm:", msg);
}

static void set_bed_mode(LabApp *a, int bed, int mode) {
    if (!a || !a->p || bed < 0 || bed > 3) {
        return;
    }
    int max_mode = (bed == 3) ? PS_RHYTHM_TOTAL_COUNT : 2;
    mode = (mode < 0) ? 0 : ((mode > max_mode) ? max_mode : mode);
    int *modes[4] = {&a->rain_mode, &a->waves_mode, &a->creek_mode, &a->cymbal_mode};
    _Atomic int *atoms[4] = {&a->p->rain_on, &a->p->waves_on, &a->p->creek_on, &a->p->cymbal_on};
    GtkWidget *btns[4] = {a->rain_btn, a->waves_btn, a->creek_btn, a->cymbal_btn};
    *modes[bed] = mode;
    atomic_store_explicit(atoms[bed], mode, memory_order_relaxed);
    apply_cycle_btn(btns[bed], BED_LABELS[bed], mode);

    if (bed == 3) {
        if (btns[3]) {
            if (mode >= 1 && mode <= PS_RHYTHM_DIGITAL_COUNT) {
                gtk_widget_add_css_class(btns[3], "qs-rhythm-dig");
                gtk_widget_remove_css_class(btns[3], "qs-rhythm-ana");
            } else if (mode > PS_RHYTHM_DIGITAL_COUNT) {
                gtk_widget_remove_css_class(btns[3], "qs-rhythm-dig");
                gtk_widget_add_css_class(btns[3], "qs-rhythm-ana");
            } else {
                gtk_widget_remove_css_class(btns[3], "qs-rhythm-dig");
                gtk_widget_remove_css_class(btns[3], "qs-rhythm-ana");
            }
        }
        if (a->cymbal_bank_lbl) {
            char btxt[20];
            if (mode >= 1 && mode <= PS_RHYTHM_DIGITAL_COUNT) {
                snprintf(btxt, sizeof(btxt), "Dig %d/%d", mode, PS_RHYTHM_DIGITAL_COUNT);
            } else if (mode > PS_RHYTHM_DIGITAL_COUNT) {
                snprintf(btxt, sizeof(btxt), "Ana %d/%d", mode - PS_RHYTHM_DIGITAL_COUNT, PS_RHYTHM_ANALOG_COUNT);
            } else {
                snprintf(btxt, sizeof(btxt), "—");
            }
            gtk_label_set_text(GTK_LABEL(a->cymbal_bank_lbl), btxt);
            gtk_widget_set_opacity(a->cymbal_bank_lbl, (mode > 0) ? 0.90 : 0.45);
        }
        if (mode > 0) {
            update_rhythm_status(a);
        }
    }
}

void set_rain_mode(LabApp *a, int mode) {
    set_bed_mode(a, 0, mode);
}

void set_waves_mode(LabApp *a, int mode) {
    set_bed_mode(a, 1, mode);
}

void set_creek_mode(LabApp *a, int mode) {
    set_bed_mode(a, 2, mode);
}

void set_cymbal_mode(LabApp *a, int mode) {
    set_bed_mode(a, 3, mode);
}

void set_cymbal_sync_mode(LabApp *a, int sync_mode) {
    if (!a || !a->p) {
        return;
    }
    sync_mode = (sync_mode < 0) ? 0 : ((sync_mode > 3) ? 3 : sync_mode);
    a->cymbal_sync_mode = sync_mode;
    atomic_store_explicit(&a->p->cymbal_sync_mode, sync_mode, memory_order_relaxed);
    if (a->cymbal_sync_btn) {
        gtk_button_set_label(GTK_BUTTON(a->cymbal_sync_btn), CYM_SYNC_LABELS[sync_mode]);
        if (sync_mode > 0) {
            gtk_widget_add_css_class(a->cymbal_sync_btn, "qs-active");
        } else {
            gtk_widget_remove_css_class(a->cymbal_sync_btn, "qs-active");
        }
    }
    update_rhythm_rst_style(a);
    if (!a->config_loading && a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        static const char *const SYNC_DESC[4] = {"Auto (locks to D1/D2 loops)", "D1 only (locks to Layer D1)", "D2 only (locks to Layer D2)",
                                                 "Free (own steady internal tempo — 5% < > nudge)"};
        set_status_kv(a, "Rhythm Sync:", SYNC_DESC[sync_mode]);
    }
}

void on_cymbal_sync_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (a) {
        set_cymbal_sync_mode(a, (a->cymbal_sync_mode + 1) % 4);
    }
}

void on_cymbal_sync_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)g;
    (void)n;
    (void)x;
    (void)y;
    set_cymbal_sync_mode((LabApp *)data, 0);
}

void set_cymbal_nudge(LabApp *a, int nudge) {
    if (!a || !a->p) {
        return;
    }
    nudge = (nudge < -16) ? -16 : ((nudge > 16) ? 16 : nudge);
    a->cymbal_nudge = nudge;
    atomic_store_explicit(&a->p->cymbal_nudge, nudge, memory_order_relaxed);
    update_rhythm_rst_style(a);
    update_rhythm_status(a);
}

void set_cymbal_sync_ratio(LabApp *a, int ratio) {
    if (!a || !a->p) {
        return;
    }
    ratio = (ratio < -1) ? -1 : ((ratio > 1) ? 1 : ratio);
    a->cymbal_sync_ratio = ratio;
    atomic_store_explicit(&a->p->cymbal_sync_ratio, ratio, memory_order_relaxed);
    update_rhythm_rst_style(a);
    update_rhythm_status(a);
}

void on_cymbal_nudge_dec_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (!a || !a->p) {
        return;
    }
    int can_status = (!a->config_loading && a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire));
    if (a->cymbal_mode <= 0) {
        if (can_status) {
            set_status_kv(a, "Rhythm:", "Off — click Rhythm left (Digital) or right (Analog) to enable");
        }
        return;
    }
    int src = rhythm_eff_src(a);
    double ref = rhythm_ref_bpm(a, a->cymbal_mode);
    if (src == 1 || src == 2) {
        const char *slot = (src == 1) ? "D1" : "D2";
        int cur_eff = (a->cymbal_sync_ratio < 0 && ref * 0.5 >= 30.0) ? -1 : ((a->cymbal_sync_ratio > 0 && ref * 2.0 <= 240.0) ? 1 : 0);
        if (cur_eff <= -1) {
            if (can_status) {
                char msg[96];
                snprintf(msg, sizeof(msg), "%s  ·  %.0f BPM (already at ½× min on %s)", BED_LABELS[3][a->cymbal_mode], ref * 0.5, slot);
                set_status_kv(a, "Rhythm:", msg);
            }
            return;
        }
        int target = (cur_eff > 0) ? 0 : -1;
        if (target < 0 && ref * 0.5 < 30.0) {
            if (can_status) {
                char msg[96];
                snprintf(msg, sizeof(msg), "%s  ·  %.0f BPM (½× below 30 BPM limit on %s)", BED_LABELS[3][a->cymbal_mode], ref, slot);
                set_status_kv(a, "Rhythm:", msg);
            }
            return;
        }
        set_cymbal_sync_ratio(a, target);
    } else {
        double cur_bpm = ref * pow(1.05, (double)a->cymbal_nudge);
        if (a->cymbal_nudge <= -16 || cur_bpm <= 30.5) {
            if (can_status) {
                char msg[96];
                snprintf(msg, sizeof(msg), "%s  ·  %.0f BPM (at 30 BPM min)", BED_LABELS[3][a->cymbal_mode], (cur_bpm < 30.0) ? 30.0 : cur_bpm);
                set_status_kv(a, "Rhythm:", msg);
            }
            return;
        }
        set_cymbal_nudge(a, a->cymbal_nudge - 1);
    }
}

void on_cymbal_nudge_rst_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (!a || !a->p) {
        return;
    }
    if (a->cymbal_mode <= 0) {
        set_cymbal_nudge(a, 0);
        set_cymbal_sync_ratio(a, 0);
        if (!a->config_loading && a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
            set_status_kv(a, "Rhythm:", "Tempo offsets reset");
        }
        return;
    }
    int src = rhythm_eff_src(a);
    if (src == 1 || src == 2) {
        set_cymbal_sync_ratio(a, 0);
    } else {
        set_cymbal_nudge(a, 0);
    }
}

void on_cymbal_nudge_inc_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (!a || !a->p) {
        return;
    }
    int can_status = (!a->config_loading && a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire));
    if (a->cymbal_mode <= 0) {
        if (can_status) {
            set_status_kv(a, "Rhythm:", "Off — click Rhythm left (Digital) or right (Analog) to enable");
        }
        return;
    }
    int src = rhythm_eff_src(a);
    double ref = rhythm_ref_bpm(a, a->cymbal_mode);
    if (src == 1 || src == 2) {
        const char *slot = (src == 1) ? "D1" : "D2";
        int cur_eff = (a->cymbal_sync_ratio < 0 && ref * 0.5 >= 30.0) ? -1 : ((a->cymbal_sync_ratio > 0 && ref * 2.0 <= 240.0) ? 1 : 0);
        if (cur_eff >= 1) {
            if (can_status) {
                char msg[96];
                snprintf(msg, sizeof(msg), "%s  ·  %.0f BPM (already at 2× max on %s)", BED_LABELS[3][a->cymbal_mode], ref * 2.0, slot);
                set_status_kv(a, "Rhythm:", msg);
            }
            return;
        }
        int target = (cur_eff < 0) ? 0 : 1;
        if (target > 0 && ref * 2.0 > 240.0) {
            if (can_status) {
                char msg[96];
                snprintf(msg, sizeof(msg), "%s  ·  %.0f BPM (2× exceeds 240 BPM limit on %s)", BED_LABELS[3][a->cymbal_mode], ref, slot);
                set_status_kv(a, "Rhythm:", msg);
            }
            return;
        }
        set_cymbal_sync_ratio(a, target);
    } else {
        double cur_bpm = ref * pow(1.05, (double)a->cymbal_nudge);
        if (a->cymbal_nudge >= 16 || cur_bpm >= 239.5) {
            if (can_status) {
                char msg[96];
                snprintf(msg, sizeof(msg), "%s  ·  %.0f BPM (at 240 BPM max)", BED_LABELS[3][a->cymbal_mode], (cur_bpm > 240.0) ? 240.0 : cur_bpm);
                set_status_kv(a, "Rhythm:", msg);
            }
            return;
        }
        set_cymbal_nudge(a, a->cymbal_nudge + 1);
    }
}

void on_cymbal_btn_pressed(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)n;
    (void)y;
    LabApp *a = (LabApp *)data;
    if (!a) {
        return;
    }
    GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
    int width = w ? gtk_widget_get_width(w) : 0;
    a->cymbal_click_dir = (width > 0 && x < (double)width * 0.5) ? -1 : 1;
}

void on_bed_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int bed = find_bed_widget_idx(a, GTK_WIDGET(btn));
    if (bed >= 0) {
        if (bed == 3) {
            int cur = a->cymbal_mode;
            int dir = a->cymbal_click_dir;
            a->cymbal_click_dir = 0;
            int next;
            if (dir < 0) {
                /* Left half: Digital bank (1..5 -> Off) */
                if (cur >= 1 && cur < PS_RHYTHM_DIGITAL_COUNT) {
                    next = cur + 1;
                } else if (cur == PS_RHYTHM_DIGITAL_COUNT) {
                    next = 0;
                } else {
                    next = 1;
                }
            } else if (dir > 0) {
                /* Right half: Analog bank (6..10 -> Off) */
                if (cur > PS_RHYTHM_DIGITAL_COUNT && cur < PS_RHYTHM_TOTAL_COUNT) {
                    next = cur + 1;
                } else if (cur == PS_RHYTHM_TOTAL_COUNT) {
                    next = 0;
                } else {
                    next = PS_RHYTHM_DIGITAL_COUNT + 1;
                }
            } else {
                next = (cur + 1) % (PS_RHYTHM_TOTAL_COUNT + 1);
            }
            set_bed_mode(a, 3, next);
            return;
        }
        int *modes[3] = {&a->rain_mode, &a->waves_mode, &a->creek_mode};
        set_bed_mode(a, bed, (*modes[bed] + 1) % 3);
    }
}

void on_bed_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)n;
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
    int bed = find_bed_widget_idx(a, w);
    if (bed >= 0) {
        set_bed_mode(a, bed, 0);
    }
}

/** @brief Attaches a right-click gesture to jump a multi-state button straight to Off. */
void attach_rclick_off(GtkWidget *btn, GCallback cb, gpointer data) {
    GtkGesture *rc = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rc), GDK_BUTTON_SECONDARY);
    g_signal_connect(rc, "pressed", cb, data);
    gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(rc));
}

/** @brief Updates Layer D2 & D3 Test button sensitivity based on loaded and Loop state. */
void update_test_buttons(LabApp *a) {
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
int find_cust_widget_idx(GtkWidget *const arr[PS_CUSTOM_SLOTS], GtkWidget *w) {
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

void set_mel_mode(LabApp *a, int v, int mode) {
    if (v < 0 || v >= PS_MEL_VOICE_COUNT) {
        return;
    }
    mode = (mode < 0) ? 0 : ((mode > 3) ? 3 : mode);
    a->mel_mode[v] = mode;
    atomic_store_explicit(&a->p->mel_voice[v].enabled, mode, memory_order_relaxed);
    apply_cycle_btn(a->mel_en_btn[v], MEL_VAR_LABELS[v], mode);
}

void on_mel_en_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int v = find_mel_widget_idx(a->mel_en_btn, GTK_WIDGET(btn));
    if (v >= 0) {
        set_mel_mode(a, v, (a->mel_mode[v] + 1) % 4);
    }
}

void on_mel_en_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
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

void on_mel_test_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int v = find_mel_widget_idx(a->mel_test_btn, GTK_WIDGET(btn));
    if (v >= 0) {
        atomic_store_explicit(&a->p->mel_voice[v].trig, 1, memory_order_relaxed);
    }
}

static const char *const MEL_FX_LABELS[3] = {"FX", "Rev", "R+D"};

/** @brief Sets Layer E 3-state FX routing (0 = Off, 1 = Reverb only, 2 = Reverb + Delay). */
void set_mel_fx_mode(LabApp *a, int v, int mode) {
    if (!a || !a->p || v < 0 || v >= PS_MEL_VOICE_COUNT) {
        return;
    }
    mode = (mode < 0) ? 0 : ((mode > 2) ? 2 : mode);
    a->mel_fx_mode[v] = mode;
    atomic_store_explicit(&a->p->mel_voice[v].fx, mode, memory_order_relaxed);
    apply_cycle_btn(a->mel_fx_btn[v], MEL_FX_LABELS, mode);
    if (a->mel_fx_btn[v]) {
        if (mode == 2) {
            gtk_widget_add_css_class(a->mel_fx_btn[v], "qs-fx-deep");
        } else {
            gtk_widget_remove_css_class(a->mel_fx_btn[v], "qs-fx-deep");
        }
    }
}

void on_mel_fx_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int v = find_mel_widget_idx(a->mel_fx_btn, GTK_WIDGET(btn));
    if (v >= 0) {
        set_mel_fx_mode(a, v, (a->mel_fx_mode[v] + 1) % 3);
    }
}

void on_mel_fx_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)n;
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
    int v = find_mel_widget_idx(a->mel_fx_btn, w);
    if (v >= 0) {
        set_mel_fx_mode(a, v, 0);
    }
}

void on_mel_repeats_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int v = find_mel_widget_idx(a->mel_rep_drop, GTK_WIDGET(obj));
    if (v >= 0) {
        int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
        atomic_store_explicit(&a->p->mel_voice[v].repeats, idx + 1, memory_order_relaxed);
    }
}

/** @brief Immediately triggers a Layer D2/D3 custom Accent strike to audition level and pitch. */
void on_custom_test_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_test_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        atomic_store_explicit(&a->p->custom[s].trig, 1, memory_order_relaxed);
    }
}

/** @brief Mutes/unmutes a Layer D1/D2 custom sample slot, pausing swaps while muted and re-syncing Lead key on unmute. */
void on_custom_mute_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_mute_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        int muted = gtk_toggle_button_get_active(btn) ? 1 : 0;
        atomic_store_explicit(&a->p->custom[s].mute, muted, memory_order_relaxed);
        if (muted) {
            a->custom_swap_phase[s] = 0;
            atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
        } else if (a->custom_key_mode[s] == 2) {
            apply_custom_key_lead(a, s);
        }
    }
}

/** @brief Sets exclusive Solo target (0=Off, 1=Layer A, 2=Layer B, 3=Layer D1, 4=Layer D2) and updates Mute button visuals. */
void set_solo_target(LabApp *a, int target) {
    if (!a || !a->p) {
        return;
    }
    if (target < 0 || target > 4) {
        target = 0;
    }
    a->solo_target = target;
    atomic_store_explicit(&a->p->solo_target, target, memory_order_relaxed);

    GtkWidget *btns[4] = {a->layer_ui[PS_LAYER_A].mute_btn, a->layer_ui[PS_LAYER_B].mute_btn, a->custom_mute_btn[0], a->custom_mute_btn[1]};
    for (int i = 0; i < 4; i++) {
        if (!btns[i]) {
            continue;
        }
        int is_solo = (target == (i + 1));
        gtk_button_set_label(GTK_BUTTON(btns[i]), is_solo ? "Solo" : "Mute");
        if (is_solo) {
            gtk_widget_add_css_class(btns[i], "qs-solo");
        } else {
            gtk_widget_remove_css_class(btns[i], "qs-solo");
        }
    }

    if (a->status_label && !a->config_loading && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        static const char *const NAMES[5] = {"Off", "Layer A", "Layer B", "Layer D1", "Layer D2"};
        if (target > 0) {
            char msg[96];
            snprintf(msg, sizeof(msg), "%s  (click Solo or Ctrl+Mute to exit)", NAMES[target]);
            set_status_kv(a, "Solo:", msg);
        } else {
            set_status_kv(a, "Solo:", "Off");
        }
    }
}

/** @brief Capture-phase event filter turning Ctrl+Click on Mute (or plain click while Solo) into exclusive Solo without toggling Mute. */
static gboolean on_mute_solo_event(GtkEventControllerLegacy *ctrl, GdkEvent *event, gpointer data) {
    if (gdk_event_get_event_type(event) != GDK_BUTTON_PRESS) {
        return FALSE;
    }
    if (gdk_button_event_get_button(event) != GDK_BUTTON_PRIMARY) {
        return FALSE;
    }
    LabApp *a = (LabApp *)data;
    int target = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(ctrl), "qs-solo-target"));
    GdkModifierType mods = gdk_event_get_modifier_state(event);
    if ((mods & GDK_CONTROL_MASK) != 0) {
        set_solo_target(a, (a->solo_target == target) ? 0 : target);
        return TRUE;
    }
    if (a->solo_target == target) {
        set_solo_target(a, 0);
        return TRUE;
    }
    return FALSE;
}

/** @brief Attaches Ctrl+Click Solo behavior to a Layer A/B/D1/D2 Mute toggle button. */
void attach_mute_solo(LabApp *a, GtkWidget *btn, int target) {
    if (!a || !btn) {
        return;
    }
    GtkEventController *ev = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(ev, GTK_PHASE_CAPTURE);
    g_object_set_data(G_OBJECT(ev), "qs-solo-target", GINT_TO_POINTER(target));
    g_signal_connect(ev, "event", G_CALLBACK(on_mute_solo_event), a);
    gtk_widget_add_controller(btn, ev);
}

/** @brief Switches the Layer D right-hand slider between Accent Spc (1-60 s), Loop Swap (1-240 s / Hold), and Drift Len (4-60 s / Full). */
void sync_custom_timing_ui(LabApp *a, int s) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !a->custom_spacing_sc[s]) {
        return;
    }
    int is_loop = atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed) ? 1 : 0;
    int is_drift = (!is_loop && atomic_load_explicit(&a->p->custom[s].on_drift, memory_order_relaxed)) ? 1 : 0;

    a->custom_spc_sync[s] = 1;
    if (is_loop) {
        if (a->custom_spc_title[s]) {
            gtk_label_set_text(GTK_LABEL(a->custom_spc_title[s]), "Swap");
            gtk_widget_set_tooltip_text(a->custom_spc_title[s], "Seconds between automatic playlist swaps in Loop mode (1–240 s; max = Hold)");
        }
        gtk_range_set_range(GTK_RANGE(a->custom_spacing_sc[s]), 1.0, 241.0);
        gtk_range_set_increments(GTK_RANGE(a->custom_spacing_sc[s]), 1.0, 10.0);
        double sv = (a->custom_swap_sec[s] >= 1.0 && a->custom_swap_sec[s] <= 241.0) ? a->custom_swap_sec[s] : 60.0;
        gtk_range_set_value(GTK_RANGE(a->custom_spacing_sc[s]), sv);
        gtk_widget_set_sensitive(a->custom_spacing_sc[s], TRUE);
        gtk_widget_set_tooltip_text(a->custom_spacing_sc[s], "Seconds between automatic playlist swaps in Loop mode (1–240 s; max = Hold)");
    } else if (is_drift) {
        int ab_drift = ui_any_ab_drift(a);
        if (a->custom_spc_title[s]) {
            gtk_label_set_text(GTK_LABEL(a->custom_spc_title[s]), "Len");
            gtk_widget_set_tooltip_text(a->custom_spc_title[s],
                                        "Maximum playback length per Drift Sync trigger (4–60 s; max = Full clip; requires Drift on Layer A or B)");
        }
        gtk_range_set_range(GTK_RANGE(a->custom_spacing_sc[s]), 4.0, 61.0);
        gtk_range_set_increments(GTK_RANGE(a->custom_spacing_sc[s]), 1.0, 5.0);
        double dl = (a->custom_drift_len[s] >= 4.0 && a->custom_drift_len[s] <= 61.0) ? a->custom_drift_len[s] : 61.0;
        gtk_range_set_value(GTK_RANGE(a->custom_spacing_sc[s]), dl);
        gtk_widget_set_sensitive(a->custom_spacing_sc[s], ab_drift ? TRUE : FALSE);
        gtk_widget_set_tooltip_text(a->custom_spacing_sc[s],
                                    "Maximum playback length per Drift Sync trigger (4–60 s; max = Full clip; requires Drift on Layer A or B)");
    } else {
        if (a->custom_spc_title[s]) {
            gtk_label_set_text(GTK_LABEL(a->custom_spc_title[s]), "Spc");
            gtk_widget_set_tooltip_text(a->custom_spc_title[s], "Average interval in seconds between automatic Accent triggers (1–60 s)");
        }
        gtk_range_set_range(GTK_RANGE(a->custom_spacing_sc[s]), 1.0, 60.0);
        gtk_range_set_increments(GTK_RANGE(a->custom_spacing_sc[s]), 1.0, 5.0);
        double av = (a->custom_accent_spc[s] >= 1.0 && a->custom_accent_spc[s] <= 60.0) ? a->custom_accent_spc[s] : 22.0;
        gtk_range_set_value(GTK_RANGE(a->custom_spacing_sc[s]), av);
        gtk_widget_set_sensitive(a->custom_spacing_sc[s], TRUE);
        gtk_widget_set_tooltip_text(a->custom_spacing_sc[s], "Average interval in seconds between automatic Accent triggers (1–60 s)");
    }
    a->custom_spc_sync[s] = 0;
    a->last_cust_spc_sig[s] = -1;
}

/** @brief Handles changes to the tri-mode Layer D timing slider (Accent Spc / Loop Swap / Drift Len). */
void on_custom_timing_changed(GtkRange *range, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_spacing_sc, GTK_WIDGET(range));
    if (s < 0 || a->custom_spc_sync[s]) {
        return;
    }
    double v = gtk_range_get_value(range);
    if (atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed)) {
        a->custom_swap_sec[s] = (v < 1.0) ? 1.0 : ((v > 241.0) ? 241.0 : v);
        if (a->custom_swap_sec[s] > 240.0) {
            a->custom_swap_phase[s] = 0;
            atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
        }
    } else if (atomic_load_explicit(&a->p->custom[s].on_drift, memory_order_relaxed)) {
        a->custom_drift_len[s] = (v < 4.0) ? 4.0 : ((v > 61.0) ? 61.0 : v);
        atomic_store_explicit(&a->p->custom[s].drift_len, (float)a->custom_drift_len[s], memory_order_relaxed);
    } else {
        a->custom_accent_spc[s] = (v < 1.0) ? 1.0 : ((v > 60.0) ? 60.0 : v);
        atomic_store_explicit(&a->p->custom[s].spacing, (float)a->custom_accent_spc[s], memory_order_relaxed);
    }
    a->last_cust_spc_sig[s] = -1;
}

static const char *const CUST_LOOP_LABELS[3] = {"Loop/Sync", "Loop", "Drift Sync"};

/** @brief Sets Layer D1/D2 3-state playback mode (0 = Spaced Accent, 1 = Loop, 2 = Drift Sync One-Shot). */
void set_custom_loop_mode(LabApp *a, int s, int mode) {
    if (!a || !a->p || s < 0 || s >= PS_CUSTOM_SLOTS) {
        return;
    }
    mode = (mode < 0) ? 0 : ((mode > 2) ? 2 : mode);
    a->custom_loop_mode[s] = mode;
    int is_loop = (mode == 1) ? 1 : 0;
    int on_drift = (mode == 2) ? 1 : 0;
    atomic_store_explicit(&a->p->custom[s].loop, is_loop, memory_order_relaxed);
    atomic_store_explicit(&a->p->custom[s].on_drift, on_drift, memory_order_relaxed);
    apply_cycle_btn(a->custom_loop_btn[s], CUST_LOOP_LABELS, mode);
    if (a->custom_loop_btn[s]) {
        if (mode == 2) {
            gtk_widget_add_css_class(a->custom_loop_btn[s], "qs-drift-edge");
        } else {
            gtk_widget_remove_css_class(a->custom_loop_btn[s], "qs-drift-edge");
        }
    }
    a->custom_swap_phase[s] = 0;
    atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
    if (a->custom_rep_drop[s]) {
        gtk_widget_set_sensitive(a->custom_rep_drop[s], !is_loop);
    }
    sync_custom_timing_ui(a, s);
    update_test_buttons(a);
    a->last_cust_spc_sig[s] = -1;
    if (on_drift && !a->config_loading && a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        if (!ui_any_ab_drift(a)) {
            set_status_kv(a, (s == 0) ? "Layer D1 Drift Sync:" : "Layer D2 Drift Sync:", "Enable Drift on Layer A or B to trigger");
        }
    }
}

void on_custom_loop_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_loop_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        set_custom_loop_mode(a, s, (a->custom_loop_mode[s] + 1) % 3);
    }
}

void on_custom_loop_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)n;
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
    int s = find_cust_widget_idx(a->custom_loop_btn, w);
    if (s >= 0) {
        set_custom_loop_mode(a, s, 0);
    }
}

/** @brief Applies Lead-mode key rules for slot s: pitched clips >= 3 s drive Target Key unshifted (without hijacking while muted); shorter clips follow
 * silently. */
void apply_custom_key_lead(LabApp *a, int s) {
    if (!a || !a->p || s < 0 || s >= PS_CUSTOM_SLOTS || a->custom_key_mode[s] != 2) {
        return;
    }
    int muted = atomic_load_explicit(&a->p->custom[s].mute, memory_order_relaxed) ? 1 : 0;
    int loaded = atomic_load_explicit(&a->p->custom[s].loaded, memory_order_acquire);
    if (!loaded) {
        atomic_store_explicit(&a->p->custom[s].key_lock, 0, memory_order_relaxed);
        return;
    }
    int det_pc = atomic_load_explicit(&a->p->custom[s].detected_pc, memory_order_relaxed);
    double dur = ps_engine_custom_duration(a->eng, s);
    if (det_pc >= 0 && dur >= 3.0) {
        atomic_store_explicit(&a->p->custom[s].key_lock, 0, memory_order_relaxed);
        if (!muted && a->key_drop && (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(a->key_drop)) != det_pc) {
            a->key_lead_sync = 1;
            gtk_drop_down_set_selected(GTK_DROP_DOWN(a->key_drop), (guint)det_pc);
            a->key_lead_sync = 0;
        }
    } else if (det_pc >= 0) {
        atomic_store_explicit(&a->p->custom[s].key_lock, 1, memory_order_relaxed);
    } else {
        atomic_store_explicit(&a->p->custom[s].key_lock, 0, memory_order_relaxed);
    }
}

/** @brief Cancels any pending deferred Lead handoff timer. */
void cancel_custom_lead_commit(LabApp *a) {
    if (!a) {
        return;
    }
    if (a->lead_commit_timer_id > 0) {
        g_source_remove(a->lead_commit_timer_id);
        a->lead_commit_timer_id = 0;
    }
    a->lead_commit_slot = -1;
}

static void commit_custom_key_lead(LabApp *a, int s) {
    if (!a || !a->p || s < 0 || s >= PS_CUSTOM_SLOTS || a->custom_key_mode[s] != 2) {
        return;
    }
    int other = 1 - s;
    if (a->custom_key_mode[other] == 2) {
        set_custom_key_mode(a, other, 0);
    }
    if (a->key_auto_chk && gtk_check_button_get_active(GTK_CHECK_BUTTON(a->key_auto_chk))) {
        a->key_lead_sync = 1;
        gtk_check_button_set_active(GTK_CHECK_BUTTON(a->key_auto_chk), FALSE);
        a->key_lead_sync = 0;
    }
    apply_custom_key_lead(a, s);
}

static gboolean on_custom_lead_commit_timeout(gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = a->lead_commit_slot;
    a->lead_commit_timer_id = 0;
    a->lead_commit_slot = -1;
    commit_custom_key_lead(a, s);
    return G_SOURCE_REMOVE;
}

/** @brief Sets Layer D1/D2 3-state Key mode (0 = Off, 1 = Key Follow, 2 = Lead Target Key).
 *         Interactive clicks to Lead defer exclusive handoff for 2 s so cycling past Lead preserves the other slot's Lead. */
void set_custom_key_mode(LabApp *a, int s, int mode) {
    if (!a || !a->p || s < 0 || s >= PS_CUSTOM_SLOTS) {
        return;
    }
    mode = (mode < 0) ? 0 : ((mode > 2) ? 2 : mode);
    a->custom_key_mode[s] = mode;

    if (mode != 2 && a->lead_commit_timer_id > 0 && a->lead_commit_slot == s) {
        cancel_custom_lead_commit(a);
    }

    GtkWidget *btn = a->custom_kl_btn[s];
    if (btn) {
        gtk_button_set_label(GTK_BUTTON(btn), (mode == 2) ? "Lead" : "Key");
        if (mode == 1) {
            gtk_widget_add_css_class(btn, "qs-active");
            gtk_widget_remove_css_class(btn, "qs-lead");
        } else if (mode == 2) {
            gtk_widget_remove_css_class(btn, "qs-active");
            gtk_widget_add_css_class(btn, "qs-lead");
        } else {
            gtk_widget_remove_css_class(btn, "qs-active");
            gtk_widget_remove_css_class(btn, "qs-lead");
        }
    }

    if (mode == 2) {
        cancel_custom_lead_commit(a);
        if (a->config_loading) {
            commit_custom_key_lead(a, s);
        } else {
            a->lead_commit_slot = s;
            a->lead_commit_timer_id = g_timeout_add(2000, on_custom_lead_commit_timeout, a);
        }
    } else {
        atomic_store_explicit(&a->p->custom[s].key_lock, (mode == 1) ? 1 : 0, memory_order_relaxed);
    }
}

/** @brief Loads a custom sample into slot s with Lead-mode pitch handling and post-load key sync. */
int ui_load_custom_slot(LabApp *a, int s, const char *path, char *out_info, size_t info_sz) {
    if (!a || !a->eng || !a->p || s < 0 || s >= PS_CUSTOM_SLOTS) {
        return -1;
    }
    int is_lead = (a->custom_key_mode[s] == 2) ? 1 : 0;
    int rc = ps_engine_load_custom(a->eng, s, path, is_lead, out_info, info_sz);
    if (rc == 0 && is_lead) {
        apply_custom_key_lead(a, s);
    }
    return rc;
}

void on_custom_keylock_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_kl_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        set_custom_key_mode(a, s, (a->custom_key_mode[s] + 1) % 3);
    }
}

void on_custom_keylock_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)n;
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
    int s = find_cust_widget_idx(a->custom_kl_btn, w);
    if (s >= 0) {
        set_custom_key_mode(a, s, 0);
    }
}

static const char *const CUST_FX_LABELS[3] = {"FX", "Rev", "R+D"};

/** @brief Sets Layer D1/D2 3-state FX routing (0 = Off, 1 = Reverb glue, 2 = Reverb + Delay). */
void set_custom_fx_mode(LabApp *a, int s, int mode) {
    if (!a || !a->p || s < 0 || s >= PS_CUSTOM_SLOTS) {
        return;
    }
    mode = (mode < 0) ? 0 : ((mode > 2) ? 2 : mode);
    a->custom_fx_mode[s] = mode;
    atomic_store_explicit(&a->p->custom[s].fx, mode, memory_order_relaxed);
    apply_cycle_btn(a->custom_fx_btn[s], CUST_FX_LABELS, mode);
    if (a->custom_fx_btn[s]) {
        if (mode == 2) {
            gtk_widget_add_css_class(a->custom_fx_btn[s], "qs-fx-deep");
        } else {
            gtk_widget_remove_css_class(a->custom_fx_btn[s], "qs-fx-deep");
        }
    }
}

void on_custom_fx_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_fx_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        set_custom_fx_mode(a, s, (a->custom_fx_mode[s] + 1) % 3);
    }
}

void on_custom_fx_rclick(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)n;
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
    int s = find_cust_widget_idx(a->custom_fx_btn, w);
    if (s >= 0) {
        set_custom_fx_mode(a, s, 0);
    }
}

/** @brief Toggles the Mid-Side stereo expander (Wide) on a Layer D1/D2 slot. */
void on_custom_wide_toggled(GtkToggleButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_wide_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        atomic_store_explicit(&a->p->custom[s].wide, gtk_toggle_button_get_active(btn) ? 1 : 0, memory_order_relaxed);
    }
}

void on_custom_repeats_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_rep_drop, GTK_WIDGET(obj));
    if (s >= 0) {
        int idx = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
        atomic_store_explicit(&a->p->custom[s].repeats, idx + 1, memory_order_relaxed);
    }
}

/** @brief Returns 1 if path is currently a member of Layer D slot s's curated playlist. */
int path_in_custom_pool(LabApp *a, int s, const char *path) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !a->custom_pool[s] || !path || path[0] == '\0') {
        return 0;
    }
    for (guint i = 0; i < a->custom_pool[s]->len; i++) {
        if (strcmp((const char *)g_ptr_array_index(a->custom_pool[s], i), path) == 0) {
            return 1;
        }
    }
    return 0;
}

/** @brief Clears Layer D slot s's curated playlist, optionally rescuing non-active bundled clips to Trash. */
void clear_custom_pool(LabApp *a, int s, int rescue_bundled) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS) {
        return;
    }
    if (a->custom_pool[s]) {
        if (rescue_bundled) {
            const char *tag = (s == 0) ? "D1" : "D2";
            for (guint i = 0; i < a->custom_pool[s]->len; i++) {
                const char *p = (const char *)g_ptr_array_index(a->custom_pool[s], i);
                if (p && strcmp(p, a->custom_path[s]) != 0) {
                    trash_rescue_file(a, p, tag);
                }
            }
        }
        g_ptr_array_unref(a->custom_pool[s]);
        a->custom_pool[s] = NULL;
    }
    a->custom_pool_idx[s] = 0;
}

/** @brief Refreshes a Layer D slot's filename label (with [idx/N] prefix, live key readout, and full playlist tooltip when pooled). */
void update_custom_file_label(LabApp *a, int s) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !a->custom_file_label[s]) {
        return;
    }
    const char *raw = (a->custom_info_raw[s][0] != '\0') ? a->custom_info_raw[s] : "Empty";
    char ksuf[40] = "";
    if (a->p && a->custom_info_raw[s][0] != '\0' && atomic_load_explicit(&a->p->custom[s].loaded, memory_order_relaxed)) {
        int det_pc = atomic_load_explicit(&a->p->custom[s].detected_pc, memory_order_relaxed);
        int klock = atomic_load_explicit(&a->p->custom[s].key_lock, memory_order_relaxed) ? 1 : 0;
        int tgt = atomic_load_explicit(&a->p->target_key, memory_order_relaxed) % 12;
        if (tgt < 0) {
            tgt += 12;
        }
        if (det_pc < 0) {
            snprintf(ksuf, sizeof(ksuf), " · Atonal");
        } else {
            int ks = 0;
            if (klock) {
                ks = tgt - det_pc;
                while (ks > 5) {
                    ks -= 12;
                }
                while (ks < -6) {
                    ks += 12;
                }
            }
            if (ks != 0) {
                snprintf(ksuf, sizeof(ksuf), " · %s → %s (%+d)", ps_note_name(det_pc), ps_note_name(tgt), ks);
            } else {
                snprintf(ksuf, sizeof(ksuf), " · Key: %s", ps_note_name(det_pc));
            }
        }
    }

    if (!a->custom_pool[s] || a->custom_pool[s]->len == 0) {
        char lbl[320];
        snprintf(lbl, sizeof(lbl), "%s%s", raw, ksuf);
        gtk_label_set_text(GTK_LABEL(a->custom_file_label[s]), lbl);
        gtk_widget_set_tooltip_text(a->custom_file_label[s], (a->custom_path[s][0] != '\0') ? a->custom_path[s] : NULL);
        refresh_playlist_dialog(a, s);
        return;
    }

    int idx = a->custom_pool_idx[s];
    if (idx < 0 || (guint)idx >= a->custom_pool[s]->len) {
        idx = 0;
        for (guint i = 0; i < a->custom_pool[s]->len; i++) {
            if (strcmp((const char *)g_ptr_array_index(a->custom_pool[s], i), a->custom_path[s]) == 0) {
                idx = (int)i;
                break;
            }
        }
        a->custom_pool_idx[s] = idx;
    }

    char lbl[360];
    snprintf(lbl, sizeof(lbl), "[%d/%u] %s%s", idx + 1, a->custom_pool[s]->len, raw, ksuf);
    gtk_label_set_text(GTK_LABEL(a->custom_file_label[s]), lbl);

    GString *tip = g_string_new(NULL);
    g_string_append_printf(tip, "Curated Playlist (%u clips):", a->custom_pool[s]->len);
    for (guint i = 0; i < a->custom_pool[s]->len; i++) {
        const char *p = (const char *)g_ptr_array_index(a->custom_pool[s], i);
        const char *base = strrchr(p, '/');
        base = base ? (base + 1) : p;
        g_string_append_printf(tip, "\n%s %s", ((int)i == idx) ? "▶" : "•", base);
    }
    gtk_widget_set_tooltip_text(a->custom_file_label[s], tip->str);
    g_string_free(tip, TRUE);
    refresh_playlist_dialog(a, s);
}

/** @brief Verifies playlist files on disk, auto-healing moved files via Bank D1/D2 and pruning missing ones. */
int heal_custom_pool(LabApp *a, int s) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !a->custom_pool[s]) {
        return 0;
    }
    int removed = 0;
    int healed = 0;
    for (guint i = 0; i < a->custom_pool[s]->len;) {
        const char *p = (const char *)g_ptr_array_index(a->custom_pool[s], i);
        if (p && g_file_test(p, G_FILE_TEST_IS_REGULAR)) {
            i++;
            continue;
        }
        char resolved[PS_PATH_MAX];
        if (resolve_session_audio_path(NULL, p, a->bank_dir_d[s], resolved, sizeof(resolved))) {
            g_free(a->custom_pool[s]->pdata[i]);
            a->custom_pool[s]->pdata[i] = g_strdup(resolved);
            healed++;
            i++;
        } else {
            g_ptr_array_remove_index(a->custom_pool[s], i);
            removed++;
        }
    }

    if (a->custom_pool[s]->len == 0) {
        clear_custom_pool(a, s, 0);
        set_status_err(a, (s == 0) ? "Layer D1 playlist files not found — switched back to Bank D1"
                                   : "Layer D2 playlist files not found — switched back to Bank D2");
        update_custom_file_label(a, s);
        return removed;
    }

    if (a->custom_pool_idx[s] >= (int)a->custom_pool[s]->len) {
        a->custom_pool_idx[s] = 0;
    }
    if (removed > 0) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%d missing %s removed from Layer %s playlist", removed, (removed == 1) ? "clip" : "clips", (s == 0) ? "D1" : "D2");
        set_status_kv(a, "Playlist updated:", msg);
    }
    if (removed > 0 || healed > 0) {
        update_custom_file_label(a, s);
        save_config(a);
    }
    return removed;
}

/** @brief Clears Layer D slot s (audio + playlist), rescuing bundled clips to Trash and saving config. */
void clear_custom_slot(LabApp *a, int s) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    a->pending_roll_d[s] = 0;
    a->custom_swap_phase[s] = 0;
    atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
    ps_engine_clear_custom(a->eng, s);
    trash_rescue_file(a, a->custom_path[s], (s == 0) ? "D1" : "D2");
    clear_custom_pool(a, s, 1);
    a->custom_path[s][0] = '\0';
    a->custom_info_raw[s][0] = '\0';
    update_custom_file_label(a, s);
    update_test_buttons(a);
    save_config(a);
}

/** @brief Opens the Playlist Manager window for Layer D1 (slot 0) or D2 (slot 1). */
void on_custom_load_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_load_btn, GTK_WIDGET(btn));
    if (s < 0 || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    open_playlist_dialog(a, s);
}

/** @brief Snaps the Layer A/B Pitch slider to full octaves (-12 / 0 / +12 st) while Key Lock is active. */
static void on_pitch_changed(GtkRange *range, gpointer data) {
    LayerUI *lu = (LayerUI *)data;
    if (!lu || !lu->app || !lu->app->p) {
        return;
    }
    if (!atomic_load_explicit(&lu->app->p->layer[lu->idx].key_lock, memory_order_relaxed)) {
        return;
    }
    double v = gtk_range_get_value(range);
    double snapped = (double)ps_effective_layer_pitch((float)v, 1);
    if (fabs(v - snapped) > 0.01) {
        gtk_range_set_value(range, snapped);
    }
}

static void on_key_lock_toggled(GtkToggleButton *btn, gpointer data) {
    LayerUI *lu = (LayerUI *)data;
    int kl = gtk_toggle_button_get_active(btn) ? 1 : 0;
    atomic_store_explicit(&lu->app->p->layer[lu->idx].key_lock, kl, memory_order_relaxed);
    if (lu->pit_sc) {
        gtk_range_set_increments(GTK_RANGE(lu->pit_sc), kl ? 12.0 : 1.0, kl ? 12.0 : 1.0);
        if (kl) {
            double v = gtk_range_get_value(GTK_RANGE(lu->pit_sc));
            double snapped = (double)ps_effective_layer_pitch((float)v, 1);
            if (fabs(v - snapped) > 0.01) {
                gtk_range_set_value(GTK_RANGE(lu->pit_sc), snapped);
            }
        }
    }
}

static void on_drift_toggled(GtkToggleButton *btn, gpointer data) {
    LayerUI *lu = (LayerUI *)data;
    LabApp *a = lu->app;
    int on = gtk_toggle_button_get_active(btn) ? 1 : 0;
    atomic_store_explicit(&a->p->layer[lu->idx].drift_on, on, memory_order_relaxed);
    if (!on && !a->config_loading && a->status_label && !atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        int any_d_drift = ((a->custom_loop_mode[0] == 2 && atomic_load_explicit(&a->p->custom[0].loaded, memory_order_relaxed)) ||
                           (a->custom_loop_mode[1] == 2 && atomic_load_explicit(&a->p->custom[1].loaded, memory_order_relaxed)));
        if (!ui_any_ab_drift(a) && any_d_drift) {
            set_status_kv(a, "Layer D Drift Sync paused:", "Enable Drift on Layer A or B to resume");
        }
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

static void commit_layer_ab_file(LayerUI *lu, const char *path) {
    char info[256];
    if (ps_engine_load_file(lu->app->eng, lu->idx, path, info, sizeof(info)) == 0) {
        lu->app->pending_roll[lu->idx] = 0;
        atomic_store_explicit(&lu->app->p->layer[lu->idx].swap_mute, 0, memory_order_relaxed);
        trash_rescue_file(lu->app, lu->file_path, (lu->idx == PS_LAYER_A) ? "A" : "B");
        g_strlcpy(lu->file_path, path, sizeof(lu->file_path));
        remember_parent_dir((lu->idx == PS_LAYER_A) ? lu->app->last_dir_a : lu->app->last_dir_b, path);
        gtk_label_set_text(GTK_LABEL(lu->file_label), info);
        lu->last_pitch_sig = -1;
        save_config(lu->app);
    } else {
        gtk_label_set_text(GTK_LABEL(lu->file_label), "Failed to load audio file.");
    }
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

    commit_layer_ab_file(lu, path);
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

/** @brief Draws the Layer A/B spectral playhead bar with subtle luminance ramp and soft-glow cursor. */
static void on_pos_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data) {
    (void)area;
    LayerUI *lu = (LayerUI *)data;
    if (w <= 0 || h <= 0) {
        return;
    }

    cairo_save(cr);
    ui_cairo_rounded_rect(cr, 0.0, 0.0, (double)w, (double)h, 3.0);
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

/** @brief Maps linear peak amplitude (0..1) to normalized dB meter position (-60..0 dBFS). */
static inline float meter_lin_to_norm(float lin) {
    if (lin <= 0.001f) {
        return 0.0f;
    }
    float db = 20.0f * log10f(lin);
    if (db < -60.0f) {
        return 0.0f;
    }
    float norm = (db + 60.0f) / 60.0f;
    return (norm > 1.0f) ? 1.0f : norm;
}

/** @brief Draws the stereo VU meter with an RMS loudness bar (-12/-6/-2 dBFS thresholds), sheen, and true-peak hold pip. */
void on_meter_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data) {
    (void)area;
    LabApp *a = (LabApp *)data;
    if (w <= 0 || h <= 0) {
        return;
    }
    double bar_h = ((double)h - 4.0) * 0.5;
    float lvls[2] = {meter_lin_to_norm(a->vis_l), meter_lin_to_norm(a->vis_r)};
    float peaks[2] = {meter_lin_to_norm(a->peak_hold_l), meter_lin_to_norm(a->peak_hold_r)};

    for (int c = 0; c < 2; c++) {
        double y = 1.0 + c * (bar_h + 2.0);
        cairo_save(cr);
        ui_cairo_rounded_rect(cr, 0.0, y, (double)w, bar_h, 2.5);
        cairo_clip(cr);

        cairo_set_source_rgba(cr, 0.45, 0.49, 0.54, 0.26);
        cairo_paint(cr);

        double fill = fmin(1.0, (double)lvls[c]) * (double)w;
        if (fill > 0.5) {
            cairo_pattern_t *grad = cairo_pattern_create_linear(0.0, 0.0, (double)w, 0.0);
            cairo_pattern_add_color_stop_rgb(grad, 0.00, 0.14, 0.62, 0.36);
            cairo_pattern_add_color_stop_rgb(grad, 0.73, 0.24, 0.76, 0.46);
            cairo_pattern_add_color_stop_rgb(grad, 0.83, 0.90, 0.66, 0.16);
            cairo_pattern_add_color_stop_rgb(grad, 0.90, 0.88, 0.28, 0.20);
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

        if (peaks[c] > 0.01f) {
            double px = fmin(1.0, (double)peaks[c]) * (double)w;
            if (peaks[c] >= 0.975f) {
                cairo_set_source_rgba(cr, 0.85, 0.25, 0.25, 0.92);
            } else if (peaks[c] >= 0.90f) {
                cairo_set_source_rgba(cr, 0.86, 0.58, 0.08, 0.92);
            } else {
                cairo_set_source_rgba(cr, 0.14, 0.58, 0.38, 0.88);
            }
            cairo_rectangle(cr, fmax(0.0, px - 2.0), y, 2.0, bar_h);
            cairo_fill(cr);
        }

        cairo_restore(cr);
    }
}

/** @brief Helper mapping spectral mood (0..1) to a smooth indigo -> violet -> amber -> crimson RGB palette. */
static void mood_to_rgb(double mood, double *r, double *g, double *b) {
    double m = fmin(1.0, fmax(0.0, mood));
    if (m <= 0.35) {
        double t = m / 0.35;
        *r = 0.22 + (0.62 - 0.22) * t;
        *g = 0.48 + (0.30 - 0.48) * t;
        *b = 0.96 + (0.94 - 0.96) * t;
    } else if (m <= 0.70) {
        double t = (m - 0.35) / 0.35;
        *r = 0.62 + (0.96 - 0.62) * t;
        *g = 0.30 + (0.50 - 0.30) * t;
        *b = 0.94 + (0.16 - 0.94) * t;
    } else {
        double t = (m - 0.70) / 0.30;
        *r = 0.96 + (0.92 - 0.96) * t;
        *g = 0.50 + (0.20 - 0.50) * t;
        *b = 0.16 + (0.24 - 0.16) * t;
    }
}

/** @brief Draws an elongated 3D folding fine-dust sculpture with S-curve Mood Follow expression and Layer D/E beat response. */
void on_mood_cloud_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data) {
    (void)area;
    LabApp *a = (LabApp *)data;
    if (!a || !a->p || w <= 8 || h <= 8) {
        return;
    }

    static cairo_surface_t *trail_surf = NULL;
    static int surf_w = 0;
    static int surf_h = 0;
    static double swirl_t = 0.0;
    static gint64 last_us = 0;

    if (!trail_surf || surf_w != w || surf_h != h) {
        if (trail_surf) {
            cairo_surface_destroy(trail_surf);
        }
        trail_surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        surf_w = w;
        surf_h = h;
    }

    gint64 now_us = g_get_monotonic_time();
    double dt = (last_us > 0) ? ((double)(now_us - last_us) * 1e-6) : 0.0;
    last_us = now_us;
    if (dt < 0.0 || dt > 0.1) {
        dt = 0.033;
    }

    int playing = atomic_load_explicit(&a->p->playing, memory_order_relaxed);
    double follow = fmin(1.0, fmax(0.0, (double)atomic_load_explicit(&a->p->mood_follow, memory_order_relaxed)));
    double s_follow = follow * follow * (3.0 - 2.0 * follow); /* Smoothstep S-curve: calm at 0%, expressive 25-75%, soft ceiling */
    double mood = fmin(1.0, fmax(0.0, (double)a->vis_mood));
    double pulse = fmin(1.0, fmax(0.0, (double)a->vis_cloud_pulse));
    double beat = fmin(1.0, fmax(0.0, (double)a->vis_beat));

    if (playing) {
        swirl_t += dt * (0.14 + 0.42 * s_follow + 0.08 * pulse);
    }

    double dw = (double)w;
    double dh = (double)h;

    /* Dominant mood color + secondary fold tint (blended from calm silver/slate at 0% via S-curve) */
    double mr, mg, mb, sr, sg, sb;
    mood_to_rgb(mood, &mr, &mg, &mb);
    mood_to_rgb(fmin(1.0, fmax(0.0, mood + 0.22)), &sr, &sg, &sb);
    double sat = 0.10 + 0.86 * s_follow;
    double pr = 0.78 + (mr - 0.78) * sat;
    double pg = 0.82 + (mg - 0.82) * sat;
    double pb = 0.88 + (mb - 0.88) * sat;
    double fr = 0.68 + (sr - 0.68) * sat;
    double fg = 0.72 + (sg - 0.72) * sat;
    double fb = 0.80 + (sb - 0.80) * sat;

    /* Semi-transparent dark charcoal backdrop */
    const double bg_alpha = 1;
    cairo_set_source_rgba(cr, 0.075, 0.085, 0.105, bg_alpha);
    cairo_rectangle(cr, 0.0, 0.0, dw, dh);
    cairo_fill(cr);

    /* Subtle corner ambient tint (echoes mood without washing out contrast) */
    double corner_a = 0.05 + 0.09 * s_follow;
    cairo_pattern_t *amb = cairo_pattern_create_radial(dw * 0.82, dh * 0.16, 0.0, dw * 0.82, dh * 0.16, fmax(dw, dh) * 0.85);
    cairo_pattern_add_color_stop_rgba(amb, 0.0, pr, pg, pb, corner_a);
    cairo_pattern_add_color_stop_rgba(amb, 1.0, pr, pg, pb, 0.0);
    cairo_set_source(cr, amb);
    cairo_rectangle(cr, 0.0, 0.0, dw, dh);
    cairo_fill(cr);
    cairo_pattern_destroy(amb);

    /* Beat Visual A: Soft inner ember core that breathes gently on Layer D/E hits */
    double core_a = 0.16 + 0.26 * s_follow + 0.05 * pulse + 0.13 * beat;
    double core_rx = dw * (0.42 + 0.06 * s_follow + 0.04 * beat);
    double core_ry = dh * (0.48 + 0.05 * s_follow + 0.03 * beat);
    double br = fmin(1.0, pr + 0.06 * beat);
    double bg = fmin(1.0, pg + 0.06 * beat);
    double bb = fmin(1.0, pb + 0.05 * beat);
    cairo_save(cr);
    cairo_translate(cr, dw * 0.5, dh * 0.5);
    cairo_scale(cr, core_rx, core_ry);
    cairo_pattern_t *core = cairo_pattern_create_radial(0.0, 0.0, 0.0, 0.0, 0.0, 1.0);
    cairo_pattern_add_color_stop_rgba(core, 0.0, br, bg, bb, fmin(0.72, core_a));
    cairo_pattern_add_color_stop_rgba(core, 0.45, fr, fg, fb, fmin(0.40, core_a * 0.50));
    cairo_pattern_add_color_stop_rgba(core, 0.78, fr, fg, fb, fmin(0.15, core_a * 0.16));
    cairo_pattern_add_color_stop_rgba(core, 1.0, pr, pg, pb, 0.0);
    cairo_set_source(cr, core);
    cairo_arc(cr, 0.0, 0.0, 1.0, 0.0, 2.0 * M_PI);
    cairo_fill(cr);
    cairo_pattern_destroy(core);
    cairo_restore(cr);

    /* Prepare fine-dust ARGB32 trail buffer: soft trail decay while playing, crisp clear when paused */
    cairo_surface_flush(trail_surf);
    uint32_t *pix = (uint32_t *)cairo_image_surface_get_data(trail_surf);
    int stride = cairo_image_surface_get_stride(trail_surf) / 4;
    if (playing) {
        for (int py = 0; py < h; py++) {
            uint32_t *row = pix + py * stride;
            for (int px = 0; px < w; px++) {
                uint32_t v = row[px];
                if (v == 0u) {
                    continue;
                }
                uint32_t r8 = (((v >> 16) & 0xFFu) * 176u) >> 8;
                uint32_t g8 = (((v >> 8) & 0xFFu) * 176u) >> 8;
                uint32_t b8 = ((v & 0xFFu) * 176u) >> 8;
                uint32_t a8 = (r8 > g8) ? ((r8 > b8) ? r8 : b8) : ((g8 > b8) ? g8 : b8);
                row[px] = (a8 < 3u) ? 0u : ((a8 << 24) | (r8 << 16) | (g8 << 8) | b8);
            }
        }
    } else {
        for (int py = 0; py < h; py++) {
            memset(pix + py * stride, 0, (size_t)w * sizeof(uint32_t));
        }
    }

    /* 3D folding elongated dust sculpture (32 x 42 = 1344 pinpoint motes, fixed balanced density) */
    const int NU = 32;
    const int NV = 42;
    double rot_y = swirl_t * 0.45;
    double rot_x = 0.24 * sin(swirl_t * 0.28);
    double cy_r = cos(rot_y), sy_r = sin(rot_y);
    double cx_r = cos(rot_x), sx_r = sin(rot_x);
    double scale_x = dw * (0.32 + 0.008 * beat);
    double scale_y = dh * (0.38 + 0.007 * beat);
    double half_w = dw * 0.5;
    double half_h = dh * 0.5;

    for (int iv = 0; iv < NV; iv++) {
        double v = -1.0 + 2.0 * ((double)iv + 0.5) / (double)NV;
        double v_env = 1.0 - 0.55 * v * v;
        for (int iu = 0; iu < NU; iu++) {
            double u = -1.0 + 2.0 * ((double)iu + 0.5) / (double)NU;
            double r2 = u * u + v * v * 0.78;
            if (r2 > 1.18) {
                continue;
            }
            double edge_fade = fmax(0.0, 1.0 - r2 / 1.18);

            /* Deterministic micro-jitter per particle so the grid reads as organic dust, not rows */
            uint32_t h_id = (uint32_t)(iu * 73856093u ^ iv * 19349663u);
            h_id = (h_id ^ (h_id >> 13)) * 1274126177u;
            double ju = (((double)(h_id & 0xFFu) / 255.0) - 0.5) * 0.085;
            double jv = (((double)((h_id >> 8) & 0xFFu) / 255.0) - 0.5) * 0.070;
            double uu = u + ju;
            double vv = v + jv;

            /* Smooth 3D folded ribbon / veil surface */
            double wave1 = sin(uu * 2.5 + swirl_t * 0.85 + vv * 1.4);
            double wave2 = cos(vv * 2.9 - swirl_t * 0.65 + uu * 1.2);
            double swirl = 0.17 * sin(vv * 2.1 + swirl_t * 0.50);

            double x3 = (uu * 0.68 * v_env + swirl) * (0.94 + 0.06 * wave2);
            double y3 = vv * 0.92 + 0.09 * wave1;
            double z3 = 0.38 * wave1 * wave2 + 0.18 * sin((uu - vv) * 2.2 + swirl_t * 0.72);

            /* Slow 3D rotation */
            double rx = x3 * cy_r + z3 * sy_r;
            double rz = -x3 * sy_r + z3 * cy_r;
            double ry = y3 * cx_r - rz * sx_r;
            double rz2 = y3 * sx_r + rz * cx_r;

            double persp = 2.85 / (2.85 - rz2);
            double sx_p = half_w + rx * scale_x * persp;
            double sy_p = half_h + ry * scale_y * persp;

            int ix = (int)floor(sx_p);
            int iy = (int)floor(sy_p);
            if (ix < 1 || ix >= w - 2 || iy < 1 || iy >= h - 2) {
                continue;
            }

            /* Depth shading: dark negative-space shadow pockets in back, crisp luminous front ridge */
            double depth = fmin(1.0, fmax(0.0, (rz2 + 0.80) / 1.60));
            double front = depth * sqrt(depth);
            double ridge = (depth > 0.50) ? ((depth - 0.50) / 0.50) : 0.0;

            /* Beat Visual B: gently illuminate mid-to-front dust folds on non-stretched hits */
            double lum = (0.28 + 0.72 * front) * (0.55 + 0.45 * sqrt(edge_fade)) * (0.82 + 0.24 * s_follow + 0.10 * pulse);
            lum += beat * (0.07 + 0.14 * depth);
            if (lum > 1.0) {
                lum = 1.0;
            }

            /* Blend dominant mood color (front) with secondary fold tint (mid/back) + crisp white crest */
            double mix_f = 0.30 + 0.70 * depth;
            double cr_p = fr + (pr - fr) * mix_f;
            double cg_p = fg + (pg - fg) * mix_f;
            double cb_p = fb + (pb - fb) * mix_f;
            double crest = (ridge * ridge) * 0.36 + beat * (0.04 + 0.10 * ridge);
            cr_p = fmin(1.0, cr_p + crest);
            cg_p = fmin(1.0, cg_p + crest);
            cb_p = fmin(1.0, cb_p + crest);

            /* Subpixel 2x2 bilinear splat for smooth pinpoint motion */
            double fx_p = sx_p - (double)ix;
            double fy_p = sy_p - (double)iy;
            double wts[4] = {(1.0 - fx_p) * (1.0 - fy_p), fx_p * (1.0 - fy_p), (1.0 - fx_p) * fy_p, fx_p * fy_p};
            int ox[4] = {0, 1, 0, 1};
            int oy[4] = {0, 0, 1, 1};

            for (int k = 0; k < 4; k++) {
                double wt = wts[k] * lum;
                if (wt < 0.025) {
                    continue;
                }
                uint32_t *dst = &pix[(iy + oy[k]) * stride + (ix + ox[k])];
                uint32_t cur = *dst;
                uint32_t dr = ((cur >> 16) & 0xFFu) + (uint32_t)(cr_p * wt * 305.0);
                uint32_t dg = ((cur >> 8) & 0xFFu) + (uint32_t)(cg_p * wt * 305.0);
                uint32_t db = (cur & 0xFFu) + (uint32_t)(cb_p * wt * 305.0);
                if (dr > 255u) {
                    dr = 255u;
                }
                if (dg > 255u) {
                    dg = 255u;
                }
                if (db > 255u) {
                    db = 255u;
                }
                uint32_t da = (dr > dg) ? ((dr > db) ? dr : db) : ((dg > db) ? dg : db);
                *dst = (da << 24) | (dr << 16) | (dg << 8) | db;
            }
        }
    }

    cairo_surface_mark_dirty(trail_surf);
    cairo_set_source_surface(cr, trail_surf, 0.0, 0.0);
    cairo_paint(cr);

    const double seam_w = 1.0;
    cairo_set_source_rgba(cr, 0.50, 0.54, 0.60, 0.35);
    cairo_rectangle(cr, 0.0, 0.0, seam_w, dh);
    cairo_rectangle(cr, dw - seam_w, 0.0, seam_w, dh);
    cairo_rectangle(cr, seam_w, 0.0, dw - 2.0 * seam_w, seam_w);
    cairo_rectangle(cr, seam_w, dh - seam_w, dw - 2.0 * seam_w, seam_w);
    cairo_fill(cr);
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

    commit_layer_ab_file(lu, path);
    g_free(path);
    return TRUE;
}

/** @brief Appends one or more dropped audio files into Layer D1 (slot 0) or Layer D2 (slot 1) playlist. */
gboolean on_custom_drop(GtkDropTarget *target, const GValue *value, double x, double y, gpointer data) {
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
    GPtrArray *picked = g_ptr_array_new_with_free_func(g_free);
    for (GSList *l = files; l != NULL; l = l->next) {
        char *p = g_file_get_path(G_FILE(l->data));
        if (p && g_file_test(p, G_FILE_TEST_IS_REGULAR) && is_audio_ext(p)) {
            g_ptr_array_add(picked, p);
        } else {
            g_free(p);
        }
    }
    g_slist_free(files);

    gboolean ok = (picked->len > 0);
    if (ok) {
        ui_playlist_append_paths(a, s, picked);
    }
    g_ptr_array_unref(picked);
    return ok;
}

/** @brief Builds the Layer A or Layer B card with drag-and-drop, playhead bar, toggles, and spectral sliders. */
GtkWidget *build_layer_panel(LabApp *a, int idx) {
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

    lu->prev_btn = gtk_button_new_with_label("<");
    gtk_widget_set_tooltip_text(lu->prev_btn, (idx == PS_LAYER_A) ? "Previous sample in Bank A" : "Previous sample in Bank B");
    g_signal_connect(lu->prev_btn, "clicked", G_CALLBACK(on_layer_prev_clicked), lu);

    lu->next_btn = gtk_button_new_with_label(">");
    gtk_widget_set_tooltip_text(lu->next_btn, (idx == PS_LAYER_A) ? "Next sample in Bank A" : "Next sample in Bank B");
    g_signal_connect(lu->next_btn, "clicked", G_CALLBACK(on_layer_next_clicked), lu);

    lu->file_label = gtk_label_new("Empty");
    gtk_label_set_xalign(GTK_LABEL(lu->file_label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(lu->file_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(lu->file_label, TRUE);

    gtk_box_append(GTK_BOX(frow), lu->load_btn);
    gtk_box_append(GTK_BOX(frow), lu->prev_btn);
    gtk_box_append(GTK_BOX(frow), lu->next_btn);
    gtk_box_append(GTK_BOX(frow), lu->file_label);
    gtk_box_append(GTK_BOX(vbox), frow);

    lu->pos_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(lu->pos_area, -1, 12);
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
    gtk_widget_set_size_request(lu->mute_btn, 52, -1);
    gtk_widget_set_tooltip_text(lu->mute_btn, "Mute this layer while keeping its playhead aligned  ·  Ctrl+Click: Solo");
    g_signal_connect(lu->mute_btn, "toggled", G_CALLBACK(on_mute_toggled), lu);
    attach_mute_solo(a, lu->mute_btn, idx + 1);

    lu->kl_btn = gtk_toggle_button_new_with_label("Key Lock");
    gtk_widget_add_css_class(lu->kl_btn, "qs-toggle");
    gtk_widget_add_css_class(lu->kl_btn, "qs-grp-key");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->kl_btn), TRUE);
    gtk_widget_set_tooltip_text(lu->kl_btn, "Auto-transpose the detected sample root pitch to match the Target Key");
    g_signal_connect(lu->kl_btn, "toggled", G_CALLBACK(on_key_lock_toggled), lu);

    lu->frz_btn = gtk_toggle_button_new_with_label("❄ Freeze");
    gtk_widget_add_css_class(lu->frz_btn, "qs-toggle");
    gtk_widget_add_css_class(lu->frz_btn, "qs-grp-motion");
    gtk_widget_set_tooltip_text(lu->frz_btn, "Lock the playhead in place to sustain a single endless spectral chord");
    g_signal_connect(lu->frz_btn, "toggled", G_CALLBACK(on_freeze_toggled), lu);

    lu->pp_btn = gtk_toggle_button_new_with_label("Ping-Pong");
    gtk_widget_add_css_class(lu->pp_btn, "qs-toggle");
    gtk_widget_set_size_request(lu->pp_btn, 92, -1);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->pp_btn), TRUE);
    gtk_widget_set_tooltip_text(lu->pp_btn, "Playback edge mode: Ping-Pong reverses smoothly at ends; Wrap loops back to start");
    g_signal_connect(lu->pp_btn, "toggled", G_CALLBACK(on_pingpong_toggled), lu);

    lu->dr_btn = gtk_toggle_button_new_with_label("Drift");
    gtk_widget_add_css_class(lu->dr_btn, "qs-toggle");
    gtk_widget_add_css_class(lu->dr_btn, "qs-grp-motion");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->dr_btn), atomic_load_explicit(&lp->drift_on, memory_order_relaxed) ? TRUE : FALSE);
    gtk_widget_set_tooltip_text(lu->dr_btn, "Slow mode-aware harmonic pitch drift stepping through intervals of the active Scale Mode");
    g_signal_connect(lu->dr_btn, "toggled", G_CALLBACK(on_drift_toggled), lu);

    lu->drift_label = gtk_label_new("--");
    gtk_widget_set_hexpand(lu->drift_label, TRUE);
    gtk_widget_set_halign(lu->drift_label, GTK_ALIGN_END);
    gtk_widget_set_tooltip_text(lu->drift_label, "Source key → tuned key (Key Lock / Pitch)  ·  ~ active Drift note (semitone step)");

    gtk_box_append(GTK_BOX(mrow), lu->mute_btn);
    gtk_box_append(GTK_BOX(mrow), lu->kl_btn);
    gtk_box_append(GTK_BOX(mrow), lu->frz_btn);
    gtk_box_append(GTK_BOX(mrow), lu->pp_btn);
    gtk_box_append(GTK_BOX(mrow), lu->dr_btn);
    gtk_box_append(GTK_BOX(mrow), lu->drift_label);
    gtk_box_append(GTK_BOX(vbox), mrow);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_box_append(GTK_BOX(vbox), grid);

    int r = 0;
    lu->lvl_sc = add_slider_row(grid, r++, "Level", 0.0, 2.0, 0.02, (double)atomic_load_explicit(&lp->level, memory_order_relaxed), "%.0f%%", 100.0f,
                                &lp->level, "Independent output gain for this layer (100% = unity)");
    gtk_widget_add_css_class(lu->lvl_sc, "qs-center-mark");
    lu->str_sc = add_slider_row(grid, r++, "Stretch", 1.0, 100.0, 0.5, (double)atomic_load_explicit(&lp->stretch, memory_order_relaxed), "%.1fx", 1.0f,
                                &lp->stretch, "Spectral time-stretch factor (1x = original speed, 100x = glacial cloud)");
    lu->pit_sc = add_slider_row(grid, r++, "Pitch", -12.0, 12.0, 1.0, 0.0, "%+.0f st", 1.0f, &lp->pitch_semi,
                                "Manual pitch transposition in semitones (snaps to full octaves -12 / 0 / +12 st while Key Lock is on)");
    gtk_widget_add_css_class(lu->pit_sc, "qs-center-mark");
    gtk_range_set_increments(GTK_RANGE(lu->pit_sc), 12.0, 12.0);
    g_signal_connect(lu->pit_sc, "value-changed", G_CALLBACK(on_pitch_changed), lu);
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
