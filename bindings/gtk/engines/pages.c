#include "../window/host.h"
#include "module.h"

typedef struct {
    GtkWidget *widget;
    void (*stop)(GtkWidget *);
    void (*toggle)(GtkWidget *);
    void (*media)(GtkWidget *, const char *, gboolean);
    void (*model)(GtkWidget *, const char *);
} Page;

static Page player, viewer, *active;
static GOnce player_lib = G_ONCE_INIT;

static gpointer load_player(gpointer unused) {
    return gp_module("player.so");
}
static gpointer prepare_player(gpointer unused) {
    g_once(&player_lib, load_player, NULL);
    return NULL;
}

// Only the Nautilus service with Files running reaches this hook. Resolve the
// native libraries off the GTK thread. No file descriptor or decoder is opened.
void gp_prepare_media(void) {
    if (g_getenv("GLIMPSE_LAZY_MEDIA")) return;
    gdk_display_prepare_gl(gdk_display_get_default(), NULL);
    GThread *worker = g_thread_new("glimpse-media", prepare_player, NULL);
    g_thread_unref(worker);
}
void gp_stop_page(void) {
    if (active) active->stop(active->widget);
    active = NULL;
}
void gp_toggle_playback(void) {
    if (active && active->toggle) active->toggle(active->widget);
}
const char *gp_open_page(const char *uri, const char *surface) {
    gboolean model = !strcmp(surface, "model3d");
    gboolean audio = !strcmp(surface, "audio");
    if (!model && !audio && strcmp(surface, "video")) return NULL;
    g_autofree char *path = g_filename_from_uri(uri, NULL, NULL);
    if (!path) return NULL;
    Page *page = model ? &viewer : &player;
    const char *name = model ? "model3d" : "player";
    GtkStack *stack = GTK_STACK(W("stack"));
    if (!page->widget) {
        void *lib = model ? gp_module("viewer3d.so") : g_once(&player_lib, load_player, NULL);
        if (!lib && !model) lib = gp_module("player.so");
        if (!lib) return NULL;
        GtkWidget *(*create)(void) = dlsym(lib, model ? "gp_viewer_new" : "gp_player_new");
        page->stop = dlsym(lib, model ? "gp_viewer_stop" : "gp_player_stop");
        if (model) page->model = dlsym(lib, "gp_viewer_open");
        else {
            page->media = dlsym(lib, "gp_player_open");
            page->toggle = dlsym(lib, "gp_player_toggle");
        }
        if (!create || !page->stop || (!page->model && !page->media)) return NULL;
        page->widget = create();
        if (!page->widget) return NULL;
        gtk_stack_add_named(stack, page->widget, name);
    }
    active = page;
    gtk_stack_set_visible_child_name(stack, name);
    if (model) {
        gtk_widget_grab_focus(gtk_overlay_get_child(GTK_OVERLAY(page->widget)));
        page->model(page->widget, path);
    }
    else page->media(page->widget, path, audio);
    return name;
}

void gp_refresh_page(void) {
    if (!active) return;
    GtkWidget *area = gtk_overlay_get_child(GTK_OVERLAY(active->widget));
    if (GTK_IS_GL_AREA(area) && gtk_widget_get_mapped(area))
        gtk_gl_area_queue_render(GTK_GL_AREA(area));
}
