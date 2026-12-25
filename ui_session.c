/**
 * @file ui_session.c
 * @brief Sample Bank scanning/stepping/rolling, config persistence, and
 *        libarchive .qscapes session bundling/unbundling for QScapes.
 */

#include "ui_internal.h"
#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int is_audio_ext(const char *name) {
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
        snprintf(lbl, sizeof(lbl), "%s", name);
        gtk_button_set_label(GTK_BUTTON(btn), lbl);
        char tip[128];
        snprintf(tip, sizeof(tip), "Select Sample %s folder", name);
        gtk_widget_set_tooltip_text(btn, tip);
        return;
    }
    GPtrArray *all = g_ptr_array_new_with_free_func(g_free);
    scan_audio_dir(dir_path, all, 0);
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "%s (%u)", name, all->len);
    gtk_button_set_label(GTK_BUTTON(btn), lbl);
    char tip[PS_PATH_MAX + 64];
    snprintf(tip, sizeof(tip), "%s: %s (%u audio files)", name, dir_path, all->len);
    gtk_widget_set_tooltip_text(btn, tip);
    g_ptr_array_unref(all);
}

void update_bank_buttons(LabApp *a) {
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

void on_bank_a_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_bank_dialog((LabApp *)data, 0, "Select Bank A Folder (Layer A — Base / Bed)");
}

void on_bank_b_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_bank_dialog((LabApp *)data, 1, "Select Bank B Folder (Layer B — Atmosphere / Top)");
}

void on_bank_d1_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_bank_dialog((LabApp *)data, 2, "Select Bank D1 Folder (Layer D1 Left — Accents / Loops)");
}

void on_bank_d2_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_bank_dialog((LabApp *)data, 3, "Select Bank D2 Folder (Layer D2 Right — Accents / Loops)");
}

#define PS_PITCH_CACHE_CAP 128

typedef struct {
    char path[PS_PATH_MAX];
    int pc;
} PitchCacheEntry;

static PitchCacheEntry g_pitch_cache[PS_PITCH_CACHE_CAP];
static int g_pitch_cache_len = 0;
static int g_pitch_cache_next = 0;

/** @brief Records a file's detected root pitch class (-1..11) in the in-memory bank pitch cache. */
static void pitch_cache_put(const char *path, int pc) {
    if (!path || path[0] == '\0') {
        return;
    }
    for (int i = 0; i < g_pitch_cache_len; i++) {
        if (strcmp(g_pitch_cache[i].path, path) == 0) {
            g_pitch_cache[i].pc = pc;
            return;
        }
    }
    int slot = (g_pitch_cache_len < PS_PITCH_CACHE_CAP) ? g_pitch_cache_len++ : g_pitch_cache_next;
    g_pitch_cache_next = (slot + 1) % PS_PITCH_CACHE_CAP;
    g_strlcpy(g_pitch_cache[slot].path, path, sizeof(g_pitch_cache[slot].path));
    g_pitch_cache[slot].pc = pc;
}

/** @brief Looks up a cached root pitch class; returns 1 if present, 0 if uncached. */
static int pitch_cache_get(const char *path, int *out_pc) {
    if (!path || path[0] == '\0') {
        return 0;
    }
    for (int i = 0; i < g_pitch_cache_len; i++) {
        if (strcmp(g_pitch_cache[i].path, path) == 0) {
            *out_pc = g_pitch_cache[i].pc;
            return 1;
        }
    }
    return 0;
}

/** @brief Returns shortest semitone distance (0..6) between detected root and target key. */
static int key_shift_abs(int det_pc, int target_pc) {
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
    return (diff < 0) ? -diff : diff;
}

/** @brief Picks a random audio file from dir_path, avoiding exclude1/exclude2 and preferring cached files within +/-3 st of target_key. */
static char *pick_bank_file_smart(const char *dir_path, const char *exclude1, const char *exclude2, int target_key) {
    if (!dir_path || dir_path[0] == '\0' || !g_file_test(dir_path, G_FILE_TEST_IS_DIR)) {
        return NULL;
    }
    GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
    scan_audio_dir(dir_path, files, 0);
    if (files->len == 0) {
        g_ptr_array_unref(files);
        return NULL;
    }

    guint chosen_idx = 0;
    guint *pref = (guint *)malloc(files->len * sizeof(guint));
    if (pref && files->len > 1) {
        guint n_pref = 0;
        for (guint i = 0; i < files->len; i++) {
            const char *p = (const char *)g_ptr_array_index(files, i);
            if ((exclude1 && exclude1[0] != '\0' && strcmp(p, exclude1) == 0) || (exclude2 && exclude2[0] != '\0' && strcmp(p, exclude2) == 0)) {
                continue;
            }
            int pc = -1;
            if (target_key >= 0 && pitch_cache_get(p, &pc) && pc >= 0 && key_shift_abs(pc, target_key) > 3) {
                continue;
            }
            pref[n_pref++] = i;
        }
        if (n_pref > 0) {
            chosen_idx = pref[g_random_int_range(0, (gint)n_pref)];
        } else {
            chosen_idx = (guint)g_random_int_range(0, (gint)files->len);
            const char *c = (const char *)g_ptr_array_index(files, chosen_idx);
            if (exclude1 && exclude1[0] != '\0' && strcmp(c, exclude1) == 0) {
                chosen_idx = (chosen_idx + 1u) % files->len;
            }
        }
    } else {
        chosen_idx = (guint)g_random_int_range(0, (gint)files->len);
    }
    free(pref);

    char *res = g_strdup((const char *)g_ptr_array_index(files, chosen_idx));
    g_ptr_array_unref(files);
    return res;
}

/** @brief Picks a random audio file from dir_path, avoiding exclude_path when >1 file exists. */
static char *pick_bank_file(const char *dir_path, const char *exclude_path) {
    return pick_bank_file_smart(dir_path, exclude_path, NULL, -1);
}

/** @brief Case-insensitive path comparator for deterministic alphabetical Bank stepping. */
static gint cmp_path_ptr(gconstpointer a, gconstpointer b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    int c = g_ascii_strcasecmp(sa, sb);
    return (c != 0) ? c : strcmp(sa, sb);
}

/** @brief Returns the previous (delta < 0) or next (delta > 0) sorted audio file in dir_path, wrapping at ends. */
static char *step_bank_file(const char *dir_path, const char *cur_path, int delta) {
    if (!dir_path || dir_path[0] == '\0' || !g_file_test(dir_path, G_FILE_TEST_IS_DIR)) {
        return NULL;
    }
    GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
    scan_audio_dir(dir_path, files, 0);
    if (files->len == 0) {
        g_ptr_array_unref(files);
        return NULL;
    }
    g_ptr_array_sort(files, cmp_path_ptr);

    int n = (int)files->len;
    int cur_idx = -1;
    if (cur_path && cur_path[0] != '\0') {
        for (int i = 0; i < n; i++) {
            if (strcmp((const char *)g_ptr_array_index(files, (guint)i), cur_path) == 0) {
                cur_idx = i;
                break;
            }
        }
    }

    int target;
    if (cur_idx < 0) {
        target = (delta >= 0) ? 0 : (n - 1);
    } else {
        target = (cur_idx + delta) % n;
        if (target < 0) {
            target += n;
        }
    }

    char *res = g_strdup((const char *)g_ptr_array_index(files, (guint)target));
    g_ptr_array_unref(files);
    return res;
}

/** @brief Loads a specific Bank file into Layer A/B with duration-aware Auto-Stretch and updates the pitch cache. */
int load_bank_file_ab(LabApp *a, int layer_idx, const char *path, int randomize, int reset_tone) {
    if (!a || layer_idx < 0 || layer_idx >= PS_LAYER_COUNT || !path || path[0] == '\0') {
        return 0;
    }
    char info[256];
    if (ps_engine_load_file(a->eng, layer_idx, path, info, sizeof(info)) != 0) {
        return 0;
    }
    pitch_cache_put(path, atomic_load_explicit(&a->p->layer[layer_idx].ui_detected_pc, memory_order_relaxed));
    LayerUI *lu = &a->layer_ui[layer_idx];
    trash_rescue_file(a, lu->file_path, (layer_idx == PS_LAYER_A) ? "A" : "B");
    g_strlcpy(lu->file_path, path, sizeof(lu->file_path));
    gtk_label_set_text(GTK_LABEL(lu->file_label), info);
    lu->last_pitch_sig = -1;

    double dur = ps_engine_layer_duration(a->eng, layer_idx);
    double st = calc_auto_stretch(dur, layer_idx, randomize);
    gtk_range_set_value(GTK_RANGE(lu->str_sc), st);
    if (dur > 0.0 && dur < 1.0) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lu->pp_btn), TRUE);
    }
    if (reset_tone) {
        if (layer_idx == PS_LAYER_A) {
            gtk_range_set_value(GTK_RANGE(lu->ton_sc), randomize ? g_random_double_range(2400.0, 4200.0) : 3200.0);
        } else {
            gtk_range_set_value(GTK_RANGE(lu->ton_sc), randomize ? g_random_double_range(5500.0, 9000.0) : 7200.0);
        }
    }
    return 1;
}

