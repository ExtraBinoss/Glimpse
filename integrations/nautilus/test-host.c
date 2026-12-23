#include "nautilus.h"

static GMainLoop *loop;

void gp_show_uri(const char *uri)
{
    g_print("show %s\n", uri);
    g_assert_true(gp_bus_selection(-1));
    g_assert_true(gp_bus_selection(1));
    g_assert_true(gp_bus_selection(-2));
    g_assert_true(gp_bus_selection(2));
}

void gp_request_close(void)
{
    g_main_loop_quit(loop);
}

int main(void)
{
    loop = g_main_loop_new(NULL, FALSE);
    gtk_init();
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    gp_bus_start(window, NULL);
    g_main_loop_run(loop);
    gp_bus_stop();
    gtk_window_destroy(window);
    g_main_loop_unref(loop);
    return 0;
}
