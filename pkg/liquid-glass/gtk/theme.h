#pragma once
#include <gtk/gtk.h>

// Register once per display. Only opt-in buttons match these selectors.
static inline void lg_theme_install(GdkDisplay *display) {
    if (g_object_get_data(G_OBJECT(display), "lg-theme")) return;
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider,
        "button.lg-button {"
        "min-height: 36px;"
        "min-width: 36px;"
        "padding: 0;"
        "background: transparent;"
        "color: white;"
        "border: none;"
        "border-radius: 999px;"
        "box-shadow: none;"
        "text-shadow: none;"
        "-gtk-icon-shadow: none;"
        "}"
        ".lg-light button.lg-button, .lg-light button.lg-button image, .lg-light button.lg-button label {"
        "color:#221e22;text-shadow:none;-gtk-icon-shadow:none;}"
        ".lg-surface.lg-light {border-radius:999px;"
        "box-shadow:0 2px 9px rgba(32,23,26,.14),0 0 0 1px rgba(32,23,26,.09);}"
        ".lg-light button.lg-button:focus-visible {outline-color:#a41334;}"
        "button.lg-button:disabled { opacity: 0.4; }"
        "button.lg-button:focus-visible { outline: 2px solid #fff3ec; outline-offset: -2px; }"
        "button.lg-button > .lg-surface {"
        "border-radius: 999px;"
        "transition: box-shadow 150ms ease-out;"
        "}"
        "button.lg-button:hover > .lg-surface {"
        "box-shadow: 0 0 0 1px rgba(255,244,249,.14), 0 3px 8px rgba(0,0,0,.24);"
        "}"
        "button.lg-button.dismiss:hover > .lg-surface {"
        "box-shadow: 0 0 0 1px rgba(255,90,104,.85), 0 1px 9px rgba(226,25,55,.52);"
        "color: #ff5266;"
        "}");
    gtk_style_context_add_provider_for_display(display,GTK_STYLE_PROVIDER(provider),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_set_data_full(G_OBJECT(display),"lg-theme",provider,g_object_unref);
}
