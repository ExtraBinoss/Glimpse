#pragma once
#include "theme.h"

// Owned by the host for the lifetime of the two widgets.
typedef struct {
    GtkWidget *box, *prev, *next, *entry, *bar, *total;
    GtkAdjustment *adjustment;
    void (*jump)(int index, gpointer data);
    gpointer data;
    int index, count, requested;
    gboolean syncing, dragging;
} LgPager;

static inline void lg_pager_style(GdkDisplay *display) {
    lg_theme_install(display);
    if (g_object_get_data(G_OBJECT(display), "lg-pager-style")) return;
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        ".lg-pager { color: #fff3ec; font: bold 13px monospace; }"
        ".lg-light .lg-pager, .lg-pager.lg-light { color: #211a1e; }"
        ".lg-pager label { opacity: .76; color: inherit; }"
        ".lg-pager entry { color: inherit; font: inherit; min-height: 26px; min-width: 0;"
        " border-radius: 12px; padding: 0 6px; border: 0;"
        " background: alpha(currentColor,.09); box-shadow: none; }"
        ".lg-pager entry:focus-within { outline: 2px solid #ff4258; outline-offset: -1px; }"
        "scrollbar.lg-pager-bar, .lg-pager-bar trough { background: transparent; border: none; }"
        ".lg-pager-bar slider { min-width: 6px; min-height: 30px; margin: 3px;"
        " background: rgba(255,244,240,.62); border-radius: 99px;"
        " box-shadow: 0 0 0 1px rgba(0,0,0,.2); }"
        ".lg-light .lg-pager-bar slider, .lg-pager-bar.lg-light slider {"
        " background: rgba(33,26,30,.56); box-shadow: 0 0 0 1px rgba(255,255,255,.25); }"
        "scrollbar.lg-pager-bar:hover slider, scrollbar.lg-pager-bar slider:active { background: #ff4258; }");
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(css),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    g_object_unref(css);
    g_object_set_data(G_OBJECT(display), "lg-pager-style", GINT_TO_POINTER(1));
}

static inline void lg_pager_restore(LgPager *p) {
    char text[24];
    g_snprintf(text, sizeof text, "%02d", p->index + 1);
    gtk_editable_set_text(GTK_EDITABLE(p->entry), text);
}

static inline void lg_pager_set(LgPager *p, int index, int count) {
    gboolean changed = count != p->count;
    index = CLAMP(index, 0, MAX(1, count) - 1);
    gboolean refresh = changed || index != p->index;
    p->index = index;
    p->count = count;
    if (changed) {
        char text[24];
        int digits = g_snprintf(text, sizeof text, "/ %d", count) - 2;
        gtk_label_set_text(GTK_LABEL(p->total), text);
        gtk_editable_set_width_chars(GTK_EDITABLE(p->entry), MAX(2, digits));
        gtk_editable_set_max_width_chars(GTK_EDITABLE(p->entry), MAX(2, digits));
        p->dragging = FALSE;
    }
    if (refresh) lg_pager_restore(p);
    gtk_widget_set_sensitive(p->prev, index > 0);
    gtk_widget_set_sensitive(p->next, index + 1 < count);
    gtk_widget_set_visible(p->box, count > 0);
    gtk_widget_set_visible(p->bar, count > 0);
    // Keep fractional thumb positions while a drag delivers asynchronous page changes.
    if (!p->dragging) {
        p->requested = index;
        p->syncing = TRUE;
        gtk_adjustment_configure(p->adjustment, index, 0, MAX(count, 1), 1, 1, 1);
        p->syncing = FALSE;
    }
}

static inline void lg_pager_focus_out(LgPager *p) {
    GtkRoot *root = gtk_widget_get_root(p->entry);
    if (root) gtk_root_set_focus(root, NULL);
    lg_pager_restore(p);
}

static inline void lg_pager_activate(GtkEntry *entry, LgPager *p) {
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    char *end;
    gint64 page = g_ascii_strtoll(text, &end, 10);
    gboolean valid = g_ascii_isdigit(*text) && !*end && page > 0 && page <= p->count;
    lg_pager_focus_out(p);
    if (valid && page - 1 != p->index) p->jump((int)page - 1, p->data);
}

