/**
 * @file ui_playlist.c
 * @brief Non-modal Playlist Manager for Layer D1/D2 with multi-select,
 *        button & mouse drag-and-drop reordering, external file drop, and live audition.
 */

#include "ui_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** @brief Jumps or crossfades Layer D1/D2 to the clip at playlist index idx. */
static void pl_jump_to_index(LabApp *a, int s, int idx) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    const char *path = NULL;
    if (a->custom_pool[s] && a->custom_pool[s]->len > 0) {
        if (idx < 0 || (guint)idx >= a->custom_pool[s]->len) {
            return;
        }
        path = (const char *)g_ptr_array_index(a->custom_pool[s], (guint)idx);
    } else if (idx == 0 && a->custom_path[s][0] != '\0') {
        path = a->custom_path[s];
    }
    if (!path || path[0] == '\0') {
        return;
    }

    if (strcmp(path, a->custom_path[s]) == 0) {
        if (atomic_load_explicit(&a->p->playing, memory_order_relaxed) &&
            !atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed) &&
            !atomic_load_explicit(&a->p->custom[s].mute, memory_order_relaxed)) {
            atomic_store_explicit(&a->p->custom[s].trig, 1, memory_order_relaxed);
            }
            return;
    }

    int playing = atomic_load_explicit(&a->p->playing, memory_order_relaxed);
    int loaded = atomic_load_explicit(&a->p->custom[s].loaded, memory_order_relaxed);
    int is_loop = atomic_load_explicit(&a->p->custom[s].loop, memory_order_relaxed);
    a->custom_swap_phase[s] = 0;
    if (playing && loaded && is_loop) {
        g_strlcpy(a->pending_path_d[s], path, sizeof(a->pending_path_d[s]));
        a->pending_roll_d[s] = 1;
        atomic_store_explicit(&a->p->custom[s].swap_mute, 1, memory_order_relaxed);
        const char *base = strrchr(path, '/');
        base = base ? (base + 1) : path;
        set_status_kv(a, (s == 0) ? "Fading Layer D1:" : "Fading Layer D2:", base);
        return;
    }

    a->pending_roll_d[s] = 0;
    a->pending_path_d[s][0] = '\0';
    atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
    if (load_bank_file_d(a, s, path, 1)) {
        save_config(a);
    }
}

/** @brief Appends one or more audio file paths to slot s's playlist, skipping duplicates. */
void ui_playlist_append_paths(LabApp *a, int s, GPtrArray *paths) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !paths || paths->len == 0 ||
        atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
        }

        if (!a->custom_pool[s]) {
            a->custom_pool[s] = g_ptr_array_new_with_free_func(g_free);
            if (a->custom_path[s][0] != '\0') {
                g_ptr_array_add(a->custom_pool[s], g_strdup(a->custom_path[s]));
            }
        }

        guint added = 0;
        for (guint i = 0; i < paths->len; i++) {
            const char *p = (const char *)g_ptr_array_index(paths, i);
            if (p && g_file_test(p, G_FILE_TEST_IS_REGULAR) && is_audio_ext(p) && !path_in_custom_pool(a, s, p)) {
                g_ptr_array_add(a->custom_pool[s], g_strdup(p));
                if (!g_str_has_prefix(p, "/tmp/qscapes_bundle_")) {
                    remember_parent_dir(a->last_dir_d[s], p);
                }
                added++;
            }
        }

        if (a->custom_path[s][0] == '\0' && a->custom_pool[s]->len > 0) {
            const char *first = (const char *)g_ptr_array_index(a->custom_pool[s], 0);
            load_bank_file_d(a, s, first, 1);
        }

        if (a->custom_pool[s]->len <= 1) {
            clear_custom_pool(a, s, 0);
        } else {
            a->custom_pool_idx[s] = -1;
        }

        update_custom_file_label(a, s);
        update_test_buttons(a);
        if (added > 0) {
            char msg[96];
            snprintf(msg, sizeof(msg), "Added %u %s to Layer %s", added, (added == 1) ? "clip" : "clips", (s == 0) ? "D1" : "D2");
            set_status_kv(a, "Playlist updated:", msg);
            save_config(a);
        }
}

