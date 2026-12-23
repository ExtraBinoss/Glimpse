#pragma once
#include <gtk/gtk.h>
#include "../gtk/spring.h"

// The source and destination rectangles are sampled every frame. Reversing
// a gesture keeps both velocities, even when the user resizes the window.
typedef struct {
    GtkWidget *area, *anchor;
    gint64 last;
    guint tick;
    float progress, speed, alpha, alpha_speed;
    gboolean opening;
} LgPanel;

static void lg_panel_free(gpointer data) {
    LgPanel *p = data;
    g_clear_weak_pointer(&p->area);
    g_clear_weak_pointer(&p->anchor);
    g_free(p);
}

static inline void lg_underlay_redraw(GtkWidget *area) {
    GtkWidget *layer = area ? g_object_get_data(G_OBJECT(area),"lg-underlay") : NULL;
    if (layer && gtk_widget_get_mapped(layer)) gtk_widget_queue_draw(layer);
}

static void lg_panel_redraw(LgPanel *p) {
    lg_underlay_redraw(p->area);
    if (p->area && gtk_widget_get_mapped(p->area))
        gtk_gl_area_queue_render(GTK_GL_AREA(p->area));
}

static void lg_panel_finish(GtkWidget *panel, LgPanel *p) {
    p->tick = 0;
    p->progress = p->alpha = p->opening;
    p->speed = p->alpha_speed = 0;
    gtk_widget_set_visible(panel,p->opening);
    gtk_widget_set_opacity(panel,1.);
    lg_panel_redraw(p);
}

static gboolean lg_panel_tick(GtkWidget *panel, GdkFrameClock *clock, gpointer data) {
    LgPanel *p = data;
    gint64 now = gdk_frame_clock_get_frame_time(clock);
    float dt = CLAMP((now-p->last)*1e-6f,0.f,1.f);
    p->last = now;
    gboolean moving = lg_spring_response(&p->progress,&p->speed,p->opening,dt,
                                          p->opening ? .23f : .16f,p->opening ? .76f : .96f);
    moving |= lg_spring_response(&p->alpha,&p->alpha_speed,p->opening,dt,
                                  p->opening ? .14f : .12f,.98f);
    if (!moving || !p->anchor || !p->area) {
        lg_panel_finish(panel,p);
        return G_SOURCE_REMOVE;
    }
    // Text stays sharp at its final size and fades only inside the expanded lens.
    float reveal = CLAMP((p->progress-.79f)/.21f,0.f,1.f);
    gtk_widget_set_opacity(panel,CLAMP(p->alpha,0.f,1.f)*reveal*reveal*(3-2*reveal));
    lg_panel_redraw(p);
    return G_SOURCE_CONTINUE;
}

static inline void gp_panel_toggle(GtkWidget *area, GtkWidget *anchor, GtkWidget *panel, gboolean open) {
    LgPanel *p = g_object_get_data(G_OBJECT(panel),"lg-morph");
    if (!p) {
        p = g_new0(LgPanel,1);
        g_object_set_data_full(G_OBJECT(panel),"lg-morph",p,lg_panel_free);
    }
    g_set_weak_pointer(&p->area,area);
    g_set_weak_pointer(&p->anchor,anchor);
    p->opening = open;
    gboolean animate = FALSE;
    g_object_get(gtk_widget_get_settings(panel),"gtk-enable-animations",&animate,NULL);
    gtk_widget_set_can_target(panel,open);
    if (!animate || !gtk_widget_get_mapped(anchor) || !gtk_widget_get_mapped(area)) {
        if (p->tick) gtk_widget_remove_tick_callback(panel,p->tick);
        lg_panel_finish(panel,p);
        return;
    }
    if (open && !gtk_widget_get_visible(panel)) {
        gtk_widget_set_opacity(panel,0.);
        gtk_widget_set_visible(panel,TRUE);
    }
    if (!p->tick && gtk_widget_get_visible(panel)) {
        p->last = g_get_monotonic_time();
        p->tick = gtk_widget_add_tick_callback(panel,lg_panel_tick,p,NULL);
    }
    lg_panel_redraw(p);
}

static inline float lg_panel_bounds(LgPanel *p,GtkWidget *area,graphene_rect_t *rect) {
    graphene_rect_t source;
    if (!p || !p->tick || !p->anchor || !gtk_widget_compute_bounds(p->anchor,area,&source))
        return 1.f;
    float t = CLAMP(p->progress,0.f,1.025f);
    // Expand first along the toolbar and then lift its top edge. Keep
    // the right edge near the trigger throughout the expansion.
    float u = t + .32f*t*(1.f-t);
    rect->origin.x = source.origin.x + (rect->origin.x-source.origin.x)*u;
    rect->size.width = source.size.width + (rect->size.width-source.size.width)*u;
    rect->origin.y = source.origin.y + (rect->origin.y-source.origin.y)*t;
    rect->size.height = source.size.height + (rect->size.height-source.size.height)*t;
    return CLAMP(p->alpha,0.f,1.f);
}