/** @brief Loads a pitch-aware sample from Bank A or B into Layer A/B with duration-aware Auto-Stretch. */
int roll_layer_ab(LabApp *a, int layer_idx, int randomize, int reset_tone) {
    const char *dir = (layer_idx == PS_LAYER_A) ? a->bank_dir_a : ((a->bank_dir_b[0] != '\0') ? a->bank_dir_b : a->bank_dir_a);
    const char *excl1 = a->layer_ui[layer_idx].file_path;
    const char *excl2 = a->layer_ui[1 - layer_idx].file_path;
    int tgt = atomic_load_explicit(&a->p->layer[layer_idx].key_lock, memory_order_relaxed) ? atomic_load_explicit(&a->p->target_key, memory_order_relaxed) : -1;

    char *path = pick_bank_file_smart(dir, excl1, excl2, tgt);
    if (!path) {
        return 0;
    }
    int ok = load_bank_file_ab(a, layer_idx, path, randomize, reset_tone);
    g_free(path);
    return ok;
}

/** @brief Loads a specific Bank or Playlist file into Layer D2 (slot 0) or Layer D3 (slot 1), with optional Accent audition. */
int load_bank_file_d(LabApp *a, int slot, const char *path, int audition) {
    if (!a || slot < 0 || slot >= PS_CUSTOM_SLOTS || !path || path[0] == '\0') {
        return 0;
    }
    char info[256];
    if (ui_load_custom_slot(a, slot, path, info, sizeof(info)) != 0) {
        return 0;
    }
    if (!path_in_custom_pool(a, slot, a->custom_path[slot])) {
        trash_rescue_file(a, a->custom_path[slot], (slot == 0) ? "D1" : "D2");
    }
    g_strlcpy(a->custom_path[slot], path, sizeof(a->custom_path[slot]));
    g_strlcpy(a->custom_info_raw[slot], info, sizeof(a->custom_info_raw[slot]));
    if (a->custom_pool[slot]) {
        for (guint i = 0; i < a->custom_pool[slot]->len; i++) {
            if (strcmp((const char *)g_ptr_array_index(a->custom_pool[slot], i), path) == 0) {
                a->custom_pool_idx[slot] = (int)i;
                break;
            }
        }
    }
    update_custom_file_label(a, slot);
    if (audition && atomic_load_explicit(&a->p->playing, memory_order_relaxed) && !atomic_load_explicit(&a->p->custom[slot].loop, memory_order_relaxed) &&
        !atomic_load_explicit(&a->p->custom[slot].mute, memory_order_relaxed)) {
        atomic_store_explicit(&a->p->custom[slot].trig, 1, memory_order_relaxed);
    }
    update_test_buttons(a);
    return 1;
}

/** @brief Advances Layer D2/D3 to the next clip (sequential if Randomize is off, random if on) from playlist or Bank. */
int roll_layer_d(LabApp *a, int slot) {
    if (slot < 0 || slot >= PS_CUSTOM_SLOTS) {
        return 0;
    }
    int rnd = (atomic_load_explicit(&a->p->randomize, memory_order_relaxed) >= 2) ? 1 : 0;
    if (a->custom_pool[slot]) {
        heal_custom_pool(a, slot);
        if (a->custom_pool[slot] && a->custom_pool[slot]->len > 0) {
            guint n = a->custom_pool[slot]->len;
            guint idx = 0;
            if (rnd) {
                idx = (guint)g_random_int_range(0, (gint)n);
                const char *cand = (const char *)g_ptr_array_index(a->custom_pool[slot], idx);
                if (n > 1 && a->custom_path[slot][0] != '\0' && strcmp(cand, a->custom_path[slot]) == 0) {
                    idx = (idx + 1u) % n;
                }
            } else {
                int cur = a->custom_pool_idx[slot];
                if (cur < 0 || (guint)cur >= n) {
                    cur = -1;
                    for (guint i = 0; i < n; i++) {
                        if (strcmp((const char *)g_ptr_array_index(a->custom_pool[slot], i), a->custom_path[slot]) == 0) {
                            cur = (int)i;
                            break;
                        }
                    }
                }
                idx = (cur < 0) ? 0u : (((guint)cur + 1u) % n);
            }
            const char *chosen = (const char *)g_ptr_array_index(a->custom_pool[slot], idx);
            return load_bank_file_d(a, slot, chosen, 0);
        }
    }
    char *path = rnd ? pick_bank_file(a->bank_dir_d[slot], a->custom_path[slot]) : step_bank_file(a->bank_dir_d[slot], a->custom_path[slot], 1);
    if (!path) {
        return 0;
    }
    int ok = load_bank_file_d(a, slot, path, 0);
    g_free(path);
    return ok;
}

/** @brief Steps Layer A/B through its assigned Bank (2.5 s fade when playing & loaded; instant otherwise). */
static void step_layer_ab(LabApp *a, int layer_idx, int delta) {
    if (!a || layer_idx < 0 || layer_idx >= PS_LAYER_COUNT || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    const char *dir = (layer_idx == PS_LAYER_A) ? a->bank_dir_a : ((a->bank_dir_b[0] != '\0') ? a->bank_dir_b : a->bank_dir_a);
    if (!dir || dir[0] == '\0' || !g_file_test(dir, G_FILE_TEST_IS_DIR)) {
        gtk_label_set_text(GTK_LABEL(a->status_label),
                           (layer_idx == PS_LAYER_A) ? "Select a Bank A folder first." : "Select a Bank B (or Bank A) folder first.");
        return;
    }
    const char *ref = (a->pending_roll[layer_idx] && a->pending_path[layer_idx][0] != '\0') ? a->pending_path[layer_idx] : a->layer_ui[layer_idx].file_path;
    char *path = step_bank_file(dir, ref, delta);
    if (!path) {
        gtk_label_set_text(GTK_LABEL(a->status_label), (layer_idx == PS_LAYER_A) ? "No audio files found in Bank A." : "No audio files found in Bank B.");
        return;
    }

    int playing = atomic_load_explicit(&a->p->playing, memory_order_relaxed);
    int loaded = atomic_load_explicit(&a->p->layer[layer_idx].ui_loaded, memory_order_relaxed);
    if (playing && loaded) {
        g_strlcpy(a->pending_path[layer_idx], path, sizeof(a->pending_path[layer_idx]));
        a->pending_roll[layer_idx] = 1;
        a->pending_roll_rnd[layer_idx] = 0;
        atomic_store_explicit(&a->p->layer[layer_idx].swap_mute, 1, memory_order_relaxed);
        const char *base = strrchr(path, '/');
        base = base ? (base + 1) : path;
        set_status_kv(a, (layer_idx == PS_LAYER_A) ? "Fading Layer A:" : "Fading Layer B:", base);
        g_free(path);
        return;
    }

    a->pending_roll[layer_idx] = 0;
    a->pending_path[layer_idx][0] = '\0';
    atomic_store_explicit(&a->p->layer[layer_idx].swap_mute, 0, memory_order_relaxed);
    if (load_bank_file_ab(a, layer_idx, path, 0, 0)) {
        save_config(a);
    }
    g_free(path);
}

void on_layer_prev_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LayerUI *lu = (LayerUI *)data;
    step_layer_ab(lu->app, lu->idx, -1);
}

void on_layer_next_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LayerUI *lu = (LayerUI *)data;
    step_layer_ab(lu->app, lu->idx, 1);
}

/** @brief Steps Layer D1/D2 through its curated playlist or Bank D1/D2 (2.0 s fade in Loop mode when playing). */
static void step_layer_d(LabApp *a, int slot, int delta) {
    if (!a || slot < 0 || slot >= PS_CUSTOM_SLOTS || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    const char *ref = (a->pending_roll_d[slot] && a->pending_path_d[slot][0] != '\0') ? a->pending_path_d[slot] : a->custom_path[slot];
    char *path = NULL;

    if (a->custom_pool[slot]) {
        heal_custom_pool(a, slot);
        if (a->custom_pool[slot] && a->custom_pool[slot]->len > 0) {
            int n = (int)a->custom_pool[slot]->len;
            int cur_idx = -1;
            if (ref && ref[0] != '\0') {
                for (int i = 0; i < n; i++) {
                    if (strcmp((const char *)g_ptr_array_index(a->custom_pool[slot], (guint)i), ref) == 0) {
                        cur_idx = i;
                        break;
                    }
                }
            }
            int target = (cur_idx < 0) ? ((delta >= 0) ? 0 : (n - 1)) : ((cur_idx + delta) % n);
            if (target < 0) {
                target += n;
            }
            path = g_strdup((const char *)g_ptr_array_index(a->custom_pool[slot], (guint)target));
        }
    }

    if (!path) {
        const char *dir = a->bank_dir_d[slot];
        if (!dir || dir[0] == '\0' || !g_file_test(dir, G_FILE_TEST_IS_DIR)) {
            gtk_label_set_text(GTK_LABEL(a->status_label), (slot == 0) ? "Select a Bank D1 folder first." : "Select a Bank D2 folder first.");
            return;
        }
        path = step_bank_file(dir, ref, delta);
        if (!path) {
            gtk_label_set_text(GTK_LABEL(a->status_label), (slot == 0) ? "No audio files found in Bank D1." : "No audio files found in Bank D2.");
            return;
        }
    }

    int playing = atomic_load_explicit(&a->p->playing, memory_order_relaxed);
    int loaded = atomic_load_explicit(&a->p->custom[slot].loaded, memory_order_relaxed);
    int is_loop = atomic_load_explicit(&a->p->custom[slot].loop, memory_order_relaxed);
    a->custom_swap_phase[slot] = 0;
    if (playing && loaded && is_loop) {
        g_strlcpy(a->pending_path_d[slot], path, sizeof(a->pending_path_d[slot]));
        a->pending_roll_d[slot] = 1;
        atomic_store_explicit(&a->p->custom[slot].swap_mute, 1, memory_order_relaxed);
        const char *base = strrchr(path, '/');
        base = base ? (base + 1) : path;
        set_status_kv(a, (slot == 0) ? "Fading Layer D1:" : "Fading Layer D2:", base);
        g_free(path);
        return;
    }

    a->pending_roll_d[slot] = 0;
    a->pending_path_d[slot][0] = '\0';
    atomic_store_explicit(&a->p->custom[slot].swap_mute, 0, memory_order_relaxed);
    if (load_bank_file_d(a, slot, path, 1)) {
        save_config(a);
    }
    g_free(path);
}

void on_custom_prev_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_prev_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        step_layer_d(a, s, -1);
    }
}