/** @brief Appends a single audio file path to slot s's playlist (promoting a single clip to a playlist if needed). */
void ui_playlist_append_one(LabApp *a, int s, const char *path) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !path || path[0] == '\0') {
        return;
    }
    GPtrArray *one = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(one, g_strdup(path));
    ui_playlist_append_paths(a, s, one);
    g_ptr_array_unref(one);
}

/** @brief Moves selected rows up (dir = -1) or down (dir = +1) while preserving multi-selection. */
static void pl_move_selected(LabApp *a, int s, int dir) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !a->playlist_list[s] || !a->custom_pool[s] || a->custom_pool[s]->len < 2) {
        return;
    }
    guint n = a->custom_pool[s]->len;
    uint8_t *sel = (uint8_t *)calloc(n, sizeof(uint8_t));
    if (!sel) {
        return;
    }

    GList *rows = gtk_list_box_get_selected_rows(GTK_LIST_BOX(a->playlist_list[s]));
    int any = 0;
    for (GList *l = rows; l != NULL; l = l->next) {
        int idx = gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(l->data));
        if (idx >= 0 && (guint)idx < n) {
            sel[idx] = 1;
            any = 1;
        }
    }
    g_list_free(rows);
    if (!any) {
        free(sel);
        return;
    }

    int moved = 0;
    if (dir < 0) {
        for (guint i = 1; i < n; i++) {
            if (sel[i] && !sel[i - 1]) {
                gpointer tmp = a->custom_pool[s]->pdata[i - 1];
                a->custom_pool[s]->pdata[i - 1] = a->custom_pool[s]->pdata[i];
                a->custom_pool[s]->pdata[i] = tmp;
                sel[i - 1] = 1;
                sel[i] = 0;
                moved = 1;
            }
        }
    } else {
        for (guint i = n - 1; i > 0; i--) {
            if (sel[i - 1] && !sel[i]) {
                gpointer tmp = a->custom_pool[s]->pdata[i];
                a->custom_pool[s]->pdata[i] = a->custom_pool[s]->pdata[i - 1];
                a->custom_pool[s]->pdata[i - 1] = tmp;
                sel[i] = 1;
                sel[i - 1] = 0;
                moved = 1;
            }
        }
    }

    if (moved) {
        a->custom_pool_idx[s] = -1;
        update_custom_file_label(a, s);
        for (guint i = 0; i < n; i++) {
            if (sel[i]) {
                GtkListBoxRow *row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(a->playlist_list[s]), (int)i);
                if (row) {
                    gtk_list_box_select_row(GTK_LIST_BOX(a->playlist_list[s]), row);
                }
            }
        }
        save_config(a);
    }
    free(sel);
}

/** @brief Deletes all selected rows from slot s's playlist, keeping playback valid if the active clip was removed. */
static void pl_delete_selected(LabApp *a, int s) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !a->playlist_list[s] ||
        atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
        }

        GList *rows = gtk_list_box_get_selected_rows(GTK_LIST_BOX(a->playlist_list[s]));
    if (!rows) {
        return;
    }

    if (!a->custom_pool[s] || a->custom_pool[s]->len == 0) {
        g_list_free(rows);
        clear_custom_slot(a, s);
        return;
    }

    guint n = a->custom_pool[s]->len;
    uint8_t *del = (uint8_t *)calloc(n, sizeof(uint8_t));
    if (!del) {
        g_list_free(rows);
        return;
    }

    int del_cnt = 0;
    for (GList *l = rows; l != NULL; l = l->next) {
        int idx = gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(l->data));
        if (idx >= 0 && (guint)idx < n && !del[idx]) {
            del[idx] = 1;
            del_cnt++;
        }
    }
    g_list_free(rows);

    if (del_cnt == 0) {
        free(del);
        return;
    }
    if ((guint)del_cnt >= n) {
        free(del);
        clear_custom_slot(a, s);
        return;
    }

    int active_removed = 0;
    int first_removed = -1;
    const char *tag = (s == 0) ? "D1" : "D2";
    for (int i = (int)n - 1; i >= 0; i--) {
        if (del[i]) {
            first_removed = i;
            const char *p = (const char *)g_ptr_array_index(a->custom_pool[s], (guint)i);
            if (p && strcmp(p, a->custom_path[s]) == 0) {
                active_removed = 1;
            }
            trash_rescue_file(a, p, tag);
            g_ptr_array_remove_index(a->custom_pool[s], (guint)i);
        }
    }
    free(del);

    if (a->custom_pool[s]->len == 1) {
        char lone[PS_PATH_MAX];
        g_strlcpy(lone, (const char *)g_ptr_array_index(a->custom_pool[s], 0), sizeof(lone));
        clear_custom_pool(a, s, 0);
        a->pending_roll_d[s] = 0;
        a->custom_swap_phase[s] = 0;
        atomic_store_explicit(&a->p->custom[s].swap_mute, 0, memory_order_relaxed);
        if (active_removed) {
            load_bank_file_d(a, s, lone, 0);
        }
        update_custom_file_label(a, s);
        save_config(a);
        return;
    }

    a->custom_pool_idx[s] = -1;
    if (active_removed) {
        int next_idx = first_removed;
        if (next_idx < 0 || (guint)next_idx >= a->custom_pool[s]->len) {
            next_idx = 0;
        }
        pl_jump_to_index(a, s, next_idx);
    }
    update_custom_file_label(a, s);
    save_config(a);
}

