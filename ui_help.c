/**
 * @file ui_help.c
 * @brief Visual Help & Guide window with theme-aware 6-zone Cairo wireframe diagram
 *        and 6-tab plain-English manual (including dedicated Glossary).
 */

#include "ui_internal.h"

static void on_help_destroyed(GtkWidget *w, gpointer data) {
    (void)w;
    LabApp *a = (LabApp *)data;
    a->help_win = NULL;
}

/** @brief Draws a numbered blue circle badge inside the Help wireframe diagram. */
static void help_draw_badge(cairo_t *cr, double cx, double cy, double r, const char *num) {
    cairo_set_source_rgb(cr, 0.22, 0.53, 0.86);
    cairo_arc(cr, cx, cy, r, 0.0, 2.0 * M_PI);
    cairo_fill(cr);

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, r * 1.18);
    cairo_text_extents_t te;
    cairo_text_extents(cr, num, &te);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_move_to(cr, cx - te.width * 0.5 - te.x_bearing, cy - te.height * 0.5 - te.y_bearing);
    cairo_show_text(cr, num);
}

/** @brief Draws one theme-aware labeled rounded section box in the Help wireframe diagram. */
static void help_draw_box(cairo_t *cr, double x, double y, double w, double h, const char *num, const char *title, const char *sub, double sr, double sg,
                          double sb, int is_dark, const GdkRGBA *fg) {
    cairo_save(cr);
    ui_cairo_rounded_rect(cr, x, y, w, h, 6.0);
    if (is_dark) {
        cairo_set_source_rgb(cr, 0.17, 0.19, 0.22);
    } else {
        cairo_set_source_rgb(cr, 0.98, 0.985, 0.99);
    }
    cairo_fill_preserve(cr);
    if (is_dark) {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.14);
    } else {
        cairo_set_source_rgba(cr, 0.25, 0.30, 0.36, 0.22);
    }
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);

    if (sr >= 0.0) {
        ui_cairo_rounded_rect(cr, x, y, w, h, 6.0);
        cairo_clip(cr);
        cairo_set_source_rgb(cr, sr, sg, sb);
        cairo_rectangle(cr, x, y, 3.5, h);
        cairo_fill(cr);
    }
    cairo_restore(cr);

    double br = (h >= 34.0) ? 8.5 : 7.5;
    double bx = x + 15.0;
    double by = y + h * 0.5;
    help_draw_badge(cr, bx, by, br, num);

    double tx = bx + br + 8.0;
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.2);
    if (is_dark) {
        cairo_set_source_rgba(cr, fg->red, fg->green, fg->blue, 0.94);
    } else {
        cairo_set_source_rgb(cr, 0.14, 0.17, 0.21);
    }
    if (sub && sub[0] != '\0' && h >= 32.0) {
        cairo_move_to(cr, tx, y + h * 0.43);
        cairo_show_text(cr, title);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 9.6);
        if (is_dark) {
            cairo_set_source_rgba(cr, fg->red, fg->green, fg->blue, 0.62);
        } else {
            cairo_set_source_rgb(cr, 0.38, 0.43, 0.49);
        }
        cairo_move_to(cr, tx, y + h * 0.79);
        cairo_show_text(cr, sub);
    } else {
        cairo_text_extents_t te;
        cairo_text_extents(cr, title, &te);
        cairo_move_to(cr, tx, by - te.height * 0.5 - te.y_bearing);
        cairo_show_text(cr, title);
    }
}

