#pragma once
#include <gtk/gtk.h>

// Embed in the host alongside its LgChoice fields. Widgets are owned by root.
// The host toggles panel visibility (directly or through gp_panel_toggle).
typedef struct {
    GtkWidget *panel, *home, *area, *menu;
    void (*bind)(GtkWidget *area, GtkWidget *button);
    guint page_tick;
    gint64 page_start;
} LgChoicePanel;

static void lg_choice_redraw_scroll(GtkAdjustment *adj, LgChoicePanel *p);

static void lg_choice_draw_arrow(GtkDrawingArea *widget, cairo_t *cr, int w, int h, gpointer data) {
    gboolean back = GPOINTER_TO_INT(data);
    gboolean rtl = gtk_widget_get_direction(GTK_WIDGET(widget)) == GTK_TEXT_DIR_RTL;
    double direction = back != rtl ? -1. : 1.;
    cairo_translate(cr, w * .5, h * .5);
    cairo_set_source_rgba(cr, 1., .96, .94, back ? 1. : .78);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_width(cr, 1.7);
    cairo_move_to(cr, -2.5 * direction, -5.);
    cairo_line_to(cr, 2.5 * direction, 0.);
    cairo_line_to(cr, -2.5 * direction, 5.);
    cairo_stroke(cr);
}

static GtkWidget *lg_choice_chevron(gboolean back) {
    GtkWidget *arrow = gtk_drawing_area_new();
    gtk_widget_set_size_request(arrow, 16, 16);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(arrow), lg_choice_draw_arrow, GINT_TO_POINTER(back),
                                   NULL);
    return arrow;
}

// Navigation stays in the host stack. There is no separate popup window or
// screen-space positioning. The host owns the choice for the stack's lifetime.
typedef struct LgChoice LgChoice;
typedef void (*LgPick)(LgChoice *, guint, gpointer);
struct LgChoice {
    GtkStack *stack;
    LgChoicePanel *owner;
    GtkWidget *link, *value, *page, *back, *items;
    GtkStringList *model; // owned by page
    guint selected;
    LgPick pick;
    gpointer data;
};

static GtkWidget *lg_choice_text(const char *text) {
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_label_set_single_line_mode(GTK_LABEL(label), TRUE);
    gtk_widget_set_hexpand(label, TRUE);
    return label;
}

static GtkWidget *lg_choice_scroll(GtkWidget *child) {
    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkScrolledWindow *sc = GTK_SCROLLED_WINDOW(scroll);
    gtk_scrolled_window_set_policy(sc, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(sc, TRUE);
    gtk_scrolled_window_set_overlay_scrolling(sc, FALSE);
    gtk_scrolled_window_set_max_content_height(sc, 282);
    gtk_scrolled_window_set_child(sc, child);
    gtk_widget_set_vexpand(scroll, TRUE);
    return scroll;
}

static GtkWidget *lg_choice_button(GtkWidget *parent, const char *icon, const char *title) {
    GtkWidget *button = gtk_button_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    gtk_button_set_child(GTK_BUTTON(button), box);
    if (icon)
        gtk_box_append(GTK_BOX(box), gtk_image_new_from_icon_name(icon));
    gtk_box_append(GTK_BOX(box), lg_choice_text(title));
    gtk_box_append(GTK_BOX(parent), button);
    return button;
}

static void lg_choice_back(LgChoice *c) {
    gtk_stack_set_visible_child_name(c->stack, "home");
    gtk_widget_grab_focus(c->link);
}

static GtkWidget *lg_choice_item(LgChoice *c, guint index) {
    GtkWidget *item = gtk_widget_get_first_child(c->items);
    while (item && index--)
        item = gtk_widget_get_next_sibling(item);
    return item;
}

static void lg_choice_open(LgChoice *c) {
    gtk_stack_set_visible_child(c->stack, c->page);
    GtkWidget *item = lg_choice_item(c, c->selected);
    gtk_widget_grab_focus(item ? item : c->back);
}

static void lg_choice_select(LgChoice *c, guint selected) {
    const char *value = gtk_string_list_get_string(c->model, selected);
    if (!value)
        return;
    c->selected = selected;
    gtk_label_set_text(GTK_LABEL(c->value), value);
    guint index = 0;
    for (GtkWidget *row = gtk_widget_get_first_child(c->items); row;
         row = gtk_widget_get_next_sibling(row), ++index) {
        GtkWidget *check = gtk_widget_get_last_child(gtk_button_get_child(GTK_BUTTON(row)));
        gboolean current = selected == index;
        gtk_widget_set_opacity(check, current ? 1 : 0);
        if (current)
            gtk_widget_add_css_class(row, "lg-picked");
        else
            gtk_widget_remove_css_class(row, "lg-picked");
        gtk_accessible_update_state(
            GTK_ACCESSIBLE(row), GTK_ACCESSIBLE_STATE_PRESSED,
            current ? GTK_ACCESSIBLE_TRISTATE_TRUE : GTK_ACCESSIBLE_TRISTATE_FALSE, -1);
    }
}

static void lg_choice_activate(GtkWidget *item, LgChoice *c) {
    guint index = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(item), "lg-index"));
    lg_choice_select(c, index);
    lg_choice_back(c);
    c->pick(c, index, c->data);
}