/** @brief Provides the dragged row index as a G_TYPE_INT payload for internal row reordering. */
static GdkContentProvider *on_pl_drag_prepare(GtkDragSource *src, double x, double y, gpointer data) {
    (void)src;
    (void)x;
    (void)y;
    return gdk_content_provider_new_typed(G_TYPE_INT, GPOINTER_TO_INT(data));
}

/** @brief Moves a dragged row to the drop target row's position inside custom_pool[s]. */
static gboolean on_pl_row_drop(GtkDropTarget *target, const GValue *value, double x, double y, gpointer data) {
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(target), "qs-pl-slot"));
    int dst = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(target), "qs-pl-row"));
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !a->custom_pool[s] || a->custom_pool[s]->len < 2) {
        return FALSE;
    }
    int src = g_value_get_int(value);
    int n = (int)a->custom_pool[s]->len;
    if (src < 0 || src >= n || dst < 0 || dst >= n || src == dst) {
        return FALSE;
    }

    gpointer moved = a->custom_pool[s]->pdata[src];
    if (src < dst) {
        for (int i = src; i < dst; i++) {
            a->custom_pool[s]->pdata[i] = a->custom_pool[s]->pdata[i + 1];
        }
    } else {
        for (int i = src; i > dst; i--) {
            a->custom_pool[s]->pdata[i] = a->custom_pool[s]->pdata[i - 1];
        }
    }
    a->custom_pool[s]->pdata[dst] = moved;
    a->custom_pool_idx[s] = -1;
    update_custom_file_label(a, s);
    if (a->playlist_list[s]) {
        GtkListBoxRow *row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(a->playlist_list[s]), dst);
        if (row) {
            gtk_list_box_select_row(GTK_LIST_BOX(a->playlist_list[s]), row);
        }
    }
    save_config(a);
    return TRUE;
}

/** @brief Appends audio files dragged from an external file manager into the Playlist Manager. */
static gboolean on_pl_files_drop(GtkDropTarget *target, const GValue *value, double x, double y, gpointer data) {
    (void)x;
    (void)y;
    LabApp *a = (LabApp *)data;
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(target), "qs-pl-slot"));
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
        if (p) {
            g_ptr_array_add(picked, p);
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

typedef struct {
    LabApp *app;
    int slot;
} PlAddCtx;

/** @brief Appends user-chosen files from the native multi-file dialog into slot s's playlist. */
static void on_pl_add_finish(GObject *src, GAsyncResult *res, gpointer data) {
    PlAddCtx *ctx = (PlAddCtx *)data;
    LabApp *a = ctx->app;
    int s = ctx->slot;
    g_free(ctx);

    GError *err = NULL;
    GListModel *files = gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(src), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!files) {
        return;
    }

    guint n = g_list_model_get_n_items(files);
    GPtrArray *picked = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; i < n; i++) {
        GFile *f = G_FILE(g_list_model_get_item(files, i));
        if (f) {
            char *p = g_file_get_path(f);
            if (p) {
                g_ptr_array_add(picked, p);
            }
            g_object_unref(f);
        }
    }
    g_object_unref(files);

    ui_playlist_append_paths(a, s, picked);
    g_ptr_array_unref(picked);
}

