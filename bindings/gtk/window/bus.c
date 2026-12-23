#ifndef GLIMPSE_STANDALONE
#include "../../../integrations/nautilus/nautilus.c"
#else
#include <gtk/gtk.h>
void gp_bus_start(GtkWindow *window, void (*prepare)(void)) {}
int gp_bus_selection(int delta) { return 0; }
int gp_bus_idle(void) { return 0; }
void gp_bus_stop(void) {}
#endif
