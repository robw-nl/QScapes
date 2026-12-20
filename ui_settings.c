/**
 * @file ui_settings.c
 * @brief Folder Settings and first-run Welcome dialog for QScapes.
 */

#include "ui_internal.h"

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
void update_settings_labels(LabApp *a) {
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
        "Select Bank B Folder (Layer B)", "Select Bank D1 Folder (Layer D1)",   "Select Bank D2 Folder (Layer D2)"};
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
void open_settings_dialog(LabApp *a, int first_run) {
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
        "Bank B (Layer B)", "Bank D1 (Layer D1)",   "Bank D2 (Layer D2)"};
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

void on_settings_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    open_settings_dialog((LabApp *)data, 0);
}
