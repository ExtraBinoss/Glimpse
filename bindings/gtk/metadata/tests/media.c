#define _GNU_SOURCE
#include <gio/gio.h>
#include <cairo-pdf.h>

typedef struct {
    GCancellable *cancel;
    GString *text;
} Meta;

static void meta_add(Meta *m, const char *group, const char *key, const char *value) {
    g_string_append_printf(m->text, "%s / %s = %s\n", group, key, value);
}

#include "../media.h"

int main(void) {
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    g_autoptr(GString) text = g_string_new(NULL);
    Meta m = {cancel, text};
    meta_media("film.mp4", "video/mp4", &m);
    g_print("%s", text->str);
    g_assert_nonnull(strstr(text->str, "Video · 1 / Width = 480 px"));
    g_assert_nonnull(strstr(text->str, "Audio · 2 / Sample rate = 44100 Hz"));
    g_string_truncate(text, 0);
    meta_media("track.flac", "audio/flac", &m);
    g_print("%s", text->str);
    g_assert_nonnull(strstr(text->str, "Media / Artist = Café"));
    g_string_truncate(text, 0);
    cairo_surface_t *pdf = cairo_pdf_surface_create("test.pdf", 612, 792);
    cairo_pdf_surface_set_metadata(pdf, CAIRO_PDF_METADATA_TITLE, "Résumé");
    cairo_surface_show_page(pdf);
    cairo_surface_show_page(pdf);
    cairo_surface_destroy(pdf);
    meta_media("test.pdf", "application/pdf", &m);
    g_print("%s", text->str);
    g_assert_nonnull(strstr(text->str, "PDF / Pages = 2"));
    g_assert_nonnull(strstr(text->str, "PDF / Title = Résumé"));
    g_string_truncate(text, 0);
    g_file_set_contents("bad.mp4", "#EXTM3U\nhttps://invalid.invalid/media.mp4\n", -1, NULL);
    meta_media("bad.mp4", "video/mp4", &m);
    meta_media("bad.mp4", "application/pdf", &m);
    meta_media("https://invalid.invalid/media.mp4", "video/mp4", &m);
    g_assert_cmpint(mkfifo("pipe", 0600), ==, 0);
    meta_media("pipe", "audio/flac", &m);
    g_cancellable_cancel(cancel);
    meta_media("film.mp4", "video/mp4", &m);
    g_assert_cmpuint(text->len, ==, 0);
}
