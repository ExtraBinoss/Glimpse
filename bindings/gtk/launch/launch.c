#include "launch.h"

static gboolean is_glimpse(GAppInfo *app)
{
    const char *exe = g_app_info_get_executable(app);
    g_autofree char *base = exe ? g_path_get_basename(exe) : NULL;
    return !g_strcmp0(g_app_info_get_id(app), "io.github.glimpse.Preview.desktop") ||
           !g_strcmp0(base, "glimpse");
}

static void report_error(GtkWindow *parent, const char *detail)
{
    g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("Could not open file");
    gtk_alert_dialog_set_detail(alert, detail);
    gtk_alert_dialog_show(alert, parent);
}

static void launched(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GtkWindow) parent = data;
    g_autoptr(GError) error = NULL;
    if (!g_app_info_launch_uris_finish(G_APP_INFO(source), result, &error) &&
        gtk_widget_get_visible(GTK_WIDGET(parent)))
        report_error(parent, error->message);
}

static void launch(GtkWindow *parent, GAppInfo *app, const char *uri)
{
    GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(parent));
    g_autoptr(GdkAppLaunchContext) context = gdk_display_get_app_launch_context(display);
    extern gboolean gp_selected_renderer;
    if (gp_selected_renderer) g_app_launch_context_unsetenv(G_APP_LAUNCH_CONTEXT(context), "GSK_RENDERER");
    GList files = { .data = (char *)uri };
    g_app_info_launch_uris_async(app, &files, G_APP_LAUNCH_CONTEXT(context),
                                 NULL, launched, g_object_ref(parent));
}

static void activate(GtkListBox *list, GtkListBoxRow *row, gpointer data)
{
    (void)list;
    GtkWindow *dialog = data;
    launch(gtk_window_get_transient_for(dialog),
           g_object_get_data(G_OBJECT(row), "app"),
           g_object_get_data(G_OBJECT(dialog), "uri"));
    gtk_window_destroy(dialog);
}

static gint by_name(gconstpointer a, gconstpointer b)
{
    return g_utf8_collate(g_app_info_get_display_name((GAppInfo *)a),
                          g_app_info_get_display_name((GAppInfo *)b));
}

static void add_app(GtkListBox *list, GAppInfo *app)
{
    GtkWidget *row = gtk_list_box_row_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GIcon *icon = g_app_info_get_icon(app);
    GtkWidget *image = icon ? gtk_image_new_from_gicon(icon) :
        gtk_image_new_from_icon_name("application-x-executable-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(image), 32);
    gtk_box_append(GTK_BOX(box), image);
    GtkWidget *label = gtk_label_new(g_app_info_get_display_name(app));
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(box), label);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
    g_object_set_data_full(G_OBJECT(row), "app", g_object_ref(app), g_object_unref);
    gtk_list_box_append(list, row);
}

void gp_open_with(GtkWindow *parent, const char *uri, const char *mime, int use_default)
{
    g_return_if_fail(GTK_IS_WINDOW(parent) && uri && *uri);
    const char *type = mime && *mime ? mime : "application/octet-stream";
    g_autoptr(GFile) file = g_file_new_for_uri(uri);
    gboolean remote = !g_file_is_native(file);
    if (use_default) {
        g_autoptr(GAppInfo) app = g_app_info_get_default_for_type(type, remote);
        if (app && !is_glimpse(app)) {
            launch(parent, app, uri);
            return;
        }
    }

    /* Keep MIME handlers first. Unknown formats still get a choice. */
    g_autoptr(GtkListBox) list = g_object_ref_sink(GTK_LIST_BOX(gtk_list_box_new()));
    gtk_list_box_set_selection_mode(list, GTK_SELECTION_NONE);
    GList *preferred = g_app_info_get_all_for_type(type);
    GList *others = g_list_sort(g_app_info_get_all(), by_name);
    g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
    GList *apps = g_list_concat(preferred, others);
    gboolean associated = TRUE;
    for (GList *item = apps; item; item = item->next) {
        GAppInfo *app = item->data;
        const char *id = g_app_info_get_id(app);
        /* File-only desktop entries can be hidden from the app grid. */
        if (item == others) associated = FALSE;
        if (is_glimpse(app) || (!associated && !g_app_info_should_show(app)) ||
            !(g_app_info_supports_uris(app) || (!remote && g_app_info_supports_files(app))) ||
            (id && !g_hash_table_add(seen, (gpointer)id)))
            continue;
        add_app(list, app);
    }
    g_list_free_full(apps, g_object_unref);
    if (!gtk_list_box_get_row_at_index(list, 0)) {
        report_error(parent, "No other apps available.");
        return;
    }

    GtkWindow *dialog = GTK_WINDOW(gtk_window_new());
    gtk_window_set_title(dialog, "Open with");
    gtk_window_set_transient_for(dialog, parent);
    gtk_window_set_destroy_with_parent(dialog, TRUE);
    gtk_window_set_modal(dialog, TRUE);
    gtk_window_set_default_size(dialog, 380, 420);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(list));
    gtk_window_set_child(dialog, scroll);
    g_object_set_data_full(G_OBJECT(dialog), "uri", g_strdup(uri), g_free);
    g_signal_connect(list, "row-activated", G_CALLBACK(activate), dialog);
    gtk_window_present(dialog);
}
