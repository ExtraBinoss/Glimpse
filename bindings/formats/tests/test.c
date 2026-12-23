#include "../formats.h"
#include <cairo-pdf.h>
#include <stdio.h>
#include <string.h>

static void check(const char *path, const char *part, gboolean success)
{
    char *text;
    GdkTexture *texture;
    g_test_message("%s", path);
    g_assert_cmpint(gp_format_preview(path, NULL, NULL, &text, &texture), ==, success);
    if (!success) {
        g_assert_null(text);
        g_assert_null(texture);
    } else if (part) {
        g_assert_null(texture);
        g_assert_nonnull(text);
        g_assert_true(g_utf8_validate(text, -1, NULL));
        g_assert_nonnull(strstr(text, part));
    } else {
        g_assert_null(text);
        g_assert_nonnull(texture);
        g_assert_cmpint(gdk_texture_get_width(texture), <=, 2048);
        g_assert_cmpint(gdk_texture_get_height(texture), <=, 2048);
    }
    g_free(text);
    g_clear_object(&texture);
}

static void save(const char *name, const char *value)
{
    g_assert_true(g_file_set_contents(name, value, -1, NULL));
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    save("sample.md", "# Preview\n- café\n<script>alert(1)</script>");
    check("sample.md", "•  café", TRUE);
    check("sample.md", "<script>alert(1)</script>", TRUE);
    save("sample.csv", "Title;Note\r\n\"Café; in Zürich\";\"one \"\"word\"\"\nmore\"\r\n");
    check("sample.csv", "Café; in Zürich  │  one \"word\" ↵ more", TRUE);
    save("sample.json", "{\"fruit\":[\"café\",1]}");
    check("sample.json", "\n  \"fruit\"", TRUE);
    check("sample.zip", "hello.txt", TRUE);
    check("sample.tar", "hello.txt", TRUE);
    check("sample.tgz", "hello.txt", TRUE);
    check("large.tgz", NULL, FALSE);
    check("empty.tar", "Empty archive", TRUE);
    check("many.tar", "Partial listing", TRUE);
    check("long.tar", "File name too long", TRUE);
    check("sample.ttf", NULL, TRUE);
    cairo_surface_t *pdf = cairo_pdf_surface_create("sample.pdf", 800, 2000);
    cairo_t *cr = cairo_create(pdf);
    cairo_rectangle(cr, 20, 20, 50, 20);
    cairo_fill(cr);
    cairo_show_page(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(pdf);
    check("sample.pdf", NULL, TRUE);

    const char *suffix[] = { "md", "csv", "json", "zip", "tar", "tgz", "ttf", "pdf" };
    for (guint i = 0; i < G_N_ELEMENTS(suffix); i++) {
        g_autofree char *bad = g_strconcat("bad.", suffix[i], NULL);
        save(bad, i == 0 ? "\xff" : i == 1 ? "\"open" : "broken");
        check(bad, NULL, FALSE);
        if (!strcmp(suffix[i], "pdf")) continue; // large.pdf uses random access
        g_autofree char *large = g_strconcat("oversize.", suffix[i], NULL);
        FILE *file = fopen(large, "wb");
        g_assert_nonnull(file);
        g_assert_cmpint(fseek(file, i < 3 ? 256 * 1024 : 32 * 1024 * 1024, SEEK_SET), ==, 0);
        fputc('x', file);
        fclose(file);
        check(large, NULL, FALSE);
    }
    g_autoptr(GCancellable) stop = g_cancellable_new();
    g_cancellable_cancel(stop);
    char *text;
    GdkTexture *texture;
    g_assert_false(gp_format_preview("sample.pdf", NULL, stop, &text, &texture));
    g_assert_null(text);
    g_assert_null(texture);
    check("hello.txt", NULL, FALSE);
    g_print("Formats OK\n");
    return 0;
}
