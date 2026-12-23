#include "host.h"
#include "../metadata/panel.h"
#include <locale.h>
#include "../../editor/editor.h"
#include "../launch/launch.h"
#include "../../../integrations/nautilus/nautilus.h"

// Embed the GTK layout and theme from the current source tree.
static const char ui[] = {
#embed "../../../packages/design/window.ui"
, 0 };
static const char css[] = {
#embed "../../../packages/design/theme.css"
, 0 };

GtkWindow *window;
gboolean gp_selected_renderer;
GtkBuilder *builder;
static GQueue actions = G_QUEUE_INIT;
static char *requested;
static GpResult *current;
static guint64 expected;
static gboolean service;
static char position[64];
static GtkTextBuffer *buffer;
static gboolean editor_ready;
static guint loading_timeout;

static gboolean show_loading(gpointer unused) {
    loading_timeout = 0;
    gtk_spinner_start(GTK_SPINNER(W("spinner")));
    gtk_widget_set_visible(W("subtitle_label"), FALSE);
    gtk_label_set_text(GTK_LABEL(W("title_label")), "Loading…");
    return G_SOURCE_REMOVE;
}

void gp_emit(enum Action action) {
    g_queue_push_tail(&actions, GINT_TO_POINTER(action));
}
void gp_request_close(void) { gp_emit(CLOSE); }
void gp_show_uri(const char *uri) {
    g_set_str(&requested, uri);
    gp_emit(SHOW);
}
void gp_loaded(GpResult *result) {
    if (result->id != expected) { gp_result_free(result); return; }
    current = result;
    gp_emit(READY);
}
int gp_next(GpShader shader, int (*token)(const unsigned char *, size_t)) {
    gp_shader = shader;
    ge_token = token;
    int action;
    do {
        while (g_queue_is_empty(&actions)) g_main_context_iteration(NULL, TRUE);
        action = GPOINTER_TO_INT(g_queue_pop_head(&actions));
    } while ((action == CLOSE || (action >= SHOW && action <= DOWN)) && !ge_guard());
    ge_token = NULL;
    gp_shader = NULL;
    return action;
}
size_t gp_field(int key, unsigned char *out, size_t capacity) {
    const char *s = key == 3 ? requested : key == 0 ? current->uri :
                    key == 1 ? current->name : current->mime;
    size_t n = s ? strlen(s) : 0;
    if (n > capacity) return n;
    if (n) memcpy(out, s, n);
    return n;
}
gint64 gp_size(void) { return current->size; }
int gp_kind(void) { return current->kind; }
guint64 gp_generation(void) { return current ? current->id : 0; }

int gp_init(int bus, int interactive) {
#ifdef GLIMPSE_STANDALONE
    if (bus) return 0;
#endif
    g_set_prgname("io.github.glimpse.Preview");
    g_set_application_name("Glimpse");
    // Avoid a GL-to-CPU readback on every frame of a movie or an orbit.
    // The Nautilus shell can switch from text to 3D without recreating a window.
    if (!g_getenv("GSK_RENDERER")) {
        g_setenv("GSK_RENDERER", bus || interactive ? "vulkan" : "cairo", FALSE);
        gp_selected_renderer = TRUE;
    }
    if (!gtk_init_check()) return 0;
    setlocale(LC_MESSAGES, "C");
    setlocale(LC_NUMERIC, "C");
    GtkCssProvider *style = gtk_css_provider_new();
    gtk_css_provider_load_from_string(style, css);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(style), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(style);
    builder = gtk_builder_new_from_string(ui, -1);
    window = GTK_WINDOW(W("window"));
    buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(W("text_view")));
    gtk_text_buffer_set_enable_undo(buffer, FALSE);
    service = bus;
    g_object_set_data(G_OBJECT(window), "bus", GINT_TO_POINTER(bus));
    gp_glass_init();
    gp_info_init();
    ge_watch_copy(GTK_OVERLAY(W("viewport")));
    gp_bind_input();
    gp_canvas_init();
    if (bus) gp_bus_start(window, gp_prepare_media);
    return 1;
}

void gp_begin(const unsigned char *bytes, size_t len, guint64 id, guint64 index, guint64 count) {
    g_autofree char *path = g_strndup((const char *)bytes, len);
    gp_info_file(NULL);
    expected = id;
    gp_load(path, id);
    gp_stop_page();
    gtk_widget_set_visible(W("controls"), TRUE);
    gtk_widget_set_visible(W("zoom_controls"), TRUE);
    g_clear_pointer(&current, gp_result_free);
    gp_canvas_set(NULL);
    if (editor_ready) ge_reset();
    gtk_text_buffer_set_text(buffer, "", 0);
    gtk_stack_set_visible_child_name(GTK_STACK(W("stack")), "loading");
    g_clear_handle_id(&loading_timeout, g_source_remove);
    loading_timeout = g_timeout_add(90, show_loading, NULL);
    gtk_widget_set_sensitive(W("open_button"), FALSE);
    gtk_widget_set_sensitive(W("prev_button"), count != 1);
    gtk_widget_set_sensitive(W("next_button"), count != 1);
    position[0] = 0;
    if (count > 1) g_snprintf(position, sizeof position, "  ·  %lu / %lu", index + 1, count);
    gtk_label_set_text(GTK_LABEL(W("title_label")), "");
    gtk_label_set_text(GTK_LABEL(W("subtitle_label")), "");
    gboolean opening = !gtk_widget_get_visible(GTK_WIDGET(window));
    if (service || opening) gtk_window_present(window);
    if (opening) {
        // GTK may select a title button on map, or restore it on reuse.
        // Start without a focused action. Tab resumes normal GTK traversal.
        gtk_window_set_focus(window, NULL);
        gtk_window_set_focus_visible(window, FALSE);
    }
}