static void on_pl_add_clicked(GtkButton *btn, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "qs-pl-slot"));
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || atomic_load_explicit(&a->export_active, memory_order_acquire)) {
        return;
    }
    static const char *const AUDIO_PATS[] = {"*.wav", "*.WAV", "*.flac", "*.FLAC", "*.mp3", "*.MP3", "*.ogg", "*.OGG", NULL};
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, (s == 0) ? "Add Clip(s) to Layer D1 Playlist" : "Add Clip(s) to Layer D2 Playlist");
    const char *init_d = (a->last_dir_d[s][0] != '\0') ? a->last_dir_d[s] : a->bank_dir_d[s];
    set_dialog_initial_dir(dlg, init_d);
    set_dialog_filter(dlg, "Audio Files (*.wav, *.flac, *.mp3, *.ogg)", AUDIO_PATS);
    PlAddCtx *ctx = (PlAddCtx *)g_malloc0(sizeof(PlAddCtx));
    ctx->app = a;
    ctx->slot = s;
    GtkWindow *parent = GTK_WINDOW(a->playlist_win[s] ? a->playlist_win[s] : a->window);
    gtk_file_dialog_open_multiple(dlg, parent, NULL, on_pl_add_finish, ctx);
    g_object_unref(dlg);
}

static void on_pl_up_clicked(GtkButton *btn, gpointer data) {
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "qs-pl-slot"));
    pl_move_selected((LabApp *)data, s, -1);
}

static void on_pl_down_clicked(GtkButton *btn, gpointer data) {
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "qs-pl-slot"));
    pl_move_selected((LabApp *)data, s, 1);
}

static void on_pl_del_clicked(GtkButton *btn, gpointer data) {
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "qs-pl-slot"));
    pl_delete_selected((LabApp *)data, s);
}

static void on_pl_row_activated(GtkListBox *lb, GtkListBoxRow *row, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(lb), "qs-pl-slot"));
    if (row) {
        pl_jump_to_index(a, s, gtk_list_box_row_get_index(row));
    }
}

/** @brief Clears selection when clicking empty space inside the Playlist list. */
static void on_pl_empty_click(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    (void)g;
    (void)n;
    (void)x;
    GtkWidget *lb = GTK_WIDGET(data);
    GtkListBoxRow *row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(lb), (int)y);
    if (!row || !gtk_list_box_row_get_selectable(row)) {
        gtk_list_box_unselect_all(GTK_LIST_BOX(lb));
    }
}

/** @brief Handles Playlist Manager keyboard shortcuts (Esc: unselect/close, Ctrl+A: select all, Delete/BackSpace: remove). */
static gboolean on_pl_key_pressed(GtkEventControllerKey *ctrl, guint keyval, guint keycode, GdkModifierType state, gpointer data) {
    (void)keycode;
    LabApp *a = (LabApp *)data;
    GtkWidget *win = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(ctrl));
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(win), "qs-pl-slot"));
    if (keyval == GDK_KEY_Escape) {
        if (a && s >= 0 && s < PS_CUSTOM_SLOTS && a->playlist_list[s]) {
            GList *sel = gtk_list_box_get_selected_rows(GTK_LIST_BOX(a->playlist_list[s]));
            if (sel) {
                g_list_free(sel);
                gtk_list_box_unselect_all(GTK_LIST_BOX(a->playlist_list[s]));
                return TRUE;
            }
        }
        gtk_window_destroy(GTK_WINDOW(win));
        return TRUE;
    }
    if ((state & GDK_CONTROL_MASK) != 0 && (keyval == GDK_KEY_a || keyval == GDK_KEY_A)) {
        if (a && s >= 0 && s < PS_CUSTOM_SLOTS && a->playlist_list[s]) {
            gtk_list_box_select_all(GTK_LIST_BOX(a->playlist_list[s]));
        }
        return TRUE;
    }
    if (keyval == GDK_KEY_Delete || keyval == GDK_KEY_BackSpace) {
        pl_delete_selected(a, s);
        return TRUE;
    }
    return FALSE;
}

