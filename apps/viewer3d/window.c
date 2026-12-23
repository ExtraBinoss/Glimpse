#include "../../bindings/models/view/viewer.h"
#include <locale.h>

#include "../player/titlebar.h"

static GtkWindow *window;
static GtkWidget *viewer;
static GQueue actions = G_QUEUE_INIT;

enum { QUIT, PREVIOUS, NEXT, FULLSCREEN };

static gboolean close_requested(GtkWindow *self, gpointer data)
{
    (void)self;
    (void)data;
    g_queue_push_head(&actions, GINT_TO_POINTER(QUIT));
    return TRUE;
}

static void clicked(GtkButton *button, gpointer action)
{
    (void)button;
    g_queue_push_tail(&actions, action);
}

static gboolean key(GtkEventControllerKey *keys, guint symbol, guint code,
                    GdkModifierType state, gpointer data)
{
    (void)keys;
    (void)code;
    (void)state;
    (void)data;
    int action;
    switch (symbol) {
    case GDK_KEY_Left: action = PREVIOUS; break;
    case GDK_KEY_Right: action = NEXT; break;
    case GDK_KEY_F11: action = FULLSCREEN; break;
    case GDK_KEY_Escape: action = gtk_window_is_fullscreen(window) ? FULLSCREEN : QUIT; break;
    default: return FALSE;
    }
    g_queue_push_tail(&actions, GINT_TO_POINTER(action));
    return TRUE;
}

static GtkWidget *control(const char *icon, const char *label, int action)
{
    GtkWidget *button = title_button(icon, label);
    g_signal_connect(button, "clicked", G_CALLBACK(clicked), GINT_TO_POINTER(action));
    return button;
}

int gp_window_init(int multiple)
{
    g_set_prgname("io.github.glimpse.Viewer3D");
    g_set_application_name("Glimpse 3D");
    if (!gtk_init_check())
        return 0;
    setlocale(LC_MESSAGES, "C");
    window = GTK_WINDOW(gtk_window_new());
    gtk_window_set_default_size(window, 960, 680);
    GtkHeaderBar *bar = title_bar(window);
    if (multiple) {
        gtk_header_bar_pack_start(bar, control("go-previous-symbolic", "Previous model (←)", PREVIOUS));
        gtk_header_bar_pack_start(bar, control("go-next-symbolic", "Next model (→)", NEXT));
    }
    gtk_header_bar_pack_end(bar, control("view-fullscreen-symbolic", "Full screen (F11)", FULLSCREEN));
    gtk_window_set_titlebar(window, GTK_WIDGET(bar));
    viewer = gp_viewer_new();
    gtk_window_set_child(window, viewer);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(key), NULL);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    g_signal_connect(window, "close-request", G_CALLBACK(close_requested), NULL);
    return 1;
}

void gp_window_open(const unsigned char *bytes, size_t length)
{
    g_autofree char *path = g_strndup((const char *)bytes, length);
    g_autofree char *title = g_filename_display_basename(path);
    gtk_window_set_title(window, title);
    gtk_window_present(window);
    gp_viewer_open(viewer, path);
}

int gp_window_next(LgShader shader)
{
    active_shader = shader;
    while (g_queue_is_empty(&actions))
        g_main_context_iteration(NULL, TRUE);
    active_shader = NULL;
    return GPOINTER_TO_INT(g_queue_pop_head(&actions));
}

void gp_window_fullscreen(void)
{
    if (gtk_window_is_fullscreen(window))
        gtk_window_unfullscreen(window);
    else
        gtk_window_fullscreen(window);
}

void gp_window_close(void)
{
    gp_viewer_stop(viewer);
    gtk_window_destroy(window);
    g_queue_clear(&actions);
}
