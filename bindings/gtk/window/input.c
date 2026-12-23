#include "host.h"
#include "../metadata/panel.h"
#include "../../editor/editor.h"

static gboolean key(GtkEventControllerKey *keys, guint symbol, guint code,
                    GdkModifierType state, gpointer data) {
    GtkWidget *focus = gtk_window_get_focus(window);
    // Space belongs to Quick Look even if a clicked button still owns focus.
    if (symbol == GDK_KEY_space || symbol == GDK_KEY_KP_Space) {
        int edit = ge_key(symbol,state);
        if (edit >= 0) return edit;
        gp_emit(CLOSE);
        return TRUE;
    }
    for (GtkWidget *w = focus; w; w = gtk_widget_get_parent(w)) {
        if (gtk_widget_has_css_class(w,"lg-pager") &&
            (GTK_IS_EDITABLE(focus) || symbol == GDK_KEY_Return ||
             symbol == GDK_KEY_KP_Enter)) return FALSE;
    }
    // Escape backs out of the foreground choices before the inspector.
    if (symbol == GDK_KEY_Escape) {
        for (GtkWidget *w = focus; w; w = gtk_widget_get_parent(w))
            if (gtk_widget_has_css_class(w, "gp-settings")) return FALSE;
        if (gp_info_close()) return TRUE;
    }
    int handled = ge_key(symbol, state);
    if (handled >= 0) return handled;
    if (gdk_keyval_to_lower(symbol) == GDK_KEY_i &&
        !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) &&
        !GTK_IS_EDITABLE(focus)) {
        GtkToggleButton *button = GTK_TOGGLE_BUTTON(W("info_button"));
        gtk_toggle_button_set_active(button,!gtk_toggle_button_get_active(button));
        return TRUE;
    }
    for (GtkWidget *w = focus; w; w = gtk_widget_get_parent(w))
        if (gtk_widget_has_css_class(w, "gp-settings")) return FALSE;
    const char *page = gtk_stack_get_visible_child_name(GTK_STACK(W("stack")));
    if ((symbol == GDK_KEY_Return || symbol == GDK_KEY_KP_Enter) && !g_strcmp0(page,"player")) {
        gp_toggle_playback();
        return TRUE;
    }
    if (focus && (focus == W("info_button") || gp_info_contains(focus)) &&
        gtk_widget_has_visible_focus(focus) &&
        (symbol == GDK_KEY_Return || symbol == GDK_KEY_KP_Enter ||
         symbol == GDK_KEY_Up || symbol == GDK_KEY_Down)) return FALSE;
    if (GTK_IS_RANGE(focus) && gtk_widget_has_visible_focus(focus) &&
        (symbol == GDK_KEY_Left || symbol == GDK_KEY_Right ||
         symbol == GDK_KEY_Up || symbol == GDK_KEY_Down)) return FALSE;
    if ((!g_strcmp0(page, "model3d") || !g_strcmp0(page, "player")) &&
        (symbol == GDK_KEY_0 || symbol == GDK_KEY_plus || symbol == GDK_KEY_minus ||
         symbol == GDK_KEY_equal || symbol == GDK_KEY_KP_Add || symbol == GDK_KEY_KP_Subtract))
        return FALSE;
    switch (symbol) {
    case GDK_KEY_Escape: gp_emit(gtk_window_is_fullscreen(window) ? FULLSCREEN : CLOSE); break;
    case GDK_KEY_Page_Down: return gp_pdf_step(1);
    case GDK_KEY_Page_Up: return gp_pdf_step(-1);
    case GDK_KEY_Left: gp_emit(PREV); break;
    case GDK_KEY_Right: gp_emit(NEXT); break;
    case GDK_KEY_Up: case GDK_KEY_Down:
        if (gtk_stack_get_visible_child_name(GTK_STACK(W("stack"))) &&
            !strcmp(gtk_stack_get_visible_child_name(GTK_STACK(W("stack"))), "text") &&
            !GPOINTER_TO_INT(data)) return FALSE;
        gp_emit(symbol == GDK_KEY_Up ? UP : DOWN); break;
    case GDK_KEY_Return: case GDK_KEY_KP_Enter: gp_emit(DEFAULT_APP); break;
    case GDK_KEY_h:
        if (g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(W("stack"))), "image")) return FALSE;
        gp_emit(TOGGLE_CONTROLS);
        break;
    case GDK_KEY_k: gp_toggle_playback(); break;
    case GDK_KEY_F11: gp_emit(FULLSCREEN); break;
    case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add: gp_emit(ZOOM_IN); break;
    case GDK_KEY_minus: case GDK_KEY_KP_Subtract: gp_emit(ZOOM_OUT); break;
    case GDK_KEY_0: gp_emit(FIT); break;
    case GDK_KEY_1: gp_emit(ACTUAL); break;
    case GDK_KEY_o: if (!(state & GDK_CONTROL_MASK)) return FALSE; gp_emit(OPEN); break;
    default: return FALSE;
    }
    return TRUE;
}

static void clicked(GtkButton *button, gpointer action) { gp_emit(GPOINTER_TO_INT(action)); }
static gboolean close_requested(GtkWindow *win, gpointer data) { gp_request_close(); return TRUE; }
// GDK maps the two thumb buttons to 8 and 9. Wheel events stay with
// the image, the player or the scrolled widget under the pointer.
static gboolean navigate_button(guint button) {
    if (button != 8 && button != 9) return FALSE;
    gp_emit(button == 8 ? PREV : NEXT);
    return TRUE;
}

static gboolean pointer_event(GtkEventControllerLegacy *controller, GdkEvent *event, gpointer data) {
    if (gdk_event_get_event_type(event) != GDK_BUTTON_PRESS) return FALSE;
    return navigate_button(gdk_button_event_get_button(event));
}

void gp_bind_input(void) {
    GtkEventController *pointer = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(pointer, GTK_PHASE_CAPTURE);
    g_signal_connect(pointer,"event",G_CALLBACK(pointer_event),NULL);
    gtk_widget_add_controller(GTK_WIDGET(window),pointer);
    const struct { const char *id; int action; } keys[] = {
        {"prev_button", PREV}, {"next_button", NEXT}, {"open_button", OPEN},
        {"fallback_open_button", OPEN}, {"fullscreen_button", FULLSCREEN},
        {"zoom_out_button", ZOOM_OUT}, {"zoom_in_button", ZOOM_IN},
        {"zoom_label", ACTUAL}, {"zoom_fit_button", FIT},
    };
    for (size_t i = 0; i < G_N_ELEMENTS(keys); ++i)
        g_signal_connect(W(keys[i].id), "clicked", G_CALLBACK(clicked), GINT_TO_POINTER(keys[i].action));
    GtkEventController *controller = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(controller, GTK_PHASE_CAPTURE);
    g_signal_connect(controller, "key-pressed", G_CALLBACK(key), g_object_get_data(G_OBJECT(window), "bus"));
    gtk_widget_add_controller(GTK_WIDGET(window), controller);
    g_signal_connect(window, "close-request", G_CALLBACK(close_requested), NULL);
}
