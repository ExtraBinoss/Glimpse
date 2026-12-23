#include "file.h"
#include "../../pkg/liquid-glass/gtk/widget-backdrop.h"
#include <pango/pangocairo.h>

// Keep only a C proxy on the widget. The host lends the Blood callback
// for the duration of a dispatch, including nested GTK dialogs.
#ifndef GE_ACTIVE_SHADER
LgShader ge_shader;
#define GE_ACTIVE_SHADER ge_shader
#endif

static void ge_paint(unsigned char *dst, size_t len, const unsigned char *src,
                     size_t src_len, guint64 w, guint64 h, int accent) {
    if (GE_ACTIVE_SHADER)
        GE_ACTIVE_SHADER(dst, len, src, src_len, w, h, accent);
}

int (*ge_token)(const unsigned char *, size_t);
typedef struct {
    GtkWindow *window;
    GtkTextView *view;
    GtkTextBuffer *buffer;
    GtkWidget *toolbar, *edit, *actions, *search, *query, *replacement, *save_button, *numbers;
    GtkWidget *toast, *message, *open_saved;
    GFile *saved;
    guint toast_timeout;
    GtkLabel *edit_label;
    GtkTextTag *styles[6];
    char *path, *baseline, *preview_path, *preview_text;
    const char *eol;
    gboolean standalone, attached, editing, modal;
    guint idle;
    int line;
} Editor;
static Editor ed;

static char *content(void) {
    GtkTextIter a, b;
    gtk_text_buffer_get_bounds(ed.buffer, &a, &b);
    return gtk_text_buffer_get_text(ed.buffer, &a, &b, TRUE);
}

static const char *plain(const char *raw) {
    return g_str_has_prefix(raw, GE_BOM) ? raw + 3 : raw;
}

static gboolean dismiss_toast(gpointer unused) {
    (void)unused;
    g_clear_handle_id(&ed.toast_timeout, g_source_remove);
    gtk_revealer_set_reveal_child(GTK_REVEALER(ed.toast), FALSE);
    g_clear_object(&ed.saved);
    return G_SOURCE_REMOVE;
}

static void notify_editor(const char *message, const char *path) {
    g_clear_handle_id(&ed.toast_timeout, g_source_remove);
    g_clear_object(&ed.saved);
    if (path) ed.saved = g_file_new_for_path(path);
    gtk_label_set_text(GTK_LABEL(ed.message), message);
    gtk_widget_set_visible(ed.open_saved, path != NULL);
    gtk_revealer_set_reveal_child(GTK_REVEALER(ed.toast), TRUE);
    ed.toast_timeout = g_timeout_add(path ? 5000 : 2500, dismiss_toast, NULL);
}

#include "clipboard.h"

static void opened_saved(GObject *source, GAsyncResult *result, gpointer data) {
    (void)data;
    g_autoptr(GError) error = NULL;
    GtkFileLauncher *launcher = GTK_FILE_LAUNCHER(source);
    if (!gtk_file_launcher_launch_finish(launcher, result, &error) &&
        !g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
        ed.attached && !ed.saved && ed.path &&
        g_strcmp0(ed.path, g_file_peek_path(gtk_file_launcher_get_file(launcher))) == 0)
        notify_editor("Could not open file", NULL);
}

static void open_saved(void) {
    if (!ed.saved) return;
    g_autoptr(GtkFileLauncher) launcher = gtk_file_launcher_new(ed.saved);
    dismiss_toast(NULL);
    gtk_widget_grab_focus(GTK_WIDGET(ed.view));
    gtk_file_launcher_launch(launcher, ed.window, NULL, opened_saved, NULL);
}

static void alert_done(GObject *source, GAsyncResult *result, gpointer data) {
    *(int *)data = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL);
}

static int alert(const char *message, const char *detail, const char *const *buttons) {
    g_autoptr(GtkAlertDialog) dialog = gtk_alert_dialog_new("%s", message);
    gtk_alert_dialog_set_detail(dialog, detail);
    if (buttons) gtk_alert_dialog_set_buttons(dialog, buttons);
    gtk_alert_dialog_set_cancel_button(dialog, 0);
    gtk_alert_dialog_set_default_button(dialog, buttons ? 2 : 0);
    int answer = -2;
    ed.modal = TRUE;
    gtk_alert_dialog_choose(dialog, ed.window, NULL, alert_done, &answer);
    while (answer == -2) g_main_context_iteration(NULL, TRUE);
    ed.modal = FALSE;
    return answer;
}

