#include <locale.h>
#include "../../bindings/editor/editor.h"

#include "../../pkg/liquid-glass/gtk/surface.h"

extern LgShader ge_shader;
static const char css[] = {
#embed "../../packages/design/theme.css"
, 0 };

static GtkWindow *window;
static gboolean closing;

static gboolean close_requested(GtkWindow *self, gpointer data)
{
    (void)self;
    (void)data;
    if (ge_guard())
        closing = TRUE;
    return TRUE;
}

static gboolean key(GtkEventControllerKey *keys, guint symbol, guint code,
                    GdkModifierType state, gpointer data)
{
    (void)keys;
    (void)code;
    (void)data;
    int handled = ge_key(symbol, state);
    if (handled >= 0)
        return handled;
    if ((state & GDK_CONTROL_MASK) && symbol == GDK_KEY_w) {
        gtk_window_close(window);
        return TRUE;
    }
    return FALSE;
}

typedef int (*Token)(const unsigned char *, size_t);

int ge_window_open(const unsigned char *bytes, size_t length, Token token, LgShader shader)
{
    g_autofree char *arg = g_strndup((const char *)bytes, length);
    if (g_uri_peek_scheme(arg)) {
        g_printerr("Glimpse · provide a local path.\n");
        return 0;
    }
    g_autofree char *path = g_canonicalize_filename(arg, NULL);
    g_autoptr(GError) error = NULL;
    g_autofree char *text = ge_read(path, &error);
    if (!text) {
        g_printerr("Glimpse · %s\n", error ? error->message : "Could not read file.");
        return 0;
    }
    g_set_prgname("io.github.glimpse.Editor");
    g_set_application_name("Glimpse · Editor");
    // A standalone text window needs no GPU media surfaces. Avoid compiling
    // Vulkan pipelines on the first frame and on the first edit.
    g_setenv("GSK_RENDERER", "cairo", FALSE);
    if (!gtk_init_check()) {
        g_printerr("Glimpse · could not start GTK.\n");
        return 0;
    }
    setlocale(LC_MESSAGES, "C");
    g_autoptr(GtkCssProvider) provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    window = GTK_WINDOW(gtk_window_new());
    gtk_widget_add_css_class(GTK_WIDGET(window), "glimpse");
    gtk_window_set_default_size(window, 920, 680);
    g_autofree char *title = g_filename_display_basename(path);
    gtk_window_set_title(window, title);
    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkTextView *view = GTK_TEXT_VIEW(gtk_text_view_new());
    gtk_text_view_set_monospace(view, TRUE);
    gtk_text_view_set_top_margin(view, 16);
    gtk_text_view_set_bottom_margin(view, 84);
    gtk_text_view_set_left_margin(view, 14);
    gtk_text_view_set_right_margin(view, 14);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(view));
    GtkWidget *stage = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(stage), scroll);
    gtk_window_set_child(window, stage);

    ge_shader = shader;
    ge_token = token;
    ge_init(window, view, TRUE);
    ge_watch_copy(GTK_OVERLAY(stage));
    ge_open_document(path, g_steal_pointer(&text));
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(key), NULL);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    g_signal_connect(window, "close-request", G_CALLBACK(close_requested), NULL);
    gtk_window_present(window);
    gtk_widget_grab_focus(GTK_WIDGET(view));
    if (g_getenv("GLIMPSE_TRACE"))
        g_printerr("editor ready\n");
    ge_token = NULL;
    ge_shader = NULL;
    return 1;
}

void ge_window_dispatch(Token token, LgShader shader)
{
    ge_shader = shader;
    ge_token = token;
    while (!closing)
        g_main_context_iteration(NULL, TRUE);
    ge_token = NULL;
    ge_shader = NULL;
}

void ge_window_close(void)
{
    ge_shutdown();
    gtk_window_destroy(window);
}
