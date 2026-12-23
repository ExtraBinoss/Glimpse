#include "../viewer.c"

/* Tessellate a square without increasing overdraw. */
static void grid(GpScene *scene) {
    const int side = 224;
    scene->n_vertices = scene->meshes[0].count = side * side * 6;
    g_free(scene->vertices);
    scene->vertices = g_new0(GpVertex, scene->n_vertices);
    GpVertex *v = scene->vertices;
    for (int y = 0; y < side; y++)
        for (int x = 0; x < side; x++)
            for (int i = 0; i < 6; i++, v++) {
                float u = (x + (i == 1 || i == 2 || i == 4)) / (float)side;
                float t = (y + (i == 2 || i == 4 || i == 5)) / (float)side;
                *v = (GpVertex){{4 + u*2, -1 + t*2, 0}, {0,0,1}, {u,t}};
            }
}

/* A tiny synthetic import keeps the lifetime test independent of file I/O. */
static gint alive;
static gint waiting;
static gint cancelled;

GpScene *gp_scene_load(const char *path, GCancellable *token, GError **error) {
    if (!strcmp(path, "pending")) {
        g_atomic_int_set(&waiting, 1);
        while (!g_cancellable_is_cancelled(token)) g_usleep(1000);
        g_atomic_int_set(&cancelled, 1);
        g_cancellable_set_error_if_cancelled(token, error);
        return NULL;
    }
    GpScene *s = g_new0(GpScene, 1);
    g_atomic_int_inc(&alive);
    const GpVertex triangle[] = {
        {{4,-1,0}, {0,0,1}, {0,1}},
        {{6,-1,0}, {0,0,1}, {1,1}},
        {{5, 1,0}, {0,0,1}, {.5,0}},
    };
    s->vertices = g_memdup2(triangle, sizeof triangle);
    s->n_vertices = 3;
    s->min[0] = 4;
    s->max[0] = 6;
    s->min[1] = -1;
    s->max[1] = 1;
    s->n_meshes = 1;
    s->meshes = g_new0(GpMesh, 1);
    s->meshes[0] = (GpMesh){ .count = 3, .color = {1,1,1,1} };
    s->meshes[0].texture = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 3, 3);
    gdk_pixbuf_fill(s->meshes[0].texture, 0xee0011ff);
    if (!strcmp(path, "grid")) grid(s);
    return s;
}

void gp_scene_free(GpScene *s) {
    g_atomic_int_add(&alive, -1);
    g_object_unref(s->meshes[0].texture);
    g_free(s->meshes);
    g_free(s->vertices);
    g_free(s);
}

#define UNTIL(test) do { \
    gint64 end = g_get_monotonic_time() + 5000000; \
    while (!(test) && g_get_monotonic_time() < end) { \
        g_main_context_iteration(NULL, FALSE); g_usleep(1000); \
    } \
    g_assert(test); \
} while(0)

/* Compare the complete framebuffer with an unindexed, uncropped draw
 * before timing anything. Use identical lighting and projection. */
static void verify_geometry(Viewer *v) {
    Geometry reference = *v->geometry;
    reference.scene = gp_scene_load("grid", NULL, NULL);
    reference.bounds = NULL;
    reference.indices = NULL;
    g_assert(v->geometry->indices && v->geometry->bounds);
    g_assert_cmpuint(v->scene->n_vertices, <, reference.elements/2);
    for (guint i=0; i<reference.elements; i++) {
        guint index = v->geometry->indices[i];
        g_assert_cmpuint(index, <, v->scene->n_vertices);
        g_assert_cmpmem(v->scene->vertices+index,sizeof(GpVertex),
                        reference.scene->vertices+i,sizeof(GpVertex));
    }
    Renderer original = {0};
    g_assert(renderer_init(&original,&reference));
    GLint box[4];
    glGetIntegerv(GL_VIEWPORT,box);
    int w=box[2], h=box[3];
    gsize bytes = (gsize)w*h*4;
    g_autofree guint8 *a = g_malloc(bytes);
    g_autofree guint8 *b = g_malloc(bytes);
    Camera cameras[] = {
        { .yaw=.25, .pitch=-.4, .zoom=1. },
        { .yaw=-.75, .pitch=.3, .zoom=3.5, .x=300, .y=-172 },
        { .yaw=.2, .pitch=.8, .zoom=10, .x=-240, .y=170, .wire=TRUE }
    };
    for (guint i=0; i<G_N_ELEMENTS(cameras); i++) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        renderer_draw(&original,&reference,&cameras[i],w,h);
        glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,a);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        renderer_draw(&v->gpu,v->geometry,&cameras[i],w,h);
        glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,b);
        g_assert_cmpmem(a,bytes,b,bytes);
    }
    renderer_clear(&original);
    gp_scene_free(reference.scene);
    g_print("Geometry and three framebuffers match the original grid\n");
}