/** @brief Renders the theme-aware 6-zone QScapes UI wireframe at the top of the Help & Guide window. */
static void on_help_wireframe_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data) {
    (void)data;
    if (w < 120 || h < 120) {
        return;
    }

    GdkRGBA fg;
    gtk_widget_get_color(GTK_WIDGET(area), &fg);
    double fg_lum = 0.2126 * fg.red + 0.7152 * fg.green + 0.0722 * fg.blue;
    int is_dark = (fg_lum > 0.5) ? 1 : 0;

    double pad = 2.0;
    double gap = 5.0;
    double uw = (double)w - pad * 2.0;
    double half = (uw - gap) * 0.5;
    double avail_h = (double)h - pad * 2.0 - gap * 5.0;

    double h1 = avail_h * 0.13;
    double h2 = avail_h * 0.21;
    double h3 = avail_h * 0.13;
    double h4 = avail_h * 0.19;
    double h5 = avail_h * 0.19;
    double h6 = avail_h - (h1 + h2 + h3 + h4 + h5);
    double y = pad;

    help_draw_box(cr, pad, y, uw, h1, "1", "Top Bar  —  Play / Stop / Rec · < > Sessions · Key, Mode & 440 Hz · VU Meter", NULL, -1.0, 0.0, 0.0, is_dark,
                  &fg);
    y += h1 + gap;

    help_draw_box(cr, pad, y, half, h2, "2", "Layer A — Base / Bed", "Stretched foundation pad & tone sliders", 0.35, 0.59, 0.85, is_dark, &fg);
    help_draw_box(cr, pad + half + gap, y, half, h2, "2", "Layer B — Atmosphere / Top", "Stretched upper texture, Drift & shimmer", 0.58, 0.46, 0.86, is_dark,
                  &fg);
    y += h2 + gap;

    help_draw_box(cr, pad, y, uw, h3, "3", "Layer C  —  Atmospheric Beds (Rain · Waves · Creek · Rhythm)", NULL, 0.32, 0.64, 0.65, is_dark, &fg);
    y += h3 + gap;

    help_draw_box(cr, pad, y, uw, h4, "4", "Layers D & E — Custom Samples & Built-in Accents",
                  "Top: Layer D1 (Left / Bank D1) & Layer D2 (Right / Bank D2)  ·  Bottom (E1–E4): Bell, Bowl, Sparkle, Thunder", 0.87, 0.63, 0.28, is_dark,
                  &fg);
    y += h4 + gap;

    double cloud_w = 84.0;
    double side_w = (uw - cloud_w - gap * 2.0) * 0.5;
    help_draw_box(cr, pad, y, side_w, h5, "5", "Master Blend & Evolution", "Scale Filter, Breathing, Mood Follow & Vol", 0.51, 0.57, 0.64, is_dark, &fg);
    help_draw_box(cr, pad + side_w + gap, y, cloud_w, h5, "5", "Mood", NULL, 0.51, 0.57, 0.64, is_dark, &fg);
    help_draw_box(cr, pad + side_w + cloud_w + gap * 2.0, y, side_w, h5, "5", "Post-Cloud Space (FX)", "Reverb, Delay & Space Tone", 0.51, 0.57, 0.64, is_dark,
                  &fg);
    y += h5 + gap;

    help_draw_box(cr, pad, y, uw, h6, "6", "Bottom Bars  —  Sample Banks · Roll / Auto Roll · Export · Sessions & Settings", NULL, -1.0, 0.0, 0.0, is_dark,
                  &fg);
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

/** @brief Creates a scrollable Help tab inside stack and returns its configured GtkTextBuffer. */
static GtkTextBuffer *help_make_page(GtkWidget *stack, const char *id, const char *title) {
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_hexpand(scroll, TRUE);
    gtk_widget_set_vexpand(scroll, TRUE);

    GtkWidget *tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 14);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 14);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 10);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(tv), 10);
    gtk_text_view_set_pixels_below_lines(GTK_TEXT_VIEW(tv), 3);
    gtk_widget_add_css_class(tv, "qs-help-tv");
    gtk_widget_set_hexpand(tv, TRUE);
    gtk_widget_set_vexpand(tv, TRUE);

    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_create_tag(buf, "sec", "weight", PANGO_WEIGHT_BOLD, "scale", 0.90, "foreground", "#6b86a3", NULL);
    gtk_text_buffer_create_tag(buf, "b", "weight", PANGO_WEIGHT_BOLD, NULL);
    gtk_text_buffer_create_tag(buf, "i", "style", PANGO_STYLE_ITALIC, NULL);
    gtk_text_buffer_create_tag(buf, "mono", "family", "monospace", "scale", 0.92, NULL);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), tv);
    gtk_stack_add_titled(GTK_STACK(stack), scroll, id, title);
    return buf;
}

