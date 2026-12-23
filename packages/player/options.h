#pragma once
#include "../../pkg/liquid-glass/gtk/popover.h"

static void hide_panel(GtkWidget *bar, GParamSpec *prop, GpPlayer *p) {
    (void)prop;
    if (!gtk_widget_get_visible(bar)) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->menu), FALSE);
}
static void volume_label(GtkRange *range, GtkLabel *label) {
    char value[24];
    g_snprintf(value, sizeof value, "%.0f%%", gtk_range_get_value(range));
    gtk_label_set_text(label, value);
}
static GtkWidget *settings_panel(GpPlayer *p) {
    GtkWidget *home = lg_popover_new(&p->choices, p->root, p->area, p->menu);
    p->panel = p->choices.panel;
    g_signal_connect(p->controls, "notify::visible", G_CALLBACK(hide_panel), p);
    return home;
}
static void add_sound_row(GpPlayer *p, GtkWidget *options) {
    GtkWidget *title = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    gtk_widget_set_margin_start(title, 10);
    gtk_widget_set_margin_end(title, 10);
    gtk_widget_set_margin_top(title, 4);
    GtkWidget *text = gtk_label_new("Volume");
    gtk_widget_set_hexpand(text, TRUE);
    gtk_widget_set_halign(text, GTK_ALIGN_START);
    GtkWidget *level = gtk_label_new(NULL);
    gtk_widget_add_css_class(level, "gp-level");
    gtk_box_append(GTK_BOX(title), gtk_image_new_from_icon_name("audio-volume-high-symbolic"));
    gtk_box_append(GTK_BOX(title), text);
    gtk_box_append(GTK_BOX(title), level);
    g_signal_connect_object(p->volume, "value-changed", G_CALLBACK(volume_label), level, 0);
    volume_label(GTK_RANGE(p->volume), GTK_LABEL(level));
    gtk_box_append(GTK_BOX(options), title);
    gtk_box_append(GTK_BOX(options), p->volume);
}