typedef struct { gboolean done; GFile *file; } Choice;
static void chosen(GObject *source, GAsyncResult *result, gpointer data) {
    Choice *choice = data;
    choice->file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, NULL);
    choice->done = TRUE;
}

static char *choose_path(void) {
    g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Save As");
    g_autoptr(GFile) initial = g_file_new_for_path(ed.path);
    gtk_file_dialog_set_initial_file(dialog, initial);
    Choice choice = {0};
    ed.modal = TRUE;
    gtk_file_dialog_save(dialog, ed.window, NULL, chosen, &choice);
    while (!choice.done) g_main_context_iteration(NULL, TRUE);
    ed.modal = FALSE;
    if (!choice.file) return NULL;
    char *path = g_file_get_path(choice.file);
    g_object_unref(choice.file);
    if (!path) alert("Could not save file", "Choose a local path.", NULL);
    return path;
}

static gboolean save_to(const char *target, GError **error) {
    g_autofree char *text = content();
    g_autofree char *bytes = plain(ed.baseline) == ed.baseline
        ? g_steal_pointer(&text) : g_strconcat(GE_BOM, text, NULL);
    gboolean same = g_str_equal(target, ed.path);
    if (!ge_write(target, same ? ed.baseline : NULL, bytes, error)) return FALSE;
    // The preview host still points at its original selection after Save As.
    if (!same && !ed.standalone && !ed.preview_path) {
        ed.preview_path = g_strdup(ed.path);
        ed.preview_text = g_strdup(plain(ed.baseline));
    }
    g_set_str(&ed.path, target);
    g_free(ed.baseline);
    ed.baseline = g_steal_pointer(&bytes);
    gtk_text_buffer_set_modified(ed.buffer, FALSE);
    g_autofree char *name = g_filename_display_basename(target);
    notify_editor("Saved", ed.path);
    gtk_widget_set_tooltip_text(ed.open_saved, name);
    if (ed.standalone) gtk_window_set_title(ed.window, name);
    return TRUE;
}

static gboolean save(gboolean save_as) {
    g_autofree char *target = save_as ? choose_path() : g_strdup(ed.path);
    if (!target) return FALSE;
    g_autoptr(GError) error = NULL;
    if (save_to(target, &error)) return TRUE;
    alert("Could not save file", error->message, NULL);
    return FALSE;
}

gboolean ge_guard(void) {
    if (ed.modal) return FALSE;
    if (!ed.editing || !gtk_text_buffer_get_modified(ed.buffer)) return TRUE;
    g_autofree char *text = content();
    if (g_str_equal(text, plain(ed.baseline))) return TRUE;
    const char *buttons[] = { "Cancel", "Discard", "Save", NULL };
    g_autofree char *name = g_filename_display_basename(ed.path);
    switch (alert("Save your changes?", name, buttons)) {
    case 1:
        gtk_text_buffer_set_text(ed.buffer, plain(ed.baseline), -1);
        gtk_text_buffer_set_modified(ed.buffer, FALSE);
        return TRUE;
    case 2: return save(FALSE);
    default: return FALSE;
    }
}

static void numbers(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data) {
    (void)data;
    GdkRectangle viewport;
    gtk_text_view_get_visible_rect(ed.view, &viewport);
    GtkTextIter iter;
    gtk_text_view_get_line_at_y(ed.view, &iter, viewport.y, NULL);
    g_autoptr(PangoLayout) layout = gtk_widget_create_pango_layout(GTK_WIDGET(area), NULL);
    GtkTextIter cursor;
    gtk_text_buffer_get_iter_at_mark(ed.buffer, &cursor, gtk_text_buffer_get_insert(ed.buffer));
    do {
        int y;
        gtk_text_view_get_line_yrange(ed.view, &iter, &y, NULL);
        y -= viewport.y;
        if (y >= height) break;
        char line[24];
        g_snprintf(line, sizeof line, "%d", gtk_text_iter_get_line(&iter) + 1);
        pango_layout_set_text(layout, line, -1);
        int w;
        pango_layout_get_pixel_size(layout, &w, NULL);
        if (gtk_text_iter_get_line(&iter) == gtk_text_iter_get_line(&cursor))
            cairo_set_source_rgb(cr, 1, 0.25, 0.36);
        else cairo_set_source_rgb(cr, 0.56, 0.53, 0.55);
        cairo_move_to(cr, width - w - 8, y);
        pango_cairo_show_layout(cr, layout);
    } while (gtk_text_iter_forward_line(&iter));
}