void on_custom_next_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = find_cust_widget_idx(a->custom_next_btn, GTK_WIDGET(btn));
    if (s >= 0) {
        step_layer_d(a, s, 1);
    }
}

void on_roll_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    int has_pool_d = (a->custom_pool[0] && a->custom_pool[0]->len > 0) || (a->custom_pool[1] && a->custom_pool[1]->len > 0);
    if (a->bank_dir_a[0] == '\0' && a->bank_dir_b[0] == '\0' && a->bank_dir_d[0][0] == '\0' && a->bank_dir_d[1][0] == '\0' && !has_pool_d) {
        gtk_label_set_text(GTK_LABEL(a->status_label), "Select at least one Sample Bank folder (Bank A / B / D1 / D2) first.");
        return;
    }

    int playing = atomic_load_explicit(&a->p->playing, memory_order_relaxed);
    if (playing) {
        int started = 0;
        if (a->bank_dir_a[0] != '\0') {
            a->pending_path[PS_LAYER_A][0] = '\0';
            a->pending_roll[PS_LAYER_A] = 1;
            a->pending_roll_rnd[PS_LAYER_A] = 1;
            atomic_store_explicit(&a->p->layer[PS_LAYER_A].swap_mute, 1, memory_order_relaxed);
            started = 1;
        }
        if (a->bank_dir_b[0] != '\0' || a->bank_dir_a[0] != '\0') {
            a->pending_path[PS_LAYER_B][0] = '\0';
            a->pending_roll[PS_LAYER_B] = 1;
            a->pending_roll_rnd[PS_LAYER_B] = 1;
            atomic_store_explicit(&a->p->layer[PS_LAYER_B].swap_mute, 1, memory_order_relaxed);
            started = 1;
        }
        for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
            if (a->bank_dir_d[s][0] != '\0' || (a->custom_pool[s] && a->custom_pool[s]->len > 0)) {
                a->custom_swap_phase[s] = 0;
                if (atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed)) {
                    a->pending_path_d[s][0] = '\0';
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
    gtk_label_set_text(GTK_LABEL(a->status_label), "Rolled soundscape with Auto-Stretch");
}

/** @brief Master Auto: rotates Layer A (240s) and Layer B (150s) from Banks A/B; never alters Key/Mode/Layer D/Warmth. */
void on_master_auto_toggled(GtkToggleButton *btn, gpointer data) {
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
        for (int l = 0; l < PS_LAYER_COUNT; l++) {
            a->pending_roll[l] = 0;
            atomic_store_explicit(&a->p->layer[l].swap_mute, 0, memory_order_relaxed);
        }
        gtk_label_set_text(GTK_LABEL(a->status_label), "Master Auto Off");
    }
}

char *get_config_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "qscapes", NULL);
    g_mkdir_with_parents(dir, 0755);
    char *path = g_build_filename(dir, "config", NULL);
    g_free(dir);
    return path;
}

