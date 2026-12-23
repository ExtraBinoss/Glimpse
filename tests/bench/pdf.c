#include "../../bindings/gtk/loader/loader.h"

static GpResult *document;

void gp_loaded(GpResult *result)
{
    g_assert_null(document);
    document = result;
}

/* The seven black/white squares in the margin encode the one-based page
 * number. Check every rendered texture, outside the measured interval. */
static void verify(GdkTexture *texture, int number)
{
    g_assert_nonnull(texture);
    int w = gdk_texture_get_width(texture), h = gdk_texture_get_height(texture);
    g_assert_cmpint(w, ==, 1190);
    g_assert_cmpint(h, ==, 1684);
    g_autofree guint32 *pixels = g_new(guint32, (gsize)w * h);
    gdk_texture_download(texture, (guchar *)pixels, w * sizeof *pixels);
    int observed = 0;
    for (int bit = 0; bit < 7; ++bit) {
        guint32 color = pixels[2 * 24 * w + 2 * (44 + 10 * bit)];
        g_assert_true(color == 0xff000000 || color == 0xffffffff);
        if (color == 0xff000000) observed |= 1 << bit;
    }
    g_assert_cmpint(observed, ==, number);
}

int main(int argc, char **argv)
{
    g_assert_cmpint(argc, >, 2);
    gint64 begin = g_get_monotonic_time();
    gp_load(argv[1], 1);
    while (!document) g_main_context_iteration(NULL, TRUE);
    gint64 first = g_get_monotonic_time() - begin;
    g_assert_cmpint(document->kind, ==, 7);
    g_assert_cmpint(document->pages, ==, 100);
    g_assert_nonnull(document->pdf);
    g_assert_nonnull(document->render_page);
    verify(document->texture, 1);
    g_print("%" G_GINT64_FORMAT, first);
    g_autoptr(GCancellable) token = g_cancellable_new();
    for (int i = 2; i < argc; ++i) {
        int page = (int)g_ascii_strtoll(argv[i], NULL, 10);
        begin = g_get_monotonic_time();
        g_autoptr(GdkTexture) texture = document->render_page(document->pdf, page - 1, token);
        gint64 elapsed = g_get_monotonic_time() - begin;
        verify(texture, page);
        g_print(" %" G_GINT64_FORMAT, elapsed);
    }
    g_print("\n");
    // Keep page 1 alive through eviction to detect unsafe pixel reuse.
    verify(document->texture, 1);
    gp_result_free(document);
    return 0;
}
