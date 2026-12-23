// Observe the page texture itself. The pager can show a pending destination.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gtk/gtk.h>

static int visible, previous;

static void painted(GdkFrameClock *clock, gpointer unused) {
    (void)clock;
    (void)unused;
    if (visible && previous != visible)
        g_printerr("painted-page %d %" G_GINT64_FORMAT "\n", visible, g_get_monotonic_time());
    previous = visible;
}

void gtk_window_present(GtkWindow *window) {
    void (*present)(GtkWindow *) = dlsym(RTLD_NEXT, "gtk_window_present");
    present(window);
    GdkFrameClock *clock = gtk_widget_get_frame_clock(GTK_WIDGET(window));
    if (clock && !g_object_get_data(G_OBJECT(clock), "page-probe")) {
        g_signal_connect(clock, "after-paint", G_CALLBACK(painted), NULL);
        g_object_set_data(G_OBJECT(clock), "page-probe", GINT_TO_POINTER(1));
    }
}

void gtk_snapshot_append_scaled_texture(GtkSnapshot *snap, GdkTexture *texture,
        GskScalingFilter filter, const graphene_rect_t *bounds) {
    void (*append)(GtkSnapshot *, GdkTexture *, GskScalingFilter, const graphene_rect_t *)
        = dlsym(RTLD_NEXT, "gtk_snapshot_append_scaled_texture");
    append(snap, texture, filter, bounds);
    if (gdk_texture_get_width(texture) != 1190 || gdk_texture_get_height(texture) != 1684 ||
        bounds->origin.y > 340 || bounds->origin.y + bounds->size.height <= 340) return;
    cairo_surface_t *surface = g_object_get_data(G_OBJECT(texture), "glimpse-pixels");
    if (!surface) return;
    const guint32 *row = (const guint32 *)(cairo_image_surface_get_data(surface) +
                                           48 * cairo_image_surface_get_stride(surface));
    visible = 0;
    for (int bit = 0; bit < 7; ++bit)
        if (row[2*(44+10*bit)] == 0xff000000) visible |= 1<<bit;
}
