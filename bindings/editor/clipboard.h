#pragma once

// Observe only ownership changes on the regular clipboard. Never read or
// retain clipboard bytes. A selection or an empty Copy does not set content.
static gboolean hide_copy(gpointer data) {
    GtkRevealer *toast = data;
    g_object_set_data(G_OBJECT(toast), "copy-timeout", NULL);
    gtk_revealer_set_reveal_child(toast, FALSE);
    return G_SOURCE_REMOVE;
}

static void cancel_copy(gpointer data) {
    g_source_remove(GPOINTER_TO_UINT(data));
}

static void clipboard_changed(GdkClipboard *clipboard, GtkWidget *toast) {
    GtkRoot *root = gtk_widget_get_root(toast);
    if (!GTK_IS_WINDOW(root) || !gtk_widget_get_mapped(GTK_WIDGET(root)) ||
        !gdk_clipboard_is_local(clipboard) || !gdk_clipboard_get_content(clipboard)) return;
    if (ed.attached && ed.window == GTK_WINDOW(root)) {
        notify_editor("Copied", NULL);
        return;
    }
    gtk_revealer_set_reveal_child(GTK_REVEALER(toast), TRUE);
    g_object_set_data_full(G_OBJECT(toast), "copy-timeout",
                           GUINT_TO_POINTER(g_timeout_add(1800, hide_copy, toast)), cancel_copy);
}

void ge_watch_copy(GtkOverlay *stage) {
    GtkWidget *toast = gtk_revealer_new();
    GtkWidget *glass = gtk_overlay_new();
    GtkWidget *label = gtk_label_new("Copied");
    gtk_widget_set_size_request(label, 112, 44);
    gtk_overlay_set_child(GTK_OVERLAY(glass), gtk_drawing_area_new());
    gtk_overlay_add_overlay(GTK_OVERLAY(glass), label);
    lg_surface_attach(glass, 0, FALSE, ge_paint, NULL);
    gtk_revealer_set_child(GTK_REVEALER(toast), glass);
    gtk_revealer_set_transition_type(GTK_REVEALER(toast), GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_revealer_set_transition_duration(GTK_REVEALER(toast), 150);
    gtk_widget_set_halign(toast, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(toast, GTK_ALIGN_START);
    gtk_widget_set_margin_top(toast, 78);
    gtk_widget_set_can_target(toast, FALSE);
    gtk_overlay_add_overlay(stage, toast);
    g_signal_connect_object(gtk_widget_get_clipboard(toast), "changed",
                            G_CALLBACK(clipboard_changed), toast, 0);
}
