#pragma once

#include <gtk/gtk.h>
#include "spring.h"
#include "theme.h"

G_BEGIN_DECLS

/* Include this header in the host and link GTK4 and libm. Pass a stable C
 * trampoline when the Blood closure is borrowed during event dispatch. */
typedef void (*LgShader)(unsigned char *, size_t, const unsigned char *, size_t,
                         guint64, guint64, int);
/* Transfer full. Return a tightly packed ARGB32 image at device resolution,
 * or NULL for glass without a photo. */
typedef cairo_surface_t *(*LgBackdrop)(GtkWidget *, int, int, double);

typedef struct {
    LgShader shader;
    LgBackdrop backdrop;
    cairo_surface_t *image;
    gboolean red, button, interactive, adaptive, light;
    double factor;
    guint tick;
    gint64 time, pulse_until;
    float target, amount, velocity;
    float pressed, pressure, pressure_speed;
} LgSurface;

static inline LgSurface *lg_surface_data(GtkWidget *area) {
    return g_object_get_data(G_OBJECT(area), "liquid-glass-surface");
}

static void lg_surface_free(gpointer data) {
    LgSurface *s = data;
    g_clear_pointer(&s->image, cairo_surface_destroy);
    g_free(s);
}

/* Invalidate only when the sampled image or its position changes. The spring
 * reuses this small surface and never reruns the shader on its own. */
static inline void lg_surface_invalidate(GtkWidget *area) {
    LgSurface *s = lg_surface_data(area);
    g_return_if_fail(s);
    g_clear_pointer(&s->image, cairo_surface_destroy);
    gtk_widget_queue_draw(area);
}

// Only the sampled optical layer changes resolution. Icons, labels, focus
// outlines and hit targets always remain at native display scale.
static inline void lg_surface_interactive(GtkWidget *area, gboolean interactive) {
    LgSurface *s = lg_surface_data(area);
    g_return_if_fail(s);
    if (s->interactive == interactive) return;
    s->interactive = interactive;
    lg_surface_invalidate(area);
}

static cairo_surface_t *lg_surface_image(LgSurface *s, GtkWidget *area, int w, int h) {
    double factor = gtk_widget_get_scale_factor(area) * (s->interactive && h >= 4 ? .5 : 1.);
    if (w < h || w > 4096 / factor || h > 512 / factor || h < 2) return NULL;
    int width = (int)ceil(w * factor), height = (int)ceil(h * factor);
    if (s->image && s->factor == factor &&
        cairo_image_surface_get_width(s->image) == width &&
        cairo_image_surface_get_height(s->image) == height)
        return s->image;
    g_clear_pointer(&s->image, cairo_surface_destroy);
    cairo_surface_t *image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(image) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(image);
        return NULL;
    }
    cairo_surface_t *patch = s->backdrop ? s->backdrop(area, width, height, factor) : NULL;
    if (patch && (cairo_surface_status(patch) != CAIRO_STATUS_SUCCESS ||
                  cairo_surface_get_type(patch) != CAIRO_SURFACE_TYPE_IMAGE ||
                  cairo_image_surface_get_format(patch) != CAIRO_FORMAT_ARGB32 ||
                  cairo_image_surface_get_width(patch) != width ||
                  cairo_image_surface_get_height(patch) != height ||
                  cairo_image_surface_get_stride(patch) != width * 4))
        g_clear_pointer(&patch, cairo_surface_destroy);
    if (patch) cairo_surface_flush(patch);
    // Change ink only for a clearly light or dark backdrop. Hysteresis
    // prevents a line of text crossing the lens from toggling the palette.
    if (s->adaptive) {
        gboolean light = FALSE;
        if (patch) {
            const unsigned char *src = cairo_image_surface_get_data(patch);
            guint64 sum = 0, count = 0;
            for (int y=0; y<height; y+=3)
                for (int x=0; x<width; x+=3) {
                    const unsigned char *p = src + 4*(y*width+x);
                    sum += 21*p[2] + 72*p[1] + 7*p[0];
                    count++;
                }
            light = sum > count * (s->light ? 11200 : 17500);
        }
        if (light != s->light) {
            s->light = light;
            GtkWidget *layer = gtk_widget_get_parent(area);
            if (light) gtk_widget_add_css_class(layer,"lg-light");
            else gtk_widget_remove_css_class(layer,"lg-light");
        }
    }
    if (gtk_widget_has_css_class(area,"lg-nested")) {
        GtkWidget *group = gtk_widget_get_parent(area);
        while (group && !gtk_widget_has_css_class(group,"lg-light"))
            group = gtk_widget_get_parent(group);
        s->light = group && patch;
    }
    size_t len = (size_t)width * height * 4;
    s->shader(cairo_image_surface_get_data(image), len,
              patch ? cairo_image_surface_get_data(patch) : NULL, patch ? len : 0,
              width, height, s->light ? 2 : s->red);
    if (patch) cairo_surface_destroy(patch);
    cairo_surface_mark_dirty(image);
    cairo_surface_set_device_scale(image, (double)width/w, (double)height/h);
    s->factor = factor;
    return s->image = image;
}

