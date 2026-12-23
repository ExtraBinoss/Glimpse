#pragma once
#include <gtk/gtk.h>

// One editor per host. The token callback is borrowed only during GTK dispatch.
extern int (*ge_token)(const unsigned char *, size_t);
void ge_watch_copy(GtkOverlay *stage);
void ge_init(GtkWindow *window, GtkTextView *view, gboolean standalone);
// Consumes the buffer returned by ge_read on opening a standalone document.
void ge_open_document(const char *path, char *raw);
void ge_attach(const char *uri, gboolean partial);
void ge_reset(void);
void ge_shutdown(void);
gboolean ge_guard(void);
int ge_key(guint symbol, GdkModifierType state);
char *ge_read(const char *path, GError **error);
