/**
 * @file ui_trash.c
 * @brief Managed Session Audio Trash rescue, date-clustered multi-select dialog,
 *        and persistent restore tracking for QScapes.
 */

#include "ui_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/** @brief Returns the managed ~/.config/qscapes/trash directory path (creating it if needed). */
static char *get_trash_dir(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "qscapes", "trash", NULL);
    g_mkdir_with_parents(dir, 0755);
    return dir;
}

/** @brief Descending lexicographical comparator so YYYYMMDD_HHMMSS trash files sort newest-first. */
static gint cmp_str_desc(gconstpointer a, gconstpointer b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sb, sa);
}

/** @brief Scans ~/.config/qscapes/trash for regular audio files sorted newest-first. */
static GPtrArray *list_trash_files(const char *tdir) {
    GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
    GDir *d = g_dir_open(tdir, 0, NULL);
    if (!d) {
        return files;
    }
    const char *name = NULL;
    while ((name = g_dir_read_name(d)) != NULL) {
        if (name[0] == '.' || !is_audio_ext(name)) {
            continue;
        }
        char *full = g_build_filename(tdir, name, NULL);
        if (g_file_test(full, G_FILE_TEST_IS_REGULAR)) {
            g_ptr_array_add(files, g_strdup(name));
        }
        g_free(full);
    }
    g_dir_close(d);
    g_ptr_array_sort(files, cmp_str_desc);
    return files;
}

/** @brief Loads persistent restored-target bitmasks (A=1, B=2, D1=4, D2=8) from ~/.config/qscapes/trash/state. */
static GHashTable *trash_state_load(const char *tdir) {
    GHashTable *ht = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    char *sp = g_build_filename(tdir, "state", NULL);
    FILE *f = fopen(sp, "r");
    g_free(sp);
    if (!f) {
        return ht;
    }
    char line[PS_PATH_MAX];
    while (fgets(line, sizeof(line), f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) {
            *nl = '\0';
        }
        char *eq = strrchr(line, '=');
        if (!eq || eq == line) {
            continue;
        }
        *eq = '\0';
        int mask = atoi(eq + 1) & 0x0F;
        if (mask != 0) {
            g_hash_table_replace(ht, g_strdup(line), GINT_TO_POINTER(mask));
        }
    }
    fclose(f);
    return ht;
}

/** @brief Atomically writes ~/.config/qscapes/trash/state, pruning any entries not in valid_files. */
static void trash_state_save(const char *tdir, GHashTable *ht, GPtrArray *valid_files) {
    char *sp = g_build_filename(tdir, "state", NULL);
    char tmp[PS_PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s.tmp.%d", sp, (int)getpid());
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        g_free(sp);
        return;
    }
    if (ht && valid_files) {
        for (guint i = 0; i < valid_files->len; i++) {
            const char *fname = (const char *)g_ptr_array_index(valid_files, i);
            int mask = GPOINTER_TO_INT(g_hash_table_lookup(ht, fname)) & 0x0F;
            if (mask != 0) {
                fprintf(f, "%s=%d\n", fname, mask);
            }
        }
    }
    fclose(f);
    if (rename(tmp, sp) != 0) {
        unlink(tmp);
    }
    g_free(sp);
}

/** @brief Records target layer bit (0=A, 1=B, 2=D1, 3=D2) as restored for fname on disk. */
static void trash_state_mark(const char *tdir, const char *fname, int target) {
    if (!tdir || !fname || target < 0 || target > 3) {
        return;
    }
    GPtrArray *files = list_trash_files(tdir);
    GHashTable *ht = trash_state_load(tdir);
    int mask = GPOINTER_TO_INT(g_hash_table_lookup(ht, fname)) | (1 << target);
    g_hash_table_replace(ht, g_strdup(fname), GINT_TO_POINTER(mask));
    trash_state_save(tdir, ht, files);
    g_hash_table_unref(ht);
    g_ptr_array_unref(files);
}

