#include "player.c"
#include "../../pkg/liquid-glass/gtk/slider_tests.h"
#include <locale.h>

static void spin(int ms) {
    gint64 end = g_get_monotonic_time() + ms * 1000;
    while (g_get_monotonic_time() < end) {
        while (g_main_context_iteration(NULL, FALSE)) {
        }
        g_usleep(2000);
    }
}

static void click_choice(LgChoice *choice, guint index) {
    g_signal_emit_by_name(choice->link,"clicked");
    spin(260);
    g_assert_true(gtk_stack_get_visible_child(choice->stack) == choice->page);
    g_assert_true(gtk_root_get_focus(gtk_widget_get_root(choice->page)) == lg_choice_item(choice, choice->selected));
    GtkWidget *item = lg_choice_item(choice, index);
    g_assert_nonnull(item);
    g_signal_emit_by_name(item,"clicked");
    spin(260);
    g_assert_cmpstr(gtk_stack_get_visible_child_name(choice->stack), ==, "home");
    g_assert_true(gtk_root_get_focus(gtk_widget_get_root(choice->page)) == choice->link);
    g_assert_cmpuint(choice->selected, ==, index);
}

static void test_panel_keys(GpPlayer *p) {
    // Exercise a far-away selection in a list taller than the video.
    g_autoptr(GtkStringList) tracks = gtk_string_list_new(NULL);
    for (int i = 0; i < 80; i++) {
        g_autofree char *label = g_strdup_printf("Track %d · French · Director’s commentary",i);
        gtk_string_list_append(tracks,label);
    }
    lg_choice_model(&p->audio_tracks,tracks,72);
    GtkRoot *root = gtk_widget_get_root(p->panel);
    gtk_window_set_default_size(GTK_WINDOW(root),420,310);
    spin(180);
    gtk_widget_grab_focus(p->rate.link);
    g_assert_true(lg_choice_panel_key(NULL,GDK_KEY_Down,0,0,&p->choices));
    g_assert_true(gtk_root_get_focus(root) == p->audio_tracks.link);
    g_assert_true(lg_choice_panel_key(NULL,GDK_KEY_Right,0,0,&p->choices));
    spin(710);
    GtkWidget *focused = gtk_root_get_focus(root);
    g_assert_true(focused == lg_choice_item(&p->audio_tracks,72));
    graphene_rect_t pos;
    g_assert_true(gtk_widget_compute_bounds(focused,p->root,&pos));
    g_assert_cmpfloat(pos.origin.y,>=,0);
    g_assert_cmpfloat(pos.origin.y + pos.size.height,<=,gtk_widget_get_height(p->root)-80);
    g_assert_true(gtk_widget_compute_bounds(p->panel,p->root,&pos));
    g_assert_cmpfloat(pos.origin.y,>=,0);
    g_assert_cmpfloat(pos.origin.x,>=,0);
    g_assert_cmpfloat(pos.origin.x+pos.size.width,<=,gtk_widget_get_width(p->root));
    g_assert_true(lg_choice_panel_key(NULL,GDK_KEY_Up,0,0,&p->choices));
    g_assert_true(gtk_root_get_focus(root) == lg_choice_item(&p->audio_tracks,71));
    g_assert_true(lg_choice_panel_key(NULL,GDK_KEY_Escape,0,0,&p->choices));
    g_assert_true(gtk_root_get_focus(root) == p->audio_tracks.link);
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->menu)));
    g_assert_true(lg_choice_panel_key(NULL,GDK_KEY_Escape,0,0,&p->choices));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->menu)));
    g_assert_true(gtk_root_get_focus(root) == p->menu);
    gtk_window_set_default_size(GTK_WINDOW(root),960,640);
    spin(500);
}

