#include "viewer.h"
#include "render.h"
#include "../../../pkg/liquid-glass/gpu/lens.h"

typedef struct {
    GtkGLArea *area;
    GtkWidget *bar, *wire, *scale, *notice, *spinner;
    Renderer gpu;
    GpGlass glass;
    Camera camera;
    Geometry *geometry;
    GpScene *scene;
    GCancellable *loading;
    CameraMotion motion;
    guint tick;
    gint64 last_frame;
    int percent;
    gboolean unavailable, animate;
    double last_x, last_y;
} Viewer;

static Viewer *viewer(GtkWidget *widget) {
    return g_object_get_data(G_OBJECT(widget), "gp-viewer");
}

static void status(Viewer *v, const char *message, gboolean spinning) {
    if (message && !spinning && g_getenv("GLIMPSE_TRACE"))
        g_printerr("viewer error %s\n", message);
    gtk_spinner_set_spinning(GTK_SPINNER(v->spinner), spinning);
    gtk_widget_set_visible(v->spinner, spinning);
    gtk_label_set_text(GTK_LABEL(v->notice), message ? message : "");
    gtk_widget_set_visible(v->notice, message != NULL);
    gtk_widget_set_visible(v->bar, v->scene && !message);
}

static void redraw(Viewer *v) {
    int percent = (int)lround(v->camera.zoom * 100);
    if (percent != v->percent) {
        char text[24];
        g_snprintf(text, sizeof text, "%d%%", percent);
        gtk_label_set_text(GTK_LABEL(v->scale), text);
        v->percent = percent;
    }
    gtk_gl_area_queue_render(v->area);
}

static void stop_motion(Viewer *v) {
    if (v->tick) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(v->area), v->tick);
        v->tick = 0;
    }
    v->motion = (CameraMotion){ .zoom_target = v->camera.zoom };
    gtk_widget_set_cursor_from_name(GTK_WIDGET(v->area), "grab");
}

static gboolean advance(GtkWidget *widget, GdkFrameClock *clock, gpointer data) {
    Viewer *v = data;
    gint64 now = gdk_frame_clock_get_frame_time(clock);
    if (now <= v->last_frame) return G_SOURCE_CONTINUE;
    double dt = (now - v->last_frame) * .000001;
    v->last_frame = now;
    gboolean more = camera_step(&v->camera, &v->motion, dt);
    redraw(v);
    if (!more) v->tick = 0;
    return more;
}

static void schedule(Viewer *v) {
    GtkWidget *area = GTK_WIDGET(v->area);
    if (!v->animate || !gtk_widget_get_mapped(area)) {
        camera_step(&v->camera, &v->motion, INFINITY);
        redraw(v);
    } else if (!v->tick) {
        v->last_frame = gdk_frame_clock_get_frame_time(gtk_widget_get_frame_clock(area));
        v->tick = gtk_widget_add_tick_callback(area, advance, v, NULL);
    }
}

static void animations_changed(GtkSettings *settings, GParamSpec *spec, GtkWidget *widget) {
    Viewer *v = viewer(widget);
    g_object_get(settings, "gtk-enable-animations", &v->animate, NULL);
    if (!v->animate) stop_motion(v);
}

static void reset(Viewer *v) {
    camera_reset(&v->camera);
    stop_motion(v);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(v->wire), FALSE);
    redraw(v);
}

static void zoom(Viewer *v, double factor) {
    if (!v->scene || v->unavailable) return;
    double target = CLAMP(v->motion.zoom_target * factor, .1, 32.);
    if (target == v->motion.zoom_target) return;
    v->motion.zoom_target = target;
    schedule(v);
}

static void wire_changed(GtkToggleButton *button, Viewer *v) {
    v->camera.wire = gtk_toggle_button_get_active(button);
    redraw(v);
}

static gboolean key(GtkEventControllerKey *controller, guint code, guint hardware,
                    GdkModifierType state, Viewer *v) {
    if (state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) return FALSE;
    switch (code) {
        case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add: zoom(v, 1.25); break;
        case GDK_KEY_minus: case GDK_KEY_KP_Subtract: zoom(v, .8); break;
        case GDK_KEY_0: case GDK_KEY_KP_0: reset(v); break;
        case GDK_KEY_f: case GDK_KEY_F:
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(v->wire), !v->camera.wire); break;
        default: return FALSE;
    }
    return TRUE;
}