/** @brief Removes oldest entries in ~/.config/qscapes/trash beyond max_keep files and prunes state. */
static void trash_prune_old(const char *tdir, guint max_keep) {
    GPtrArray *files = list_trash_files(tdir);
    int pruned = 0;
    for (guint i = max_keep; i < files->len; i++) {
        char *full = g_build_filename(tdir, (const char *)g_ptr_array_index(files, i), NULL);
        unlink(full);
        g_free(full);
        pruned = 1;
    }
    if (pruned) {
        g_ptr_array_set_size(files, max_keep);
        GHashTable *ht = trash_state_load(tdir);
        trash_state_save(tdir, ht, files);
        g_hash_table_unref(ht);
    }
    g_ptr_array_unref(files);
}

static void populate_trash_list(LabApp *a);

/** @brief Updates the bottom-bar Session Trash button label and tooltip count. */
void update_trash_btn(LabApp *a) {
    if (!a || !a->trash_btn) {
        return;
    }
    char *tdir = get_trash_dir();
    GPtrArray *files = list_trash_files(tdir);
    guint n = files->len;
    g_ptr_array_unref(files);
    g_free(tdir);

    char lbl[32];
    char tip[128];
    if (n > 0) {
        snprintf(lbl, sizeof(lbl), "🗑 %u", n);
        snprintf(tip, sizeof(tip), "Session Audio Trash (%u rescued bundled %s) — restore replaced or cleared clips", n, (n == 1) ? "clip" : "clips");
    } else {
        snprintf(lbl, sizeof(lbl), "🗑");
        snprintf(tip, sizeof(tip), "Session Audio Trash (empty) — replaced or cleared bundled session clips are rescued here");
    }
    gtk_button_set_label(GTK_BUTTON(a->trash_btn), lbl);
    gtk_widget_set_tooltip_text(a->trash_btn, tip);
}

/** @brief Copies a replaced or cleared bundled session clip (/tmp/qscapes_bundle_*) into managed trash. */
void trash_rescue_file(LabApp *a, const char *path, const char *slot_tag) {
    if (!a || a->config_loading || !path || !g_str_has_prefix(path, "/tmp/qscapes_bundle_") || !g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
        return;
    }
    char *raw_base = g_path_get_basename(path);
    const char *clean_base = raw_base;
    if (g_str_has_prefix(raw_base, "A_") || g_str_has_prefix(raw_base, "B_")) {
        clean_base = raw_base + 2;
    } else if (g_str_has_prefix(raw_base, "D1_") || g_str_has_prefix(raw_base, "D2_") || g_str_has_prefix(raw_base, "D3_")) {
        clean_base = raw_base + 3;
    }
    if (clean_base[0] == '\0') {
        clean_base = raw_base;
    }

    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);

    char *tdir = get_trash_dir();
    char dst_path[PS_PATH_MAX];
    for (int seq = 0; seq < 100; seq++) {
        char fname[512];
        if (seq == 0) {
            snprintf(fname, sizeof(fname), "%04d%02d%02d_%02d%02d%02d__%s__%s", tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday, tm_now.tm_hour,
                     tm_now.tm_min, tm_now.tm_sec, slot_tag ? slot_tag : "Clip", clean_base);
        } else {
            snprintf(fname, sizeof(fname), "%04d%02d%02d_%02d%02d%02d_%02d__%s__%s", tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday, tm_now.tm_hour,
                     tm_now.tm_min, tm_now.tm_sec, seq, slot_tag ? slot_tag : "Clip", clean_base);
        }
        char *cand = g_build_filename(tdir, fname, NULL);
        g_strlcpy(dst_path, cand, sizeof(dst_path));
        g_free(cand);
        if (!g_file_test(dst_path, G_FILE_TEST_EXISTS)) {
            break;
        }
    }

    GFile *src_f = g_file_new_for_path(path);
    GFile *dst_f = g_file_new_for_path(dst_path);
    (void)g_file_copy(src_f, dst_f, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, NULL);
    g_object_unref(src_f);
    g_object_unref(dst_f);
    g_free(raw_base);

    trash_prune_old(tdir, 50);
    g_free(tdir);
    update_trash_btn(a);
    if (a->trash_win) {
        populate_trash_list(a);
    }
}

