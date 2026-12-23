#pragma once
#include "surface.h"

// Bind a lens to a separate content widget, never to its overlay ancestor.
// Watch GTK's invalidations, including scrolling, selection and layout changes.
static inline void lg_watch_content(GtkWidget *area, GtkWidget *content) {
    GdkPaintable *paintable = g_object_get_data(G_OBJECT(content), "lg-content");
    if (!paintable) {
        paintable = gtk_widget_paintable_new(content);
        g_object_set_data_full(G_OBJECT(content), "lg-content", paintable, g_object_unref);
    }
    g_signal_connect_object(paintable, "invalidate-contents", G_CALLBACK(lg_surface_invalidate),
                            area, G_CONNECT_SWAPPED);
    g_object_set_data_full(G_OBJECT(area), "lg-source", g_object_ref(paintable), g_object_unref);
}

static inline cairo_surface_t *lg_widget_patch(GtkWidget *area, int w, int h, double scale) {
    GtkWidgetPaintable *paintable = g_object_get_data(G_OBJECT(area), "lg-source");
    GtkWidget *content = paintable ? gtk_widget_paintable_get_widget(paintable) : NULL;
    if (!content || !gtk_widget_get_mapped(content)) return NULL;
    graphene_point_t origin;
    if (!gtk_widget_compute_point(area, content, &GRAPHENE_POINT_INIT(0,0), &origin)) return NULL;
    // The content has already been painted below us. Replay its cached node
    // clipped to the lens instead of downloading a full-window texture.
    GtkSnapshot *snap = gtk_snapshot_new();
    gdk_paintable_snapshot(GDK_PAINTABLE(paintable), snap,
                           gtk_widget_get_width(content), gtk_widget_get_height(content));
    GskRenderNode *node = gtk_snapshot_free_to_node(snap);
    if (!node) return NULL;
    cairo_surface_t *patch = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(patch);
    cairo_scale(cr, scale, scale);
    cairo_translate(cr, -origin.x, -origin.y);
    gsk_render_node_draw(node, cr);
    cairo_destroy(cr);
    gsk_render_node_unref(node);
    return patch;
}