// Syntax never owns a copy of the document. Bound each slice to short lines.
static gboolean highlight(gpointer data) {
    (void)data;
    int lines = gtk_text_buffer_get_line_count(ed.buffer);
    gint64 deadline = g_get_monotonic_time() + 2500;
    while (ed.line < lines && g_get_monotonic_time() < deadline) {
        GtkTextIter a, b;
        gtk_text_buffer_get_iter_at_line(ed.buffer, &a, ed.line++);
        b = a;
        gtk_text_iter_forward_line(&b);
        gtk_text_buffer_remove_all_tags(ed.buffer, &a, &b);
        if (!ge_token || gtk_text_iter_get_chars_in_line(&a) > 4096) continue;
        g_autofree char *line = gtk_text_buffer_get_text(ed.buffer, &a, &b, TRUE);
        const char *p = line;
        while (*p) {
            const char *start = p;
            if (p[0] == '/' && p[1] == '/') p += strlen(p);
            else if (*p == '"' || *p == '\'') {
                char quote = *p++;
                while (*p) {
                    if (*p == '\\' && p[1]) { p += 2; continue; }
                    if (*p++ == quote) break;
                }
            } else if (g_ascii_isalnum(*p) || *p == '_') {
                do { p++; } while (g_ascii_isalnum(*p) || *p == '_');
            } else { p = g_utf8_next_char(p); continue; }
            int style = ge_token((const unsigned char *)start, p - start);
            if (style <= 0 || (guint)style >= G_N_ELEMENTS(ed.styles)) continue;
            GtkTextIter left = a;
            gtk_text_iter_set_line_index(&left, start - line);
            GtkTextIter right = left;
            gtk_text_iter_forward_chars(&right, g_utf8_strlen(start, p - start));
            gtk_text_buffer_apply_tag(ed.buffer, ed.styles[style], &left, &right);
        }
    }
    if (ed.line < lines) return G_SOURCE_CONTINUE;
    ed.idle = 0;
    return G_SOURCE_REMOVE;
}

static void refresh(void) {
    gtk_widget_queue_draw(ed.numbers);
    if (!ed.editing || !g_str_has_suffix(ed.path, ".blood")) return;
    ed.line = 0;
    if (!ed.idle) ed.idle = g_idle_add(highlight, NULL);
}

static void modified(void) {
    if (!ed.editing) return;
    gboolean dirty = gtk_text_buffer_get_modified(ed.buffer);
    if (dirty) gtk_widget_add_css_class(ed.save_button, "modified");
    else gtk_widget_remove_css_class(ed.save_button, "modified");
    gtk_widget_set_tooltip_text(ed.save_button, dirty ? "Unsaved changes · Save (Ctrl+S)" : "Save (Ctrl+S)");
}

static void show_search(gboolean visible) {
    gtk_widget_set_visible(ed.search, visible);
    gtk_text_view_set_bottom_margin(ed.view, visible ? 136 : 84);
}

static void inactive(void) {
    g_clear_handle_id(&ed.idle, g_source_remove);
    ed.editing = FALSE;
    gtk_text_view_set_editable(ed.view, FALSE);
    gtk_text_view_set_cursor_visible(ed.view, FALSE);
    gtk_text_buffer_set_enable_undo(ed.buffer, FALSE);
    if (ed.preview_path) {
        g_free(ed.path);
        ed.path = g_steal_pointer(&ed.preview_path);
        gtk_text_buffer_set_text(ed.buffer, ed.preview_text, -1);
        g_clear_pointer(&ed.preview_text, g_free);
    }
    GtkTextIter a, b;
    gtk_text_buffer_get_bounds(ed.buffer, &a, &b);
    gtk_text_buffer_remove_all_tags(ed.buffer, &a, &b);
    gtk_widget_set_visible(ed.edit, TRUE);
    gtk_widget_set_visible(ed.actions, FALSE);
    show_search(FALSE);
    gtk_widget_set_visible(ed.numbers, FALSE);
    gtk_editable_set_text(GTK_EDITABLE(ed.query), "");
    gtk_editable_set_text(GTK_EDITABLE(ed.replacement), "");
    gtk_label_set_text(ed.edit_label, "Edit  Ctrl+E");
    gtk_widget_set_tooltip_text(ed.edit, "Edit (Ctrl+E)");
    dismiss_toast(NULL);
    g_clear_pointer(&ed.baseline, g_free);
}

