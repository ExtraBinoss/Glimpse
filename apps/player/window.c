#include "../../bindings/mpv/player.h"
#include <locale.h>

#include "titlebar.h"

static GtkWindow *window;
static GtkWidget *player;
static GQueue actions = G_QUEUE_INIT;
enum Action { CLOSE, TOGGLE, FULLSCREEN, PREVIOUS, NEXT };

static void emit(enum Action action)
{
    g_queue_push_tail(&actions, GINT_TO_POINTER(action));
}

static gboolean key(GtkEventControllerKey *keys, guint symbol, guint code,
                    GdkModifierType state, gpointer data)
{
    (void)keys;
    (void)code;
    (void)data;
    // Let the inline settings page handle navigation and Escape first.
    for (GtkWidget *w = gtk_window_get_focus(window); w; w = gtk_widget_get_parent(w))
        if (gtk_widget_has_css_class(w, "gp-settings")) return FALSE;
    switch (symbol) {
    case GDK_KEY_Return: case GDK_KEY_KP_Enter:
    case GDK_KEY_space: case GDK_KEY_AudioPlay: emit(TOGGLE); break;
    case GDK_KEY_F11: emit(FULLSCREEN); break;
    case GDK_KEY_Escape: emit(gtk_window_is_fullscreen(window) ? FULLSCREEN : CLOSE); break;
    case GDK_KEY_Page_Up: case GDK_KEY_AudioPrev: emit(PREVIOUS); break;
    case GDK_KEY_Page_Down: case GDK_KEY_AudioNext: emit(NEXT); break;
    case GDK_KEY_w: if (!(state & GDK_CONTROL_MASK)) return FALSE;
        [[fallthrough]];
    case GDK_KEY_q: emit(CLOSE); break;
    default: return FALSE;
    }
    return TRUE;
}

static gboolean close_requested(GtkWindow *win, gpointer data)
{
    (void)win;
    (void)data;
    emit(CLOSE);
    return TRUE;
}

static void clicked(GtkButton *button, gpointer action)
{
    (void)button;
    emit(GPOINTER_TO_INT(action));
}

static GtkWidget *control(const char *icon, const char *label, enum Action action)
{
    GtkWidget *button = title_button(icon, label);
    g_signal_connect(button, "clicked", G_CALLBACK(clicked), GINT_TO_POINTER(action));
    return button;
}

int gp_standalone_init(int multiple)
{
    g_set_prgname("io.github.glimpse.Player");
    g_set_application_name("Glimpse Player");
    if (!gtk_init_check()) return 0;
    setlocale(LC_MESSAGES, "C");
    setlocale(LC_NUMERIC, "C");
    window = GTK_WINDOW(gtk_window_new());
    gtk_window_set_default_size(window, 960, 600);
    GtkHeaderBar *bar = title_bar(window);
    if (multiple) {
        gtk_header_bar_pack_start(bar, control("go-previous-symbolic", "Previous (Page Up)", PREVIOUS));
        gtk_header_bar_pack_start(bar, control("go-next-symbolic", "Next (Page Down)", NEXT));
    }
    gtk_header_bar_pack_end(bar, control("view-fullscreen-symbolic", "Full screen (F11)", FULLSCREEN));
    gtk_window_set_titlebar(window, GTK_WIDGET(bar));
    player = gp_player_new();
    gtk_window_set_child(window, player);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(key), NULL);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    g_signal_connect(window, "close-request", G_CALLBACK(close_requested), NULL);
    return 1;
}

static char *local_path(const char *arg)
{
    const char *scheme = g_uri_peek_scheme(arg);
    if (!scheme) return g_canonicalize_filename(arg, NULL);
    if (g_ascii_strcasecmp(scheme, "file")) return NULL;
    g_autofree char *host = NULL;
    g_autofree char *path = g_filename_from_uri(arg, &host, NULL);
    if (!path || (host && *host && g_ascii_strcasecmp(host, "localhost"))) return NULL;
    return g_steal_pointer(&path);
}

int gp_standalone_open(const unsigned char *bytes, size_t length)
{
    g_autofree char *arg = g_strndup((const char *)bytes, length);
    g_autofree char *path = local_path(arg);
    if (!path || !g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
        g_printerr("Glimpse · Local file not found or invalid — %s\n", arg);
        return 0;
    }
    g_autofree char *name = g_filename_display_basename(path);
    g_autofree char *title = g_strconcat(name, " — Glimpse Player", NULL);
    g_autofree char *type = g_content_type_guess(path, NULL, 0, NULL);
    gtk_window_set_title(window, title);
    gtk_window_present(window);
    gp_player_open(player, path, g_str_has_prefix(type, "audio/"));
    return 1;
}

int gp_standalone_next(LgShader shader)
{
    active_shader = shader;
    while (g_queue_is_empty(&actions)) g_main_context_iteration(NULL, TRUE);
    active_shader = NULL;
    return GPOINTER_TO_INT(g_queue_pop_head(&actions));
}

void gp_standalone_toggle(void)
{
    gp_player_toggle(player);
}

void gp_standalone_fullscreen(void)
{
    if (gtk_window_is_fullscreen(window)) gtk_window_unfullscreen(window);
    else gtk_window_fullscreen(window);
}

void gp_standalone_close(void)
{
    gp_player_stop(player);
    gtk_window_destroy(window);
    g_queue_clear(&actions);
}