static void lg_surface_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data) {
    LgSurface *s = data;
    double a = CLAMP(s->amount, 0., 1.);
    double pressure = CLAMP(s->pressure, 0., 1.12);
    /* Pressure changes geometry. Keep the key light fixed through release:
     * switching between dark and white masks caused a second flash after
     * the press pulse, especially when hovering over a nested control. */
    double hover = a * MAX(0., 1. - pressure);
    /* Nested controls share their group's resting background. */
    gboolean nested = gtk_widget_has_css_class(GTK_WIDGET(area), "lg-nested");
    double alpha = nested ? MAX(a, MIN(1.,pressure)) : 1.;
    if (alpha == 0) return;
    cairo_surface_t *image = lg_surface_image(s, GTK_WIDGET(area), w, h);
    if (!image) return;
    cairo_save(cr);
    if (s->button) {
        cairo_translate(cr, w*.5, h*.5);
        double lift = .90 * (1. + .10 * pressure);
        if (gtk_widget_has_css_class(GTK_WIDGET(area), "lg-full-height")) lift = 1. - .06*pressure;
        cairo_scale(cr, 1 + (lift - 1 + .033*hover)*h/w, lift + .022*hover);
        cairo_translate(cr, -w*.5, -h*.5);
    }
    cairo_set_source_surface(cr, image, 0, 0);
    cairo_paint_with_alpha(cr, alpha);
    if (s->button && a > 0) {
        cairo_pattern_t *glint = cairo_pattern_create_radial(
            w*.36, 0, 0, w*.36, 0, MAX(w*.56, h));
        cairo_pattern_add_color_stop_rgba(glint, 0, 1, 1, 1, .055*a);
        cairo_pattern_add_color_stop_rgba(glint, 1, 1, 1, 1, 0);
        cairo_set_source(cr, glint);
        cairo_mask_surface(cr, image, 0, 0);
        cairo_pattern_destroy(glint);
    }
    if (pressure > 0) {
        cairo_set_source_rgba(cr, 0, 0, 0, .045*pressure);
        cairo_mask_surface(cr, image, 0, 0);
    }
    cairo_restore(cr);
}

static gboolean lg_surface_tick(GtkWidget *area, GdkFrameClock *clock, gpointer data) {
    LgSurface *s = data;
    gint64 now = gdk_frame_clock_get_frame_time(clock);
    float dt = MAX(0.f, (now - s->time) * 1e-6f);
    s->time = now;
    gboolean active = lg_spring_step(&s->amount, &s->velocity, s->target, dt);
    gboolean pulse = now < s->pulse_until;
    active |= lg_spring_step(&s->pressure, &s->pressure_speed, pulse ? 1.f : s->pressed, dt);
    active |= pulse;
    gtk_widget_queue_draw(area);
    if (active) return G_SOURCE_CONTINUE;
    s->tick = 0;
    return G_SOURCE_REMOVE;
}

static void lg_surface_settle(GtkWidget *area, LgSurface *s) {
    if (s->tick) gtk_widget_remove_tick_callback(area, s->tick);
    s->tick = 0;
    s->pulse_until = 0;
    s->velocity = s->pressure_speed = 0;
    s->amount = s->target;
    s->pressure = s->pressed;
    gtk_widget_queue_draw(area);
}

static void lg_surface_preferences(GtkSettings *settings, GParamSpec *spec, GtkWidget *area) {
    (void)spec;
    LgSurface *s = lg_surface_data(area);
    gboolean animate;
    g_object_get(settings, "gtk-enable-animations", &animate, NULL);
    if (!animate && s->tick) lg_surface_settle(area, s);
}

