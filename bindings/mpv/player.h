#pragma once
#include <gtk/gtk.h>

G_BEGIN_DECLS
// All calls belong to the GTK main thread. The widget owns its session.
GtkWidget *gp_player_new(void);
void gp_player_open(GtkWidget *widget, const char *local_path, gboolean audio);
void gp_player_stop(GtkWidget *widget);
void gp_player_toggle(GtkWidget *widget);
G_END_DECLS
