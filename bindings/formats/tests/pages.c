#include "../../gtk/loader/loader.h"
#include <stdio.h>
#include <unistd.h>

static GpResult *result;

void gp_loaded(GpResult *r)
{
    g_assert_null(result);
    result = r;
}

static void pixel(GdkTexture *texture, guint32 expected)
{
    g_assert_nonnull(texture);
    g_assert_cmpint(gdk_texture_get_width(texture), ==, 180);
    g_assert_cmpint(gdk_texture_get_height(texture), ==, 120);
    guint32 pixels[120][180];
    gdk_texture_download(texture, (guchar *)pixels, sizeof pixels[0]);
    g_assert_cmphex(pixels[60][90], ==, expected);
}

static guint64 read_bytes(void)
{
    g_autofree char *io = NULL;
    g_assert_true(g_file_get_contents("/proc/self/io", &io, NULL, NULL));
    g_assert_true(g_str_has_prefix(io, "rchar: "));
    return g_ascii_strtoull(io + 7, NULL, 10);
}

int main(void)
{
    guint64 start = read_bytes();
    gp_load("large.pdf", 1);
    while (!result) g_main_context_iteration(NULL, TRUE);
    g_assert_cmpint(result->kind, ==, 7);
    g_assert_cmpint(result->size, >=, 78 * 1024 * 1024);
    g_assert_cmpint(result->pages, ==, 2);
    g_assert_nonnull(result->pdf);
    g_assert_nonnull(result->render_page);
    pixel(result->texture, 0xffff0000);

    // Keep an outstanding worker reference while the selection is replaced.
    GObject *document = g_object_ref(result->pdf);
    GdkTexture *(*render)(GObject *, int, GCancellable *) = result->render_page;
    g_clear_pointer(&result, gp_result_free);
    g_assert_cmpint(unlink("large.pdf"), ==, 0);
    g_autoptr(GCancellable) stop = g_cancellable_new();
    g_cancellable_cancel(stop);
    g_assert_null(render(document, 1, stop));
    g_assert_null(render(document, -1, NULL));
    g_assert_null(render(document, 2, NULL));
    g_autoptr(GdkTexture) second = render(document, 1, NULL);
    g_autoptr(GdkTexture) first = render(document, 0, NULL);
    GObject *weak = document;
    g_object_add_weak_pointer(document, (gpointer *)&weak);
    g_object_unref(document);
    g_assert_null(weak);
    pixel(second, 0xff0000ff);
    pixel(first, 0xffff0000);
    guint64 bytes = read_bytes() - start;
    g_print("78 MiB PDF, pages 1 → 2 → 1, process rchar = %" G_GUINT64_FORMAT "\n", bytes);
    g_assert_cmpuint(bytes, <, 32 * 1024 * 1024);
}
