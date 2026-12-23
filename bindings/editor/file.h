#pragma once
#include "editor.h"
#define GE_MAX_BYTES (1024u * 1024u)
#define GE_BOM "\xef\xbb\xbf"

// A NULL baseline requires an unused destination. Never follow a final symlink.
gboolean ge_write(const char *path, const char *baseline, const char *bytes, GError **error);