/** @brief Parses a managed trash filename into clean display name, YYYYMMDD date key, HH:MM time, and original slot. */
static void parse_trash_entry_name(const char *fname, char *disp_name, size_t disp_sz, char *date_key, size_t date_sz, char *time_str, size_t time_sz,
                                   char *slot_str, size_t slot_sz) {
    const char *sep1 = strstr(fname, "__");
    const char *sep2 = sep1 ? strstr(sep1 + 2, "__") : NULL;
    if (sep1 && sep2 && (sep1 - fname) >= 15) {
        size_t slen = (size_t)(sep2 - (sep1 + 2));
        if (slen >= slot_sz) {
            slen = slot_sz - 1;
        }
        memcpy(slot_str, sep1 + 2, slen);
        slot_str[slen] = '\0';
        g_strlcpy(disp_name, sep2 + 2, disp_sz);
        snprintf(date_key, date_sz, "%.8s", fname);
        snprintf(time_str, time_sz, "%.2s:%.2s", fname + 9, fname + 11);
    } else {
        g_strlcpy(disp_name, fname, disp_sz);
        g_strlcpy(date_key, "00000000", date_sz);
        time_str[0] = '\0';
        slot_str[0] = '\0';
    }
}

/** @brief Formats a YYYYMMDD date key as "Today — YYYY-MM-DD", "Yesterday — YYYY-MM-DD", or "YYYY-MM-DD". */
static void format_date_header(const char *date_key, char *out, size_t out_sz) {
    if (!date_key || strlen(date_key) != 8 || strcmp(date_key, "00000000") == 0) {
        g_strlcpy(out, "Other Clips", out_sz);
        return;
    }
    time_t now = time(NULL);
    struct tm tm_today, tm_yest;
    localtime_r(&now, &tm_today);
    time_t yest = now - 86400;
    localtime_r(&yest, &tm_yest);
    char today_k[16], yest_k[16];
    snprintf(today_k, sizeof(today_k), "%04d%02d%02d", tm_today.tm_year + 1900, tm_today.tm_mon + 1, tm_today.tm_mday);
    snprintf(yest_k, sizeof(yest_k), "%04d%02d%02d", tm_yest.tm_year + 1900, tm_yest.tm_mon + 1, tm_yest.tm_mday);

    if (strcmp(date_key, today_k) == 0) {
        snprintf(out, out_sz, "Today — %.4s-%.2s-%.2s", date_key, date_key + 4, date_key + 6);
    } else if (strcmp(date_key, yest_k) == 0) {
        snprintf(out, out_sz, "Yesterday — %.4s-%.2s-%.2s", date_key, date_key + 4, date_key + 6);
    } else {
        snprintf(out, out_sz, "%.4s-%.2s-%.2s", date_key, date_key + 4, date_key + 6);
    }
}

/** @brief Formats a restored-target bitmask into a comma-separated layer list (e.g. "D2" or "A, D2"). */
static void format_restored_targets(int mask, char *out, size_t out_sz) {
    static const char *const NAMES[4] = {"A", "B", "D1", "D2"};
    out[0] = '\0';
    for (int t = 0; t < 4; t++) {
        if ((mask & (1 << t)) != 0) {
            if (out[0] != '\0') {
                g_strlcat(out, ", ", out_sz);
            }
            g_strlcat(out, NAMES[t], out_sz);
        }
    }
}

