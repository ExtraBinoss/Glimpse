#include "../scene.h"

static void check(const char *file, gboolean valid, gboolean textured)
{
    g_autoptr(GError) error = NULL;
    GpScene *scene = gp_scene_load(file, NULL, &error);
    if (!valid) {
        g_assert_null(scene);
        g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
        return;
    }
    g_assert_no_error(error);
    g_assert_nonnull(scene);
    g_assert_cmpuint(scene->n_vertices, ==, 3);
    g_assert_cmpuint(scene->n_meshes, ==, 1);
    g_assert_cmpuint(scene->meshes[0].count, ==, 3);
    g_assert_cmpfloat(scene->vertices[0].normal[2], ==, 1);
    GdkPixbuf *pix = scene->meshes[0].texture;
    if (textured) {
        g_assert_nonnull(pix);
        g_assert_cmpint(gdk_pixbuf_get_width(pix), ==, 2);
        g_assert_cmpint(gdk_pixbuf_read_pixels(pix)[0], ==, 255);
        g_assert_cmpfloat(scene->vertices[2].uv[0], ==, .5);
        g_assert_cmpfloat(scene->min[0], ==, 1);
        g_assert_cmpfloat(scene->max[0], ==, 5);
    } else {
        g_assert_null(pix);
    }
    gp_scene_free(scene);
}

int main(void)
{
    check("triangle.glb", TRUE, TRUE);
    check("triangle.gltf", TRUE, TRUE);
    check("material.glb", TRUE, TRUE);
    check("inline.gltf", TRUE, TRUE);
    check("missing.gltf", TRUE, FALSE);
    check("triangle.obj", TRUE, FALSE);
    check("triangle.stl", TRUE, FALSE);
    check("ascii.stl", TRUE, FALSE);
    const char *invalid[] = {
        "broken.glb", "broken.gltf", "broken.obj", "broken.stl",
        "large.gltf", "large.obj", "oversize.obj",
        "escape.gltf", "remote.gltf", "link.gltf", "url.gltf"
    };
    for (guint i = 0; i < G_N_ELEMENTS(invalid); ++i)
        check(invalid[i], FALSE, FALSE);
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    g_cancellable_cancel(cancel);
    g_autoptr(GError) error = NULL;
    g_assert_null(gp_scene_load("triangle.glb", cancel, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_print("Scene import OK\n");
    return 0;
}