static void test_viewport(GpPlayer *p) {
    GpViewport *v = &p->viewport;
    g_assert_cmpfloat(v->zoom, ==, 1);
    viewport_zoom(v, 2, gtk_widget_get_width(v->area)/2. + 120,
                  gtk_widget_get_height(v->area)/2.);
    spin(100);
    g_assert_cmpfloat(v->x, ==, -120);
    g_assert_cmpint(v->width, ==, 480);
    g_assert_cmpint(v->height, ==, 270);
    GLuint frame = v->frame;
    g_assert_cmpuint(frame, !=, 0);
    viewport_drag_start(NULL, 0, 0, v);
    viewport_drag(NULL, 100, -80, v);
    spin(100);
    g_assert_cmpuint(v->frame, ==, frame);
    g_assert_cmpfloat(v->x, ==, -20);
    g_assert_cmpfloat(v->y, ==, -80);
    gtk_gl_area_make_current(GTK_GL_AREA(v->area));
    gtk_gl_area_attach_buffers(GTK_GL_AREA(v->area));
    unsigned char pixel[4];
    glReadPixels(480, 300, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    g_assert_cmpint(pixel[0] + pixel[1] + pixel[2], >, 100);
    g_assert_cmpuint(glGetError(), ==, GL_NO_ERROR);
    viewport_press(NULL, 2, 0, 0, v);
    g_assert_cmpfloat(v->zoom, ==, 1);
    g_assert_cmpfloat(v->x, ==, 0);
    g_assert_cmpfloat(v->y, ==, 0);
}

static void test_file(GtkWidget *widget, const char *path, gboolean audio) {
    GpPlayer *p = g_object_get_data(G_OBJECT(widget), "gp-player");
    g_print("Opening %s\n", path);
    gp_player_open(widget, path, audio);
    for (int i = 0; i < 120 && (!p->loaded || (!audio && !p->drawing) || p->position <= .1); i++)
        spin(30);
    g_assert_true(p->loaded);
    g_assert_true(audio || p->drawing);
    g_assert_true(p->position > .1);
    if (!audio) {
        gtk_gl_area_make_current(GTK_GL_AREA(p->area));
        gtk_gl_area_attach_buffers(GTK_GL_AREA(p->area));
        unsigned char pixel[4];
        glReadPixels(480, 300, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        g_assert_cmpint(pixel[0] + pixel[1] + pixel[2], >, 100);
        g_assert_cmpuint(glGetError(), ==, GL_NO_ERROR);
    }
    gp_player_toggle(widget);
    spin(180);
    g_assert_true(p->paused);
    if (!audio) test_viewport(p);
    gtk_range_set_value(GTK_RANGE(p->seek), .5);
    gtk_range_set_value(GTK_RANGE(p->volume), 35);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->menu), TRUE);
    spin(440);
    g_assert_true(gtk_root_get_focus(gtk_widget_get_root(p->panel)) == p->volume);
    click_choice(&p->rate, 4);
    spin(220);
    g_assert_true(p->position > .8);
    double v = 0;
    g_assert_cmpint(mpv_get_property(p->session->core, "speed", MPV_FORMAT_DOUBLE, &v), >=, 0);
    g_assert_cmpfloat(v, ==, 1.5);
    g_assert_cmpint(mpv_get_property(p->session->core, "volume", MPV_FORMAT_DOUBLE, &v), >=, 0);
    g_assert_cmpfloat(v, ==, 35);
    if (g_str_has_suffix(path, ".mkv")) {
        click_choice(&p->audio_tracks, 2);
        click_choice(&p->subtitles, 0);
        spin(180);
        char *aid = mpv_get_property_string(p->session->core, "aid");
        g_assert_cmpstr(aid, ==, "2");
        mpv_free(aid);
        click_choice(&p->subtitles, 1);
        spin(180);
        char *sid = mpv_get_property_string(p->session->core, "sid");
        g_assert_cmpstr(sid, ==, "1");
        mpv_free(sid);
        test_panel_keys(p);
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->menu), FALSE);
    gp_player_toggle(widget);
    spin(180);
    g_assert_false(p->paused);
    int media_fd = p->session->fd;
    gp_player_stop(widget);
    g_assert_cmpint(fcntl(media_fd, F_GETFD), ==, -1);
    g_assert_cmpint(errno, ==, EBADF);
    g_assert_null(p->session);
    g_assert_cmpuint(p->viewport.frame, ==, 0);
    g_assert_cmpuint(p->watch, ==, 0);
}