static void begin_edit(char *raw) {
    ed.baseline = raw;
    const char *text = plain(raw);
    const char *eol = strpbrk(text, "\r\n");
    ed.eol = !eol || *eol == '\n' ? "\n" : eol[1] == '\n' ? "\r\n" : "\r";
    ed.editing = TRUE;
    gtk_text_buffer_set_modified(ed.buffer, FALSE);
    modified();
    gtk_text_buffer_set_enable_undo(ed.buffer, TRUE);
    gtk_text_view_set_editable(ed.view, TRUE);
    gtk_text_view_set_cursor_visible(ed.view, TRUE);
    gtk_widget_set_visible(ed.edit, !ed.standalone);
    gtk_label_set_text(ed.edit_label, "Preview");
    gtk_widget_set_tooltip_text(ed.edit, "Preview (Ctrl+E)");
    gtk_widget_set_visible(ed.actions, TRUE);
    gtk_widget_set_visible(ed.numbers, TRUE);
    gtk_widget_grab_focus(GTK_WIDGET(ed.view));
    refresh();
}

// The standalone host has just validated this exact snapshot. Retain it
// for conflict detection at save time without re-reading or flattening GTK.
void ge_open_document(const char *path, char *raw) {
    ed.path = g_strdup(path);
    ed.attached = TRUE;
    gtk_text_buffer_set_text(ed.buffer, plain(raw), -1);
    GtkTextIter start;
    gtk_text_buffer_get_start_iter(ed.buffer, &start);
    gtk_text_buffer_place_cursor(ed.buffer, &start);
    gtk_widget_set_visible(ed.toolbar, TRUE);
    begin_edit(raw);
}

static void toggle(void) {
    if (ed.editing) {
        if (!ed.standalone && ge_guard()) inactive();
        return;
    }
    if (!ed.path) return;
    g_autoptr(GError) error = NULL;
    g_autofree char *raw = ge_read(ed.path, &error);
    g_autofree char *text = content();
    if (!raw || !g_str_equal(plain(raw), text)) {
        alert("Editing unavailable", error ? error->message : "The file changed. Reopen the preview.", NULL);
        return;
    }
    begin_edit(g_steal_pointer(&raw));
}

static void find_next(void) {
    const char *query = gtk_editable_get_text(GTK_EDITABLE(ed.query));
    if (!*query) return;
    GtkTextIter start, a, b;
    gtk_text_buffer_get_iter_at_mark(ed.buffer, &start, gtk_text_buffer_get_insert(ed.buffer));
    if (!gtk_text_iter_forward_search(&start, query, GTK_TEXT_SEARCH_TEXT_ONLY, &a, &b, NULL)) {
        gtk_text_buffer_get_start_iter(ed.buffer, &start);
        if (!gtk_text_iter_forward_search(&start, query, GTK_TEXT_SEARCH_TEXT_ONLY, &a, &b, NULL)) {
            notify_editor("No matches found", NULL);
            return;
        }
    }
    gtk_text_buffer_select_range(ed.buffer, &b, &a);
    gtk_text_view_scroll_to_iter(ed.view, &a, 0.1, FALSE, 0, 0);
    modified();
}

static void insert(const char *text) {
    gtk_text_buffer_begin_user_action(ed.buffer);
    gtk_text_buffer_delete_selection(ed.buffer, TRUE, TRUE);
    gtk_text_buffer_insert_at_cursor(ed.buffer, text, -1);
    gtk_text_buffer_end_user_action(ed.buffer);
    gtk_text_view_scroll_mark_onscreen(ed.view, gtk_text_buffer_get_insert(ed.buffer));
}

