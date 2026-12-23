#pragma once

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gio/gio.h>

G_BEGIN_DECLS

typedef struct {
    float position[3], normal[3], uv[2];
} GpVertex;

typedef struct {
    guint first, count;
    float color[4];
    GdkPixbuf *texture;
} GpMesh;

/* World-space triangle list. UV origin top left. All arrays and images are
 * owned by the scene. The caller must run gp_scene_load off the UI thread. */
typedef struct {
    GpVertex *vertices;
    guint n_vertices;
    GpMesh *meshes;
    guint n_meshes;
    float min[3], max[3];
} GpScene;

GpScene *gp_scene_load(const char *local_path, GCancellable *cancel, GError **error);
void gp_scene_free(GpScene *scene);

G_END_DECLS