static void on_pl_destroyed(GtkWidget *w, gpointer data) {
    LabApp *a = (LabApp *)data;
    int s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "qs-pl-slot"));
    if (a && s >= 0 && s < PS_CUSTOM_SLOTS && a->playlist_win[s] == w) {
        a->playlist_win[s] = NULL;
        a->playlist_list[s] = NULL;
        a->playlist_hdr[s] = NULL;
    }
}

/** @brief Rebuilds or updates the Playlist Manager list rows in-place to mirror slot s's active clip and curated pool. */
void refresh_playlist_dialog(LabApp *a, int s) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS || !a->playlist_win[s] || !a->playlist_list[s]) {
        return;
    }
    GtkWidget *lb = a->playlist_list[s];
    int has_pool = (a->custom_pool[s] && a->custom_pool[s]->len > 0);
    guint count = has_pool ? a->custom_pool[s]->len : ((a->custom_path[s][0] != '\0') ? 1u : 0u);

    if (a->playlist_hdr[s]) {
        char hdr[96];
        if (count == 0) {
            snprintf(hdr, sizeof(hdr), "Layer %s — Empty", (s == 0) ? "D1" : "D2");
        } else if (count == 1) {
            snprintf(hdr, sizeof(hdr), "Layer %s — 1 clip (click Add... to build playlist)", (s == 0) ? "D1" : "D2");
        } else {
            snprintf(hdr, sizeof(hdr), "Layer %s — %u clips (double-click to play · drag to reorder)", (s == 0) ? "D1" : "D2", count);
        }
        gtk_label_set_text(GTK_LABEL(a->playlist_hdr[s]), hdr);
    }

    if (count > 0) {
        guint existing = 0;
        int same_list = 1;
        for (GtkWidget *w = gtk_widget_get_first_child(lb); w != NULL; w = gtk_widget_get_next_sibling(w)) {
            const char *rp = (const char *)g_object_get_data(G_OBJECT(w), "qs-pl-path");
            if (!rp || existing >= count) {
                same_list = 0;
                break;
            }
            const char *want = has_pool ? (const char *)g_ptr_array_index(a->custom_pool[s], existing) : a->custom_path[s];
            if (strcmp(rp, want) != 0) {
                same_list = 0;
                break;
            }
            existing++;
        }
        if (same_list && existing == count) {
            guint i = 0;
            for (GtkWidget *w = gtk_widget_get_first_child(lb); w != NULL; w = gtk_widget_get_next_sibling(w), i++) {
                const char *p = has_pool ? (const char *)g_ptr_array_index(a->custom_pool[s], i) : a->custom_path[s];
                int is_cur = (strcmp(p, a->custom_path[s]) == 0);
                GtkWidget *nlbl = GTK_WIDGET(g_object_get_data(G_OBJECT(w), "qs-pl-nlbl"));
                GtkWidget *flbl = GTK_WIDGET(g_object_get_data(G_OBJECT(w), "qs-pl-flbl"));
                if (nlbl) {
                    char num_txt[24];
                    snprintf(num_txt, sizeof(num_txt), "%s %u.", is_cur ? "▶" : "  ", i + 1u);
                    gtk_label_set_text(GTK_LABEL(nlbl), num_txt);
                    if (is_cur) {
                        gtk_widget_add_css_class(nlbl, "qs-title");
                    } else {
                        gtk_widget_remove_css_class(nlbl, "qs-title");
                    }
                }
                if (flbl) {
                    if (is_cur) {
                        gtk_widget_add_css_class(flbl, "qs-title");
                    } else {
                        gtk_widget_remove_css_class(flbl, "qs-title");
                    }
                }
            }
            return;
        }
    }

    GtkWidget *child = gtk_widget_get_first_child(lb);
    while (child) {
        GtkWidget *nxt = gtk_widget_get_next_sibling(child);
        gtk_list_box_remove(GTK_LIST_BOX(lb), child);
        child = nxt;
    }

    if (count == 0) {
        GtkWidget *row = gtk_list_box_row_new();
        gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
        GtkWidget *empty = gtk_label_new("Empty — click Add... or drop audio files here");
        gtk_widget_set_opacity(empty, 0.72);
        gtk_widget_set_margin_top(empty, 18);
        gtk_widget_set_margin_bottom(empty, 18);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), empty);
        gtk_list_box_append(GTK_LIST_BOX(lb), row);
        return;
    }

    for (guint i = 0; i < count; i++) {
        const char *p = has_pool ? (const char *)g_ptr_array_index(a->custom_pool[s], i) : a->custom_path[s];
        const char *base = strrchr(p, '/');
        base = base ? (base + 1) : p;
        int is_cur = (strcmp(p, a->custom_path[s]) == 0);

        GtkWidget *row = gtk_list_box_row_new();
        GtkWidget *rbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_margin_top(rbox, 4);
        gtk_widget_set_margin_bottom(rbox, 4);
        gtk_widget_set_margin_start(rbox, 6);
        gtk_widget_set_margin_end(rbox, 6);

        char num_txt[24];
        snprintf(num_txt, sizeof(num_txt), "%s %u.", is_cur ? "▶" : "  ", i + 1u);
        GtkWidget *nlbl = gtk_label_new(num_txt);
        gtk_widget_set_size_request(nlbl, 42, -1);
        gtk_label_set_xalign(GTK_LABEL(nlbl), 0.0f);
        if (is_cur) {
            gtk_widget_add_css_class(nlbl, "qs-title");
        }

        GtkWidget *flbl = gtk_label_new(base);
        gtk_label_set_xalign(GTK_LABEL(flbl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(flbl), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_hexpand(flbl, TRUE);
        gtk_widget_set_tooltip_text(flbl, p);
        if (is_cur) {
            gtk_widget_add_css_class(flbl, "qs-title");
        }

        g_object_set_data_full(G_OBJECT(row), "qs-pl-path", g_strdup(p), g_free);
        g_object_set_data(G_OBJECT(row), "qs-pl-nlbl", nlbl);
        g_object_set_data(G_OBJECT(row), "qs-pl-flbl", flbl);

        gtk_box_append(GTK_BOX(rbox), nlbl);
        gtk_box_append(GTK_BOX(rbox), flbl);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), rbox);

        if (count > 1) {
            GtkDragSource *ds = gtk_drag_source_new();
            gtk_drag_source_set_actions(ds, GDK_ACTION_MOVE);
            g_signal_connect(ds, "prepare", G_CALLBACK(on_pl_drag_prepare), GINT_TO_POINTER((int)i));
            gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(ds));

            GtkDropTarget *dt = gtk_drop_target_new(G_TYPE_INT, GDK_ACTION_MOVE);
            g_object_set_data(G_OBJECT(dt), "qs-pl-slot", GINT_TO_POINTER(s));
            g_object_set_data(G_OBJECT(dt), "qs-pl-row", GINT_TO_POINTER((int)i));
            g_signal_connect(dt, "drop", G_CALLBACK(on_pl_row_drop), a);
            gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(dt));
        }

        gtk_list_box_append(GTK_LIST_BOX(lb), row);
    }
}