char *get_sessions_dir(LabApp *a) {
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

/** @brief Recursively removes a directory tree without spawning a shell or following symlinks. */
static void remove_dir_recursive(const char *dir_path) {
    if (!dir_path || dir_path[0] == '\0') {
        return;
    }
    GDir *d = g_dir_open(dir_path, 0, NULL);
    if (d) {
        const char *name = NULL;
        while ((name = g_dir_read_name(d)) != NULL) {
            char *full = g_build_filename(dir_path, name, NULL);
            struct stat st;
            if (lstat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
                remove_dir_recursive(full);
            } else {
                unlink(full);
            }
            g_free(full);
        }
        g_dir_close(d);
    }
    rmdir(dir_path);
}

/** @brief Removes the previously extracted session bundle temp directory if active. */
void cleanup_bundle_tmp_dir(LabApp *a) {
    if (!a || a->bundle_tmp_dir[0] == '\0') {
        return;
    }
    if (g_str_has_prefix(a->bundle_tmp_dir, "/tmp/qscapes_bundle_")) {
        remove_dir_recursive(a->bundle_tmp_dir);
    }
    a->bundle_tmp_dir[0] = '\0';
}

/** @brief Removes orphaned qscapes_bundle_<pid>_* dirs and qscapes_rec_<pid>_*.flac files from dead processes. */
void purge_stale_bundle_tmp_dirs(void) {
    const char *tmp_dir = g_get_tmp_dir();
    GDir *dir = g_dir_open(tmp_dir, 0, NULL);
    if (!dir) {
        return;
    }
    const char *ent;
    while ((ent = g_dir_read_name(dir)) != NULL) {
        int is_bundle = g_str_has_prefix(ent, "qscapes_bundle_");
        int is_rec = (!is_bundle && g_str_has_prefix(ent, "qscapes_rec_") && g_str_has_suffix(ent, ".flac"));
        if (!is_bundle && !is_rec) {
            continue;
        }
        const char *p = ent + (is_bundle ? strlen("qscapes_bundle_") : strlen("qscapes_rec_"));
        char *end = NULL;
        long pid = strtol(p, &end, 10);
        if (pid > 0 && end && *end == '_') {
            if (kill((pid_t)pid, 0) == -1 && errno == ESRCH) {
                char *full = g_build_filename(tmp_dir, ent, NULL);
                struct stat st;
                if (lstat(full, &st) == 0) {
                    if (is_bundle && S_ISDIR(st.st_mode)) {
                        remove_dir_recursive(full);
                    } else if (is_rec && S_ISREG(st.st_mode)) {
                        unlink(full);
                    }
                }
                g_free(full);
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
int resolve_session_audio_path(const char *extract_dir, const char *raw_val, const char *bank_dir, char *out_path, size_t out_sz) {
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
        } else if (g_str_has_prefix(want_base, "D1_") || g_str_has_prefix(want_base, "D2_") || g_str_has_prefix(want_base, "D3_")) {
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

/** @brief Registers an audio file for config or .qscapes archive bundling, deduplicating by source path. */
static int register_bundle_asset(GPtrArray *srcs, GPtrArray *refs, const char *src_path, const char *tag, int include_banks, char *out_ref, size_t out_sz) {
    out_ref[0] = '\0';
    if (!src_path || src_path[0] == '\0' || !g_file_test(src_path, G_FILE_TEST_IS_REGULAR)) {
        return 0;
    }
    if (include_banks) {
        if (g_str_has_prefix(src_path, "/tmp/qscapes_bundle_")) {
            return 0;
        }
        g_strlcpy(out_ref, src_path, out_sz);
        return 1;
    }
    for (guint i = 0; i < srcs->len; i++) {
        if (strcmp((const char *)g_ptr_array_index(srcs, i), src_path) == 0) {
            g_strlcpy(out_ref, (const char *)g_ptr_array_index(refs, i), out_sz);
            return 1;
        }
    }
    char *base = g_path_get_basename(src_path);
    char pfx[16];
    snprintf(pfx, sizeof(pfx), "%s_", tag);
    char cand[PS_PATH_MAX];
    for (int seq = 0; seq < 1000; seq++) {
        if (seq == 0) {
            if (g_str_has_prefix(base, pfx)) {
                snprintf(cand, sizeof(cand), "audio/%s", base);
            } else {
                snprintf(cand, sizeof(cand), "audio/%s_%s", tag, base);
            }
        } else {
            snprintf(cand, sizeof(cand), "audio/%s_%d_%s", tag, seq, base);
        }
        int clash = 0;
        for (guint j = 0; j < refs->len; j++) {
            if (strcmp((const char *)g_ptr_array_index(refs, j), cand) == 0) {
                clash = 1;
                break;
            }
        }
        if (!clash) {
            break;
        }
    }
    g_free(base);
    g_ptr_array_add(srcs, g_strdup(src_path));
    g_ptr_array_add(refs, g_strdup(cand));
    g_strlcpy(out_ref, cand, out_sz);
    return 1;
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

    GPtrArray *arc_srcs = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *arc_refs = g_ptr_array_new_with_free_func(g_free);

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
        fprintf(f, "last_session_path=%s\n", a->session_path);
    }

    char layer_ref[PS_LAYER_COUNT][PS_PATH_MAX];
    char custom_ref[PS_CUSTOM_SLOTS][PS_PATH_MAX];
    memset(layer_ref, 0, sizeof(layer_ref));
    memset(custom_ref, 0, sizeof(custom_ref));

    const char *slot_paths[4] = {a->layer_ui[0].file_path, a->layer_ui[1].file_path, a->custom_path[0], a->custom_path[1]};
    const char *slot_tags[4] = {"A", "B", "D1", "D2"};
    char *slot_refs[4] = {layer_ref[0], layer_ref[1], custom_ref[0], custom_ref[1]};

    for (int i = 0; i < 4; i++) {
        register_bundle_asset(arc_srcs, arc_refs, slot_paths[i], slot_tags[i], include_banks, slot_refs[i], PS_PATH_MAX);
    }

    fprintf(f, "win_idx=1\n");
    fprintf(f, "target_key=%d\n", atomic_load_explicit(&p->target_key, memory_order_relaxed));
    fprintf(f, "key_auto=%d\n", atomic_load_explicit(&p->key_auto, memory_order_relaxed));
    fprintf(f, "scale_mode=%d\n", atomic_load_explicit(&p->scale_mode, memory_order_relaxed));
    fprintf(f, "mode_auto=%d\n", atomic_load_explicit(&p->mode_auto, memory_order_relaxed));
    fprintf(f, "modal_sieve=%d\n", atomic_load_explicit(&p->modal_sieve, memory_order_relaxed));
    write_cfg_double(f, "ref_a_hz", "%.1f", atomic_load_explicit(&p->ref_a_hz, memory_order_relaxed));
    fprintf(f, "randomize=%d\n", atomic_load_explicit(&p->randomize, memory_order_relaxed));
    write_cfg_double(f, "breathe", "%.4f", atomic_load_explicit(&p->breathe, memory_order_relaxed));
    write_cfg_double(f, "tone_lfo", "%.4f", atomic_load_explicit(&p->tone_lfo, memory_order_relaxed));
    write_cfg_double(f, "swell_b", "%.4f", atomic_load_explicit(&p->swell_b, memory_order_relaxed));
    write_cfg_double(f, "drift_hold_sec", "%.2f", atomic_load_explicit(&p->drift_hold_sec, memory_order_relaxed));
    write_cfg_double(f, "mood_follow", "%.4f", atomic_load_explicit(&p->mood_follow, memory_order_relaxed));
    write_cfg_double(f, "volume", "%.4f", atomic_load_explicit(&p->volume, memory_order_relaxed));
    fprintf(f, "fx_target=%d\n", atomic_load_explicit(&p->fx_target, memory_order_relaxed));
    write_cfg_double(f, "rev_mix", "%.4f", atomic_load_explicit(&p->rev_mix, memory_order_relaxed));
    write_cfg_double(f, "rev_decay", "%.4f", atomic_load_explicit(&p->rev_decay, memory_order_relaxed));
    write_cfg_double(f, "dly_mix", "%.4f", atomic_load_explicit(&p->dly_mix, memory_order_relaxed));
    write_cfg_double(f, "dly_time_ms", "%.2f", atomic_load_explicit(&p->dly_time_ms, memory_order_relaxed));
    write_cfg_double(f, "dly_fb", "%.4f", atomic_load_explicit(&p->dly_fb, memory_order_relaxed));
    write_cfg_double(f, "space_tone", "%.4f", atomic_load_explicit(&p->space_tone, memory_order_relaxed));

    fprintf(f, "rain_on=%d\n", a->rain_mode);
    write_cfg_double(f, "rain_level", "%.4f", atomic_load_explicit(&p->rain_level, memory_order_relaxed));
    fprintf(f, "waves_on=%d\n", a->waves_mode);
    write_cfg_double(f, "waves_level", "%.4f", atomic_load_explicit(&p->waves_level, memory_order_relaxed));
    fprintf(f, "creek_on=%d\n", a->creek_mode);
    write_cfg_double(f, "creek_level", "%.4f", atomic_load_explicit(&p->creek_level, memory_order_relaxed));
    fprintf(f, "cymbal_on=%d\n", a->cymbal_mode);
    write_cfg_double(f, "cymbal_level", "%.4f", atomic_load_explicit(&p->cymbal_level, memory_order_relaxed));
    fprintf(f, "cymbal_nudge=%d\n", a->cymbal_nudge);
    fprintf(f, "cymbal_sync_mode=%d\n", a->cymbal_sync_mode);
    fprintf(f, "cymbal_sync_ratio=%d\n", a->cymbal_sync_ratio);

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        PsMelVoiceParams *vc = &p->mel_voice[v];
        const char *n = MEL_CFG_NAMES[v];
        char key[64];
        fprintf(f, "mel_%s_en=%d\n", n, a->mel_mode[v]);
        fprintf(f, "mel_%s_fx=%d\n", n, atomic_load_explicit(&vc->fx, memory_order_relaxed));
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
        fprintf(f, "%s_mute=%d\n", pfx, atomic_load_explicit(&cp->mute, memory_order_relaxed));
        fprintf(f, "%s_key_lock=%d\n", pfx, a->custom_key_mode[s]);
        fprintf(f, "%s_path=%s\n", pfx, custom_ref[s]);
        fprintf(f, "%s_loop=%d\n", pfx, atomic_load_explicit(&cp->loop, memory_order_relaxed));
        fprintf(f, "%s_fx=%d\n", pfx, atomic_load_explicit(&cp->fx, memory_order_relaxed));
        fprintf(f, "%s_wide=%d\n", pfx, atomic_load_explicit(&cp->wide, memory_order_relaxed));
        fprintf(f, "%s_on_drift=%d\n", pfx, atomic_load_explicit(&cp->on_drift, memory_order_relaxed));
        fprintf(f, "%s_repeats=%d\n", pfx, atomic_load_explicit(&cp->repeats, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_lvl", pfx);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&cp->level, memory_order_relaxed));
        snprintf(key, sizeof(key), "%s_spc", pfx);
        write_cfg_double(f, key, "%.2f", a->custom_accent_spc[s]);
        snprintf(key, sizeof(key), "%s_swap_sec", pfx);
        write_cfg_double(f, key, "%.1f", a->custom_swap_sec[s]);
        snprintf(key, sizeof(key), "%s_drift_len", pfx);
        write_cfg_double(f, key, "%.1f", a->custom_drift_len[s]);
        if (a->custom_pool[s] && a->custom_pool[s]->len > 0) {
            const char *tag = (s == 0) ? "D1" : "D2";
            guint p_out = 0;
            for (guint pi = 0; pi < a->custom_pool[s]->len; pi++) {
                char pref[PS_PATH_MAX];
                const char *pp = (const char *)g_ptr_array_index(a->custom_pool[s], pi);
                if (register_bundle_asset(arc_srcs, arc_refs, pp, tag, include_banks, pref, sizeof(pref))) {
                    fprintf(f, "%s_pool_%u=%s\n", pfx, p_out++, pref);
                }
            }
        }
    }

    fprintf(f, "master_auto=%d\n", a->master_auto);
    fprintf(f, "dur_min=%d\n", a->dur_min);
    fprintf(f, "song_fade=%d\n", a->song_fade);
    write_cfg_double(f, "play_elapsed_sec", "%.2f", a->play_elapsed_sec);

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
        snprintf(key, sizeof(key), "%s_pos", pfx);
        write_cfg_double(f, key, "%.4f", atomic_load_explicit(&lp->ui_pos_norm, memory_order_relaxed));
    }

    fflush(f);
    fclose(f);

    if (!cfg_mem) {
        g_ptr_array_unref(arc_srcs);
        g_ptr_array_unref(arc_refs);
        return -1;
    }

    if (include_banks) {
        g_ptr_array_unref(arc_srcs);
        g_ptr_array_unref(arc_refs);
        char tmp[PS_PATH_MAX];
        snprintf(tmp, sizeof(tmp), "%s.tmp.%d", path, (int)getpid());
        FILE *out = fopen(tmp, "wb");
        if (!out) {
            fprintf(stderr, "[QScapes] Config save open failed (%s): %s\n", tmp, strerror(errno));
            free(cfg_mem);
            return -1;
        }
        size_t w = fwrite(cfg_mem, 1, cfg_len, out);
        fclose(out);
        free(cfg_mem);
        if (w != cfg_len || rename(tmp, path) != 0) {
            fprintf(stderr, "[QScapes] Config save write/rename failed (%s): %s\n", path, strerror(errno));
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
        fprintf(stderr, "[QScapes] Session archive open failed (%s): %s\n", tmp_arc, archive_error_string(aw));
        archive_write_free(aw);
        free(cfg_mem);
        g_ptr_array_unref(arc_srcs);
        g_ptr_array_unref(arc_refs);
        unlink(tmp_arc);
        return -1;
    }

    int arc_err = bundle_write_mem_entry(aw, "session.cfg", cfg_mem, cfg_len);
    free(cfg_mem);

    for (guint i = 0; i < arc_srcs->len && arc_err == 0; i++) {
        arc_err = bundle_write_file_entry(aw, (const char *)g_ptr_array_index(arc_refs, i), (const char *)g_ptr_array_index(arc_srcs, i));
    }
    g_ptr_array_unref(arc_srcs);
    g_ptr_array_unref(arc_refs);

    if (archive_write_close(aw) != ARCHIVE_OK) {
        fprintf(stderr, "[QScapes] Session archive close failed (%s): %s\n", tmp_arc, archive_error_string(aw));
        arc_err = -1;
    }
    archive_write_free(aw);

    if (arc_err != 0 || rename(tmp_arc, path) != 0) {
        if (arc_err == 0) {
            fprintf(stderr, "[QScapes] Session archive rename failed (%s): %s\n", path, strerror(errno));
        }
        unlink(tmp_arc);
        return -1;
    }
    return 0;
}

void save_config(LabApp *a) {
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
    set_cymbal_mode(a, 0);
    set_cymbal_sync_mode(a, 0);
    set_cymbal_nudge(a, 0);
    set_cymbal_sync_ratio(a, 0);
    gtk_range_set_value(GTK_RANGE(a->cymbal_sc), 0.35);

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        set_mel_mode(a, v, 0);
        set_mel_fx_mode(a, v, 1);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(a->mel_rep_drop[v]), 0);
        gtk_range_set_value(GTK_RANGE(a->mel_lvl_sc[v]), 0.45);
        gtk_range_set_value(GTK_RANGE(a->mel_spc_sc[v]), 22.0);
    }
    gtk_range_set_value(GTK_RANGE(a->dis_sc), 0.35);
    gtk_range_set_value(GTK_RANGE(a->d_tone_sc), 14000.0);

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        a->pending_roll_d[s] = 0;
        a->custom_swap_phase[s] = 0;
        atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
        ps_engine_clear_custom(a->eng, s);
        clear_custom_pool(a, s, 0);
        a->custom_path[s][0] = '\0';
        a->custom_info_raw[s][0] = '\0';
        update_custom_file_label(a, s);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_mute_btn[s]), FALSE);
        set_custom_loop_mode(a, s, 0);
        set_custom_key_mode(a, s, 1);
        set_custom_fx_mode(a, s, 1);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_wide_btn[s]), FALSE);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(a->custom_rep_drop[s]), 0);
        gtk_range_set_value(GTK_RANGE(a->custom_lvl_sc[s]), 0.50);
        a->custom_accent_spc[s] = 22.0;
        a->custom_swap_sec[s] = 60.0;
        a->custom_drift_len[s] = 61.0;
        atomic_store_explicit(&a->p->custom[s].spacing, 22.0f, memory_order_relaxed);
        atomic_store_explicit(&a->p->custom[s].drift_len, 61.0f, memory_order_relaxed);
        sync_custom_timing_ui(a, s);
    }

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->sieve_btn), FALSE);
    set_ref_a_hz(a, 440.0);
    set_randomize_mode(a, 0);
    atomic_store_explicit(&a->p->balance, 0.0f, memory_order_relaxed);
    gtk_range_set_value(GTK_RANGE(a->brt_sc), 0.35);
    gtk_range_set_value(GTK_RANGE(a->tlfo_sc), 0.30);
    gtk_range_set_value(GTK_RANGE(a->swl_sc), 0.85);
    gtk_range_set_value(GTK_RANGE(a->drh_sc), 24.0);
    gtk_range_set_value(GTK_RANGE(a->vol_sc), 1.0);
    gtk_range_set_value(GTK_RANGE(a->mood_sc), 0.35);

    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->fxt_drop), 1);
    gtk_range_set_value(GTK_RANGE(a->rev_mix_sc), 0.48);
    gtk_range_set_value(GTK_RANGE(a->rev_dec_sc), 0.82);
    gtk_range_set_value(GTK_RANGE(a->dly_mix_sc), 0.36);
    gtk_range_set_value(GTK_RANGE(a->dly_ms_sc), 480.0);
    gtk_range_set_value(GTK_RANGE(a->dly_fb_sc), 0.55);
    gtk_range_set_value(GTK_RANGE(a->space_tone_sc), 0.60);

    a->vis_mood = 0.5f;
    if (a->mood_cloud_area) {
        gtk_widget_queue_draw(a->mood_cloud_area);
    }

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->auto_btn), FALSE);
    set_solo_target(a, 0);
    a->play_elapsed_sec = 0.0;
    a->last_play_us = 0;
    a->last_time_sig = -1;
    a->master_auto = 0;
    a->key_auto_sec = 0.0;
    a->mode_auto_sec = 0.0;
    a->swap_cooldown_sec = 0.0;
    a->pending_key_auto = 0;
    a->pending_mode_auto = 0;
    a->key_defer_sec = 0.0;
    a->mode_defer_sec = 0.0;
    a->auto_a_sec = 0.0;
    a->auto_b_sec = 0.0;
    atomic_store_explicit(&a->p->key_auto, 0, memory_order_relaxed);
    atomic_store_explicit(&a->p->mode_auto, 0, memory_order_relaxed);
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        a->auto_d_sec[s] = 0.0;
        a->last_cust_accent_done[s] = 0u;
    }
}

