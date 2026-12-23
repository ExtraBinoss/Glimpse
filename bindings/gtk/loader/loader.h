#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef struct {
    guint64 id;
    char *uri, *name, *mime, *error, *text;
    gint64 size;   /* -1 if unavailable */
    int kind;      /* 0 fallback, 1 UTF-8, 2 PNG, 3 JPEG, 4 video, 5 audio, 6 model, 7 rendered page, 8 formatted text, 9 extension */
    gboolean partial; /* bounded UTF-8 prefix */
    GdkTexture *texture;
    /* PDF only. Hold a strong reference for each pending worker and serialize
     * access to a document. Page indices start at zero. */
    GObject *pdf;
    int pages;
    GdkTexture *(*render_page)(GObject *pdf, int index, GCancellable *cancel);
} GpResult;

/* Call on the GTK main thread. Loading replaces any previous request. */
void gp_load(const char *uri_or_path, guint64 id);
void gp_cancel(void);

/* Provided by the host. Takes ownership, including on failure. */
void gp_loaded(GpResult *result);
void gp_result_free(GpResult *result);

G_END_DECLS