static void replace(void) {
    GtkTextIter a, b;
    if (gtk_text_buffer_get_selection_bounds(ed.buffer, &a, &b)) {
        g_autofree char *selected = gtk_text_buffer_get_text(ed.buffer, &a, &b, TRUE);
        if (g_str_equal(selected, gtk_editable_get_text(GTK_EDITABLE(ed.query))))
            insert(gtk_editable_get_text(GTK_EDITABLE(ed.replacement)));
    }
    find_next();
}

static void search(void) {
    show_search(TRUE);
    gtk_widget_grab_focus(ed.query);
}

static void newline(void) {
    GtkTextIter end;
    gtk_text_buffer_get_iter_at_mark(ed.buffer, &end, gtk_text_buffer_get_insert(ed.buffer));
    GtkTextIter start = end;
    gtk_text_iter_set_line_offset(&start, 0);
    g_autofree char *prefix = gtk_text_buffer_get_text(ed.buffer, &start, &end, TRUE);
    prefix[strspn(prefix, " \t")] = 0;
    g_autofree char *text = g_strconcat(ed.eol, prefix, NULL);
    insert(text);
}

// Jump directly to distant document boundaries. Scrolling through thousands
// of intermediate lines delays the caret and can race GTK layout validation.
static gboolean jump_to_boundary(guint symbol, GdkModifierType state) {
    if ((symbol != GDK_KEY_Home && symbol != GDK_KEY_End) ||
        (state & gtk_accelerator_get_default_mod_mask()) != GDK_CONTROL_MASK ||
        !gtk_widget_has_focus(GTK_WIDGET(ed.view)))
        return FALSE;
    GtkAdjustment *v = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(ed.view));
    if (gtk_adjustment_get_upper(v) < 3 * gtk_adjustment_get_page_size(v))
        return FALSE;
    gtk_text_view_reset_im_context(ed.view);
    GtkTextIter target;
    gboolean end = symbol == GDK_KEY_End;
    if (end) gtk_text_buffer_get_end_iter(ed.buffer, &target);
    else gtk_text_buffer_get_start_iter(ed.buffer, &target);
    gtk_text_buffer_place_cursor(ed.buffer, &target);
    gtk_adjustment_set_value(v, end ? gtk_adjustment_get_upper(v) : gtk_adjustment_get_lower(v));
    gtk_text_view_scroll_mark_onscreen(ed.view, gtk_text_buffer_get_insert(ed.buffer));
    return TRUE;
}

static void editor_fullscreen(void) {
    if (gtk_window_is_fullscreen(ed.window)) gtk_window_unfullscreen(ed.window);
    else gtk_window_fullscreen(ed.window);
}

int ge_key(guint symbol, GdkModifierType state) {
    if (!ed.attached) return -1;
    gboolean ctrl = state & GDK_CONTROL_MASK;
    if (ctrl && gdk_keyval_to_lower(symbol) == GDK_KEY_e) { toggle(); return TRUE; }
    if (!ed.editing) return -1;
    if (symbol == GDK_KEY_F11) { editor_fullscreen(); return TRUE; }
    // Preserve native input methods in the view and the search entries.
    // A focused window button must never consume a space meant for the document.
    if (symbol == GDK_KEY_space || symbol == GDK_KEY_KP_Space) {
        GtkWidget *focus = gtk_window_get_focus(ed.window);
        if (focus == GTK_WIDGET(ed.view) || GTK_IS_EDITABLE(focus)) return FALSE;
        gtk_widget_grab_focus(GTK_WIDGET(ed.view));
        if (!(state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK))) insert(" ");
        return TRUE;
    }
    if (ctrl) {
        if (jump_to_boundary(symbol, state)) return TRUE;
        switch (gdk_keyval_to_lower(symbol)) {
        case GDK_KEY_s: save(state & GDK_SHIFT_MASK); return TRUE;
        case GDK_KEY_f: case GDK_KEY_h: search(); return TRUE;
        case GDK_KEY_w: gtk_window_close(ed.window); return TRUE;
        default: return FALSE;
        }
    }
    if (symbol == GDK_KEY_Escape) {
        if (gtk_widget_get_visible(ed.search)) {
            show_search(FALSE);
            gtk_widget_grab_focus(GTK_WIDGET(ed.view));
        } else if (gtk_window_is_fullscreen(ed.window)) editor_fullscreen();
        else if (!ed.standalone) toggle();
        else return FALSE;
        return TRUE;
    }
    if (gtk_widget_has_focus(GTK_WIDGET(ed.view))) {
        if (symbol == GDK_KEY_Tab) { insert("    "); return TRUE; }
        if (symbol == GDK_KEY_Return || symbol == GDK_KEY_KP_Enter) { newline(); return TRUE; }
    }
    return FALSE;
}