enum { PS_PEND_NONE = 0, PS_PEND_NEW, PS_PEND_LOAD, PS_PEND_PREV, PS_PEND_NEXT, PS_PEND_CLOSE };

static inline uint64_t fnv_u32(uint64_t h, uint32_t v) {
    for (int i = 0; i < 4; i++) {
        h ^= (uint64_t)((v >> (i * 8)) & 0xFFu);
        h *= 1099511628211ULL;
    }
    return h;
}

static inline uint64_t fnv_f32(uint64_t h, float v) {
    return fnv_u32(h, (uint32_t)(int32_t)llround((double)v * 1000.0));
}

static inline uint64_t fnv_str(uint64_t h, const char *s) {
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            h ^= (uint64_t)(*p);
            h *= 1099511628211ULL;
        }
    }
    h ^= 0xFFu;
    return h * 1099511628211ULL;
}

/** @brief Computes a deterministic FNV-1a hash of all persisted session settings and playlists (ignoring playhead/auto-drift ticks). */
static uint64_t session_state_hash(LabApp *a) {
    if (!a || !a->p) {
        return 0u;
    }
    PsParams *p = a->p;
    uint64_t h = 14695981039346656037ULL;

    int key_auto = atomic_load_explicit(&p->key_auto, memory_order_relaxed) ? 1 : 0;
    int mode_auto = atomic_load_explicit(&p->mode_auto, memory_order_relaxed) ? 1 : 0;
    int lead_on = (a->custom_key_mode[0] == 2 || a->custom_key_mode[1] == 2);
    h = fnv_u32(h, (uint32_t)key_auto);
    if (!key_auto && !lead_on) {
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&p->target_key, memory_order_relaxed));
    }
    h = fnv_u32(h, (uint32_t)mode_auto);
    if (!mode_auto) {
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&p->scale_mode, memory_order_relaxed));
    }
    h = fnv_u32(h, (uint32_t)atomic_load_explicit(&p->modal_sieve, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->ref_a_hz, memory_order_relaxed));
    h = fnv_u32(h, (uint32_t)atomic_load_explicit(&p->randomize, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->breathe, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->tone_lfo, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->swell_b, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->drift_hold_sec, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->mood_follow, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->volume, memory_order_relaxed));
    h = fnv_u32(h, (uint32_t)atomic_load_explicit(&p->fx_target, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->rev_mix, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->rev_decay, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->dly_mix, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->dly_time_ms, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->dly_fb, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->space_tone, memory_order_relaxed));

    h = fnv_u32(h, (uint32_t)a->rain_mode);
    h = fnv_f32(h, atomic_load_explicit(&p->rain_level, memory_order_relaxed));
    h = fnv_u32(h, (uint32_t)a->waves_mode);
    h = fnv_f32(h, atomic_load_explicit(&p->waves_level, memory_order_relaxed));
    h = fnv_u32(h, (uint32_t)a->creek_mode);
    h = fnv_f32(h, atomic_load_explicit(&p->creek_level, memory_order_relaxed));
    h = fnv_u32(h, (uint32_t)a->cymbal_mode);
    h = fnv_u32(h, (uint32_t)a->cymbal_sync_mode);
    h = fnv_u32(h, (uint32_t)a->cymbal_nudge);
    h = fnv_u32(h, (uint32_t)a->cymbal_sync_ratio);
    h = fnv_f32(h, atomic_load_explicit(&p->cymbal_level, memory_order_relaxed));

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        PsMelVoiceParams *vc = &p->mel_voice[v];
        h = fnv_u32(h, (uint32_t)a->mel_mode[v]);
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&vc->fx, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&vc->repeats, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&vc->level, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&vc->spacing, memory_order_relaxed));
    }
    h = fnv_f32(h, atomic_load_explicit(&p->layer_d_dissolve, memory_order_relaxed));
    h = fnv_f32(h, atomic_load_explicit(&p->layer_d_tone_hz, memory_order_relaxed));

    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        PsCustomParams *cp = &p->custom[s];
        if (a->custom_pool[s] && a->custom_pool[s]->len > 0) {
            h = fnv_u32(h, (uint32_t)a->custom_pool[s]->len);
            for (guint pi = 0; pi < a->custom_pool[s]->len; pi++) {
                h = fnv_str(h, (const char *)g_ptr_array_index(a->custom_pool[s], pi));
            }
        } else {
            h = fnv_u32(h, 0u);
            h = fnv_str(h, a->custom_path[s]);
        }
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&cp->mute, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&cp->loop, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)a->custom_key_mode[s]);
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&cp->fx, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&cp->wide, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&cp->on_drift, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&cp->repeats, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&cp->level, memory_order_relaxed));
        h = fnv_f32(h, (float)a->custom_accent_spc[s]);
        h = fnv_f32(h, (float)a->custom_swap_sec[s]);
        h = fnv_f32(h, (float)a->custom_drift_len[s]);
    }

    h = fnv_u32(h, (uint32_t)a->master_auto);
    h = fnv_u32(h, (uint32_t)a->dur_min);
    h = fnv_u32(h, (uint32_t)a->song_fade);

    for (int l = 0; l < PS_LAYER_COUNT; l++) {
        PsLayerParams *lp = &p->layer[l];
        if (!a->master_auto) {
            h = fnv_str(h, a->layer_ui[l].file_path);
            h = fnv_f32(h, atomic_load_explicit(&lp->stretch, memory_order_relaxed));
        }
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&lp->mute, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&lp->freeze, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&lp->ping_pong, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&lp->key_lock, memory_order_relaxed));
        h = fnv_u32(h, (uint32_t)atomic_load_explicit(&lp->drift_on, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&lp->level, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&lp->pitch_semi, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&lp->tone_hz, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&lp->hpf_hz, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&lp->shimmer, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&lp->fifth, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&lp->sub_oct, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&lp->trim_start, memory_order_relaxed));
        h = fnv_f32(h, atomic_load_explicit(&lp->trim_end, memory_order_relaxed));
    }
    return h;
}