/** @brief Opens (or focuses) the QScapes visual Help & Guide window with wireframe and 6-tab manual (F1 / ? Help). */
void on_help_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    LabApp *a = (LabApp *)data;
    if (a->help_win) {
        gtk_window_present(GTK_WINDOW(a->help_win));
        return;
    }

    GtkWidget *win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), "QScapes Help & Guide");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(a->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), 800, 820);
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

    GtkWidget *wire = gtk_drawing_area_new();
    gtk_widget_set_hexpand(wire, TRUE);
    gtk_widget_set_size_request(wire, -1, 224);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(wire), on_help_wireframe_draw, NULL, NULL);
    gtk_box_append(GTK_BOX(vbox), wire);

    GtkWidget *stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_stack_set_transition_duration(GTK_STACK(stack), 140);
    gtk_widget_set_hexpand(stack, TRUE);
    gtk_widget_set_vexpand(stack, TRUE);

    GtkWidget *switcher = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(stack));
    gtk_widget_set_halign(switcher, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(vbox), switcher);

    GtkTextBuffer *b1 = help_make_page(stack, "basics", "Basics");
    help_append(b1, NULL,
                "QScapes turns short audio clips into endless, slowly evolving soundscapes — ideal for relaxing, focus, or playing guitar over a living "
                "backing pad. You do not need any audio engineering background to use it. On a fresh start it loads built-in Bell and Sparkle sounds so you "
                "can press ");
    help_append(b1, "b", "Play");
    help_append(b1, NULL, " right away.\n\n");

    help_append(b1, "sec", "HOW QSCAPES CREATES SOUNDSCAPES\n");
    help_append(b1, NULL,
                "Rather than playing a fixed song from start to finish, QScapes stretches your audio clips into smooth, dreamy layers and lets them slowly "
                "shift over time. You can mix in live weather (rain, waves, creek), add chimes or your own loops, and let QScapes keep the whole mix "
                "harmonically in tune automatically.\n\n");

    help_append(b1, "sec", "THE 6 AREAS OF QSCAPES\n");
    help_append(b1, "b", "• [1] Top Bar: ");
    help_append(b1, NULL,
                "Start/stop playback, record live audio, step through saved sessions (< >), choose the overall musical Key, Mode & Reference A (Hz), and watch "
                "the stereo volume meter.\n");
    help_append(b1, "b", "• [2] Layers A & B: ");
    help_append(b1, NULL, "Your two main stretched sound layers. Layer A forms the steady foundation; Layer B adds movement and shimmer on top.\n");
    help_append(b1, "b", "• [3] Layer C (Weather Beds): ");
    help_append(b1, NULL, "Continuous Rain, Ocean Waves, and Running Creek generated live — no audio files needed.\n");
    help_append(b1, "b", "• [4] Layers D & E (Custom Samples & Built-in Accents): ");
    help_append(b1, NULL,
                "Two slots for your own normal-speed samples or playlists (top row, D1/D2) plus gentle built-in chimes and thunder (bottom row, E1–E4).\n");
    help_append(b1, "b", "• [5] Master Blend & Space FX: ");
    help_append(b1, NULL, "Add slow motion, dial in Reverb & Delay, and let Mood Follow & the 3D Mood Cloud react to live brightness.\n");
    help_append(b1, "b", "• [6] Bottom Bars: ");
    help_append(b1, NULL, "Assign Sample Bank folders, roll new combinations, export tracks, and save/load complete sessions.\n\n");

    help_append(b1, "sec", "BUTTON COLOR GROUPS\n");
    help_append(b1, NULL, "Active toggle buttons are softly color-coded by role so you can read the mix at a glance: ");
    help_append(b1, "b", "amber");
    help_append(b1, NULL, " for Key / Lead / Scale Filter, ");
    help_append(b1, "b", "blue");
    help_append(b1, NULL, " for Motion (Freeze, Drift, Loop, Auto Roll, Randomize), ");
    help_append(b1, "b", "purple");
    help_append(b1, NULL, " for FX / Rev / R+D / Wide, ");
    help_append(b1, "b", "teal");
    help_append(b1, NULL, " for Weather Beds, and ");
    help_append(b1, "b", "orange");
    help_append(b1, NULL, " for Solo. Buttons with a bold inner border are multi-state cycle buttons (left-click cycles modes; right-click turns Off).\n\n");

    help_append(b1, "sec", "HOW KEY, MODE & DRIFT SHAPE YOUR SOUNDSCAPE\n");
    help_append(b1, "b", "• Key (e.g. A, D, G in [1]): ");
    help_append(
        b1, NULL,
        "Think of Key as the shared musical home note for the whole soundscape. Whenever you change the Key dropdown, every pitched layer with "
        "Key Lock enabled (Layers A, B, D1, D2) and the built-in chimes (Layer E) automatically retune to match — so sounds from completely different "
        "recordings blend together instead of clashing. Non-musical sounds like rain, drums, wind, or birds are detected as Atonal and left untouched.\n");
    help_append(b1, "b", "• Mode (e.g. Natural Minor, Major, Dorian in [1]): ");
    help_append(b1, NULL,
                "Sets the emotional flavour of the soundscape: Major feels bright and open, Natural Minor feels calm and introspective, Dorian feels airy and "
                "mystical, and Phrygian feels darker and exotic. Mode controls which notes Drift and the built-in chimes are allowed to step to.\n");
    help_append(b1, "b", "• Reference A (440 Hz in [1]): ");
    help_append(b1, NULL,
                "Sets the concert pitch reference (415.0–466.0 Hz, saved per session; right-click to reset to 440 Hz). Useful when working with samples or "
                "drones tuned away from A=440 (such as 432 Hz, 444 Hz, or 174 Hz): it scales Layer E chimes, the Scale Filter grid, and root key detection to "
                "match without altering your loaded audio.\n");
    help_append(b1, "b", "• Drift (on Layer A/B) & Drift Sync (on Layer D): ");
    help_append(b1, NULL,
                "Without Drift, a stretched pad stays on one note forever. Turning on Drift on Layer A or B tells QScapes to slowly glide to another musical "
                "note in your chosen Key & Mode every Drift Hold seconds — creating the feeling of slow, endless chord changes. Cycling Layer D's Loop/Sync "
                "button to Drift Sync triggers its One-Shot clip halfway through each Layer A/B Drift Hold, while built-in Layer E chimes automatically stay "
                "harmonically aligned with those shifts.\n\n");

    help_append(b1, "i",
                "New to audio terms like Warmth, HPF Pocket, Shimmer, or Dissolve? Open the Glossary tab at the right for plain-English explanations. "
                "There are no rules here — small tweaks can create completely new worlds.\n");

    GtkTextBuffer *b2 = help_make_page(stack, "layers_ab", "Layers A & B");
    help_append(b2, NULL,
                "Layer A generally provides the underlying sound or musical foundation. Layer B adds another sound on top, creating movement, variation, "
                "and depth. You can adjust their individual Level sliders or let Breathing in [5] gently weave them together.\n\n");

    help_append(b2, "sec", "LOADING & STEPPING THROUGH SOUNDS [2]\n");
    help_append(b2, "b", "• Load... / Drag & Drop: ");
    help_append(b2, NULL,
                "Pick any audio file, or drag a file straight from your file manager onto Layer A or Layer B to replace it (replaced bundled session clips "
                "are rescued automatically to Session Audio Trash).\n");
    help_append(b2, "b", "• < and > Buttons: ");
    help_append(b2, NULL,
                "Step backward or forward through your assigned Bank A / Bank B folder in alphabetical order. While playing, QScapes smoothly crossfades "
                "into the next sound.\n\n");

    help_append(b2, "sec", "THE PLAYHEAD BAR (JUMP & TRIM) [2]\n");
    help_append(b2, NULL,
                "Use the trim markers to skip unwanted silence or quiet sections at the beginning or end of a recording without changing the original "
                "audio file.\n");
    help_append(b2, "b", "• Left-Click: ");
    help_append(b2, NULL, "Jump straight to that spot in the file.\n");
    help_append(b2, "b", "• Right-Click: ");
    help_append(b2, NULL, "Set the nearer yellow Start or End trim marker.\n");
    help_append(b2, "b", "• Shift + Right-Click: ");
    help_append(b2, NULL, "Reset trim markers back to the full file.\n\n");

    help_append(b2, "sec", "HOW KEY LOCK, DRIFT & THE KEY READOUT WORK [1] + [2]\n");
    help_append(b2, "b", "• Key Readout (to the right of Drift, e.g. E → F# (+2) or E → F# ~ C# (-5)): ");
    help_append(b2, NULL,
                "The arrow (→) shows Key Lock / Pitch retuning from the file's root to the tuned key, while the tilde (~) shows any active Pitch Drift step "
                "separately so you can always see at a glance that Key Lock is holding your home key.\n");
    help_append(b2, "i", "Example: ");
    help_append(b2, NULL,
                "Suppose the Key in the top bar [1] is F#, and Layer B holds a file in E. With Key Lock on, QScapes shifts E up 2 steps to F# — so the "
                "readout shows E → F# (+2). When Drift is also on and steps to the 5th below (-5 st, C#), the readout shows E → F# ~ C# (-5). Non-musical "
                "sounds like wind or noise show Atonal and are left unshifted.\n\n");

    help_append(b2, "sec", "BUTTONS & SLIDERS [2]\n");
    help_append(b2, "b", "• Mute / Key Lock / ❄ Freeze: ");
    help_append(b2, NULL,
                "Mute silences the layer without losing its place (Ctrl+Click Mute to Solo a layer); Key Lock retunes pitched clips to match the top-bar Key; "
                "Freeze holds the current sound in place so it sustains one endless chord.\n");
    help_append(b2, "b", "• Ping-Pong / Wrap & Drift: ");
    help_append(b2, NULL,
                "Ping-Pong bounces smoothly back and forth at the ends; Wrap crossfades back to the start; Drift slowly glides through the active Mode.\n");
    help_append(b2, "b", "• Stretch & Pitch: ");
    help_append(b2, NULL,
                "Higher Stretch moves through the file more slowly, turning brief moments into long, smooth clouds. Pitch shifts freely in semitones when "
                "Key Lock is off, or snaps strictly to full octaves (-12 / 0 / +12 st) while Key Lock is on so the layer never goes out of key.\n");
    help_append(b2, "b", "• Shimmer / Fifth (+5th) / Sub (-Oct): ");
    help_append(b2, NULL,
                "Shimmer adds a higher octave for sparkle; Fifth adds a musical fifth for organ/choir richness; Sub adds a lower octave for deep warmth.\n");

    GtkTextBuffer *b3 = help_make_page(stack, "layers_cd", "Layers C, D & E");
    help_append(b3, "sec", "LAYER C — WEATHER & RHYTHM BEDS [3]\n");
    help_append(b3, NULL,
                "Weather Beds create continuous background sounds with slow organic swells that automatically tuck softly beneath active music and bloom "
                "forward during quiet sections or breakdowns. Choose between Rain, Waves, Creek, and tempo-synced Rhythm — generated live with no audio "
                "files needed.\n");
    help_append(b3, "b", "• Left-Click (Cycle Variants): ");
    help_append(b3, NULL,
                "Rain (1: Drizzle / 2: Warm Roof), Waves (1: Surf / 2: Deep Swell), Creek (1: Forest / 2: Mountain Brook), and Rhythm (split 5/5 bank). "
                "Click the left half of Rhythm (teal edge) to cycle Digital synths (Ride / Hi-Hat / Shaker / Groove / Pulse / Off), or the right half "
                "(amber edge) to cycle embedded Analog loops (Tribal / Space / Jazz / Swing / Brushes / Off).\n");
    help_append(b3, "b", "• Rhythm Sync Source (Auto / D1 / D2 / Free) & Tempo Nudge (< | >): ");
    help_append(b3, NULL,
                "Choose what Rhythm locks to: Auto (D1/D2 rhythmic loops), D1 only, D2 only, or Free (runs on its own steady internal tempo with gentle "
                "organic breathing, independent of Layer D; right-click jumps back to Auto). Locked tempos hold steadily across ambient clips or Rest "
                "breakdowns, and volume gently dips on quiet passages instead of cutting out. When free-running, < and > nudge your baseline tempo in 5% "
                "steps (30–240 BPM). When locked to D1 or D2 (shown as ·D1 / ·D2 "
                "above < | >), < and > switch cleanly between ½×, 1×, and 2× without disturbing your free-run nudge. Click | to reset the active mode.\n");
    help_append(b3, "b", "• Right-Click: ");
    help_append(b3, NULL, "Jump straight to Off.\n\n");

    help_append(b3, "sec", "LAYER D — YOUR OWN SAMPLES (D1 LEFT / D2 RIGHT) [4]\n");
    help_append(b3, NULL, "Two independent sample slots for unstretched audio clips: Layer D1 (left) uses Bank D1, and Layer D2 (right) uses Bank D2.\n");
    help_append(b3, "b", "• Playlist & Drag & Drop: ");
    help_append(b3, NULL,
                "Click Playlist to open the Playlist Manager where you can add one or more clips (Add...), reorder tracks via drag-and-drop or Up/Down, "
                "remove selected clips (Remove / Delete / BackSpace; Ctrl+A to select all; click empty space or press Esc to unselect), or double-click any "
                "row to audition live. Dragging audio files directly from your file manager onto Layer D1 or D2 appends them to that slot's playlist "
                "(automatically promoting a single clip into a [1/N] playlist). Single-clip slots stay locked to your chosen file and never pull from Banks "
                "automatically.\n");
    help_append(b3, "b", "• Accent Mode (Loop off): ");
    help_append(b3, NULL,
                "Plays your clip in full (capped at 12 seconds) with 1x–3x repeats, then waits Spc (1–60 s) of quiet gap before the next trigger — "
                "useful for chimes, bird calls, or short phrases. For playlists of 2+ clips, QScapes silently queues the next clip during the quiet gap "
                "so each clip plays once in turn (or shuffled when Rnd + List is active).\n");
    help_append(b3, "b", "• Loop/Sync (3-State Mode Button): ");
    help_append(b3, NULL,
                "Left-click cycles Off (Loop/Sync) → Loop → Drift Sync (right-click returns to Off). "
                "When unlit (Accent mode), your clip plays in full (capped at 12 seconds) with 1x–3x repeats, then waits Spc (1–60 s) of quiet gap before "
                "the next trigger — playlists of 2+ clips silently queue the next clip during the gap (or shuffle when Rnd + List is active). "
                "In Loop mode, your clip plays continuously with a smooth equal-power crossfade and the right-hand slider becomes Swap (1–240 s, or Hold at "
                "max); at Swap >= 10 s, playlists finish the loop, fade into an automatic ambient breakdown (Rest), and bloom the next clip in aligned with "
                "Pitch Drift when active. "
                "In Drift Sync mode, One-Shot clips sync strictly to Layer A/B's Drift Midpoint (never piling up if a phrase is still playing), and the "
                "right-hand slider becomes Len (4–60 s, or Full at max) to control how long each phrase plays before fading out. If both Layer A and B Drift "
                "are off, the Len slider dims and displays Wait A/B until you enable Drift on Layer A or B.\n");
    help_append(b3, "b", "• Wide (Stereo Expander): ");
    help_append(
        b3, NULL,
        "Keeps bass centered while spreading higher details out to the left and right — leaving a clean middle space for guitar or lead instruments.\n");
    help_append(b3, "b", "• Mute, Key / Lead & FX: ");
    help_append(b3, NULL,
                "Mute silences the slot without losing loop phase (Ctrl+Click to Solo). Key cycles Off / Key (follow Target Key) / Lead (pitched clips >= 3 s "
                "drive the top-bar Key unshifted; shorter clips follow silently; right-click for Off). FX cycles Off (100% dry) / Rev (subtle Hall Reverb "
                "glue) / R+D (Hall Reverb + Ping-Pong Delay) identically in both Loop and Accent modes (right-click for Off).\n\n");

    help_append(b3, "sec", "LAYER E — BUILT-IN ACCENTS (E1–E4, BOTTOM ROW) [4]\n");
    help_append(b3, NULL,
                "Bell, Bowl, Sparkle, and Thunder are built-in sounds that follow the Key & Mode selected in the top bar [1], helping them blend "
                "musically with the rest of your soundscape without clashing.\n");
    help_append(b3, "b", "• Voice Button: ");
    help_append(
        b3, NULL,
        "Left-click cycles through 3 sound styles from low to high pitch (e.g. Temple / Bronze / Glass Bell) and Off. Right-click turns it straight Off.\n");
    help_append(b3, "b", "• ♪ Test: ");
    help_append(b3, NULL, "Strikes the sound right now (even while paused) so you can set its volume immediately.\n");
    help_append(b3, "b", "• FX & 1x–3x: ");
    help_append(b3, NULL,
                "FX cycles Off (dry) / Rev (Hall Reverb) / R+D (Hall Reverb + Ping-Pong Delay; right-click for Off). 1x–3x chooses how many fading strikes "
                "play per trigger. Built-in chimes automatically lock to consonant intervals (unison, fifth, or octave) of your Target/Lead Key and any active "
                "Layer A/B Drift so they blend cleanly without clashing.\n");
    help_append(b3, "b", "• Lvl & Spc: ");
    help_append(b3, NULL, "Volume and average seconds between triggers (shows a live count-up while playing).\n\n");

    help_append(b3, "sec", "SHARED LAYER D & E TONE [4]\n");
    help_append(b3, "b", "• Dissolve Send & Warmth / Tone: ");
    help_append(b3, NULL,
                "Dissolve melts Layer E built-in accents into a dreamy mist so they fade away gradually instead of ending abruptly. Warmth / Tone softens "
                "bright highs across all of Layers D & E.\n");

    GtkTextBuffer *b4 = help_make_page(stack, "mix_fx", "Mix, FX & Auto");
    help_append(b4, "sec", "MASTER BLEND & EVOLUTION [5]\n");
    help_append(b4, "b", "• Scale Filter: ");
    help_append(b4, NULL,
                "Gently emphasizes notes that belong to your chosen Key & Mode and softens out-of-scale frequencies, helping noisy or complex clips sound "
                "more musical.\n");
    help_append(b4, "b", "• Randomize: ");
    help_append(b4, NULL,
                "Cycles Off / Randomize (adds organic variation to Pitch Drift, hold times, Layer B Swell gaps, and accent timing while preserving "
                "Layer D playlist order) / Rnd + List (also shuffles Layer D playlists and Bank picks; right-click for Off).\n");
    help_append(b4, "b", "• Breathing & Tone LFO: ");
    help_append(b4, NULL,
                "Slowly and automatically changes volume and brightness over roughly 30–40 seconds, creating a gentle breathing effect that keeps the "
                "soundscape from feeling static.\n");
    help_append(b4, "b", "• Layer B Swell & Drift Hold: ");
    help_append(b4, NULL, "Layer B Swell opens quiet pockets so echoes stand out; Drift Hold sets how many seconds each Drift note lasts.\n");
    help_append(b4, "b", "• Master Vol, Mood Follow & Mood Cloud: ");
    help_append(b4, NULL,
                "Master Vol sets overall loudness (100% = unity; gently limited above 100% to prevent distortion). Mood Follow reacts to how dark or bright "
                "Layers A & B sound in real time: it subtly adjusts Warmth, Shimmer, Reverb/Delay Mix, and Space Tone (without moving your sliders), while "
                "coloring and swirling the 3D Mood Cloud from cool indigo (dark) to warm amber/red (bright) and pulsing gently with Layer D & E beats.\n\n");

    help_append(b4, "sec", "POST-CLOUD SPACE [5]\n");
    help_append(b4, "b", "• Route & Space Tone: ");
    help_append(b4, NULL,
                "Route chooses which stretched layers pass through Reverb and Delay (Layer B Only keeps Layer A clean and grounded). Space Tone shapes "
                "the brightness of the Reverb and Delay tails from dark velvet (0%) to airy shimmer (100%).\n");
    help_append(b4, "i", "Tip: ");
    help_append(b4, NULL,
                "If you are playing guitar or bass over QScapes, try Layer B Only and raise Layer B's HPF Pocket to around 250–400 Hz. This clears out "
                "competing bass frequencies and leaves more room for your instrument.\n\n");

    help_append(b4, "sec", "HOW AUTO-ROTATION TIMERS WORK [1] + [4] + [6]\n");
    help_append(b4, NULL,
                "All timers operate independently while playing — enabling one automatic feature does not change or reset the timing of the others:\n");
    help_append(b4, "mono",
                "• Mode Auto  [1]  Every 1.0 min    Steps scale modes (defers to D Rest if pitched loop active)\n"
                "• Key Auto   [1]  Every 1.5 min    Moves Key by fifths (defers to D Rest if pitched loop active)\n"
                "• Auto Roll  [6]  2.5m B / 4.0m A  Pitch-aware Bank A/B swaps with 18 s spacing guard\n"
                "• D1/D2 Pool [4]  Spc / Swap       One-Shot: next clip after Spc gap · Loop: Swap or Hold\n");

    GtkTextBuffer *b5 = help_make_page(stack, "banks_rec", "Banks, Rec & Tips");
    help_append(b5, "sec", "SAMPLE BANKS & ROLL [6]\n");
    help_append(b5, NULL,
                "A Sample Bank is simply a folder of audio files that QScapes can draw from. You can organize different types of sounds into separate "
                "folders and assign them to the layers.\n");
    help_append(b5, "b", "• Bank A / B / D1 / D2: ");
    help_append(b5, NULL,
                "Click any Bank button (or Settings) to assign a folder. Bank D1 feeds Layer D1 (left) and Bank D2 feeds Layer D2 (right). "
                "The number in parentheses shows how many audio files were found.\n");
    help_append(b5, "b", "• ↻ Roll: ");
    help_append(b5, NULL,
                "Use Roll whenever you want inspiration or a fresh starting point. QScapes picks a new combination from your assigned Banks and chooses "
                "a suitable Stretch setting automatically (crossfading smoothly if playing).\n\n");

    help_append(b5, "sec", "LIVE RECORDING VS OFFLINE EXPORT [1] + [6]\n");
    help_append(b5, "b", "• Live Recording (Rec) [1]: ");
    help_append(b5, NULL,
                "Captures exactly what you hear while QScapes is playing into a 24-bit FLAC file with automatic 3-second fade-in and fade-out. Click Rec "
                "(or press R) again while recording to pause or resume. Set Length in [6] to Unlim (0) to record until you click Stop, or pick a 1–15 min "
                "auto-stop limit. Stopping a recording opens the Save dialog (pre-filled with your active session name) while playback continues; click Stop "
                "again to halt playback.\n");
    help_append(b5, "b", "• Offline Export (Export...) [6]: ");
    help_append(b5, NULL,
                "Creates the finished audio file faster than real time — following your Layer D1/D2 playlists, Loop Swaps, Rest breakdowns, "
                "and Lead key changes so it matches a live recording. Use Length in [6] to choose a 1–15 min output track "
                "duration (0 defaults to 3 min), as either a 3s Fade song or a 4s Seamless loop in 24-bit FLAC or WAV. Saving a FLAC also creates "
                "a companion 320 kbps MP3 in the background when ffmpeg is installed.\n\n");

    help_append(b5, "sec", "SESSIONS & CONNECTING TO QJAMS [6]\n");
    help_append(b5, "b", "• < > Session Stepper [1]: ");
    help_append(b5, NULL,
                "Quickly rotate backward or forward through all saved .qscapes files in your Sessions folder (wraps around and keeps playback running if "
                "already playing).\n");
    help_append(b5, "b", "• ↺ New / Load Session / Save Session [6]: ");
    help_append(b5, NULL,
                "A .qscapes file bundles your settings and loaded audio clips (including Layer D1/D2 playlists) so you can save, share, and reopen a "
                "complete soundscape project. If you have unsaved edits, QScapes prompts to Save, Discard, or Cancel before switching sessions, clicking "
                "↺ New, or closing the window. Your last state also reopens automatically next time you launch QScapes.\n");
    help_append(b5, "b", "• 🗑 Session Audio Trash: ");
    help_append(b5, NULL,
                "Whenever you replace or remove a bundled session clip, QScapes rescues a copy into the in-app Session Trash (keeping the latest 50) "
                "so you can restore it directly to Layer A, B, D1, or D2 (appending to D1/D2 playlists if occupied). Select rows to delete with Delete / "
                "BackSpace or Empty Selection, press Ctrl+A to select all, or click empty space / a date header (or press Esc) to unselect.\n");
    help_append(b5, "b", "• Using QScapes with QJams: ");
    help_append(b5, NULL,
                "QScapes outputs standard JACK/PipeWire stereo ports (QScapes:out_L / out_R). In QJams, select QScapes as an AUX input — once connected, "
                "QScapes behaves like another sound source in QJams, so you can practice or record your guitar and the soundscape together.\n\n");

    help_append(b5, "sec", "SHORTCUTS & MOUSE TIPS\n");
    help_append(b5, "b", "• Space / P: ");
    help_append(b5, NULL, "Play / Pause\n");
    help_append(b5, "b", "• S: ");
    help_append(b5, NULL, "Stop active recording, halt playback in place (1st press), or rewind & reset timers (2nd press)\n");
    help_append(b5, "b", "• R: ");
    help_append(b5, NULL, "Start live recording, or Pause / Resume while recording (press S to stop & save)\n");
    help_append(b5, "b", "• Ctrl+S: ");
    help_append(b5, NULL, "Quick-save current session (no confirmation prompt)\n");
    help_append(b5, "b", "• Ctrl+Click Mute: ");
    help_append(b5, NULL, "Solo that layer (click again to exit Solo)\n");
    help_append(b5, "b", "• F1 / Esc: ");
    help_append(b5, NULL, "Open / Close Help & Guide (Esc also stops active playback/recording in the main window, or unselects/closes in Playlist & Trash)\n");
    help_append(b5, "b", "• Right-Click: ");
    help_append(b5, NULL,
                "Instant Off on any bold-edged cycle button (Weather, Layer E voice, Layer D Key/Lead, Layer D Loop/Sync, Layer D/E FX, and Randomize); "
                "set Start/End trim on Playhead bars\n");
    help_append(b5, "b", "• Hover: ");
    help_append(b5, NULL, "Rest your mouse over any button or slider for a quick reminder of what it does.\n");

    GtkTextBuffer *b6 = help_make_page(stack, "glossary", "Glossary");
    // help_append(b6, "sec", "PLAIN-ENGLISH GLOSSARY\n");
    help_append(b6, "b", "• Atonal: ");
    help_append(b6, NULL,
                "A sound with no clear musical note — such as rain, wind, drums, or bird calls. QScapes leaves atonal clips at their natural pitch even "
                "when Key Lock is on.\n");
    help_append(b6, "b", "• Breathing & Swell: ");
    help_append(b6, NULL,
                "Slow, automatic volume waves. Breathing gently raises and lowers Layers A & B out of sync so the mix feels alive; Layer B Swell creates "
                "brief quiet pockets so Reverb and Delay echoes shine through.\n");
    help_append(b6, "b", "• Dissolve: ");
    help_append(b6, NULL, "Melts Layer E chimes and built-in accents into a soft background mist so they fade away gradually instead of stopping abruptly.\n");
    help_append(b6, "b", "• Drift (Pitch Drift): ");
    help_append(b6, NULL,
                "Slowly moves a layer's pitch through musical notes that fit your chosen Key & Mode, turning a single steady drone into gentle, evolving "
                "chord changes. On Layer D, setting Loop/Sync to Drift Sync triggers its One-Shot clip at the midpoint of Layer A/B's Drift Hold.\n");
    help_append(b6, "b", "• HPF Pocket (High-Pass Filter): ");
    help_append(b6, NULL,
                "Trims away deep bass frequencies from a layer. Raising it on Layer B clears space in the low end so Layer A — or a live guitar or bass — "
                "sounds clean instead of muddy.\n");
    help_append(b6, "b", "• Key & Key Lock: ");
    help_append(b6, NULL,
                "Key is the home note of your soundscape (like A or G). Key Lock automatically retunes pitched audio clips to match that Key so different "
                "recordings blend harmoniously without clashing.\n");
    help_append(b6, "b", "• Layer: ");
    help_append(b6, NULL,
                "One individual sound source in your mix (a stretched pad, weather, a sample loop, or a chime). Combining layers builds a rich soundscape.\n");
    help_append(b6, "b", "• Mode (Scale Mode): ");
    help_append(b6, NULL,
                "The set of musical notes that defines the mood — for example Major (bright), Natural Minor (calm/melancholic), Dorian (airy), or "
                "Phrygian (dark/exotic). Mode guides Pitch Drift, Scale Filter, and the built-in chimes.\n");
    help_append(b6, "b", "• Mood Follow & Mood Cloud: ");
    help_append(b6, NULL,
                "QScapes listens to how dark or bright your stretched pads are right now. Mood Follow uses that reading to gently open or soften your tone "
                "and space effects automatically, while the 3D Mood Cloud visualizes it (indigo = dark, amber/red = bright) and pulses softly with beats.\n");
    help_append(b6, "b", "• Reference A (Hz): ");
    help_append(b6, NULL,
                "The tuning anchor (concert pitch A4, standard 440.0 Hz) used to align Layer E chimes, the Scale Filter, and root key detection with "
                "non-440 Hz recordings (such as 432 Hz or 444 Hz).\n");
    help_append(b6, "b", "• Reverb & Delay (Post-Cloud Space): ");
    help_append(b6, NULL,
                "Reverb adds the spacious ambience of a large hall; Delay adds gentle left-to-right echoes. Space Tone controls whether those tails sound "
                "dark and velvety or bright and airy.\n");
    help_append(b6, "b", "• Sample Bank: ");
    help_append(b6, NULL,
                "Any folder of audio files (WAV, FLAC, MP3, OGG) assigned to Bank A, B, D1, or D2 so you can step through clips (< >) or roll new "
                "combinations automatically.\n");
    help_append(b6, "b", "• Scale Filter: ");
    help_append(b6, NULL, "A musical filter that boosts frequencies belonging to your chosen Key & Mode and quiets out-of-scale notes.\n");
    help_append(b6, "b", "• Session (.qscapes): ");
    help_append(b6, NULL,
                "A single self-contained project file that stores all your sliders, switches, and loaded audio clips so you can reopen or share an exact "
                "soundscape later.\n");
    help_append(b6, "b", "• Shimmer / Fifth (+5th) / Sub (-Oct): ");
    help_append(b6, NULL,
                "Harmonic layers blended directly into the stretched sound: Shimmer adds a sparkling high octave, Fifth adds an organ/choir-like fifth, "
                "and Sub adds a deep lower octave.\n");
    help_append(b6, "b", "• Stretching (PaulStretch): ");
    help_append(b6, NULL,
                "Slowing a clip down 10x to 100x without lowering its pitch, turning even a one-second note or chord into a smooth, endless cloud.\n");
    help_append(b6, "b", "• Warmth (Tone): ");
    help_append(b6, NULL, "Softens sharp or bright high frequencies. Lowering Warmth makes a sound darker, smoother, and further in the background.\n");
    help_append(b6, "b", "• Wide: ");
    help_append(b6, NULL,
                "Spreads higher frequencies toward the left and right speakers while keeping bass centered — creating a wide stereo feel with room in the "
                "middle.\n");

    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(card, "qs-card");
    gtk_widget_set_hexpand(card, TRUE);
    gtk_widget_set_vexpand(card, TRUE);
    gtk_box_append(GTK_BOX(card), stack);
    gtk_box_append(GTK_BOX(vbox), card);

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *credit = gtk_label_new("QScapes © 2026 Rob Wijhenke");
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