static void drag_begin(GtkGestureDrag *gesture, double x, double y, Viewer *v) {
    if (!v->scene || v->unavailable) return;
    gtk_widget_grab_focus(GTK_WIDGET(v->area));
    stop_motion(v);
    v->last_x = v->last_y = 0;
    GtkEventController *controller = GTK_EVENT_CONTROLLER(gesture);
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
    GdkModifierType state = gtk_event_controller_get_current_event_state(controller);
    v->motion.dragging = TRUE;
    v->motion.sample_ms = gtk_event_controller_get_current_event_time(controller);
    v->motion.panning = button == 2 || button == 3 || (state & GDK_SHIFT_MASK);
    gtk_widget_set_cursor_from_name(GTK_WIDGET(v->area), v->motion.panning ? "move" : "grabbing");
}

static void drag_sample(Viewer *v, double x, double y, guint32 ms) {
    if (!v->motion.dragging || (x == v->last_x && y == v->last_y)) return;
    camera_sample(&v->motion, x - v->last_x, y - v->last_y, ms);
    v->last_x = x;
    v->last_y = y;
    schedule(v);
}

static void drag_update(GtkGestureDrag *gesture, double x, double y, Viewer *v) {
    drag_sample(v, x, y, gtk_event_controller_get_current_event_time(GTK_EVENT_CONTROLLER(gesture)));
}

static void drag_end(GtkGestureDrag *gesture, double x, double y, Viewer *v) {
    if (!v->motion.dragging) return;
    guint32 ms = gtk_event_controller_get_current_event_time(GTK_EVENT_CONTROLLER(gesture));
    drag_sample(v, x, y, ms);
    if (v->animate) {
        camera_release(&v->motion, ms);
        if (v->motion.coast_x || v->motion.coast_y) schedule(v);
    } else {
        v->motion.dragging = FALSE;
    }
    gtk_widget_set_cursor_from_name(GTK_WIDGET(v->area), "grab");
}

static gboolean wheel(GtkEventControllerScroll *controller, double dx, double dy, Viewer *v) {
    zoom(v, exp(-.16*dy));
    return TRUE;
}

static void realize(GtkGLArea *area, Viewer *v) {
    gtk_gl_area_make_current(area);
    v->unavailable = gtk_gl_area_get_error(area) != NULL;
    if (v->unavailable)
        status(v, "OpenGL 3.3 is unavailable on this device.", FALSE);
    else if (v->scene)
        status(v, NULL, FALSE);
}

static void release_gpu(GtkGLArea *area, Viewer *v) {
    if (!v->gpu.program && !v->glass.program) return;
    gtk_gl_area_make_current(area);
    gp_glass_release(&v->glass);
    gtk_widget_remove_css_class(v->bar, "gp-refracted");
    renderer_clear(&v->gpu);
}

static gboolean render(GtkGLArea *area, GdkGLContext *context, Viewer *v) {
    glClearColor(0,0,0,0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!v->scene || v->unavailable) return TRUE;
    gboolean first = !v->gpu.program;
    if (first && !renderer_init(&v->gpu, v->geometry)) {
        renderer_clear(&v->gpu);
        v->unavailable = TRUE;
        status(v, "Could not initialize OpenGL rendering.", FALSE);
        return TRUE;
    }
    GtkWidget *widget = GTK_WIDGET(area);
    renderer_draw(&v->gpu, v->geometry, &v->camera,
                  gtk_widget_get_width(widget), gtk_widget_get_height(widget));
    gp_glass_draw(&v->glass,widget,v->bar);
    if (first && g_getenv("GLIMPSE_TRACE")) g_printerr("viewer rendered\n");
    return TRUE;
}

static void cancel(Viewer *v) {
    if (v->loading) {
        g_cancellable_cancel(v->loading);
        g_clear_object(&v->loading);
    }
    v->scene = NULL;
    g_clear_pointer(&v->geometry, geometry_free);
}

static void destroy(gpointer data) {
    Viewer *v = data;
    cancel(v);
    g_free(v);
}

static void load(GTask *task, gpointer source, gpointer path, GCancellable *cancelled) {
    if (g_task_return_error_if_cancelled(task)) return;
    GError *error = NULL;
    GpScene *scene = gp_scene_load(path, cancelled, &error);
    Geometry *geometry = scene ? geometry_prepare(scene, cancelled) : NULL;
    if (geometry) g_task_return_pointer(task, geometry, geometry_free);
    else if (error) g_task_return_error(task, error);
    else g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Could not read the model.");
}