/** @brief Stages a rescued trash clip into the active session temp dir under its clean original filename. */
static int trash_stage_clean_copy(LabApp *a, const char *trash_path, const char *clean_name, const char *slot_tag, char *out_path, size_t out_sz) {
    if (!a || !trash_path || !clean_name || clean_name[0] == '\0') {
        return 0;
    }
    if (a->bundle_tmp_dir[0] == '\0' || !g_file_test(a->bundle_tmp_dir, G_FILE_TEST_IS_DIR)) {
        char tmpl[PS_PATH_MAX];
        snprintf(tmpl, sizeof(tmpl), "/tmp/qscapes_bundle_%ld_XXXXXX", (long)getpid());
        char *tmp_root = mkdtemp(tmpl);
        if (!tmp_root) {
            return 0;
        }
        g_strlcpy(a->bundle_tmp_dir, tmp_root, sizeof(a->bundle_tmp_dir));
    }

    char *audio_dir = g_build_filename(a->bundle_tmp_dir, "audio", NULL);
    g_mkdir_with_parents(audio_dir, 0755);

    char pfx[16];
    snprintf(pfx, sizeof(pfx), "%s_", slot_tag ? slot_tag : "Clip");
    char dst[PS_PATH_MAX];
    for (int seq = 0; seq < 1000; seq++) {
        char fname[512];
        if (seq == 0) {
            if (g_str_has_prefix(clean_name, pfx)) {
                g_strlcpy(fname, clean_name, sizeof(fname));
            } else {
                snprintf(fname, sizeof(fname), "%s%s", pfx, clean_name);
            }
        } else {
            snprintf(fname, sizeof(fname), "%s%d_%s", pfx, seq, clean_name);
        }
        char *cand = g_build_filename(audio_dir, fname, NULL);
        g_strlcpy(dst, cand, sizeof(dst));
        g_free(cand);
        if (!g_file_test(dst, G_FILE_TEST_EXISTS)) {
            break;
        }
    }
    g_free(audio_dir);

    GFile *src_f = g_file_new_for_path(trash_path);
    GFile *dst_f = g_file_new_for_path(dst);
    gboolean ok = g_file_copy(src_f, dst_f, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, NULL);
    g_object_unref(src_f);
    g_object_unref(dst_f);
    if (!ok) {
        return 0;
    }
    g_strlcpy(out_path, dst, out_sz);
    return 1;
}

/** @brief Restores a rescued trash clip into Layer A (0), B (1), D1 (2), or D2 (3), persisting restore state on disk. */
static void on_trash_restore_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    if (!a || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    const char *raw_path = (const char *)g_object_get_data(G_OBJECT(btn), "qs-trash-path");
    int target = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "qs-trash-target"));
    if (!raw_path || !g_file_test(raw_path, G_FILE_TEST_IS_REGULAR)) {
        set_status_err(a, "Rescued file is no longer available.");
        populate_trash_list(a);
        update_trash_btn(a);
        return;
    }

    char src_path[PS_PATH_MAX];
    g_strlcpy(src_path, raw_path, sizeof(src_path));
    char *fname = g_path_get_basename(src_path);
    char clean_name[256], date_key[16], time_str[16], slot_str[16];
    parse_trash_entry_name(fname, clean_name, sizeof(clean_name), date_key, sizeof(date_key), time_str, sizeof(time_str), slot_str, sizeof(slot_str));

    static const char *const TAGS[4] = {"A", "B", "D1", "D2"};
    char path[PS_PATH_MAX];
    if (!trash_stage_clean_copy(a, src_path, clean_name, (target >= 0 && target < 4) ? TAGS[target] : "Clip", path, sizeof(path))) {
        g_strlcpy(path, src_path, sizeof(path));
    }

    int ok = 0;
    char info[256];
    if (target == 0 || target == 1) {
        LayerUI *lu = &a->layer_ui[target];
        if (ps_engine_load_file(a->eng, target, path, info, sizeof(info)) == 0) {
            a->pending_roll[target] = 0;
            atomic_store_explicit(&a->p->layer[target].swap_mute, 0, memory_order_relaxed);
            trash_rescue_file(a, lu->file_path, (target == PS_LAYER_A) ? "A" : "B");
            g_strlcpy(lu->file_path, path, sizeof(lu->file_path));
            gtk_label_set_text(GTK_LABEL(lu->file_label), info);
            lu->last_pitch_sig = -1;
            save_config(a);
            set_status_kv(a, (target == PS_LAYER_A) ? "Restored to Layer A:" : "Restored to Layer B:", clean_name);
            ok = 1;
        } else {
            set_status_err(a, "Failed to restore clip from Session Trash.");
        }
    } else if (target == 2 || target == 3) {
        int s = target - 2;
        int occupied = ((a->custom_pool[s] && a->custom_pool[s]->len > 0) || a->custom_path[s][0] != '\0');
        if (occupied) {
            ui_playlist_append_one(a, s, path);
            set_status_kv(a, (s == 0) ? "Added to Layer D1 playlist:" : "Added to Layer D2 playlist:", clean_name);
            ok = 1;
        } else if (ui_load_custom_slot(a, s, path, info, sizeof(info)) == 0) {
            a->pending_roll_d[s] = 0;
            a->custom_swap_phase[s] = 0;
            atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
            g_strlcpy(a->custom_path[s], path, sizeof(a->custom_path[s]));
            g_strlcpy(a->custom_info_raw[s], info, sizeof(a->custom_info_raw[s]));
            update_custom_file_label(a, s);
            update_test_buttons(a);
            save_config(a);
            set_status_kv(a, (s == 0) ? "Restored to Layer D1:" : "Restored to Layer D2:", clean_name);
            ok = 1;
        } else {
            set_status_err(a, "Failed to restore clip from Session Trash.");
        }
    }

    if (ok) {
        char *tdir = get_trash_dir();
        trash_state_mark(tdir, fname, target);
        g_free(tdir);
        populate_trash_list(a);
    }
    g_free(fname);
}

