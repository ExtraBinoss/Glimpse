#include "nautilus.h"
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/wayland/gdkwayland.h>
#endif

#define NAME "org.gnome.NautilusPreviewer"
#define IFACE NAME "2"
#define PATH_PREVIEW "/org/gnome/NautilusPreviewer"

/* Nautilus 50.4 consumes uint32, despite the uint16 in Sushi 50's XML. */
static const char xml[] =
    "<node><interface name='" IFACE "'>"
    "<method name='ShowFile'>"
    "<arg type='s' name='uri' direction='in'/>"
    "<arg type='s' name='windowHandle' direction='in'/>"
    "<arg type='b' name='closeIfAlreadyShown' direction='in'/>"
    "<arg type='s' name='activationToken' direction='in'/>"
    "</method><method name='Close'/>"
    "<property name='ParentHandle' type='s' access='read'/>"
    "<property name='Visible' type='b' access='read'/>"
    "<signal name='SelectionEvent'><arg type='u' name='direction'/></signal>"
    "</interface></node>";

static GtkWindow *preview;
static GDBusConnection *bus;
static guint owner, registration, idle_timer, files_watch;
static gboolean files_running, retiring;
static void (*prepare_shell)(void);
static GFileMonitor *service_monitor, *binary_monitor;
static GFile *current;
static char *parent_handle;

static void notify_state(void)
{
    GVariantBuilder changed;
    g_variant_builder_init(&changed, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&changed, "{sv}", "Visible", g_variant_new_boolean(current != NULL));
    g_variant_builder_add(&changed, "{sv}", "ParentHandle",
                          g_variant_new_string(parent_handle ? parent_handle : ""));
    g_dbus_connection_emit_signal(bus, NULL, PATH_PREVIEW, "org.freedesktop.DBus.Properties",
                                  "PropertiesChanged",
                                  g_variant_new("(sa{sv}as)", IFACE, &changed, NULL), NULL);
}

static GVariant *get_property(GDBusConnection *connection G_GNUC_UNUSED,
                              const char *sender G_GNUC_UNUSED, const char *path G_GNUC_UNUSED,
                              const char *interface G_GNUC_UNUSED, const char *property,
                              GError **error G_GNUC_UNUSED, gpointer data G_GNUC_UNUSED)
{
    if (g_str_equal(property, "Visible"))
        return g_variant_new_boolean(current != NULL);
    return g_variant_new_string(parent_handle ? parent_handle : "");
}

static void handle_call(GDBusConnection *connection G_GNUC_UNUSED,
                        const char *sender G_GNUC_UNUSED, const char *path G_GNUC_UNUSED,
                        const char *interface G_GNUC_UNUSED, const char *method,
                        GVariant *parameters, GDBusMethodInvocation *invocation,
                        gpointer data G_GNUC_UNUSED)
{
    if (g_str_equal(method, "Close")) {
        g_dbus_method_invocation_return_value(invocation, NULL);
        gp_request_close();
        return;
    }

    const char *uri, *handle, *token;
    gboolean toggle;
    g_variant_get(parameters, "(&s&sb&s)", &uri, &handle, &toggle, &token);
    g_autoptr(GVariant) keep = g_variant_ref(parameters);
    g_dbus_method_invocation_return_value(invocation, NULL);
    g_autoptr(GFile) file = g_file_new_for_uri(uri);
    if (toggle && current && g_file_equal(current, file)) {
        gp_request_close();
        return;
    }

    g_clear_handle_id(&idle_timer, g_source_remove);
    g_set_object(&current, file);
    if (*token)
        gtk_window_set_startup_id(preview, token);
    if (g_set_str(&parent_handle, handle)) {
#ifdef GDK_WINDOWING_WAYLAND
        if (g_str_has_prefix(handle, "wayland:") && handle[8]) {
            gtk_widget_realize(GTK_WIDGET(preview));
            GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(preview));
            if (GDK_IS_WAYLAND_TOPLEVEL(surface))
                gdk_wayland_toplevel_set_transient_for_exported(GDK_TOPLEVEL(surface), handle + 8);
        }
#endif
    }
    gp_show_uri(uri);
    notify_state();
}

static void register_preview(GDBusConnection *connection, const char *name G_GNUC_UNUSED,
                             gpointer data G_GNUC_UNUSED)
{
    static const GDBusInterfaceVTable handlers = {
        .method_call = handle_call, .get_property = get_property
    };
    g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(xml, NULL);
    g_autoptr(GError) error = NULL;
    bus = g_object_ref(connection);
    registration = g_dbus_connection_register_object(bus, PATH_PREVIEW, node->interfaces[0],
                                                       &handlers, NULL, NULL, &error);
    if (!registration) {
        g_warning("Cannot register previewer: %s", error->message);
        gp_request_close();
    }
}

static void name_lost(GDBusConnection *connection, const char *name, gpointer data G_GNUC_UNUSED)
{
    g_warning("%s: %s", name, connection ? "name unavailable (Sushi?)" : "session bus unavailable");
    gp_request_close();
}