static void loaded(GObject *source, GAsyncResult *result, gpointer data) {
    GWeakRef *ref = data;
    g_autoptr(GtkWidget) widget = g_weak_ref_get(ref);
    g_weak_ref_clear(ref);
    g_free(ref);
    if (!widget) return;
    Viewer *v = viewer(widget);
    GTask *task = G_TASK(result);
    if (g_task_get_cancellable(task) != v->loading) return;
    g_clear_object(&v->loading);
    g_autoptr(GError) error = NULL;
    v->geometry = g_task_propagate_pointer(task, &error);
    v->scene = v->geometry ? v->geometry->scene : NULL;
    if (error) status(v, error->message, FALSE);
    else if (v->unavailable) status(v, "OpenGL 3.3 is unavailable on this device.", FALSE);
    else status(v, NULL, FALSE);
    redraw(v);
}

void gp_viewer_stop(GtkWidget *widget) {
    Viewer *v = viewer(widget);
    stop_motion(v);
    release_gpu(v->area, v);
    cancel(v);
    status(v, NULL, FALSE);
    gtk_gl_area_queue_render(v->area);
}

void gp_viewer_open(GtkWidget *widget, const char *local_path) {
    gp_viewer_stop(widget);
    Viewer *v = viewer(widget);
    reset(v);
    if (!local_path || !*local_path) {
        status(v, "A local file is required.", FALSE);
        return;
    }
    v->unavailable = gtk_gl_area_get_error(v->area) != NULL;
    if (v->unavailable) {
        status(v, "OpenGL 3.3 is unavailable on this device.", FALSE);
        return;
    }
    status(v, "Loading model…", TRUE);
    v->loading = g_cancellable_new();
    GWeakRef *ref = g_new(GWeakRef, 1);
    g_weak_ref_init(ref, widget);
    GTask *task = g_task_new(NULL, v->loading, loaded, ref);
    g_task_set_task_data(task, g_strdup(local_path), g_free);
    g_task_run_in_thread(task, load);
    g_object_unref(task);
}

static void style(GtkWidget *widget) {
    GdkDisplay *display = gtk_widget_get_display(widget);
    if (g_object_get_data(G_OBJECT(display), "gp-viewer-css")) return;
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        ".gp-scene { background: radial-gradient(ellipse at 50% 36%, #f5f5f5, #b8b8b8 86%); color: #fff3ec; }"
        ".gp-scene .gp-scene-status { color: #242328; }"
        ".gp-scene .gp-controls { border-radius: 30px; padding: 3px; background: rgba(32,26,30,.88);"
        " border: 1px solid rgba(255,235,231,.20); box-shadow: inset 0 1px rgba(255,255,255,.09), 0 5px 16px rgba(0,0,0,.4); }"
        ".gp-scene .gp-controls.gp-refracted { background: transparent; border-color: transparent;"
        " box-shadow: 0 5px 16px rgba(0,0,0,.24); }"
        ".gp-scene .gp-controls button { border-radius: 24px; color: #fff3ec; background: transparent;"
        " border: none; box-shadow: none; padding: 0; min-height: 36px; min-width: 36px; }"
        ".gp-scene .gp-controls:not(.gp-refracted) button:hover { background: rgba(255,235,231,.13); }"
        ".gp-scene .gp-controls button:checked { color: #ff6078; }"
        ".gp-scene .gp-controls label { min-width: 58px; font: bold 12px monospace; }"
        ".gp-scene .gp-controls separator { margin: 7px 4px; background: rgba(255,235,231,.25); }"
        ".gp-scene spinner { color: #ff4258; min-width: 28px; min-height: 28px; }");
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION+1);
    g_object_set_data_full(G_OBJECT(display), "gp-viewer-css", css, g_object_unref);
}

static void zoom_out(Viewer *v) { zoom(v, .8); }
static void zoom_in(Viewer *v) { zoom(v, 1.25); }

static void button(Viewer *v, const char *icon, const char *tip, GCallback action) {
    GtkWidget *b = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_accessible_update_property(GTK_ACCESSIBLE(b), GTK_ACCESSIBLE_PROPERTY_LABEL, tip, -1);
    g_signal_connect_swapped(b, "clicked", action, v);
    gtk_box_append(GTK_BOX(v->bar), b);
    gtk_widget_add_css_class(b, "lg-nested");
    gp_glass_button(GTK_WIDGET(v->area), b);
}