/** @brief Syncs the bottom-left Trash action button between "Empty Trash" and "Empty Selection (N)". */
static void update_trash_empty_btn(LabApp *a) {
    if (!a || !a->trash_empty_btn || !a->trash_list_box) {
        return;
    }
    GList *rows = gtk_list_box_get_selected_rows(GTK_LIST_BOX(a->trash_list_box));
    guint n = g_list_length(rows);
    g_list_free(rows);
    if (n > 0) {
        char lbl[48];
        snprintf(lbl, sizeof(lbl), "Empty Selection (%u)", n);
        gtk_button_set_label(GTK_BUTTON(a->trash_empty_btn), lbl);
    } else {
        gtk_button_set_label(GTK_BUTTON(a->trash_empty_btn), "Empty Trash");
    }
}

static void on_trash_selection_changed(GtkListBox *lb, gpointer data) {
    (void)lb;
    update_trash_empty_btn((LabApp *)data);
}

/** @brief Permanently deletes all selected rows from Session Audio Trash and prunes state. */
static void delete_selected_trash(LabApp *a) {
    if (!a || !a->trash_list_box) {
        return;
    }
    GList *rows = gtk_list_box_get_selected_rows(GTK_LIST_BOX(a->trash_list_box));
    if (!rows) {
        return;
    }
    guint removed = 0;
    for (GList *l = rows; l != NULL; l = l->next) {
        const char *p = (const char *)g_object_get_data(G_OBJECT(l->data), "qs-trash-path");
        if (p && p[0] != '\0' && unlink(p) == 0) {
            removed++;
        }
    }
    g_list_free(rows);

    if (removed > 0) {
        char *tdir = get_trash_dir();
        GPtrArray *files = list_trash_files(tdir);
        GHashTable *ht = trash_state_load(tdir);
        trash_state_save(tdir, ht, files);
        g_hash_table_unref(ht);
        g_ptr_array_unref(files);
        g_free(tdir);
        update_trash_btn(a);
        populate_trash_list(a);
        char msg[64];
        snprintf(msg, sizeof(msg), "Deleted %u %s", removed, (removed == 1) ? "clip" : "clips");
        set_status_kv(a, "Session Trash:", msg);
    }
}

static void on_trash_empty_confirm(GObject *src, GAsyncResult *res, gpointer data) {
    LabApp *a = (LabApp *)data;
    GError *err = NULL;
    int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (choice != 0) {
        return;
    }
    char *tdir = get_trash_dir();
    GPtrArray *files = list_trash_files(tdir);
    for (guint i = 0; i < files->len; i++) {
        char *full = g_build_filename(tdir, (const char *)g_ptr_array_index(files, i), NULL);
        unlink(full);
        g_free(full);
    }
    g_ptr_array_unref(files);
    char *sp = g_build_filename(tdir, "state", NULL);
    unlink(sp);
    g_free(sp);
    g_free(tdir);
    update_trash_btn(a);
    populate_trash_list(a);
    set_status_kv(a, "Session Trash:", "Emptied");
}