/* Nautilus pings the service on startup, possibly without opening a file. */
static gboolean expire_idle(gpointer data G_GNUC_UNUSED)
{
    idle_timer = 0;
    gp_request_close();
    return G_SOURCE_REMOVE;
}

// Nautilus probes us when its first window is created. Prepare the hidden
// surface once, without mapping it, reading files or starting playback.
static void files_started(GDBusConnection *connection G_GNUC_UNUSED,
                          const char *name G_GNUC_UNUSED, const char *unique G_GNUC_UNUSED,
                          gpointer data G_GNUC_UNUSED)
{
    files_running = TRUE;
    g_clear_handle_id(&idle_timer, g_source_remove);
    if (!current) {
        gtk_widget_realize(GTK_WIDGET(preview));
        if (prepare_shell) prepare_shell();
        prepare_shell = NULL;
    }
}

static void files_stopped(GDBusConnection *connection G_GNUC_UNUSED,
                          const char *name G_GNUC_UNUSED, gpointer data G_GNUC_UNUSED)
{
    files_running = FALSE;
    if (!current && !idle_timer) idle_timer = g_timeout_add_seconds(30, expire_idle, NULL);
}

// Release the name on upgrade or opt-out, without closing an active preview.
static void changed_installation(GFileMonitor *monitor G_GNUC_UNUSED,
                                 GFile *file G_GNUC_UNUSED, GFile *other G_GNUC_UNUSED,
                                 GFileMonitorEvent event, gpointer data G_GNUC_UNUSED)
{
    if (event != G_FILE_MONITOR_EVENT_DELETED && event != G_FILE_MONITOR_EVENT_CREATED &&
        event != G_FILE_MONITOR_EVENT_MOVED_OUT && event != G_FILE_MONITOR_EVENT_RENAMED)
        return;
    if (retiring) return;
    retiring = TRUE;
    if (!current) gp_request_close();
}

static GFileMonitor *watch_file(const char *path)
{
    if (!path) return NULL;
    g_autoptr(GFile) file = g_file_new_for_path(path);
    GFileMonitor *monitor = g_file_monitor_file(file, G_FILE_MONITOR_NONE, NULL, NULL);
    if (monitor) g_signal_connect(monitor, "changed", G_CALLBACK(changed_installation), NULL);
    return monitor;
}

void gp_bus_start(GtkWindow *window, void (*prepare)(void))
{
    preview = window;
    prepare_shell = prepare;
    g_autofree char *exe = g_file_read_link("/proc/self/exe", NULL);
    g_autofree char *unit = g_build_filename(g_get_user_data_dir(), "dbus-1", "services", NAME ".service", NULL);
    binary_monitor = watch_file(exe);
    service_monitor = watch_file(unit);
    files_watch = g_bus_watch_name(G_BUS_TYPE_SESSION, "org.gnome.Nautilus",
        G_BUS_NAME_WATCHER_FLAGS_NONE, files_started, files_stopped, NULL, NULL);
    owner = g_bus_own_name(G_BUS_TYPE_SESSION, NAME, G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
                           register_preview, NULL, name_lost, NULL, NULL);
    idle_timer = g_timeout_add_seconds(12, expire_idle, NULL);
}

int gp_bus_selection(int delta)
{
    if (!current)
        return 0;
    GtkDirectionType direction;
    switch (delta) {
    case -1: direction = GTK_DIR_LEFT; break;
    case  1: direction = GTK_DIR_RIGHT; break;
    case -2: direction = GTK_DIR_UP; break;
    case  2: direction = GTK_DIR_DOWN; break;
    default: return 0;
    }
    g_dbus_connection_emit_signal(bus, NULL, PATH_PREVIEW, IFACE, "SelectionEvent",
                                  g_variant_new("(u)", (guint)direction), NULL);
    return 1;
}

int gp_bus_idle(void)
{
    if (retiring || !current || !bus || g_dbus_connection_is_closed(bus))
        return 0;
    g_clear_object(&current);
    g_clear_pointer(&parent_handle, g_free);
    notify_state();
    g_clear_handle_id(&idle_timer, g_source_remove);
    if (!files_running) idle_timer = g_timeout_add_seconds(30, expire_idle, NULL);
    return 1;
}

void gp_bus_stop(void)
{
    g_clear_handle_id(&idle_timer, g_source_remove);
    g_clear_pointer(&parent_handle, g_free);
    if (current) {
        g_clear_object(&current);
        notify_state();
    }
    if (registration) {
        g_dbus_connection_unregister_object(bus, registration);
        registration = 0;
    }
    if (bus)
        g_dbus_connection_flush_sync(bus, NULL, NULL);
    g_clear_object(&service_monitor);
    g_clear_object(&binary_monitor);
    g_clear_handle_id(&files_watch, g_bus_unwatch_name);
    g_clear_handle_id(&owner, g_bus_unown_name);
    g_clear_object(&bus);
    preview = NULL;
}
