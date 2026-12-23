#pragma once
#include <math.h>

// Pointer positions and translation are in logical pixels relative to the center.
// The retained video frame never contains controls or refractive overlays.
typedef struct {
    GtkWidget *area;
    double zoom, x, y, drag_x, drag_y, pinch;
    double mouse_x, mouse_y;
    int source_w, source_h, width, height;
    GLuint frame, color;
    gboolean dirty;
} GpViewport;

static void viewport_release(GpViewport *v) {
    if (v->color)
        glDeleteRenderbuffers(1, &v->color);
    if (v->frame)
        glDeleteFramebuffers(1, &v->frame);
    if (v->zoom > 1)
        gtk_widget_set_cursor(v->area, NULL);
    *v = (GpViewport){.area = v->area, .zoom = 1};
}

static double viewport_fit(GpViewport *v, int w, int h) {
    return MIN((double)w / v->width, (double)h / v->height);
}

static void viewport_clamp(GpViewport *v) {
    int w = gtk_widget_get_width(v->area), h = gtk_widget_get_height(v->area);
    int fw = v->width ? v->width : w, fh = v->height ? v->height : h;
    double scale = v->zoom * (v->width ? viewport_fit(v, w, h) : 1);
    double limit_x = MAX(0., (fw * scale - w) / 2);
    double limit_y = MAX(0., (fh * scale - h) / 2);
    v->x = CLAMP(v->x, -limit_x, limit_x);
    v->y = CLAMP(v->y, -limit_y, limit_y);
}

static void viewport_zoom(GpViewport *v, double factor, double x, double y) {
    double zoom = CLAMP(v->zoom * factor, 1., 8.);
    if (zoom == v->zoom)
        return;
    double ratio = zoom / v->zoom;
    v->x += (x - gtk_widget_get_width(v->area) / 2. - v->x) * (1 - ratio);
    v->y += (y - gtk_widget_get_height(v->area) / 2. - v->y) * (1 - ratio);
    if (v->zoom == 1 || zoom == 1)
        gtk_widget_set_cursor_from_name(v->area, zoom == 1 ? NULL : "grab");
    v->zoom = zoom;
    viewport_clamp(v);
    gtk_gl_area_queue_render(GTK_GL_AREA(v->area));
}

// Scroll events may omit the pointer position on Wayland.
static void viewport_motion(GtkEventControllerMotion *motion, double x, double y, GpViewport *v) {
    (void)motion;
    v->mouse_x = x;
    v->mouse_y = y;
}

static gboolean viewport_scroll(GtkEventControllerScroll *scroll, double dx, double dy,
                                GpViewport *v) {
    (void)scroll;
    (void)dx;
    viewport_zoom(v, exp(-.18 * CLAMP(dy, -6., 6.)), v->mouse_x, v->mouse_y);
    return TRUE;
}

static void viewport_pinch_start(GtkGesture *gesture, GdkEventSequence *seq, GpViewport *v) {
    (void)gesture;
    (void)seq;
    v->pinch = 1;
}

static void viewport_pinch(GtkGestureZoom *gesture, double scale, GpViewport *v) {
    double x, y;
    if (scale > 0 && v->pinch > 0 &&
        gtk_gesture_get_bounding_box_center(GTK_GESTURE(gesture), &x, &y))
        viewport_zoom(v, scale / v->pinch, x, y);
    v->pinch = scale;
}

static void viewport_drag_start(GtkGestureDrag *drag, double x, double y, GpViewport *v) {
    (void)drag;
    (void)x;
    (void)y;
    gtk_widget_grab_focus(v->area);
    v->drag_x = v->drag_y = 0;
}

static void viewport_drag(GtkGestureDrag *drag, double x, double y, GpViewport *v) {
    (void)drag;
    v->x += x - v->drag_x;
    v->y += y - v->drag_y;
    v->drag_x = x;
    v->drag_y = y;
    viewport_clamp(v);
    if (v->zoom > 1)
        gtk_gl_area_queue_render(GTK_GL_AREA(v->area));
}

static void viewport_press(GtkGestureClick *click, int count, double x, double y, GpViewport *v) {
    (void)click;
    if (count == 2)
        viewport_zoom(v, 0, x, y);
}