static void on_trash_empty_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (a->trash_list_box) {
        GList *rows = gtk_list_box_get_selected_rows(GTK_LIST_BOX(a->trash_list_box));
        guint n = g_list_length(rows);
        g_list_free(rows);
        if (n > 0) {
            delete_selected_trash(a);
            return;
        }
    }
    GtkAlertDialog *dlg = gtk_alert_dialog_new("Empty Session Audio Trash?");
    gtk_alert_dialog_set_detail(dlg, "Permanently delete all rescued session audio clips? This cannot be undone.");
    const char *const btns[] = {"Empty Trash", "Cancel", NULL};
    gtk_alert_dialog_set_buttons(dlg, btns);
    gtk_alert_dialog_set_default_button(dlg, 1);
    gtk_alert_dialog_set_cancel_button(dlg, 1);
    gtk_alert_dialog_set_modal(dlg, TRUE);
    gtk_alert_dialog_choose(dlg, GTK_WINDOW(a->trash_win ? a->trash_win : a->window), NULL, on_trash_empty_confirm, a);
    g_object_unref(dlg);
}

/** @brief Clears selection when clicking empty space or a date header inside Session Trash. */
static void on_trash_bg_click(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)g;
    (void)n;
    (void)x;
    GtkWidget *lb = GTK_WIDGET(data);
    GtkListBoxRow *row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(lb), (int)y);
    if (!row || !gtk_list_box_row_get_selectable(row)) {
        gtk_list_box_unselect_all(GTK_LIST_BOX(lb));
    }
}

/** @brief Handles Trash dialog keyboard shortcuts (Esc: unselect/close, Ctrl+A: select all, Delete/BackSpace: delete selected). */
static gboolean on_trash_key_pressed(GtkEventControllerKey *ctrl, guint keyval, guint keycode, GdkModifierType state, gpointer data) {
    (void)ctrl;
    (void)keycode;
    LabApp *a = (LabApp *)data;
    if (keyval == GDK_KEY_Escape) {
        if (a->trash_list_box) {
            GList *sel = gtk_list_box_get_selected_rows(GTK_LIST_BOX(a->trash_list_box));
            if (sel) {
                g_list_free(sel);
                gtk_list_box_unselect_all(GTK_LIST_BOX(a->trash_list_box));
                return TRUE;
            }
        }
        if (a->trash_win) {
            gtk_window_destroy(GTK_WINDOW(a->trash_win));
        }
        return TRUE;
    }
    if ((state & GDK_CONTROL_MASK) != 0 && (keyval == GDK_KEY_a || keyval == GDK_KEY_A)) {
        if (a->trash_list_box) {
            gtk_list_box_select_all(GTK_LIST_BOX(a->trash_list_box));
        }
        return TRUE;
    }
    if (keyval == GDK_KEY_Delete || keyval == GDK_KEY_BackSpace) {
        delete_selected_trash(a);
        return TRUE;
    }
    return FALSE;
}

