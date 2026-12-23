#pragma once
#include <gtk/gtk.h>

/* Worker only. Exactly one owned output on success, neither on failure. */
gboolean gp_format_preview(const char *path, const char *mime, GCancellable *cancel,
                           char **text, GdkTexture **texture);

/* Worker only. Both functions return a new reference. Serialize rendering
 * for each document, using indices in [0, pages). */
GObject *gp_pdf_open(const char *path, GCancellable *cancel, int *pages);
GdkTexture *gp_pdf_render(GObject *pdf, int index, GCancellable *cancel);