/** @brief Records the current session state as clean (saved/loaded baseline). */
void mark_session_clean(LabApp *a) {
    if (a) {
        a->saved_session_hash = session_state_hash(a);
    }
}

/** @brief Returns 1 if session settings or playlists differ from the last saved/loaded baseline. */
int is_session_dirty(LabApp *a) {
    if (!a || !a->p) {
        return 0;
    }
    return (session_state_hash(a) != a->saved_session_hash) ? 1 : 0;
}

static void confirm_unsaved_session(LabApp *a, int act);

/** @brief Executes session reset to defaults without prompting. */
static void do_new_session(LabApp *a) {
    on_stop_clicked(NULL, a);
    trash_rescue_file(a, a->layer_ui[PS_LAYER_A].file_path, "A");
    trash_rescue_file(a, a->layer_ui[PS_LAYER_B].file_path, "B");
    trash_rescue_file(a, a->custom_path[0], "D1");
    trash_rescue_file(a, a->custom_path[1], "D2");
    clear_custom_pool(a, 0, 1);
    clear_custom_pool(a, 1, 1);
    cleanup_bundle_tmp_dir(a);
    a->config_loading = 1;
    reset_to_defaults(a);
    a->session_name[0] = '\0';
    a->session_path[0] = '\0';
    a->config_loading = 0;
    update_window_title(a);
    update_test_buttons(a);
    mark_session_clean(a);
    save_config(a);
    if (a->client) {
        set_status_bar_err(a, 0);
        gtk_label_set_markup(GTK_LABEL(a->status_label), "<span weight='600'>QScapes Ready</span>  ·  Session cleared to defaults");
    } else {
        set_status_err(a, "JACK Offline");
    }
}

/** @brief One-click handler to unload the current session and reset all controls to defaults. */
void on_new_session_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    confirm_unsaved_session(a, PS_PEND_NEW);
}

/** @brief Loads config or single-file bundled session from path; unpacks bundles to /tmp and cleans up immediately.
 *  @return 0 on success, -1 on failure. */
