#pragma once
#include <gtk/gtk.h>

G_BEGIN_DECLS

/* Main thread only. The returned overlay owns its camera and GL resources.
 * Opening another local file cancels the previous import. Stop is idempotent. */
GtkWidget *gp_viewer_new(void);
void gp_viewer_open(GtkWidget *widget, const char *local_path);
void gp_viewer_stop(GtkWidget *widget);

G_END_DECLS