static GtkWidget *append(GtkWidget *box, GtkWidget *widget) {
    gtk_box_append(GTK_BOX(box), widget);
    return widget;
}

static GtkWidget *button(GtkWidget *box, const char *icon, const char *hint, void (*action)(void)) {
    GtkWidget *widget = icon ? gtk_button_new_from_icon_name(icon) : gtk_button_new_with_label(hint);
    gtk_widget_set_tooltip_text(widget, hint);
    gtk_widget_set_focus_on_click(widget, FALSE);
    gtk_widget_set_cursor_from_name(widget, "pointer");
    gtk_widget_set_valign(widget, GTK_ALIGN_CENTER);
    int width = 36;
    if (!icon) {
        GtkWidget *label = gtk_button_get_child(GTK_BUTTON(widget));
        if (action == toggle) ed.edit_label = GTK_LABEL(label);
        gtk_widget_measure(label, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &width, NULL, NULL);
        if (action == toggle) {
            gtk_widget_set_margin_start(label, 16);
            gtk_widget_set_margin_end(label, 16);
            width = 36;
        } else width += 32;
    }
    gboolean accent = !g_strcmp0(icon, "document-save-symbolic");
    GtkWidget *surface = lg_surface_attach(widget, width, accent, ge_paint, NULL);
    gtk_widget_add_css_class(surface, "lg-nested");
    if (accent) gtk_widget_add_css_class(widget, "editor-save");
    g_signal_connect(widget, "clicked", G_CALLBACK(action), NULL);
    return append(box, widget);
}

static GtkWidget *entry(GtkWidget *box, const char *hint, void (*action)(void)) {
    GtkWidget *widget = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(widget), hint);
    gtk_widget_set_hexpand(widget, TRUE);
    gtk_editable_set_width_chars(GTK_EDITABLE(widget), 9);
    g_signal_connect(widget, "activate", G_CALLBACK(action), NULL);
    return append(box, widget);
}

static void save_current(void) { save(FALSE); }
static void save_copy(void) { save(TRUE); }
static void undo(void) { if (gtk_text_buffer_get_can_undo(ed.buffer)) gtk_text_buffer_undo(ed.buffer); }
static void redo(void) { if (gtk_text_buffer_get_can_redo(ed.buffer)) gtk_text_buffer_redo(ed.buffer); }

static GtkWidget *tool_group(GtkWidget *scroll, int spacing, GtkWidget **row) {
    GtkWidget *group = gtk_overlay_new();
    gtk_widget_set_halign(group, GTK_ALIGN_CENTER);
    gtk_overlay_set_child(GTK_OVERLAY(group), gtk_drawing_area_new());
    *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, spacing);
    gtk_widget_add_css_class(*row, "editor-tools");
    gtk_overlay_add_overlay(GTK_OVERLAY(group), *row);
    lg_watch_content(lg_surface_attach(group, 0, FALSE, ge_paint, lg_widget_patch), scroll);
    return group;
}