int load_config_from_path(LabApp *a, const char *path, int is_session) {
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
                            int dr;
                            while ((dr = archive_read_data_block(ar, &buff, &size, &offset)) == ARCHIVE_OK) {
                                if (fwrite(buff, 1, size, ef) != size) {
                                    fprintf(stderr, "[QScapes] Session extract write error (%s): %s\n", out_p, strerror(errno));
                                    break;
                                }
                            }
                            if (dr != ARCHIVE_EOF && dr != ARCHIVE_OK) {
                                fprintf(stderr, "[QScapes] Session archive read error (%s): %s\n", epath, archive_error_string(ar));
                            }
                            fclose(ef);
                        } else {
                            fprintf(stderr, "[QScapes] Session extract open failed (%s): %s\n", out_p, strerror(errno));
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
        if (is_session) {
            fprintf(stderr, "[QScapes] Session config open failed (%s): %s\n", cfg_file, strerror(errno));
        }
        if (extract_dir[0] != '\0') {
            remove_dir_recursive(extract_dir);
        }
        return -1;
    }

    a->config_loading = 1;
    if (is_session) {
        reset_to_defaults(a);
    }

    int got_master_vol = 0;
    int got_fifth[PS_LAYER_COUNT] = {0, 0};
    float saved_pos[PS_LAYER_COUNT] = {-1.0f, -1.0f};
    int pool_missing[PS_CUSTOM_SLOTS] = {0, 0};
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
        } else if (!is_session && strcmp(k, "last_session_path") == 0) {
            g_strlcpy(a->session_path, v, sizeof(a->session_path));
        } else if (!is_session && strcmp(k, "sessions_dir") == 0) {
            g_strlcpy(a->sessions_dir, v, sizeof(a->sessions_dir));
        } else if (!is_session && strcmp(k, "last_dir_out") == 0) {
            g_strlcpy(a->last_dir_out, v, sizeof(a->last_dir_out));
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
        } else if (strcmp(k, "ref_a_hz") == 0) {
            set_ref_a_hz(a, parse_cfg_double(v));
        } else if (strcmp(k, "randomize") == 0) {
            set_randomize_mode(a, atoi(v));
        } else if (strcmp(k, "fx_target") == 0 || strcmp(k, "route_mode") == 0) {
            int rm = atoi(v);
            if (rm >= 0 && rm <= 2) {
                gtk_drop_down_set_selected(GTK_DROP_DOWN(a->fxt_drop), (guint)rm);
            }
        } else if (strcmp(k, "breathe") == 0 || strcmp(k, "bright") == 0) {
            gtk_range_set_value(GTK_RANGE(a->brt_sc), parse_cfg_double(v));
        } else if (strcmp(k, "tone_lfo") == 0) {
            gtk_range_set_value(GTK_RANGE(a->tlfo_sc), parse_cfg_double(v));
        } else if (strcmp(k, "swell_b") == 0 || strcmp(k, "swell") == 0) {
            gtk_range_set_value(GTK_RANGE(a->swl_sc), parse_cfg_double(v));
        } else if (strcmp(k, "drift_hold_sec") == 0 || strcmp(k, "drift_hold") == 0) {
            gtk_range_set_value(GTK_RANGE(a->drh_sc), parse_cfg_double(v));
        } else if (strcmp(k, "mood_follow") == 0) {
            gtk_range_set_value(GTK_RANGE(a->mood_sc), parse_cfg_double(v));
        } else if (strcmp(k, "master_auto") == 0 || strcmp(k, "auto_rotate") == 0) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->auto_btn), atoi(v) != 0);
        } else if (strcmp(k, "dur_min") == 0) {
            gtk_range_set_value(GTK_RANGE(a->dur_sc), parse_cfg_double(v));
        } else if (strcmp(k, "song_fade") == 0 || strcmp(k, "fade_enabled") == 0) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fade_btn), atoi(v) != 0);
        } else if (strcmp(k, "play_elapsed_sec") == 0) {
            double pe = parse_cfg_double(v);
            a->play_elapsed_sec = (pe > 0.0) ? pe : 0.0;
            a->last_play_us = 0;
            a->last_time_sig = -1;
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
        } else if (strcmp(k, "cymbal_on") == 0) {
            set_cymbal_mode(a, atoi(v));
        } else if (strcmp(k, "cymbal_level") == 0) {
            gtk_range_set_value(GTK_RANGE(a->cymbal_sc), parse_cfg_double(v));
        } else if (strcmp(k, "cymbal_nudge") == 0) {
            set_cymbal_nudge(a, atoi(v));
        } else if (strcmp(k, "cymbal_sync_mode") == 0) {
            set_cymbal_sync_mode(a, atoi(v));
        } else if (strcmp(k, "cymbal_sync_ratio") == 0) {
            set_cymbal_sync_ratio(a, atoi(v));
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
        } else if (strcmp(k, "space_tone") == 0) {
            gtk_range_set_value(GTK_RANGE(a->space_tone_sc), parse_cfg_double(v));
        } else if (strcmp(k, "mel_mode") == 0) {
            int mm = atoi(v);
            if (mm >= 1 && mm <= PS_MEL_VOICE_COUNT) {
                set_mel_mode(a, mm - 1, 1);
            }
        } else if (strcmp(k, "mel_fx") == 0) {
            int fxm = atoi(v);
            for (int mv = 0; mv < PS_MEL_VOICE_COUNT; mv++) {
                set_mel_fx_mode(a, mv, fxm);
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
                        set_mel_fx_mode(a, mv, atoi(v));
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
                    if (ui_load_custom_slot(a, s, resolved, info, sizeof(info)) == 0) {
                        g_strlcpy(a->custom_path[s], resolved, sizeof(a->custom_path[s]));
                        g_strlcpy(a->custom_info_raw[s], info, sizeof(a->custom_info_raw[s]));
                        update_custom_file_label(a, s);
                    }
                }
            } else if (strncmp(sub, "pool_", 5) == 0) {
                char resolved[PS_PATH_MAX];
                if (resolve_session_audio_path(extract_dir, v, a->bank_dir_d[s], resolved, sizeof(resolved))) {
                    if (!a->custom_pool[s]) {
                        a->custom_pool[s] = g_ptr_array_new_with_free_func(g_free);
                    }
                    if (!path_in_custom_pool(a, s, resolved)) {
                        g_ptr_array_add(a->custom_pool[s], g_strdup(resolved));
                    }
                } else if (v[0] != '\0') {
                    pool_missing[s]++;
                }
            } else if (strcmp(sub, "mute") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_mute_btn[s]), atoi(v) != 0);
            } else if (strcmp(sub, "loop") == 0) {
                if (atoi(v) != 0) {
                    set_custom_loop_mode(a, s, 1);
                } else if (a->custom_loop_mode[s] == 1) {
                    set_custom_loop_mode(a, s, 0);
                }
            } else if (strcmp(sub, "key_lock") == 0) {
                set_custom_key_mode(a, s, atoi(v));
            } else if (strcmp(sub, "fx") == 0) {
                set_custom_fx_mode(a, s, atoi(v));
            } else if (strcmp(sub, "wide") == 0) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->custom_wide_btn[s]), atoi(v) != 0);
            } else if (strcmp(sub, "on_drift") == 0) {
                if (atoi(v) != 0) {
                    if (a->custom_loop_mode[s] != 1) {
                        set_custom_loop_mode(a, s, 2);
                    }
                } else if (a->custom_loop_mode[s] == 2) {
                    set_custom_loop_mode(a, s, 0);
                }
            } else if (strcmp(sub, "repeats") == 0) {
                int rep = atoi(v) - 1;
                if (rep >= 0 && rep < 3) {
                    gtk_drop_down_set_selected(GTK_DROP_DOWN(a->custom_rep_drop[s]), (guint)rep);
                }
            } else if (strcmp(sub, "lvl") == 0 || strcmp(sub, "level") == 0) {
                gtk_range_set_value(GTK_RANGE(a->custom_lvl_sc[s]), parse_cfg_double(v));
            } else if (strcmp(sub, "spc") == 0 || strcmp(sub, "spacing") == 0) {
                double av = parse_cfg_double(v);
                if (av < 1.0) {
                    av = 1.0;
                }
                if (av > 60.0) {
                    av = 60.0;
                }
                a->custom_accent_spc[s] = av;
                atomic_store_explicit(&a->p->custom[s].spacing, (float)av, memory_order_relaxed);
            } else if (strcmp(sub, "swap_sec") == 0) {
                double sv = parse_cfg_double(v);
                if (sv < 1.0) {
                    sv = 1.0;
                }
                if (sv > 241.0) {
                    sv = 241.0;
                }
                a->custom_swap_sec[s] = sv;
            } else if (strcmp(sub, "drift_len") == 0) {
                double dl = parse_cfg_double(v);
                if (dl < 4.0) {
                    dl = 4.0;
                }
                if (dl > 61.0) {
                    dl = 61.0;
                }
                a->custom_drift_len[s] = dl;
                atomic_store_explicit(&a->p->custom[s].drift_len, (float)dl, memory_order_relaxed);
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
            } else if (strcmp(sub, "pos") == 0) {
                float pv = (float)parse_cfg_double(v);
                if (pv < 0.0f) {
                    pv = 0.0f;
                }
                if (pv > 1.0f) {
                    pv = 1.0f;
                }
                saved_pos[idx] = pv;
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
        if (saved_pos[l] >= 0.0f && atomic_load_explicit(&a->p->layer[l].ui_loaded, memory_order_relaxed)) {
            float t_lo = atomic_load_explicit(&a->p->layer[l].trim_start, memory_order_relaxed);
            float t_hi = atomic_load_explicit(&a->p->layer[l].trim_end, memory_order_relaxed);
            float pv = saved_pos[l];
            if (pv < t_lo) {
                pv = t_lo;
            }
            if (pv > t_hi) {
                pv = t_hi;
            }
            atomic_store_explicit(&a->p->layer[l].seek_req, pv, memory_order_relaxed);
            atomic_store_explicit(&a->p->layer[l].ui_pos_norm, pv, memory_order_relaxed);
            a->layer_ui[l].vis_pos = pv;
            gtk_widget_queue_draw(a->layer_ui[l].pos_area);
        }
    }
    for (int s = 0; s < PS_CUSTOM_SLOTS; s++) {
        sync_custom_timing_ui(a, s);
        if (a->custom_pool[s] && a->custom_pool[s]->len > 0) {
            if (a->custom_path[s][0] == '\0' || !path_in_custom_pool(a, s, a->custom_path[s])) {
                const char *fp = (const char *)g_ptr_array_index(a->custom_pool[s], 0);
                char info[256];
                if (ui_load_custom_slot(a, s, fp, info, sizeof(info)) == 0) {
                    g_strlcpy(a->custom_path[s], fp, sizeof(a->custom_path[s]));
                    g_strlcpy(a->custom_info_raw[s], info, sizeof(a->custom_info_raw[s]));
                }
            }
            a->custom_pool_idx[s] = -1;
            update_custom_file_label(a, s);
        }
        if (pool_missing[s] > 0) {
            if (!a->custom_pool[s] || a->custom_pool[s]->len == 0) {
                set_status_err(a, (s == 0) ? "Layer D1 playlist files not found — switched back to Bank D1"
                                           : "Layer D2 playlist files not found — switched back to Bank D2");
            } else {
                char msg[128];
                snprintf(msg, sizeof(msg), "%d missing %s skipped in Layer %s playlist", pool_missing[s], (pool_missing[s] == 1) ? "clip" : "clips",
                         (s == 0) ? "D1" : "D2");
                set_status_kv(a, "Playlist restored:", msg);
            }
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

void load_config(LabApp *a) {
    char *path = get_config_path();
    load_config_from_path(a, path, 0);
    g_free(path);
}

static void run_pending_session_action(LabApp *a, int act);

/** @brief Saves the active QScapes session to the chosen .qscapes file and persists its name. */
static void on_save_session_finish(GObject *src, GAsyncResult *res, gpointer data) {
    LabApp *a = (LabApp *)data;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        a->pending_after_save = PS_PEND_NONE;
        return;
    }
    if (!file) {
        a->pending_after_save = PS_PEND_NONE;
        return;
    }
    char *raw_path = g_file_get_path(file);
    g_object_unref(file);
    if (!raw_path) {
        a->pending_after_save = PS_PEND_NONE;
        return;
    }

    const char *slash = strrchr(raw_path, '/');
    const char *dot = strrchr(raw_path, '.');
    char *path = (dot && (!slash || dot > slash) && g_ascii_strcasecmp(dot, ".qscapes") == 0) ? g_strdup(raw_path) : g_strdup_printf("%s.qscapes", raw_path);
    g_free(raw_path);

    const char *base = strrchr(path, '/');
    base = base ? (base + 1) : path;
    int saved_ok = (save_config_to_path(a, path, 0) == 0);
    if (saved_ok) {
        g_strlcpy(a->session_name, base, sizeof(a->session_name));
        g_strlcpy(a->session_path, path, sizeof(a->session_path));
        update_window_title(a);
        mark_session_clean(a);
        save_config(a);
        set_status_kv(a, "Saved session:", base);
    } else {
        set_status_kv(a, "Failed to save session:", base);
        set_status_bar_err(a, 1);
    }
    g_free(path);

    int act = a->pending_after_save;
    a->pending_after_save = PS_PEND_NONE;
    if (saved_ok && act != PS_PEND_NONE) {
        run_pending_session_action(a, act);
    }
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
            mark_session_clean(a);
            save_config(a);
            set_status_kv(a, "Saved session:", a->session_name);
        } else {
            set_status_kv(a, "Failed to save session:", a->session_name);
            set_status_bar_err(a, 1);
        }
    } else if (choice == 1) {
        open_save_session_dialog(a);
    }
}