static void test_reopen(GtkWidget *widget, const char *path) {
    GpPlayer *p = g_object_get_data(G_OBJECT(widget), "gp-player");
    char *defaults[2] = {NULL, NULL};
    for (int i = 0; i < 2; i++) {
        gp_player_open(widget, path, FALSE);
        for (int n = 0; n < 180 && (!p->drawing || p->position <= .1); n++) spin(30);
        g_assert_true(p->drawing);
        g_assert_false(p->paused);
        g_assert_cmpfloat(p->position, >, .1);
        g_assert_cmpfloat(p->position, <, 2.);
        double value;
        mpv_handle *core = p->session->core;
        g_assert_cmpint(mpv_get_property(core, "speed", MPV_FORMAT_DOUBLE, &value), >=, 0);
        g_assert_cmpfloat(value, ==, 1.);
        g_assert_cmpint(mpv_get_property(core, "volume", MPV_FORMAT_DOUBLE, &value), >=, 0);
        g_assert_cmpfloat(value, ==, 80.);
        for (int j = 0; j < 2; j++) {
            char *id = mpv_get_property_string(core, j ? "sid" : "aid");
            if (!i) defaults[j] = id;
            else {
                g_assert_cmpstr(id, ==, defaults[j]);
                mpv_free(id);
                mpv_free(defaults[j]);
            }
        }
        if (!i) {
            session_set(p->session, "pause", "yes");
            session_set(p->session, "speed", "1.5");
            session_set(p->session, "volume", "35");
            session_set(p->session, "aid", "2");
            session_set(p->session, "sid", "no");
            session_number(p->session, "time-pos", 3.);
            spin(350);
            g_assert_true(p->paused);
            g_assert_cmpfloat(p->position, >, 2.);
        }
        int fd = p->session->fd;
        gp_player_stop(widget);
        g_assert_cmpint(fcntl(fd, F_GETFD), ==, -1);
        if (p->idle) {
            g_assert_cmpint(p->idle->fd, ==, -1);
            g_assert_cmpuint(p->expiry, >, 0);
        }
    }
    spin(2650);
    g_assert_null(p->idle);
    g_assert_cmpuint(p->expiry, ==, 0);
}

int main(int argc, char **argv) {
    g_assert_cmpint(argc, >=, 2);
    g_setenv("GLIMPSE_MPV_SILENT", "1", TRUE);
    g_setenv("GLIMPSE_MPV_TRACE", "1", TRUE);
    gtk_init();
    lg_slider_test();
    setlocale(LC_NUMERIC, "C");
    GtkWidget *widget = gp_player_new();
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    gtk_window_set_default_size(window, 960, 640);
    gtk_window_set_child(window, widget);
    gtk_window_present(window);
    for (int i = 1; i < argc; i++) {
        gboolean audio = g_str_has_suffix(argv[i], ".flac") || g_str_has_suffix(argv[i], ".wav");
        test_file(widget, argv[i], audio);
    }
    GpPlayer *p = g_object_get_data(G_OBJECT(widget), "gp-player");
    g_autofree char *dir = g_path_get_dirname(argv[1]);
    g_autofree char *multi = g_build_filename(dir, "multi.mp4", NULL);
    test_reopen(widget, multi);
    const char *rejected[] = {"playlist.mp4", "truncated.mp4", "unsupported.mp4"};
    for (size_t i = 0; i < G_N_ELEMENTS(rejected); i++) {
        g_autofree char *bad = g_build_filename(dir, rejected[i], NULL);
        g_print("Rejecting %s\n", bad);
        gp_player_open(widget, bad, FALSE);
        for (int n = 0; n < 100 && (p->loading || p->session); n++)
            spin(30);
        g_assert_null(p->loading);
        g_assert_null(p->session);
        g_assert_true(gtk_widget_get_visible(p->info));
        g_assert_false(gtk_widget_get_visible(p->controls));
    }
    for (int i = 0; i < 10; i++)
        gp_player_open(widget, argv[1], FALSE);
    gp_player_stop(widget);
    spin(300);
    g_assert_null(p->session);
    gp_player_open(widget, "https://invalid.invalid/media.mp4", FALSE);
    spin(240);
    g_assert_null(p->session);
    gtk_window_destroy(window);
    spin(100);
    return 0;
}