void ge_init(GtkWindow *window, GtkTextView *view, gboolean standalone) {
    ed.window = window;
    ed.view = view;
    ed.buffer = gtk_text_view_get_buffer(view);
    ed.standalone = standalone;
    ed.toolbar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(ed.toolbar, 12);
    gtk_widget_set_margin_end(ed.toolbar, 12);
    gtk_widget_set_margin_bottom(ed.toolbar, 14);
    gtk_widget_set_halign(ed.toolbar, GTK_ALIGN_CENTER);
    gtk_widget_set_cursor_from_name(ed.toolbar, "default");
    gtk_widget_set_valign(ed.toolbar, GTK_ALIGN_END);
    GtkWidget *scroll = gtk_widget_get_ancestor(GTK_WIDGET(view), GTK_TYPE_SCROLLED_WINDOW);
    gtk_overlay_add_overlay(GTK_OVERLAY(gtk_widget_get_parent(scroll)), ed.toolbar);
    ed.toast = append(ed.toolbar, gtk_revealer_new());
    gtk_revealer_set_transition_type(GTK_REVEALER(ed.toast), GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
    gtk_revealer_set_transition_duration(GTK_REVEALER(ed.toast), 180);
    GtkWidget *notice = NULL;
    gtk_revealer_set_child(GTK_REVEALER(ed.toast), tool_group(scroll, 8, &notice));
    gtk_widget_set_margin_bottom(ed.toast, 6);
    ed.message = append(notice, gtk_label_new(""));
    gtk_widget_set_margin_start(ed.message, 12);
    gtk_widget_set_margin_end(ed.message, 12);
    gtk_widget_set_size_request(ed.message, -1, 36);
    ed.open_saved = button(notice, NULL, "Open file", open_saved);
    gtk_widget_add_css_class(ed.open_saved, "editor-open");
    GtkWidget *fields = NULL;
    ed.search = append(ed.toolbar, tool_group(scroll, 6, &fields));
    GtkWidget *row = NULL;
    append(ed.toolbar, tool_group(scroll, 8, &row));
    ed.edit = button(row, NULL, "Edit  Ctrl+E", toggle);
    ed.actions = append(row, gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4));
    button(ed.actions, "edit-undo-symbolic", "Undo (Ctrl+Z)", undo);
    button(ed.actions, "edit-redo-symbolic", "Redo (Ctrl+Shift+Z)", redo);
    button(ed.actions, "edit-find-symbolic", "Find and replace (Ctrl+F)", search);
    ed.save_button = button(ed.actions, "document-save-symbolic", "Save (Ctrl+S)", save_current);
    button(ed.actions, "document-save-as-symbolic", "Save As… (Ctrl+Shift+S)", save_copy);
    if (standalone) button(ed.actions, "view-fullscreen-symbolic", "Full screen (F11)", editor_fullscreen);
    ed.query = entry(fields, "Find", find_next);
    button(fields, "go-down-symbolic", "Next match", find_next);
    ed.replacement = entry(fields, "Replace with", replace);
    button(fields, NULL, "Replace", replace);
    ed.numbers = gtk_drawing_area_new();
    gtk_widget_set_cursor_from_name(ed.numbers, "default");
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(ed.numbers), 58);
    g_signal_connect_object(ed.buffer, "notify::cursor-position", G_CALLBACK(gtk_widget_queue_draw),
                            ed.numbers, G_CONNECT_SWAPPED);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(ed.numbers), numbers, NULL, NULL);
    gtk_text_view_set_gutter(view, GTK_TEXT_WINDOW_LEFT, ed.numbers);
    GtkAdjustment *adj = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(view));
    g_signal_connect_object(adj, "value-changed", G_CALLBACK(gtk_widget_queue_draw),
                            ed.numbers, G_CONNECT_SWAPPED);
    const char *colors[] = { NULL, "#ff5268", "#8bbfff", "#ffc081", "#9d9897", "#99d6ae" };
    for (guint i = 1; i < G_N_ELEMENTS(colors); i++)
        ed.styles[i] = gtk_text_buffer_create_tag(ed.buffer, NULL, "foreground", colors[i], NULL);
    g_signal_connect(ed.buffer, "changed", G_CALLBACK(refresh), NULL);
    g_signal_connect(ed.buffer, "modified-changed", G_CALLBACK(modified), NULL);
    ge_reset();
}

void ge_attach(const char *uri, gboolean partial) {
    if (!uri || partial) return;
    ed.path = g_filename_from_uri(uri, NULL, NULL);
    if (!ed.path) return;
    ed.attached = TRUE;
    gtk_widget_set_visible(ed.toolbar, TRUE);
    if (ed.standalone) toggle();
}

void ge_reset(void) {
    inactive();
    ed.attached = FALSE;
    gtk_widget_set_visible(ed.toolbar, FALSE);
    g_clear_pointer(&ed.path, g_free);
}

void ge_shutdown(void) {
    ge_reset();
    g_signal_handlers_disconnect_by_func(ed.buffer, refresh, NULL);
    g_signal_handlers_disconnect_by_func(ed.buffer, modified, NULL);
    gtk_text_view_set_gutter(ed.view, GTK_TEXT_WINDOW_LEFT, NULL);
    gtk_overlay_remove_overlay(GTK_OVERLAY(gtk_widget_get_parent(ed.toolbar)), ed.toolbar);
    ed = (Editor){0};
}
