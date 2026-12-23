#include "../viewer.c"

/* Feed the production camera at ~240 Hz, independently of its frame clock.
 * GPU queries are collected after each interval, never inside a timed draw. */
enum { N = 512 };
static GLuint queries[N];
static unsigned draws;
static gboolean measuring, ready;
static gint64 start;
static int phase;

static gboolean timed_render(GtkGLArea *area, GdkGLContext *context, Viewer *v) {
    if (!v->scene) return render(area, context, v);
    if (!ready) {
        glGenQueries(N, queries);
        g_print("GPU %s, %u triangles\n",glGetString(GL_RENDERER),v->geometry->elements/3);
        ready = TRUE;
    }
    if (measuring && draws<N) glBeginQuery(GL_TIME_ELAPSED,queries[draws]);
    render(area,context,v);
    if (measuring && draws<N) {
        glEndQuery(GL_TIME_ELAPSED);
        draws++;
    }
    g_assert(!v->unavailable);
    return TRUE;
}

static gboolean move_camera(gpointer data) {
    Viewer *v = data;
    gint64 now = g_get_monotonic_time();
    double t = (now-start)*1e-6;
    if (t >= 2.4) return G_SOURCE_REMOVE;
    if (phase==0) drag_sample(v,170*sin(6*t),90*sin(8*t),now/1000);
    if (phase==1) zoom(v, exp(1.2+1.15*sin(6*t))/v->motion.zoom_target);
    if (phase==2) drag_sample(v,370*sin(6*t),180*sin(10*t),now/1000);
    return G_SOURCE_CONTINUE;
}

static void iterate_for(gint64 us) {
    gint64 end = g_get_monotonic_time()+us;
    while (g_get_monotonic_time()<end) {
        g_main_context_iteration(NULL,FALSE);
        g_usleep(200);
    }
}

int main(int argc, char **argv) {
    g_assert(argc == 2);
    gtk_init();
    GtkWidget *widget = gp_viewer_new();
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    Viewer *v = viewer(widget);
    gtk_window_set_decorated(window,FALSE);
    gtk_window_set_default_size(window,960,680);
    gtk_window_set_child(window,widget);
    g_signal_handlers_disconnect_by_func(v->area,render,v);
    g_signal_connect(v->area,"render",G_CALLBACK(timed_render),v);
    gtk_window_present(window);
    gp_viewer_open(widget,argv[1]);
    while (!ready) g_main_context_iteration(NULL,TRUE);
    g_assert(v->animate);
    iterate_for(400000);
    g_assert_cmpint(gtk_widget_get_height(v->bar)+8,==,44);
    const char *names[] = {"rotate","zoom","pan"};
    for (phase=0;phase<3;phase++) {
        reset(v);
        v->camera.zoom = v->motion.zoom_target = phase==2 ? 3.5 : 1.;
        v->last_x = v->last_y = 0;
        v->motion.panning = phase==2;
        v->motion.dragging = phase!=1;
        start = g_get_monotonic_time();
        v->motion.sample_ms = start/1000;
        g_timeout_add(4,move_camera,v);
        iterate_for(300000);
        draws = 0;
        gint64 begin = g_get_monotonic_time();
        measuring = TRUE;
        iterate_for(2000000);
        measuring = FALSE;
        gint64 end = g_get_monotonic_time();
        iterate_for(200000);
        gtk_gl_area_make_current(v->area);
        g_assert(draws>0);
        guint64 ns=0;
        for (unsigned i=0;i<draws;i++) {
            GLuint64 elapsed;
            glGetQueryObjectui64v(queries[i],GL_QUERY_RESULT,&elapsed);
            ns+=elapsed;
        }
        g_assert_cmphex(glGetError(),==,GL_NO_ERROR);
        g_print("%s %ld %ld %u %.3f\n",names[phase],begin,end,draws,ns*1.e-6/draws);
    }
    glDeleteQueries(N,queries);
    gp_viewer_stop(widget);
    gtk_window_destroy(window);
}