static void lg_choice_model(LgChoice *c, GtkStringList *model, guint selected) {
    guint count = g_list_model_get_n_items(G_LIST_MODEL(model));
    gboolean reading = gtk_stack_get_visible_child(c->stack) == c->page;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(c->items)))
        gtk_box_remove(GTK_BOX(c->items), child);
    c->model = model;
    g_object_set_data_full(G_OBJECT(c->page), "lg-model", g_object_ref(model), g_object_unref);
    for (guint i = 0; i < count; ++i) {
        const char *label = gtk_string_list_get_string(model, i);
        GtkWidget *row = lg_choice_button(c->items, NULL, label);
        if (c->owner->bind)
            c->owner->bind(c->owner->area, row);
        GtkWidget *check = gtk_image_new_from_icon_name("object-select-symbolic");
        gtk_box_append(GTK_BOX(gtk_button_get_child(GTK_BUTTON(row))), check);
        gtk_accessible_update_property(GTK_ACCESSIBLE(row), GTK_ACCESSIBLE_PROPERTY_LABEL, label, -1);
        g_object_set_data(G_OBJECT(row), "lg-index", GUINT_TO_POINTER(i));
        g_signal_connect(row, "clicked", G_CALLBACK(lg_choice_activate), c);
    }
    gtk_widget_set_sensitive(c->link, count > 1);
    lg_choice_select(c, selected);
    if (reading)
        lg_choice_open(c);
}

static void lg_choice_init(LgChoice *c, LgChoicePanel *owner, const char *name, const char *title,
                           const char *icon, LgPick pick, gpointer data) {
    c->owner = owner;
    c->stack = GTK_STACK(owner->panel);
    c->pick = pick;
    c->data = data;
    c->link = lg_choice_button(owner->home, icon, title);
    GtkBox *row = GTK_BOX(gtk_button_get_child(GTK_BUTTON(c->link)));
    c->value = lg_choice_text("");
    gtk_widget_set_hexpand(c->value, FALSE);
    gtk_label_set_max_width_chars(GTK_LABEL(c->value), 13);
    gtk_widget_add_css_class(c->value, "lg-value");
    gtk_box_append(row, c->value);
    gtk_box_append(row, lg_choice_chevron(FALSE));
    g_signal_connect_swapped(c->link, "clicked", G_CALLBACK(lg_choice_open), c);

    c->page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    c->back = lg_choice_button(c->page, NULL, title);
    gtk_box_prepend(GTK_BOX(gtk_button_get_child(GTK_BUTTON(c->back))), lg_choice_chevron(TRUE));
    if (owner->bind) {
        owner->bind(owner->area, c->link);
        owner->bind(owner->area, c->back);
    }
    gtk_widget_add_css_class(c->back, "lg-back");
    gtk_accessible_update_property(GTK_ACCESSIBLE(c->back), GTK_ACCESSIBLE_PROPERTY_LABEL, "Retour", -1);
    g_signal_connect_swapped(c->back, "clicked", G_CALLBACK(lg_choice_back), c);
    c->items = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_add_css_class(c->items, "lg-items");
    GtkWidget *scroll = lg_choice_scroll(c->items);
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll));
    g_signal_connect(adj, "value-changed", G_CALLBACK(lg_choice_redraw_scroll), owner);
    gtk_box_append(GTK_BOX(c->page), scroll);
    g_object_set_data(G_OBJECT(c->page), "lg-choice", c);
    gtk_stack_add_named(c->stack, c->page, name);
}

