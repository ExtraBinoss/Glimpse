#pragma once

#include <gtk/gtk.h>

/* Call on the GTK thread only, for a single --nautilus window. */
void gp_bus_start(GtkWindow *window, void (*prepare)(void));
int gp_bus_selection(int delta); /* left/right = -1/+1, up/down = -2/+2 */
int gp_bus_idle(void);
void gp_bus_stop(void);

/* Provided by the host. URI is borrowed for the duration of the call. */
void gp_show_uri(const char *uri);
void gp_request_close(void);
