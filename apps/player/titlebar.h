#pragma once

// Shared by the two standalone GTK hosts.
#include "../../pkg/liquid-glass/gtk/surface.h"

// Blood lends the callback only for the duration of the GTK event pump.
static LgShader active_shader;

static void paint_glass(unsigned char *dst, size_t len, const unsigned char *src,
                        size_t size, guint64 width, guint64 height, int red)
{
    if (active_shader) active_shader(dst, len, src, size, width, height, red);
}

static GtkWidget *title_button(const char *icon, const char *label)
{
    GtkWidget *button = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_tooltip_text(button, label);
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, label, -1);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    GtkWidget *area = lg_surface_attach(button, 36, FALSE, paint_glass, NULL);
    gtk_widget_add_css_class(area, "lg-nested");
    return button;
}

static void update_maximize(GtkWindow *window, GParamSpec *spec, GtkButton *button)
{
    (void)spec;
    gboolean full = gtk_window_is_maximized(window);
    GtkWidget *image = gtk_widget_get_last_child(gtk_button_get_child(button));
    gtk_image_set_from_icon_name(GTK_IMAGE(image), full ? "window-restore-symbolic" : "window-maximize-symbolic");
    const char *label = full ? "Restore" : "Maximize";
    gtk_widget_set_tooltip_text(GTK_WIDGET(button), label);
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, label, -1);
}

static GtkHeaderBar *title_bar(GtkWindow *window)
{
    GtkHeaderBar *bar = GTK_HEADER_BAR(gtk_header_bar_new());
    gtk_header_bar_set_show_title_buttons(bar, FALSE);
    gtk_widget_add_css_class(GTK_WIDGET(bar), "gp-standalone");
    g_autoptr(GtkCssProvider) css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        "headerbar.gp-standalone { background: #141414; color: #fff3ec; border: none;"
        " box-shadow: none; padding: 0 12px; min-height: 50px; }"
        "headerbar.gp-standalone button { min-width: 36px; min-height: 36px; padding: 0;"
        " background: transparent; color: white; border: none; border-radius: 999px;"
        " box-shadow: none; -gtk-icon-shadow: none; }"
        "headerbar.gp-standalone button:focus-visible { outline: 2px solid white; outline-offset: -2px; }");
    gtk_style_context_add_provider_for_display(gtk_widget_get_display(GTK_WIDGET(window)),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    GtkWidget *close = title_button("window-close-symbolic", "Close");
    GtkWidget *maximize = title_button("window-maximize-symbolic", "Maximize");
    GtkWidget *minimize = title_button("window-minimize-symbolic", "Minimize");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(close), "window.close");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(maximize), "window.toggle-maximized");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(minimize), "window.minimize");
    g_signal_connect_object(window, "notify::maximized", G_CALLBACK(update_maximize), maximize, 0);
    gtk_header_bar_pack_end(bar, close);
    gtk_header_bar_pack_end(bar, maximize);
    gtk_header_bar_pack_end(bar, minimize);
    return bar;
}
