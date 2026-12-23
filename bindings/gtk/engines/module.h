#pragma once
#include <glib.h>
#include <dlfcn.h>

// Only fixed, first-party modules adjacent to the executable. GTK types and
// async callbacks can outlive a page, so successful loads stay resident.
static inline void *gp_module(const char *file) {
    g_autofree char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (!exe) return NULL;
    g_autofree char *dir = g_path_get_dirname(exe);
    g_autofree char *path = g_build_filename(dir, "engines", file, NULL);
    void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!handle && g_getenv("GLIMPSE_TRACE")) g_printerr("%s\n", dlerror());
    return handle;
}
