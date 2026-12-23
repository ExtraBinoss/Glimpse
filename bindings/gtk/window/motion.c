#include "host.h"
static guint tick;
static gboolean advance(GtkWidget *widget, GdkFrameClock *clock, gpointer unused) {
    tick = 0;
    gp_emit(TICK);
    return G_SOURCE_REMOVE;
}
guint64 gp_time_ms(void) { return g_get_monotonic_time() / 1000; }
int gp_reduced(void) {
    gboolean enabled = FALSE;
    g_object_get(gtk_widget_get_settings(GTK_WIDGET(window)), "gtk-enable-animations", &enabled, NULL);
    return !enabled;
}
void gp_motion(double opacity, double offset, int active) {
    GtkWidget *header = W("controls"), *zoom = W("zoom_controls");
    GtkWidget *groups[] = {header, zoom};
    for (unsigned i = 0; i < G_N_ELEMENTS(groups); i++) {
        gtk_widget_set_opacity(groups[i], opacity);
        gtk_widget_set_can_target(groups[i], opacity > 0);
        gtk_widget_set_visible(groups[i], active || opacity > 0);
    }
    int shift = (int)(offset + .5);
    if (gtk_widget_get_margin_bottom(zoom) != 14 - shift) {
        gtk_widget_set_margin_top(gtk_window_handle_get_child(GTK_WINDOW_HANDLE(header)), 10 - shift);
        gtk_widget_set_margin_bottom(zoom, 14 - shift);
        gp_glass_invalidate();
        gp_refresh_page();
    }
    if (active && !tick) tick = gtk_widget_add_tick_callback(GTK_WIDGET(window), advance, NULL, NULL);
}