GtkWidget *gp_viewer_new(void) {
    GtkWidget *widget = gtk_overlay_new();
    style(widget);
    gtk_widget_add_css_class(widget, "gp-scene");
    Viewer *v = g_new0(Viewer, 1);
    g_object_set_data_full(G_OBJECT(widget), "gp-viewer", v, destroy);
    GtkWidget *area = gtk_gl_area_new();
    v->area = GTK_GL_AREA(area);
    gtk_widget_set_hexpand(area, TRUE);
    gtk_widget_set_vexpand(area, TRUE);
    gtk_widget_set_focusable(area, TRUE);
    gtk_widget_set_cursor_from_name(area, "grab");
    gtk_overlay_set_child(GTK_OVERLAY(widget), area);
    gtk_gl_area_set_allowed_apis(v->area, GDK_GL_API_GL);
    gtk_gl_area_set_required_version(v->area, 3, 3);
    gtk_gl_area_set_has_depth_buffer(v->area, TRUE);
    gtk_gl_area_set_auto_render(v->area, FALSE);
    GtkSettings *settings = gtk_widget_get_settings(area);
    animations_changed(settings, NULL, widget);
    g_signal_connect_object(settings, "notify::gtk-enable-animations",
                            G_CALLBACK(animations_changed), widget, 0);
    g_signal_connect_swapped(area, "unmap", G_CALLBACK(stop_motion), v);
    g_signal_connect(area, "realize", G_CALLBACK(realize), v);
    g_signal_connect(area, "unrealize", G_CALLBACK(release_gpu), v);
    g_signal_connect(area, "resize", G_CALLBACK(gtk_gl_area_queue_render), NULL);
    g_signal_connect(area, "render", G_CALLBACK(render), v);
    GtkGesture *drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), 0);
    g_signal_connect_swapped(drag, "cancel", G_CALLBACK(stop_motion), v);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(drag_begin), v);
    g_signal_connect(drag, "drag-update", G_CALLBACK(drag_update), v);
    g_signal_connect(drag, "drag-end", G_CALLBACK(drag_end), v);
    gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(drag));
    GtkEventController *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    g_signal_connect(scroll, "scroll", G_CALLBACK(wheel), v);
    gtk_widget_add_controller(area, scroll);
    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(key), v);
    gtk_widget_add_controller(widget, keys);

    GtkWidget *message = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_add_css_class(message, "gp-scene-status");
    gtk_widget_set_halign(message, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(message, GTK_ALIGN_CENTER);
    gtk_widget_set_can_target(message, FALSE);
    v->spinner = gtk_spinner_new();
    gtk_widget_set_halign(v->spinner, GTK_ALIGN_CENTER);
    v->notice = gtk_label_new(NULL);
    gtk_label_set_wrap(GTK_LABEL(v->notice), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(v->notice), 48);
    gtk_label_set_justify(GTK_LABEL(v->notice), GTK_JUSTIFY_CENTER);
    gtk_box_append(GTK_BOX(message), v->spinner);
    gtk_box_append(GTK_BOX(message), v->notice);
    gtk_overlay_add_overlay(GTK_OVERLAY(widget), message);

    v->bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_set_halign(v->bar, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(v->bar, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(v->bar, 18);
    gtk_widget_add_css_class(v->bar, "gp-controls");
    button(v, "zoom-out-symbolic", "Zoom out (−)", G_CALLBACK(zoom_out));
    v->scale = gtk_label_new(NULL);
    gtk_box_append(GTK_BOX(v->bar), v->scale);
    button(v, "zoom-in-symbolic", "Zoom in (+)", G_CALLBACK(zoom_in));
    gtk_box_append(GTK_BOX(v->bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    button(v, "zoom-fit-best-symbolic", "Reset view (0)", G_CALLBACK(reset));
    v->wire = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(v->wire), "view-grid-symbolic");
    gtk_widget_set_tooltip_text(v->wire, "Wireframe (F)");
    gtk_accessible_update_property(GTK_ACCESSIBLE(v->wire), GTK_ACCESSIBLE_PROPERTY_LABEL, "Wireframe", -1);
    g_signal_connect(v->wire, "toggled", G_CALLBACK(wire_changed), v);
    gtk_box_append(GTK_BOX(v->bar), v->wire);
    gtk_widget_add_css_class(v->wire, "lg-nested");
    gp_glass_button(GTK_WIDGET(v->area), v->wire);
    gtk_overlay_add_overlay(GTK_OVERLAY(widget), v->bar);
    reset(v);
    status(v, NULL, FALSE);
    return widget;
}