/** @brief Opens (or focuses) the non-modal Playlist Manager window for Layer D1 (slot 0) or D2 (slot 1). */
void open_playlist_dialog(LabApp *a, int s) {
    if (!a || s < 0 || s >= PS_CUSTOM_SLOTS) {
        return;
    }
    if (a->playlist_win[s]) {
        refresh_playlist_dialog(a, s);
        gtk_window_present(GTK_WINDOW(a->playlist_win[s]));
        return;
    }

    GtkWidget *win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), (s == 0) ? "QScapes — Layer D1 Playlist" : "QScapes — Layer D2 Playlist");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(a->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);
    gtk_window_set_modal(GTK_WINDOW(win), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(win), 460, 340);
    gtk_widget_add_css_class(win, "qs-window");
    g_object_set_data(G_OBJECT(win), "qs-pl-slot", GINT_TO_POINTER(s));
    g_signal_connect(win, "destroy", G_CALLBACK(on_pl_destroyed), a);
    a->playlist_win[s] = win;

    GtkEventController *kc = gtk_event_controller_key_new();
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_pl_key_pressed), a);
    gtk_widget_add_controller(win, kc);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(vbox, 10);
    gtk_widget_set_margin_bottom(vbox, 10);
    gtk_widget_set_margin_start(vbox, 12);
    gtk_widget_set_margin_end(vbox, 12);
    gtk_window_set_child(GTK_WINDOW(win), vbox);

    GtkWidget *tbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(tbar, "qs-bar");

    static const char *const LABELS[4] = {"Add...", "Up", "Down", "Remove"};
    static const char *const TIPS[4] = {
        "Add clip(s) to playlist...",
        "Move selected track(s) up",
        "Move selected track(s) down",
        "Remove selected track(s) (Delete)"};
        const GCallback CBS[4] = {
            G_CALLBACK(on_pl_add_clicked),
            G_CALLBACK(on_pl_up_clicked),
            G_CALLBACK(on_pl_down_clicked),
            G_CALLBACK(on_pl_del_clicked)};

            for (int i = 0; i < 4; i++) {
                GtkWidget *btn = gtk_button_new_with_label(LABELS[i]);
                gtk_widget_set_tooltip_text(btn, TIPS[i]);
                g_object_set_data(G_OBJECT(btn), "qs-pl-slot", GINT_TO_POINTER(s));
                g_signal_connect(btn, "clicked", CBS[i], a);
                gtk_box_append(GTK_BOX(tbar), btn);
            }

            GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
            gtk_widget_set_hexpand(sp, TRUE);
            gtk_box_append(GTK_BOX(tbar), sp);

            GtkWidget *close_btn = gtk_button_new_with_label("Close");
            gtk_widget_set_size_request(close_btn, 72, -1);
            g_signal_connect_swapped(close_btn, "clicked", G_CALLBACK(gtk_window_destroy), win);
            gtk_box_append(GTK_BOX(tbar), close_btn);
            gtk_box_append(GTK_BOX(vbox), tbar);

            GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
            gtk_widget_add_css_class(card, "qs-card");
            gtk_widget_add_css_class(card, "qs-sec-d");
            gtk_widget_set_vexpand(card, TRUE);

            a->playlist_hdr[s] = gtk_label_new("");
            gtk_widget_add_css_class(a->playlist_hdr[s], "qs-title");
            gtk_widget_set_halign(a->playlist_hdr[s], GTK_ALIGN_START);
            gtk_box_append(GTK_BOX(card), a->playlist_hdr[s]);

            GtkWidget *scroll = gtk_scrolled_window_new();
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
            gtk_widget_set_hexpand(scroll, TRUE);
            gtk_widget_set_vexpand(scroll, TRUE);

            GtkDropTarget *fdt = gtk_drop_target_new(GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
            g_object_set_data(G_OBJECT(fdt), "qs-pl-slot", GINT_TO_POINTER(s));
            g_signal_connect(fdt, "drop", G_CALLBACK(on_pl_files_drop), a);
            gtk_widget_add_controller(scroll, GTK_EVENT_CONTROLLER(fdt));

            GtkWidget *lb = gtk_list_box_new();
            gtk_widget_add_css_class(lb, "qs-playlist-list");
            gtk_widget_set_vexpand(lb, TRUE);
            gtk_list_box_set_selection_mode(GTK_LIST_BOX(lb), GTK_SELECTION_MULTIPLE);
            gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(lb), FALSE);
            g_object_set_data(G_OBJECT(lb), "qs-pl-slot", GINT_TO_POINTER(s));
            g_signal_connect(lb, "row-activated", G_CALLBACK(on_pl_row_activated), a);
            GtkGesture *empty_clk = gtk_gesture_click_new();
            gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(empty_clk), GDK_BUTTON_PRIMARY);
            g_signal_connect(empty_clk, "pressed", G_CALLBACK(on_pl_empty_click), lb);
            gtk_widget_add_controller(lb, GTK_EVENT_CONTROLLER(empty_clk));
            a->playlist_list[s] = lb;

            gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), lb);
            gtk_box_append(GTK_BOX(card), scroll);
            gtk_box_append(GTK_BOX(vbox), card);

            refresh_playlist_dialog(a, s);
            gtk_window_present(GTK_WINDOW(win));
}