static int frames;
static gint64 first_draw, last_draw;
static int measured;
static gboolean probe(GtkGLArea *area, GdkGLContext *context, Viewer *v) {
    if (!v->scene) return FALSE;
    render(area, context, v);
    g_assert(!v->unavailable);
    if (v->scene->n_vertices > 3) {
        static gboolean checked;
        if (!checked) {
            verify_geometry(v);
            checked = TRUE;
            render(area,context,v);
        }
        last_draw = g_get_monotonic_time();
        if (!measured++) first_draw = last_draw;
    } else if (!frames) {
        int viewport[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        guint8 pixel[4];
        glReadPixels(viewport[2]/2, viewport[3]/2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        g_assert_cmphex(glGetError(), ==, GL_NO_ERROR);
        g_print("Pixel %u %u %u, %s\n", pixel[0], pixel[1], pixel[2], glGetString(GL_RENDERER));
        g_assert_cmpint(pixel[0], >, 100);
        g_assert_cmpint(pixel[1], <, 80);
    }
    frames++;
    return TRUE;
}

static Camera simulate(int hz) {
    Camera c;
    camera_reset(&c);
    CameraMotion motion = { .zoom_target = 1.25, .sample_ms = 100 };
    camera_sample(&motion, 10, 0, 120);
    camera_release(&motion, 128);
    for (int i = 0; i < hz / 2; i++) camera_step(&c, &motion, 1. / hz);
    return c;
}

static void test_camera(void) {
    Camera a = simulate(60), b = simulate(144);
    g_assert_cmpfloat_with_epsilon(a.yaw, b.yaw, 1e-10);
    g_assert_cmpfloat_with_epsilon(a.zoom, b.zoom, 1e-10);
    CameraMotion slow = {0}, fast = {0}, held = {0};
    camera_sample(&slow, 5, 0, 20);
    camera_sample(&fast, 10, 0, 20);
    held = fast;
    camera_release(&held, 150);
    camera_release(&slow, 20);
    camera_release(&fast, 20);
    g_assert_cmpfloat(held.coast_x, ==, 0);
    g_assert_cmpfloat(slow.coast_x, >, 0);
    g_assert_cmpfloat(fast.coast_x, ==, slow.coast_x * 2);
}

int main(void) {
    test_camera();
    gtk_init();
    GtkWidget *w = gtk_window_new(), *widget = gp_viewer_new();
    GtkWindow *window = GTK_WINDOW(w);
    Viewer *v = viewer(widget);
    gtk_window_set_default_size(window, 640, 480);
    gtk_window_set_child(window, widget);
    g_signal_handlers_disconnect_by_func(v->area, render, v);
    g_signal_connect(v->area, "render", G_CALLBACK(probe), v);
    gtk_window_present(window);
    if (g_getenv("TEST_NO_GL")) {
        UNTIL(v->unavailable);
        gp_viewer_open(widget, "triangle");
        g_assert(!v->loading && gtk_widget_get_visible(v->notice));
        gtk_window_destroy(window);
        return 0;
    }
    gp_viewer_open(widget, "triangle");
    UNTIL(frames > 0);
    gtk_widget_set_size_request(widget, 800, 550);
    UNTIL(gtk_widget_get_width(widget) > 700 && frames >= 2);
    GtkSettings *settings = gtk_widget_get_settings(widget);
    g_object_set(settings, "gtk-enable-animations", TRUE, NULL);
    // The toolbar supplies the only idle lens. Hover creates a child lens
    // and leaving the button settles it back to zero, including wireframe.
    int controls = 0;
    for (GtkWidget *child = gtk_widget_get_first_child(v->bar); child;
         child = gtk_widget_get_next_sibling(child)) {
        if (!GTK_IS_BUTTON(child)) continue;
        g_assert_true(gtk_widget_has_css_class(child, "lg-nested"));
        ++controls;
    }
    g_assert_cmpint(controls, ==, 4);
    LgButton *lens = g_object_get_data(G_OBJECT(v->wire), "lg-button");
    g_assert_nonnull(lens);
    g_assert_cmpfloat(lens->visibility, ==, 0.f);
    gtk_widget_set_state_flags(v->wire, GTK_STATE_FLAG_PRELIGHT, FALSE);
    UNTIL(lens->visibility > .8f);
    gtk_widget_unset_state_flags(v->wire, GTK_STATE_FLAG_PRELIGHT);
    UNTIL(!lens->tick);
    g_assert_cmpfloat(lens->visibility, ==, 0.f);
    if (g_getenv("TEST_DRAG")) {
        g_autoptr(GSubprocess) drag = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE,
            NULL, "python3", "bindings/models/view/tests/drag.py", NULL);
        g_assert_nonnull(drag);
        UNTIL(v->motion.dragging);
        UNTIL(!v->motion.dragging);
        g_assert_cmpfloat(v->motion.coast_x, >, 0);
        double released = v->camera.yaw;
        UNTIL(v->camera.yaw > released + .04);
        UNTIL(v->motion.dragging && v->motion.panning);
        UNTIL(!v->motion.dragging);
        g_assert_cmpfloat(v->motion.coast_x, ==, 0);
        g_assert_cmpfloat(v->camera.x, >, 0);
        g_assert(g_subprocess_wait_check(drag, NULL, NULL));
        g_print("Pointer flick and hold OK\n");
        reset(v);
        v->last_x = v->last_y = 0;
    }
    v->motion.dragging = TRUE;
    drag_sample(v, 30, 30, 32);
    UNTIL(!v->tick);
    g_assert(v->camera.yaw > -.38);
    v->motion.panning = TRUE;
    drag_sample(v, 50, 20, 200);
    UNTIL(!v->tick);
    g_assert_cmpfloat_with_epsilon(v->camera.x, 20, .001);
    g_assert_cmpfloat_with_epsilon(v->camera.y, -10, .001);
    key(NULL, GDK_KEY_plus, 0, 0, v);
    key(NULL, GDK_KEY_f, 0, 0, v);
    UNTIL(v->camera.zoom > 1);
    g_assert(v->camera.wire && v->camera.zoom < 1.25);
    key(NULL, GDK_KEY_0, 0, 0, v);
    g_assert(!v->tick && !v->camera.wire && v->camera.x == 0 && v->camera.zoom == 1);
    g_object_set(settings, "gtk-enable-animations", FALSE, NULL);
    zoom(v, 1.25);
    g_assert(!v->tick && v->camera.zoom == 1.25);
    g_object_set(settings, "gtk-enable-animations", TRUE, NULL);

    gp_viewer_open(widget, "grid");
    UNTIL(measured > 0);
    measured = 0;
    v->motion.dragging = TRUE;
    v->last_x = v->last_y = 0;
    drag_sample(v, 34, 0, 32);
    camera_release(&v->motion, 32);
    UNTIL(v->camera.yaw > -.38 + 34 * .009);
    UNTIL(!v->tick);
    g_assert_cmpint(measured, >, 2);
    g_print("100352 triangles, %dx%d, %d draws in %.3f s, %.1f draws/s\n",
            gtk_widget_get_width(GTK_WIDGET(v->area)), gtk_widget_get_height(GTK_WIDGET(v->area)),
            measured, (last_draw - first_draw) / 1e6,
            (measured - 1) * 1e6 / (last_draw - first_draw));
    gint64 end_time = g_get_monotonic_time() + 120000;
    UNTIL(g_get_monotonic_time() >= end_time);
    int idle = measured;
    end_time = g_get_monotonic_time() + 150000;
    UNTIL(g_get_monotonic_time() >= end_time);
    g_assert_cmpint(measured, ==, idle);
    zoom(v, 1.25);
    g_assert(v->tick);
    gp_viewer_stop(widget);
    gp_viewer_stop(widget);
    g_assert(!v->tick);
    g_assert(!v->gpu.program && !v->scene && !g_atomic_int_get(&alive));
    gp_viewer_open(widget, "pending");
    UNTIL(g_atomic_int_get(&waiting));
    gtk_window_destroy(window);
    UNTIL(g_atomic_int_get(&cancelled));
    g_print("OK (%d frames)\n", frames);
}