static gboolean lg_choice_panel_key(GtkEventControllerKey *keys, guint key, guint code,
                                    GdkModifierType state, LgChoicePanel *p) {
    (void)keys;
    (void)code;
    GtkWidget *page = gtk_stack_get_visible_child(GTK_STACK(p->panel));
    LgChoice *choice = g_object_get_data(G_OBJECT(page), "lg-choice");
    GtkWidget *focus = gtk_root_get_focus(gtk_widget_get_root(p->panel));
    if (key == GDK_KEY_Escape || key == GDK_KEY_BackSpace || (choice && key == GDK_KEY_Left)) {
        if (choice)
            lg_choice_back(choice);
        else
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->menu), FALSE);
        return TRUE;
    }
    if (!choice && key == GDK_KEY_Right && GTK_IS_BUTTON(focus)) {
        gtk_widget_activate(focus);
        return TRUE;
    }
    if (key != GDK_KEY_Up && key != GDK_KEY_Down && key != GDK_KEY_Tab && key != GDK_KEY_ISO_Left_Tab)
        return FALSE;
    gboolean reverse = key == GDK_KEY_Up || key == GDK_KEY_ISO_Left_Tab ||
                       (key == GDK_KEY_Tab && (state & GDK_SHIFT_MASK));
    GtkWidget *items = choice ? choice->items : p->home;
    GtkWidget *item = focus;
    // The pinned back control participates in the same keyboard cycle.
    guint remaining = 2;
    for (GtkWidget *row = gtk_widget_get_first_child(items); row; row = gtk_widget_get_next_sibling(row))
        remaining++;
    while (remaining--) {
        if (!item || gtk_widget_get_parent(item) != items)
            item = reverse ? gtk_widget_get_last_child(items) : gtk_widget_get_first_child(items);
        else {
            item = reverse ? gtk_widget_get_prev_sibling(item) : gtk_widget_get_next_sibling(item);
            if (!item && choice)
                item = choice->back;
        }
        if (item && gtk_widget_is_sensitive(item) && gtk_widget_get_focusable(item) &&
            gtk_widget_grab_focus(item))
            break;
    }
    return TRUE;
}

// Measure the active page on each allocation, including interpolated heights.
// Scroll the page rather than allowing a tall track list to leave the player.
static gboolean lg_choice_panel_position(GtkOverlay *root, GtkWidget *child, GdkRectangle *rect,
                                         LgChoicePanel *p) {
    if (child != p->panel)
        return FALSE;
    int w = gtk_widget_get_width(GTK_WIDGET(root)), h = gtk_widget_get_height(GTK_WIDGET(root));
    int margin = w > 340 ? 24 : 8;
    int floor = h >= 232 ? 80 : 6;
    int natural;
    rect->width = CLAMP(w - 2 * margin, 1, 294);
    gtk_widget_measure(child, GTK_ORIENTATION_VERTICAL, rect->width, NULL, &natural, NULL, NULL);
    rect->height = CLAMP(h - floor - 8, 1, MAX(1, natural));
    rect->x = w - margin - rect->width;
    rect->y = h - floor - rect->height;
    return TRUE;
}

