#pragma once
#include "spring.h"
#include "../gpu/lens.h"

// Two damped dimensions give the thumb a short vertical lift on press,
// horizontal stretch while dragging and an elastic return on release.
typedef struct {
    GpGlassThumb cap;
    GtkWidget *area, *panel;
    float width_speed, height_speed, lift_speed;
    double start_y, last_x;
    float target_lift, stretch;
    guint32 last_motion;
    gint64 time;
    guint tick;
    gboolean down, dragging;
} GpSlider;

static void lg_slider_free(gpointer data) {
    GpSlider *s = data;
    if (s->panel && g_object_get_data(G_OBJECT(s->panel), "gp-thumb") == &s->cap)
        g_object_set_data(G_OBJECT(s->panel), "gp-thumb", NULL);
    g_clear_weak_pointer(&s->area);
    g_clear_weak_pointer(&s->panel);
    g_free(s);
}

static void lg_slider_redraw(GpSlider *s) {
    if (s->area && s->panel && gtk_widget_get_mapped(s->area) && gtk_widget_get_mapped(s->cap.scale))
        gtk_gl_area_queue_render(GTK_GL_AREA(s->area));
}

static gboolean lg_slider_step(GpSlider *s, gboolean hot, float dt) {
    float w = s->dragging ? 38 + s->stretch : s->down ? 33 : hot ? 29 : 21;
    float h = s->dragging ? 24 - .23f * s->stretch : s->down ? 28 : hot ? 23 : 19;
    s->stretch *= MAX(0.f, 1.f - 14.f * dt);
    gboolean active = lg_spring_step(&s->cap.width, &s->width_speed, w, dt);
    active |= lg_spring_step(&s->cap.height, &s->height_speed, h, dt);
    active |= lg_spring_step(&s->cap.lift, &s->lift_speed, s->target_lift, dt);
    return active || s->stretch > .05f;
}

static gboolean lg_slider_tick(GtkWidget *widget, GdkFrameClock *clock, gpointer data) {
    GpSlider *s = data;
    gboolean hot =
        gtk_widget_get_state_flags(widget) & (GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_FOCUS_VISIBLE);
    gint64 now = gdk_frame_clock_get_frame_time(clock);
    float dt = s->time ? CLAMP((now - s->time) * 1e-6f, 0.f, .05f) : 1.f / 60;
    s->time = now;
    gboolean active = lg_slider_step(s, hot, dt);
    lg_slider_redraw(s);
    if (active && s->panel && s->area && gtk_widget_get_mapped(s->area))
        return G_SOURCE_CONTINUE;
    s->time = 0;
    s->tick = 0;
    return G_SOURCE_REMOVE;
}

static void lg_slider_wake(GpSlider *s) {
    if (s->tick || !s->panel || !s->area || !gtk_widget_get_mapped(s->area) ||
        !gtk_widget_get_mapped(s->cap.scale))
        return;
    gboolean animate;
    g_object_get(gtk_widget_get_settings(s->cap.scale), "gtk-enable-animations", &animate, NULL);
    if (animate)
        s->tick = gtk_widget_add_tick_callback(s->cap.scale, lg_slider_tick, s, NULL);
    else {
        s->cap.width = s->down ? 33 : 21;
        s->cap.height = s->down ? 24 : 19;
        s->cap.lift = 0;
        lg_slider_redraw(s);
    }
}

static void lg_slider_state(GtkWidget *widget, GtkStateFlags previous, GpSlider *s) {
    GtkStateFlags diff = previous ^ gtk_widget_get_state_flags(widget);
    if (diff & (GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_FOCUS_VISIBLE))
        lg_slider_wake(s);
}

// Observe capture events without competing with GtkRange's drag gesture.
static gboolean lg_slider_event(GtkEventControllerLegacy *controller, GdkEvent *event, GpSlider *s) {
    (void)controller;
    double x, y;
    switch (gdk_event_get_event_type(event)) {
    case GDK_BUTTON_PRESS:
        if (gdk_button_event_get_button(event) != GDK_BUTTON_PRIMARY)
            return FALSE;
        G_GNUC_FALLTHROUGH;
    case GDK_TOUCH_BEGIN:
        gdk_event_get_position(event, &s->last_x, &s->start_y);
        s->last_motion = gdk_event_get_time(event);
        s->down = TRUE;
        s->target_lift = 1.5f;
        break;
    case GDK_TOUCH_UPDATE:
    case GDK_MOTION_NOTIFY:
        if (!s->down || !gdk_event_get_position(event, &x, &y))
            return FALSE;
        // GTK may generate a motion event at the press position.
        if (!s->dragging && ABS(x - s->last_x) < 2 && ABS(y - s->start_y) < 2)
            return FALSE;
        guint32 now = gdk_event_get_time(event);
        double speed = ABS(x - s->last_x) / MAX(1u, now - s->last_motion);
        s->stretch = MAX(s->stretch, MIN(speed * 7., 10.));
        s->target_lift = CLAMP(1.5 + (s->start_y - y) * .25, -4., 4.);
        s->last_x = x;
        s->last_motion = now;
        s->dragging = TRUE;
        break;
    case GDK_BUTTON_RELEASE:
    case GDK_TOUCH_CANCEL:
    case GDK_TOUCH_END:
    case GDK_GRAB_BROKEN:
        s->target_lift = s->stretch = 0;
        s->down = s->dragging = FALSE;
        break;
    default:
        return FALSE;
    }
    lg_slider_wake(s);
    return FALSE;
}

static void lg_slider_unmap(GtkWidget *widget, GpSlider *s) {
    if (s->tick)
        gtk_widget_remove_tick_callback(widget, s->tick);
    *s = (GpSlider){.cap = {widget, 21, 19, 0}, .area = s->area, .panel = s->panel};
    gtk_widget_remove_css_class(widget, "gp-liquid");
}

// One horizontal scale per optical panel. The scale owns the animation,
// the panel borrows its geometry only for the duration of a GL frame.
static inline void lg_slider_bind(GtkWidget *scale, GtkWidget *panel, GtkWidget *area) {
    g_return_if_fail(GTK_IS_RANGE(scale) && GTK_IS_WIDGET(panel) && GTK_IS_GL_AREA(area));
    g_return_if_fail(gtk_orientable_get_orientation(GTK_ORIENTABLE(scale)) == GTK_ORIENTATION_HORIZONTAL);
    if (g_object_get_data(G_OBJECT(scale), "gp-slider"))
        return;
    g_return_if_fail(!g_object_get_data(G_OBJECT(panel), "gp-thumb"));
    GpSlider *s = g_new0(GpSlider, 1);
    g_set_weak_pointer(&s->area, area);
    g_set_weak_pointer(&s->panel, panel);
    s->cap = (GpGlassThumb){scale, 21, 19, 0};
    g_object_set_data_full(G_OBJECT(scale), "gp-slider", s, lg_slider_free);
    g_object_set_data(G_OBJECT(panel), "gp-thumb", &s->cap);
    gtk_widget_add_css_class(scale, "lg-slider");
    GtkEventController *observer = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(observer, GTK_PHASE_CAPTURE);
    g_signal_connect(observer, "event", G_CALLBACK(lg_slider_event), s);
    gtk_widget_add_controller(scale, observer);
    g_signal_connect(scale, "state-flags-changed", G_CALLBACK(lg_slider_state), s);
    g_signal_connect(scale, "unmap", G_CALLBACK(lg_slider_unmap), s);
    g_signal_connect_swapped(scale, "map", G_CALLBACK(lg_slider_redraw), s);
}
