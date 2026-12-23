#pragma once

#include <gio/gio.h>

/* Worker only. Returns plain UTF-8 owned by the caller, NULL for any failure. */
char *gp_extension_preview(const char *path, const char *mime, GCancellable *cancel);