/** @brief Quick-saves the active session without confirmation (Ctrl+S), or opens Save As if unnamed. */
void quick_save_session(LabApp *a) {
    if (!a || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    if (a->session_name[0] != '\0' && a->session_path[0] != '\0') {
        if (save_config_to_path(a, a->session_path, 0) == 0) {
            mark_session_clean(a);
            save_config(a);
            set_status_kv(a, "Quick-saved session:", a->session_name);
        } else {
            set_status_kv(a, "Failed to save session:", a->session_name);
            set_status_bar_err(a, 1);
        }
        return;
    }
    open_save_session_dialog(a);
}

/** @brief Prompts to overwrite an active session (Save / Save As... / Cancel), or opens Save As directly. */
void on_save_session_clicked(GtkButton *btn, gpointer data) {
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
    if (load_config_from_path(a, path, 1) == 0) {
        g_strlcpy(a->session_name, base, sizeof(a->session_name));
        g_strlcpy(a->session_path, path, sizeof(a->session_path));
        update_window_title(a);
        mark_session_clean(a);
        save_config(a);
        set_status_kv(a, "Loaded session:", base);
    } else {
        set_status_kv(a, "Failed to load session:", base);
        set_status_bar_err(a, 1);
    }
    g_free(path);
}

/** @brief Opens the Load Session file chooser dialog directly. */
static void do_load_session_dialog(LabApp *a) {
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

void on_load_session_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    confirm_unsaved_session(a, PS_PEND_LOAD);
}

/** @brief Steps backward (delta < 0) or forward (delta > 0) through sorted .qscapes files in the Sessions folder, wrapping at ends. */
static void step_session(LabApp *a, int delta) {
    if (!a || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    if (ps_engine_rec_status(a->eng, NULL, NULL)) {
        set_status_err(a, "Stop live recording before switching sessions.");
        return;
    }

    char *sdir = get_sessions_dir(a);
    GDir *d = g_dir_open(sdir, 0, NULL);
    if (!d) {
        g_free(sdir);
        set_status_err(a, "Could not open Sessions folder.");
        return;
    }

    GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
    const char *name = NULL;
    while ((name = g_dir_read_name(d)) != NULL) {
        if (name[0] == '.') {
            continue;
        }
        const char *dot = strrchr(name, '.');
        if (!dot || g_ascii_strcasecmp(dot, ".qscapes") != 0) {
            continue;
        }
        char *full = g_build_filename(sdir, name, NULL);
        if (g_file_test(full, G_FILE_TEST_IS_REGULAR)) {
            g_ptr_array_add(files, full);
        } else {
            g_free(full);
        }
    }
    g_dir_close(d);
    g_free(sdir);

    if (files->len == 0) {
        g_ptr_array_unref(files);
        set_status_kv(a, "Sessions:", "No .qscapes files found in Sessions folder");
        return;
    }

    g_ptr_array_sort(files, cmp_path_ptr);
    int n = (int)files->len;
    int cur_idx = -1;
    for (int i = 0; i < n; i++) {
        const char *p = (const char *)g_ptr_array_index(files, (guint)i);
        if (a->session_path[0] != '\0' && strcmp(p, a->session_path) == 0) {
            cur_idx = i;
            break;
        }
        if (a->session_name[0] != '\0') {
            const char *b = strrchr(p, '/');
            b = b ? (b + 1) : p;
            if (strcmp(b, a->session_name) == 0) {
                cur_idx = i;
                break;
            }
        }
    }

    int target;
    if (cur_idx < 0) {
        target = (delta >= 0) ? 0 : (n - 1);
    } else {
        target = (cur_idx + delta) % n;
        if (target < 0) {
            target += n;
        }
    }

    const char *chosen = (const char *)g_ptr_array_index(files, (guint)target);
    if (n == 1 && cur_idx == 0) {
        g_ptr_array_unref(files);
        set_status_kv(a, "Sessions:", "Only 1 session in Sessions folder");
        return;
    }

    int was_playing = atomic_load_explicit(&a->p->playing, memory_order_relaxed) ? 1 : 0;
    on_stop_clicked(NULL, a);

    const char *base = strrchr(chosen, '/');
    base = base ? (base + 1) : chosen;
    if (load_config_from_path(a, chosen, 1) == 0) {
        g_strlcpy(a->session_name, base, sizeof(a->session_name));
        g_strlcpy(a->session_path, chosen, sizeof(a->session_path));
        update_window_title(a);
        mark_session_clean(a);
        save_config(a);
        if (was_playing && a->play_btn && gtk_widget_get_sensitive(a->play_btn)) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->play_btn), TRUE);
        }
        char disp[256];
        g_strlcpy(disp, base, sizeof(disp));
        char *dot = strrchr(disp, '.');
        if (dot && g_ascii_strcasecmp(dot, ".qscapes") == 0) {
            *dot = '\0';
        }
        char msg[320];
        snprintf(msg, sizeof(msg), "%s  (%d/%d)", disp, target + 1, n);
        set_status_kv(a, "Session:", msg);
    } else {
        set_status_kv(a, "Failed to load session:", base);
        set_status_bar_err(a, 1);
    }

    g_ptr_array_unref(files);
}

/** @brief Executes a deferred session navigation or close action after Save/Discard confirmation. */
static void run_pending_session_action(LabApp *a, int act) {
    if (!a) {
        return;
    }
    switch (act) {
    case PS_PEND_NEW:
        do_new_session(a);
        break;
    case PS_PEND_LOAD:
        do_load_session_dialog(a);
        break;
    case PS_PEND_PREV:
        step_session(a, -1);
        break;
    case PS_PEND_NEXT:
        step_session(a, 1);
        break;
    case PS_PEND_CLOSE:
        a->force_close = 1;
        if (a->window) {
            gtk_window_close(GTK_WINDOW(a->window));
        }
        break;
    default:
        break;
    }
}

typedef struct {
    LabApp *app;
    int act;
} UnsavedCtx;

static void on_unsaved_prompt_finish(GObject *src, GAsyncResult *res, gpointer data) {
    UnsavedCtx *ctx = (UnsavedCtx *)data;
    LabApp *a = ctx->app;
    int act = ctx->act;
    g_free(ctx);

    GError *err = NULL;
    int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (choice == 0) {
        if (a->session_name[0] != '\0' && a->session_path[0] != '\0') {
            if (save_config_to_path(a, a->session_path, 0) == 0) {
                mark_session_clean(a);
                save_config(a);
                set_status_kv(a, "Saved session:", a->session_name);
                run_pending_session_action(a, act);
            } else {
                set_status_kv(a, "Failed to save session:", a->session_name);
                set_status_bar_err(a, 1);
            }
        } else {
            a->pending_after_save = act;
            open_save_session_dialog(a);
        }
    } else if (choice == 1) {
        run_pending_session_action(a, act);
    }
}

/** @brief Prompts to Save/Discard/Cancel when unsaved session changes exist before running act. */
static void confirm_unsaved_session(LabApp *a, int act) {
    if (!a) {
        return;
    }
    if (!is_session_dirty(a)) {
        run_pending_session_action(a, act);
        return;
    }
    GtkAlertDialog *dlg = gtk_alert_dialog_new("Unsaved Session Changes");
    char *detail;
    if (a->session_name[0] != '\0') {
        detail = g_strdup_printf("Save changes to '%s' before continuing?", a->session_name);
    } else {
        detail = g_strdup("Save changes to the current unsaved session before continuing?");
    }
    gtk_alert_dialog_set_detail(dlg, detail);
    g_free(detail);
    const char *const btns[] = {"Save Session", "Discard", "Cancel", NULL};
    gtk_alert_dialog_set_buttons(dlg, btns);
    gtk_alert_dialog_set_default_button(dlg, 0);
    gtk_alert_dialog_set_cancel_button(dlg, 2);
    gtk_alert_dialog_set_modal(dlg, TRUE);
    UnsavedCtx *ctx = (UnsavedCtx *)g_malloc0(sizeof(UnsavedCtx));
    ctx->app = a;
    ctx->act = act;
    gtk_alert_dialog_choose(dlg, GTK_WINDOW(a->window), NULL, on_unsaved_prompt_finish, ctx);
    g_object_unref(dlg);
}

/** @brief Guards window close against active Export/Recording and Unsaved Session changes. */
gboolean on_window_close_request(GtkWindow *win, gpointer data) {
    (void)win;
    LabApp *a = (LabApp *)data;
    if (!a || a->force_close) {
        return FALSE;
    }
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        set_status_err(a, "Export in progress — cancel or wait for export to finish before closing.");
        return TRUE;
    }
    if (ps_engine_rec_status(a->eng, NULL, NULL)) {
        set_status_err(a, "Live recording active — press Stop to save or discard before closing.");
        return TRUE;
    }
    if (!is_session_dirty(a)) {
        return FALSE;
    }
    confirm_unsaved_session(a, PS_PEND_CLOSE);
    return TRUE;
}

/** @brief Loads the previous session in the Sessions folder (wraps around). */
void on_prev_session_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    if (ps_engine_rec_status(a->eng, NULL, NULL)) {
        set_status_err(a, "Stop live recording before switching sessions.");
        return;
    }
    confirm_unsaved_session(a, PS_PEND_PREV);
}

/** @brief Loads the next session in the Sessions folder (wraps around). */
void on_next_session_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    if (ps_engine_rec_status(a->eng, NULL, NULL)) {
        set_status_err(a, "Stop live recording before switching sessions.");
        return;
    }
    confirm_unsaved_session(a, PS_PEND_NEXT);
}