static gboolean lg_choice_page_tick(GtkWidget *panel, GdkFrameClock *clock, gpointer data) {
    LgChoicePanel *p = data;
    GtkWidget *page = gtk_stack_get_visible_child(GTK_STACK(panel));
    gint64 now = gdk_frame_clock_get_frame_time(clock);
    float t = CLAMP((now - p->page_start) / 170000.f, 0.f, 1.f);
    gboolean moving = gtk_stack_get_transition_running(GTK_STACK(panel));
    GtkWidget *layer = g_object_get_data(G_OBJECT(p->area),"lg-underlay");
    if (layer) gtk_widget_queue_draw(layer);
    gtk_widget_set_opacity(page, moving ? t * t * (3 - 2 * t) : 1.);
    if (gtk_widget_get_mapped(p->area))
        gtk_gl_area_queue_render(GTK_GL_AREA(p->area));
    if (!moving) {
        p->page_tick = 0;
        LgChoice *c = g_object_get_data(G_OBJECT(page), "lg-choice");
        GtkWidget *focus = gtk_root_get_focus(gtk_widget_get_root(panel));
        graphene_rect_t pos;
        if (c && focus && gtk_widget_get_parent(focus) == c->items &&
            gtk_widget_compute_bounds(focus, c->items, &pos)) {
            GtkWidget *scroll = gtk_widget_get_last_child(page);
            GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll));
            gtk_adjustment_clamp_page(adj, pos.origin.y, pos.origin.y + pos.size.height);
        }
    }
    return moving;
}

static void lg_choice_page_changed(GtkStack *stack, GParamSpec *prop, LgChoicePanel *p) {
    (void)prop;
    GtkWidget *panel = GTK_WIDGET(stack);
    if (!gtk_widget_get_mapped(panel))
        return;
    p->page_start = g_get_monotonic_time();
    if (!p->page_tick)
        p->page_tick = gtk_widget_add_tick_callback(panel, lg_choice_page_tick, p, NULL);
}

static void lg_choice_redraw_scroll(GtkAdjustment *adj, LgChoicePanel *p) {
    (void)adj;
    if (gtk_widget_get_mapped(p->area))
        gtk_gl_area_queue_render(GTK_GL_AREA(p->area));
}

static inline GtkWidget *lg_choice_panel_init(LgChoicePanel *p, GtkWidget *root, GtkWidget *area,
                                              GtkWidget *trigger) {
    p->area = area;
    p->menu = trigger;
    GtkWidget *panel = p->panel = gtk_stack_new();
    GtkStack *stack = GTK_STACK(panel);
    gtk_stack_set_vhomogeneous(stack, FALSE);
    gtk_stack_set_interpolate_size(stack, TRUE);
    gtk_stack_set_transition_type(stack, GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT_RIGHT);
    gtk_stack_set_transition_duration(stack, 210);
    gtk_widget_add_css_class(panel, "gp-settings");
    gtk_widget_add_css_class(panel, "lg-choices");
    gtk_widget_set_overflow(panel, GTK_OVERFLOW_HIDDEN);
    gtk_widget_set_visible(panel, FALSE);
    GtkWidget *home = p->home = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *scroll = lg_choice_scroll(home);
    gtk_stack_add_named(stack, scroll, "home");
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll));
    g_signal_connect(adj, "value-changed", G_CALLBACK(lg_choice_redraw_scroll), p);
    gtk_overlay_add_overlay(GTK_OVERLAY(root), panel);
    g_object_set_data(G_OBJECT(p->area), "gp-panel", panel);
    g_signal_connect(root, "get-child-position", G_CALLBACK(lg_choice_panel_position), p);
    g_signal_connect(panel, "notify::visible-child", G_CALLBACK(lg_choice_page_changed), p);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(lg_choice_panel_key), p);
    gtk_widget_add_controller(panel, keys);
    return home;
}