static void lg_surface_state(GtkWidget *widget, GtkStateFlags previous, GtkWidget *area) {
    (void)previous;
    LgSurface *s = lg_surface_data(area);
    GtkStateFlags state = gtk_widget_get_state_flags(widget);
    gboolean enabled = !(state & GTK_STATE_FLAG_INSENSITIVE);
    gboolean pressed = enabled && (state & GTK_STATE_FLAG_ACTIVE);
    gboolean lit = enabled && (state & (GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_FOCUS_VISIBLE));
    float target = (lit || pressed) ? (s->button ? 1.f : .38f) : 0;
    if (s->target == target && s->pressed == pressed) return;
    if (s->button && s->pressed && !pressed && lit)
        s->pulse_until = g_get_monotonic_time() + 260000;
    if (!enabled || !lit) s->pulse_until = 0;
    s->target = target;
    s->pressed = pressed;
    gboolean animate = FALSE;
    g_object_get(gtk_widget_get_settings(area), "gtk-enable-animations", &animate, NULL);
    if (!animate || !gtk_widget_get_mapped(area)) {
        lg_surface_settle(area, s);
    } else if (!s->tick) {
        s->time = g_get_monotonic_time();
        s->tick = gtk_widget_add_tick_callback(area, lg_surface_tick, s, NULL);
    }
}

/* Attach once to a populated GtkButton, or a GtkOverlay group containing a
 * GtkDrawingArea under its content. Returns the borrowed area. Update button
 * text on the original GtkLabel to preserve the overlay. Set "lg-nested" on
 * the returned area for a control inside another glass surface. */
static inline GtkWidget *lg_surface_attach(GtkWidget *widget, int width, gboolean red,
                                          LgShader shader, LgBackdrop backdrop) {
    g_return_val_if_fail(shader && (GTK_IS_BUTTON(widget) || GTK_IS_OVERLAY(widget)), NULL);
    GtkWidget *layer = widget, *area;
    if (GTK_IS_BUTTON(widget)) {
        lg_theme_install(gtk_widget_get_display(widget));
        gtk_widget_add_css_class(widget,"lg-button");
        GtkButton *button = GTK_BUTTON(widget);
        GtkWidget *content = gtk_button_get_child(button);
        g_return_val_if_fail(content, NULL);
        g_object_ref(content);
        gtk_button_set_child(button, NULL);
        layer = gtk_overlay_new();
        area = gtk_drawing_area_new();
        gtk_widget_set_size_request(area, MAX(width, 36), 36);
        gtk_overlay_set_child(GTK_OVERLAY(layer), area);
        gtk_widget_set_halign(content, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(content, GTK_ALIGN_CENTER);
        gtk_overlay_add_overlay(GTK_OVERLAY(layer), content);
        g_object_unref(content);
        gtk_button_set_child(button, layer);
    } else {
        area = gtk_overlay_get_child(GTK_OVERLAY(layer));
        g_return_val_if_fail(GTK_IS_DRAWING_AREA(area) && !lg_surface_data(area), NULL);
    }
    gtk_widget_set_can_target(area, FALSE);
    gtk_widget_add_css_class(layer, "lg-surface");
    for (GtkWidget *child = gtk_widget_get_first_child(layer); child;
         child = gtk_widget_get_next_sibling(child))
        if (child != area) gtk_overlay_set_measure_overlay(GTK_OVERLAY(layer), child, TRUE);
    LgSurface *s = g_new0(LgSurface, 1);
    s->shader = shader;
    s->backdrop = backdrop;
    s->red = red;
    s->button = GTK_IS_BUTTON(widget);
    g_object_set_data_full(G_OBJECT(area), "liquid-glass-surface", s, lg_surface_free);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), lg_surface_draw, s, NULL);
    g_signal_connect_object(gtk_widget_get_settings(area), "notify::gtk-enable-animations",
                            G_CALLBACK(lg_surface_preferences), area, 0);
    g_signal_connect_object(widget, "state-flags-changed", G_CALLBACK(lg_surface_state), area, 0);
    g_signal_connect(area, "unmap", G_CALLBACK(lg_surface_settle), s);
    lg_surface_state(widget, 0, area);
    return area;
}

G_END_DECLS