/** @brief Rebuilds the date-clustered, multi-select list of rescued clips inside the Session Trash dialog. */
static void populate_trash_list(LabApp *a) {
    if (!a || !a->trash_list_box) {
        return;
    }
    GtkWidget *lb = a->trash_list_box;
    GtkWidget *child = gtk_widget_get_first_child(lb);
    while (child) {
        GtkWidget *nxt = gtk_widget_get_next_sibling(child);
        gtk_list_box_remove(GTK_LIST_BOX(lb), child);
        child = nxt;
    }

    char *tdir = get_trash_dir();
    GPtrArray *files = list_trash_files(tdir);
    if (files->len == 0) {
        GtkWidget *row = gtk_list_box_row_new();
        gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
        GtkWidget *empty = gtk_label_new("Trash is empty — replaced or cleared bundled session clips appear here.");
        gtk_widget_set_opacity(empty, 0.72);
        gtk_widget_set_margin_top(empty, 24);
        gtk_widget_set_margin_bottom(empty, 24);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), empty);
        gtk_list_box_append(GTK_LIST_BOX(lb), row);
        g_ptr_array_unref(files);
        g_free(tdir);
        update_trash_empty_btn(a);
        return;
    }

    GHashTable *st = trash_state_load(tdir);
    static const char *const T_LBLS[4] = {"→ A", "→ B", "→ D1", "→ D2"};
    char prev_date[16] = "";

    for (guint i = 0; i < files->len; i++) {
        const char *fname = (const char *)g_ptr_array_index(files, i);
        char *full = g_build_filename(tdir, fname, NULL);
        char disp_name[256], date_key[16], time_str[16], slot_str[16];
        parse_trash_entry_name(fname, disp_name, sizeof(disp_name), date_key, sizeof(date_key), time_str, sizeof(time_str), slot_str, sizeof(slot_str));

        if (strcmp(date_key, prev_date) != 0) {
            g_strlcpy(prev_date, date_key, sizeof(prev_date));
            char hdr_txt[64];
            format_date_header(date_key, hdr_txt, sizeof(hdr_txt));
            GtkWidget *hrow = gtk_list_box_row_new();
            gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(hrow), FALSE);
            gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(hrow), FALSE);
            GtkWidget *hlbl = gtk_label_new(hdr_txt);
            gtk_widget_add_css_class(hlbl, "qs-trash-date");
            gtk_label_set_xalign(GTK_LABEL(hlbl), 0.0f);
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(hrow), hlbl);
            gtk_list_box_append(GTK_LIST_BOX(lb), hrow);
        }

        int mask = GPOINTER_TO_INT(g_hash_table_lookup(st, fname)) & 0x0F;
        GtkWidget *lrow = gtk_list_box_row_new();
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(lrow), FALSE);
        g_object_set_data_full(G_OBJECT(lrow), "qs-trash-path", g_strdup(full), g_free);

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_add_css_class(row, "qs-subcard");
        gtk_widget_add_css_class(row, (mask != 0) ? "qs-trash-restored" : "qs-trash-unrestored");

        GtkWidget *info_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(info_box, TRUE);
        GtkWidget *nlbl = gtk_label_new(disp_name);
        gtk_widget_add_css_class(nlbl, "qs-title");
        gtk_label_set_xalign(GTK_LABEL(nlbl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(nlbl), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_tooltip_text(nlbl, disp_name);

        GtkWidget *mlbl = gtk_label_new(NULL);
        gtk_label_set_xalign(GTK_LABEL(mlbl), 0.0f);
        char base_meta[128];
        if (time_str[0] != '\0' && slot_str[0] != '\0') {
            snprintf(base_meta, sizeof(base_meta), "%s  ·  was Layer %s", time_str, slot_str);
        } else {
            g_strlcpy(base_meta, "Rescued session clip", sizeof(base_meta));
        }
        char *esc_meta = g_markup_escape_text(base_meta, -1);
        if (mask != 0) {
            char targets[32];
            format_restored_targets(mask, targets, sizeof(targets));
            char *markup = g_strdup_printf("<span alpha='78%%'>%s</span>  ·  <span weight='700'>Restored → %s</span>", esc_meta, targets);
            gtk_label_set_markup(GTK_LABEL(mlbl), markup);
            g_free(markup);
        } else {
            char *markup = g_strdup_printf("<span alpha='72%%'>%s</span>", esc_meta);
            gtk_label_set_markup(GTK_LABEL(mlbl), markup);
            g_free(markup);
        }
        g_free(esc_meta);

        gtk_box_append(GTK_BOX(info_box), nlbl);
        gtk_box_append(GTK_BOX(info_box), mlbl);
        gtk_box_append(GTK_BOX(row), info_box);

        for (int t = 0; t < 4; t++) {
            GtkWidget *rbtn = gtk_button_new_with_label(T_LBLS[t]);
            gtk_widget_add_css_class(rbtn, "qs-mini");
            if ((mask & (1 << t)) != 0) {
                gtk_widget_add_css_class(rbtn, "qs-trash-hit");
            }
            g_object_set_data_full(G_OBJECT(rbtn), "qs-trash-path", g_strdup(full), g_free);
            g_object_set_data(G_OBJECT(rbtn), "qs-trash-target", GINT_TO_POINTER(t));
            g_signal_connect(rbtn, "clicked", G_CALLBACK(on_trash_restore_clicked), a);
            gtk_box_append(GTK_BOX(row), rbtn);
        }

        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(lrow), row);
        gtk_list_box_append(GTK_LIST_BOX(lb), lrow);
        g_free(full);
    }

    g_hash_table_unref(st);
    g_ptr_array_unref(files);
    g_free(tdir);
    update_trash_empty_btn(a);
}

