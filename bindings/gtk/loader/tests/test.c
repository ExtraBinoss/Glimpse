#include "../loader.h"
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>

static GpResult *last;
static guint64 expected;

void gp_loaded(GpResult *r)
{
    g_assert_true(g_main_context_is_owner(g_main_context_default()));
    g_assert_true(r->id == expected);
    g_assert_null(last);
    g_assert_nonnull(r->mime);
    g_assert_nonnull(r->uri);
    g_assert_nonnull(r->name);
    last = r;
}

static void check(const char *input, int kind)
{
    g_clear_pointer(&last, gp_result_free);
    gp_load(input, ++expected);
    while (!last)
        g_main_context_iteration(NULL, TRUE);
    g_assert_cmpint(last->kind, ==, kind);
    g_assert_true((last->texture != NULL) == (kind >= 2));
    g_assert_true((last->text != NULL) == (kind == 1));
    if (kind)
        g_assert_null(last->error);
}

static void save_image(const char *path, const char *type, int width)
{
    g_autoptr(GdkPixbuf) pixels = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, width, 3);
    gdk_pixbuf_fill(pixels, 0x7f7f7fff);
    g_assert_true(gdk_pixbuf_save(pixels, path, type, NULL, NULL));
}

int main(int argc, char **argv)
{
    g_assert_cmpint(argc, ==, 2);
    g_autofree char *path = g_build_filename(argv[1], "Café in Zürich", NULL);
    g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
    g_autofree char *png = g_build_filename(argv[1], "a.jpg", NULL);
    g_autofree char *jpg = g_build_filename(argv[1], "b", NULL);
    g_autofree char *fifo = g_build_filename(argv[1], "fifo", NULL);
    check(path, 0);
    g_assert_nonnull(last->error);
    check(argv[1], 0);
    g_assert_cmpstr(last->error, ==, "Only regular files can be previewed.");
    g_assert_cmpint(mkfifo(fifo, 0600), ==, 0);
    check(fifo, 0);
    check("sftp://invalid.example/doc.txt", 0);
    g_assert_cmpstr(last->error, ==, "Cannot preview a remote or invalid URI.");
    g_assert_cmpint(last->size, ==, -1);
    check("file://invalid.example/etc/hosts", 0);
    g_assert_cmpint(last->size, ==, -1);

    g_assert_true(g_file_set_contents(path, "", 0, NULL));
    check(path, 1);
    g_assert_cmpstr(last->text, ==, "");
    if (geteuid() != 0) {
        g_assert_cmpint(chmod(path, 0), ==, 0);
        check(path, 0);
        g_assert_nonnull(last->error);
        g_assert_cmpint(chmod(path, 0600), ==, 0);
    }
    g_assert_true(g_file_set_contents(path, "a\0b", 3, NULL));
    check(path, 0);
    g_assert_true(g_file_set_contents(path, "a\xff", 2, NULL));
    check(path, 0);
    g_assert_true(g_file_set_contents(path, "\x89PNG\r\n\x1a\n", 8, NULL));
    check(path, 0);
    g_assert_cmpstr(last->error, ==, "The image is incomplete.");

    FILE *sparse = fopen(path, "wb");
    g_assert_nonnull(sparse);
    g_assert_cmpint(fwrite("\xff\xd8\xff", 1, 3, sparse), ==, 3);
    g_assert_cmpint(fseek(sparse, 32 * 1024 * 1024, SEEK_SET), ==, 0);
    g_assert_cmpint(fputc(0, sparse), ==, 0);
    g_assert_cmpint(fclose(sparse), ==, 0);
    check(path, 0);
    g_assert_cmpstr(last->error, ==, "The image exceeds the 32 MiB preview limit.");
    g_assert_cmpint(last->size, ==, 32 * 1024 * 1024 + 1);

    g_autofree char *large = g_strnfill(1024 * 1024 + 1, 'a');
    g_assert_true(g_file_set_contents(path, large, -1, NULL));
    check(path, 1);
    g_assert_true(last->partial);
    g_assert_cmpuint(strlen(last->text), ==, 65536);
    memcpy(large + 65535, "écho", 5);
    g_assert_true(g_file_set_contents(path, large, -1, NULL));
    check(path, 1);
    g_assert_cmpuint(strlen(last->text), ==, 65535);
    large[50000] = 0;
    g_assert_true(g_file_set_contents(path, large, 1024 * 1024 + 1, NULL));
    check(path, 0);
    large[50000] = 'a';
    g_assert_true(g_file_set_contents(path, large, 1024 * 1024, NULL));
    check(path, 1);
    g_assert_cmpint(last->size, ==, 1024 * 1024);
    g_assert_true(g_file_set_contents(path, "\xef\xbb\xbfZürich", -1, NULL));
    check(uri, 1);
    g_assert_cmpstr(last->name, ==, "Café in Zürich");
    g_assert_cmpstr(last->text, ==, "Zürich");

    save_image(png, "png", 17000);
    check(png, 0);
    g_assert_nonnull(strstr(last->error, "16 megapixels"));
    save_image(png, "png", 7);
    save_image(jpg, "jpeg", 9);
    check(png, 2);
    g_assert_cmpstr(last->mime, ==, "image/png");
    g_assert_cmpint(gdk_texture_get_width(last->texture), ==, 7);
    check(jpg, 3);
    g_assert_cmpint(gdk_texture_get_width(last->texture), ==, 9);
    g_assert_cmpstr(last->mime, ==, "image/jpeg");

    for (int i = 0; i < 2; ++i) {
        g_autofree char *data = NULL;
        gsize length;
        g_assert_true(g_file_get_contents(i ? png : jpg, &data, &length, NULL));
        g_assert_true(g_file_set_contents(path, data, length - 2, NULL));
        check(path, 0);
        g_assert_nonnull(last->error);
    }
    g_assert_true(g_file_set_contents(path, "Zürich", -1, NULL));
    const char *files[] = { png, jpg, uri, fifo };
    for (int i = 0; i < 100; ++i)
        gp_load(files[i % 4], ++expected);
    gp_cancel();
    check(path, 1);
    g_assert_cmpstr(last->text, ==, "Zürich");
    gp_result_free(last);
    g_print("Loader OK\n");
    return 0;
}