static void painted(GdkFrameClock *clock, gpointer data) {
    g_signal_handlers_disconnect_by_func(clock, painted, data);
    if (current && current->id == (guint64)(uintptr_t)data)
        g_printerr("frame %lu %s %ld\n", current->id,
            gtk_stack_get_visible_child_name(GTK_STACK(W("stack"))), g_get_monotonic_time());
}

void gp_display(const unsigned char *bytes, size_t len) {
    const char *page = "fallback";
    g_autofree char *surface = g_strndup((const char *)bytes, len);
    g_autofree char *size = current->size < 0 ? g_strdup("Unknown size") : g_format_size(current->size);
    g_autofree char *info = g_strdup_printf("%s  ·  %s", current->mime, size);
    g_autofree char *subtitle = g_strconcat(current->partial && current->text ? "Partial preview  ·  " : "", info, position, NULL);
    g_autofree char *caption = g_strconcat(current->name, " — Glimpse", NULL);
    gtk_window_set_title(window, caption);
    gtk_label_set_text(GTK_LABEL(W("title_label")), current->name);
    gtk_label_set_text(GTK_LABEL(W("subtitle_label")), subtitle);
    gtk_widget_set_visible(W("subtitle_label"), TRUE);
    gtk_widget_set_sensitive(W("open_button"), TRUE);
    g_clear_handle_id(&loading_timeout, g_source_remove);
    gtk_spinner_stop(GTK_SPINNER(W("spinner")));
    if (len == 5 && !memcmp(bytes, "image", 5) && current->texture) {
        gp_canvas_set(current->texture);
        gp_canvas_pdf(current);
        g_clear_object(&current->texture);
        page = "image";
    } else if (len == 4 && !memcmp(bytes, "text", 4) && current->text) {
        gtk_text_buffer_set_text(buffer, current->text, -1);
        if (current->kind == 1 && !current->partial) {
            if (!editor_ready) {
                ge_init(window, GTK_TEXT_VIEW(W("text_view")), FALSE);
                editor_ready = TRUE;
            }
            ge_attach(current->uri, FALSE);
        }
        g_clear_pointer(&current->text, g_free);
        GtkTextIter start;
        gtk_text_buffer_get_start_iter(buffer, &start);
        gtk_text_buffer_place_cursor(buffer, &start);
        gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(W("text_scroll"))), 0);
        page = "text";
    } else if (!(page = gp_open_page(current->uri, surface))) {
        page = "fallback";
        gtk_label_set_text(GTK_LABEL(W("fallback_name")), current->name);
        gtk_label_set_text(GTK_LABEL(W("fallback_meta")), info);
        gtk_label_set_text(GTK_LABEL(W("fallback_detail")),
            current->error ? current->error : "No preview available for this format.");
    }
    gtk_stack_set_visible_child_name(GTK_STACK(W("stack")), page);
    gp_info_file(current);
    if (g_getenv("GLIMPSE_TRACE")) {
        GdkFrameClock *clock = gtk_widget_get_frame_clock(GTK_WIDGET(window));
        if (clock) g_signal_connect(clock, "after-paint", G_CALLBACK(painted), (gpointer)(uintptr_t)current->id);
    }
}
void gp_launch(int default_app) {
    if (current) gp_open_with(window, current->uri, current->mime, default_app);
}
void gp_fullscreen(void) {
    if (gtk_window_is_fullscreen(window)) gtk_window_unfullscreen(window);
    else gtk_window_fullscreen(window);
}
// Keep only the reusable GTK shell between Nautilus previews.
int gp_idle(void) {
    if (!service || !gp_bus_idle()) return 0;
    gp_info_reset();
    expected = 0;
    gp_stop_page();
    gp_cancel();
    gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
    gtk_window_unfullscreen(window);
    g_clear_handle_id(&loading_timeout, g_source_remove);
    gtk_spinner_stop(GTK_SPINNER(W("spinner")));
    gp_canvas_set(NULL);
    g_clear_pointer(&current, gp_result_free);
    g_clear_pointer(&requested, g_free);
    if (editor_ready) ge_reset();
    gtk_text_buffer_set_text(buffer, "", 0);
    gtk_window_set_title(window, "Glimpse");
    const char *labels[] = {"title_label", "subtitle_label", "fallback_name",
                            "fallback_meta", "fallback_detail"};
    for (size_t i = 0; i < G_N_ELEMENTS(labels); ++i)
        gtk_label_set_text(GTK_LABEL(W(labels[i])), "");
    gtk_stack_set_visible_child_name(GTK_STACK(W("stack")), "loading");
    return 1;
}
void gp_shutdown(void) {
    gp_info_reset();
    expected = 0;
    gp_stop_page();
    gp_cancel();
    g_clear_handle_id(&loading_timeout, g_source_remove);
    if (service) gp_bus_stop();
    gp_canvas_set(NULL);
    g_clear_pointer(&current, gp_result_free);
    g_clear_pointer(&requested, g_free);
    if (editor_ready) ge_shutdown();
    gtk_window_destroy(window);
    g_clear_object(&builder);
    g_queue_clear(&actions);
}