static void on_trash_destroyed(GtkWidget *w, gpointer data) {
    (void)w;
    LabApp *a = (LabApp *)data;
    a->trash_win = NULL;
    a->trash_list_box = NULL;
    a->trash_empty_btn = NULL;
}

/** @brief Opens the in-app Session Audio Trash dialog for restoring rescued bundled clips. */
void on_trash_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (a->trash_win) {
        populate_trash_list(a);
        gtk_window_present(GTK_WINDOW(a->trash_win));
        return;
    }

    GtkWidget *win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), "QScapes — Session Audio Trash");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(a->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), 660, 420);
    gtk_widget_add_css_class(win, "qs-window");
    a->trash_win = win;
    g_signal_connect(win, "destroy", G_CALLBACK(on_trash_destroyed), a);

    GtkEventController *kc = gtk_event_controller_key_new();
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_trash_key_pressed), a);
    gtk_widget_add_controller(win, kc);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(vbox, 12);
    gtk_widget_set_margin_bottom(vbox, 12);
    gtk_widget_set_margin_start(vbox, 14);
    gtk_widget_set_margin_end(vbox, 14);
    gtk_window_set_child(GTK_WINDOW(win), vbox);

    GtkWidget *card = make_section_card("Rescued Session Clips (Newest First — Auto-keeps latest 50)", "qs-sec-mix");
    gtk_widget_set_vexpand(card, TRUE);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_hexpand(scroll, TRUE);
    gtk_widget_set_vexpand(scroll, TRUE);

    a->trash_list_box = gtk_list_box_new();
    gtk_widget_add_css_class(a->trash_list_box, "qs-trash-list");
    gtk_widget_set_vexpand(a->trash_list_box, TRUE);
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(a->trash_list_box), GTK_SELECTION_MULTIPLE);
    g_signal_connect(a->trash_list_box, "selected-rows-changed", G_CALLBACK(on_trash_selection_changed), a);
    GtkGesture *empty_clk = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(empty_clk), GDK_BUTTON_PRIMARY);
    g_signal_connect(empty_clk, "pressed", G_CALLBACK(on_trash_bg_click), a->trash_list_box);
    gtk_widget_add_controller(a->trash_list_box, GTK_EVENT_CONTROLLER(empty_clk));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), a->trash_list_box);
    gtk_box_append(GTK_BOX(card), scroll);
    gtk_box_append(GTK_BOX(vbox), card);

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    a->trash_empty_btn = gtk_button_new_with_label("Empty Trash");
    g_signal_connect(a->trash_empty_btn, "clicked", G_CALLBACK(on_trash_empty_clicked), a);
    GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(sp, TRUE);
    GtkWidget *close_btn = gtk_button_new_with_label("Close");
    gtk_widget_set_size_request(close_btn, 84, -1);
    g_signal_connect_swapped(close_btn, "clicked", G_CALLBACK(gtk_window_destroy), win);
    gtk_box_append(GTK_BOX(brow), a->trash_empty_btn);
    gtk_box_append(GTK_BOX(brow), sp);
    gtk_box_append(GTK_BOX(brow), close_btn);
    gtk_box_append(GTK_BOX(vbox), brow);

    populate_trash_list(a);
    gtk_window_present(GTK_WINDOW(win));
}
