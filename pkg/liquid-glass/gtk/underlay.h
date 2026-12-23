#pragma once
#include "../gpu/panel.h"

// The GL view contains the refracted pixels. An intermediate GTK layer
// (e.g. a sidebar) must let those pixels through underneath the menu.
// The mask stays in GSK, with no readback or copy of the video frame.
typedef struct { GtkBox parent; GtkWidget *panel; } LgUnderlay;
typedef GtkBoxClass LgUnderlayClass;
G_DEFINE_TYPE(LgUnderlay, lg_underlay, GTK_TYPE_BOX)

static void lg_underlay_snapshot(GtkWidget *widget, GtkSnapshot *snapshot) {
    GtkWidget *panel = ((LgUnderlay *)widget)->panel;
    GtkWidgetClass *parent = GTK_WIDGET_CLASS(lg_underlay_parent_class);
    graphene_rect_t rect;
    if (!panel || !gtk_widget_get_mapped(panel) || !gtk_widget_has_css_class(panel,"gp-refracted") ||
        !gtk_widget_compute_bounds(panel,widget,&rect)) {
        parent->snapshot(widget,snapshot);
        return;
    }
    LgPanel *morph = g_object_get_data(G_OBJECT(panel),"lg-morph");
    float alpha = lg_panel_bounds(morph,widget,&rect);
    GskRoundedRect shape;
    gsk_rounded_rect_init_from_rect(&shape,&rect,MIN(26.f,MIN(rect.size.width,rect.size.height)*.5f));
    gtk_snapshot_push_mask(snapshot,GSK_MASK_MODE_INVERTED_ALPHA);
    gtk_snapshot_push_rounded_clip(snapshot,&shape);
    gtk_snapshot_append_color(snapshot,&(GdkRGBA){1,1,1,alpha},&rect);
    gtk_snapshot_pop(snapshot);
    gtk_snapshot_pop(snapshot);
    parent->snapshot(widget,snapshot);
    gtk_snapshot_pop(snapshot);
}

static void lg_underlay_dispose(GObject *object) {
    LgUnderlay *layer = (LgUnderlay *)object;
    g_clear_weak_pointer(&layer->panel);
    G_OBJECT_CLASS(lg_underlay_parent_class)->dispose(object);
}

static void lg_underlay_class_init(LgUnderlayClass *klass) {
    GTK_WIDGET_CLASS(klass)->snapshot = lg_underlay_snapshot;
    G_OBJECT_CLASS(klass)->dispose = lg_underlay_dispose;
}
static void lg_underlay_init(LgUnderlay *layer) { (void)layer; }

static inline void lg_underlay_mount(GtkWidget *layer, GtkWidget *root) {
    GtkWidget *area = gtk_overlay_get_child(GTK_OVERLAY(root));
    GtkWidget *panel = area ? g_object_get_data(G_OBJECT(area),"gp-panel") : NULL;
    GtkWidget *old = gtk_widget_get_parent(layer);
    if (old == root) return;
    if (old) {
        GtkWidget *previous = gtk_overlay_get_child(GTK_OVERLAY(old));
        if (previous) g_object_set_data(G_OBJECT(previous),"lg-underlay",NULL);
        g_object_ref(layer);
        gtk_overlay_remove_overlay(GTK_OVERLAY(old),layer);
    }
    gtk_overlay_add_overlay(GTK_OVERLAY(root),layer);
    g_set_weak_pointer(&((LgUnderlay *)layer)->panel,panel);
    if (panel) {
        gtk_widget_insert_before(layer,root,panel);
        g_object_set_data(G_OBJECT(area),"lg-underlay",layer);
    }
    if (old) g_object_unref(layer);
}