static gboolean viewport_key(GtkEventControllerKey *keys, guint key, guint code,
                             GdkModifierType state, GpViewport *v) {
    (void)keys;
    (void)code;
    if (!gtk_widget_get_mapped(v->area) || (state & (GDK_ALT_MASK | GDK_CONTROL_MASK)))
        return FALSE;
    double factor;
    switch (key) {
    case GDK_KEY_plus:
    case GDK_KEY_equal:
    case GDK_KEY_KP_Add:
        factor = 1.25;
        break;
    case GDK_KEY_minus:
    case GDK_KEY_KP_Subtract:
        factor = .8;
        break;
    case GDK_KEY_0:
        factor = 0;
        break;
    default:
        return FALSE;
    }
    viewport_zoom(v, factor, gtk_widget_get_width(v->area) / 2.,
                  gtk_widget_get_height(v->area) / 2.);
    return TRUE;
}

static void viewport_bind(GpViewport *v, GtkWidget *area, GtkWidget *root) {
    *v = (GpViewport){.area = area, .zoom = 1};
    gtk_widget_set_focusable(area, TRUE);
    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "enter", G_CALLBACK(viewport_motion), v);
    g_signal_connect(motion, "motion", G_CALLBACK(viewport_motion), v);
    gtk_widget_add_controller(area, motion);
    GtkEventController *wheel =
        gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    g_signal_connect(wheel, "scroll", G_CALLBACK(viewport_scroll), v);
    gtk_widget_add_controller(area, wheel);
    GtkGesture *pinch = gtk_gesture_zoom_new();
    g_signal_connect(pinch, "begin", G_CALLBACK(viewport_pinch_start), v);
    g_signal_connect(pinch, "scale-changed", G_CALLBACK(viewport_pinch), v);
    gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(pinch));
    GtkGesture *drag = gtk_gesture_drag_new();
    g_signal_connect(drag, "drag-begin", G_CALLBACK(viewport_drag_start), v);
    g_signal_connect(drag, "drag-update", G_CALLBACK(viewport_drag), v);
    gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(drag));
    GtkGesture *click = gtk_gesture_click_new();
    g_signal_connect(click, "pressed", G_CALLBACK(viewport_press), v);
    gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(click));
    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(viewport_key), v);
    gtk_widget_add_controller(root, keys);
}

// Activate only while zoomed. Preserve source detail up to a 4K frame and
// retain the same allocation across resizes and input events.
static gboolean viewport_prepare(GpViewport *v, GLint target) {
    if (v->zoom == 1 || !v->source_w || !v->source_h)
        return FALSE;
    double ratio = MIN(1., 3840. / MAX(v->source_w, v->source_h));
    ratio = MIN(ratio, sqrt((3840. * 2160.) / ((double)v->source_w * v->source_h)));
    int w = MAX(1, (int)round(v->source_w * ratio)), h = MAX(1, (int)round(v->source_h * ratio));
    if (v->frame && w == v->width && h == v->height)
        return TRUE;
    GLint saved;
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &saved);
    if (!v->frame)
        glGenFramebuffers(1, &v->frame);
    if (!v->color)
        glGenRenderbuffers(1, &v->color);
    glBindRenderbuffer(GL_RENDERBUFFER, v->color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    glBindRenderbuffer(GL_RENDERBUFFER, saved);
    glBindFramebuffer(GL_FRAMEBUFFER, v->frame);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, v->color);
    gboolean complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, target);
    if (!complete) {
        viewport_release(v);
        return FALSE;
    }
    v->width = w;
    v->height = h;
    v->dirty = TRUE;
    return TRUE;
}

static void viewport_blit(GpViewport *v, int w, int h, GLint target) {
    viewport_clamp(v);
    double scale = viewport_fit(v, w, h) * v->zoom;
    double cx = w * (.5 + v->x / gtk_widget_get_width(v->area));
    double cy = h * (.5 - v->y / gtk_widget_get_height(v->area));
    double rx = v->width * scale / 2, ry = v->height * scale / 2;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, v->frame);
    glBlitFramebuffer(0, 0, v->width, v->height, round(cx - rx), round(cy - ry), round(cx + rx),
                      round(cy + ry), GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
}
