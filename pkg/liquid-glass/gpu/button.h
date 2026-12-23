#pragma once
#include <gtk/gtk.h>
#include "../gtk/spring.h"

// Animate only the lens. GTK retains the full hit target and focus ring.
typedef struct {
    GtkWidget *area;
    float amount, speed, target;
    float visibility, fade_speed;
    gint64 time, pulse_until;
    guint tick;
} LgButton;

static void lg_button_free(gpointer data) {
    LgButton *b = data;
    g_clear_weak_pointer(&b->area);
    g_free(b);
}

static gboolean lg_button_step(GtkWidget *widget, GdkFrameClock *clock, gpointer data) {
    (void)widget;
    LgButton *b = data;
    gint64 now = gdk_frame_clock_get_frame_time(clock);
    float dt = CLAMP((now - b->time)*1e-6f, 0.f, .08f);
    b->time = now;
    gboolean pulse = now < b->pulse_until;
    gboolean active = lg_spring_step(&b->amount, &b->speed, pulse ? -1.f : b->target, dt);
    // Visibility stays steady as the press spring crosses zero.
    if (gtk_widget_has_css_class(widget, "lg-nested"))
        active |= lg_spring_step(&b->visibility, &b->fade_speed, fabsf(b->target), dt);
    active |= pulse;
    if (b->area && gtk_widget_get_mapped(b->area))
        gtk_gl_area_queue_render(GTK_GL_AREA(b->area));
    else active = FALSE;
    if (!active) b->tick = 0;
    return active;
}

static void lg_button_reset(GtkWidget *widget, LgButton *b) {
    if (b->tick) gtk_widget_remove_tick_callback(widget,b->tick);
    b->tick = 0;
    b->pulse_until = 0;
    b->visibility = b->fade_speed = 0.f;
    b->amount = b->speed = b->target = 0.f;
}

static void lg_button_state(GtkWidget *widget, GtkStateFlags old, LgButton *b) {
    GtkStateFlags state = gtk_widget_get_state_flags(widget);
    const GtkStateFlags hot = GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_FOCUS_VISIBLE;
    if (!((old ^ state) & (hot | GTK_STATE_FLAG_ACTIVE)) || !b->area ||
        !gtk_widget_get_mapped(widget) || !gtk_widget_get_mapped(b->area)) return;
    if ((old & GTK_STATE_FLAG_ACTIVE) && !(state & GTK_STATE_FLAG_ACTIVE) && (state & hot))
        b->pulse_until = g_get_monotonic_time() + 260000;
    if (!(state & hot)) b->pulse_until = 0;
    b->target = state & GTK_STATE_FLAG_ACTIVE ? -1.f : state & hot ? 1.f : 0.f;
    gboolean animate = FALSE;
    g_object_get(gtk_widget_get_settings(widget), "gtk-enable-animations", &animate, NULL);
    if (!animate) {
        b->amount = b->target;
        b->speed = b->fade_speed = 0.f;
        b->visibility = fabsf(b->target);
        gtk_gl_area_queue_render(GTK_GL_AREA(b->area));
    } else if (!b->tick) {
        b->time = gdk_frame_clock_get_frame_time(gtk_widget_get_frame_clock(widget));
        b->tick = gtk_widget_add_tick_callback(widget,lg_button_step,b,NULL);
    }
}

static inline void gp_glass_button(GtkWidget *area, GtkWidget *button) {
    g_return_if_fail(GTK_IS_GL_AREA(area) && GTK_IS_WIDGET(button));
    if (g_object_get_data(G_OBJECT(button),"lg-button")) return;
    LgButton *b = g_new0(LgButton,1);
    g_set_weak_pointer(&b->area, area);
    g_object_set_data_full(G_OBJECT(button),"lg-button",b,lg_button_free);
    gtk_widget_add_css_class(button,"gp-glass-button");
    g_signal_connect(button,"state-flags-changed",G_CALLBACK(lg_button_state),b);
    g_signal_connect(button,"unmap",G_CALLBACK(lg_button_reset),b);
}