static inline gboolean lg_pager_key(GtkEventControllerKey *keys, guint key, guint code,
                                    GdkModifierType state, LgPager *p) {
    (void)keys; (void)code; (void)state;
    if (key != GDK_KEY_Escape) return FALSE;
    lg_pager_focus_out(p);
    return TRUE;
}

static inline void lg_pager_click(GtkWidget *button, LgPager *p) {
    int index = p->index + (button == p->prev ? -1 : 1);
    if (index >= 0 && index < p->count) p->jump(index, p->data);
}

static inline gboolean lg_pager_event(GtkEventControllerLegacy *controller, GdkEvent *event,
                                      LgPager *p) {
    (void)controller;
    switch (gdk_event_get_event_type(event)) {
    case GDK_BUTTON_PRESS: case GDK_TOUCH_BEGIN: p->dragging = TRUE; break;
    case GDK_BUTTON_RELEASE: case GDK_TOUCH_END: case GDK_TOUCH_CANCEL: case GDK_GRAB_BROKEN:
        p->dragging = FALSE; break;
    default: break;
    }
    return FALSE;
}

static inline void lg_pager_scroll(GtkAdjustment *adj, LgPager *p) {
    int index = (int)(gtk_adjustment_get_value(adj) + .5);
    if (p->syncing || index == p->requested || index >= p->count) return;
    p->requested = index;
    p->jump(index, p->data);
}

static inline void lg_pager_init(LgPager *p, void (*jump)(int index, gpointer data), gpointer data) {
    *p = (LgPager){ .jump = jump, .data = data };
    p->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    lg_pager_style(gtk_widget_get_display(p->box));
    gtk_widget_add_css_class(p->box, "lg-pager");
    p->prev = gtk_button_new_from_icon_name("go-previous-symbolic");
    p->next = gtk_button_new_from_icon_name("go-next-symbolic");
    gtk_widget_set_tooltip_text(p->prev, "Previous page");
    gtk_widget_set_tooltip_text(p->next, "Next page");
    gtk_widget_add_css_class(p->prev, "lg-button");
    gtk_widget_add_css_class(p->next, "lg-button");
    g_signal_connect(p->prev, "clicked", G_CALLBACK(lg_pager_click), p);
    g_signal_connect(p->next, "clicked", G_CALLBACK(lg_pager_click), p);
    p->entry = gtk_entry_new();
    gtk_widget_set_valign(p->entry, GTK_ALIGN_CENTER);
    gtk_entry_set_alignment(GTK_ENTRY(p->entry), .5f);
    gtk_entry_set_input_purpose(GTK_ENTRY(p->entry), GTK_INPUT_PURPOSE_DIGITS);
    gtk_widget_set_tooltip_text(p->entry, "Go to page");
    gtk_accessible_update_property(GTK_ACCESSIBLE(p->entry), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Page number", -1);
    g_signal_connect(p->entry, "activate", G_CALLBACK(lg_pager_activate), p);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(lg_pager_key), p);
    gtk_widget_add_controller(p->entry, keys);
    GtkEventController *focus = gtk_event_controller_focus_new();
    g_signal_connect_swapped(focus, "leave", G_CALLBACK(lg_pager_restore), p);
    gtk_widget_add_controller(p->entry, focus);
    p->total = gtk_label_new(NULL);
    gtk_box_append(GTK_BOX(p->box), p->prev);
    gtk_box_append(GTK_BOX(p->box), p->entry);
    gtk_box_append(GTK_BOX(p->box), p->total);
    gtk_box_append(GTK_BOX(p->box), p->next);

    p->adjustment = gtk_adjustment_new(0, 0, 1, 1, 1, 1);
    p->bar = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL, p->adjustment);
    gtk_widget_add_css_class(p->bar, "lg-pager-bar");
    gtk_widget_set_halign(p->bar, GTK_ALIGN_END);
    gtk_widget_set_margin_top(p->bar, 72);
    gtk_widget_set_margin_bottom(p->bar, 72);
    gtk_widget_set_margin_end(p->bar, 2);
    GtkEventController *events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(events, GTK_PHASE_CAPTURE);
    g_signal_connect(events, "event", G_CALLBACK(lg_pager_event), p);
    gtk_widget_add_controller(p->bar, events);
    g_signal_connect(p->adjustment, "value-changed", G_CALLBACK(lg_pager_scroll), p);
    lg_pager_set(p, 0, 0);
}
