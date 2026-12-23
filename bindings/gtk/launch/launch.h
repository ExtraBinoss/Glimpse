#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

/* Call only on user action. The chooser takes its own copy of the URI. */
void gp_open_with(GtkWindow *parent, const char *uri, const char *mime, int use_default);

G_END_DECLS
