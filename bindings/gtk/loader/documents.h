#pragma once
#include "../engines/module.h"

// Called only from the serial loader worker. Keep document dependencies
// off the common path and never attach an editor to a generated preview.
static gboolean document_preview(GpResult *r, const char *path, const char *ext,
                                 GCancellable *cancel) {
    const char *formats[] = {".md", ".markdown", ".csv", ".json", ".pdf", ".ttf",
                             ".otf", ".zip", ".tar", ".gz", ".tgz", NULL};
    const char *mimes[] = {"application/pdf", "application/zip", "application/x-tar",
                            "application/json", "font/otf", "font/ttf", NULL};
    if (!g_strv_contains(formats, ext) && !g_strv_contains(mimes, r->mime)) return FALSE;
    static gboolean (*preview)(const char *,const char *,GCancellable *,char **,GdkTexture **);
    static GObject *(*open_pdf)(const char *, GCancellable *, int *);
    static GdkTexture *(*render)(GObject *, int, GCancellable *);
    if (!preview) {
        void *lib = gp_module("formats.so");
        if (lib) {
            preview = dlsym(lib, "gp_format_preview");
            open_pdf = dlsym(lib, "gp_pdf_open");
            render = dlsym(lib, "gp_pdf_render");
        }
    }
    if (open_pdf && render && (!strcmp(ext, ".pdf") || !strcmp(r->mime, "application/pdf"))) {
        int pages;
        g_autoptr(GObject) doc = open_pdf(path, cancel, &pages);
        if (!doc) return FALSE;
        r->texture = render(doc, 0, cancel);
        if (!r->texture) return FALSE;
        r->pdf = g_steal_pointer(&doc);
        r->pages = pages;
        r->render_page = render;
        r->kind = 7;
        return TRUE;
    }
    if (!preview || !preview(path, r->mime, cancel, &r->text, &r->texture)) return FALSE;
    r->kind = r->texture ? 7 : 8;
    return TRUE;
}

static void extension_preview(GpResult *r, const char *path, GCancellable *cancel) {
    g_autofree char *dir = g_build_filename(g_get_user_config_dir(), "glimpse", "extensions", NULL);
    if (!g_file_test(dir, G_FILE_TEST_IS_DIR)) return;
    static char *(*preview)(const char *, const char *, GCancellable *);
    if (!preview) {
        void *lib = gp_module("extensions.so");
        if (lib) preview = dlsym(lib, "gp_extension_preview");
    }
    if (preview && (r->text = preview(path, r->mime, cancel))) r->kind = 9;
}
