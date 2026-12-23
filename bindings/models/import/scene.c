#define _GNU_SOURCE
#include "scene.h"
#include <fcntl.h>
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>

#define CGLTF_IMPLEMENTATION
#define CGLTF_ATOF(str) g_ascii_strtod(str, NULL)
#include "cgltf.h"

#define MAX_BYTES (32u * 1024 * 1024)
#define MAX_VERTICES (250000u * 3)
#define MAX_MESHES 1024
#define MAX_IMAGES 64
#define MAX_NODES 8192
#define MAX_PIXELS 16000000

typedef struct {
    GpScene *scene;
    guint capacity, nodes, triangles;
    GCancellable *cancel;
    int dir;
    gsize bytes_left, alloc_left;
    guint pixels_left;
    gboolean tried[MAX_IMAGES];
    GdkPixbuf *images[MAX_IMAGES];
} Import;

void gp_scene_free(GpScene *scene)
{
    if (!scene)
        return;
    for (guint i = 0; i < scene->n_meshes; ++i)
        g_clear_object(&scene->meshes[i].texture);
    g_free(scene->meshes);
    g_free(scene->vertices);
    g_free(scene);
}

static gboolean cancelled(Import *ctx)
{
    return g_cancellable_is_cancelled(ctx->cancel);
}

static guint8 *read_local(Import *ctx, int dir, const char *path, gsize *len)
{
    if (cancelled(ctx))
        return NULL;
    int fd = openat(dir, path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW | O_NOCTTY);
    if (fd < 0)
        return NULL;
    struct stat st;
    guint8 *data = NULL;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 &&
        (guint64)st.st_size <= ctx->bytes_left) {
        *len = st.st_size;
        ctx->bytes_left -= *len;
        data = g_malloc(*len + 1);
        data[*len] = 0;
        for (gsize pos = 0; pos < *len;) {
            ssize_t n = read(fd, data + pos, MIN(*len - pos, 65536u));
            if (n <= 0 || cancelled(ctx)) {
                g_clear_pointer(&data, g_free);
                break;
            }
            pos += n;
        }
    }
    close(fd);
    return data;
}

static GpMesh *new_mesh(Import *ctx)
{
    GpScene *s = ctx->scene;
    if (s->n_meshes == MAX_MESHES)
        return NULL;
    GpMesh *m = &s->meshes[s->n_meshes++];
    m->first = s->n_vertices;
    for (int i = 0; i < 4; ++i)
        m->color[i] = 1;
    return m;
}

static gboolean normalize(float *v)
{
    double len = hypot(hypot(v[0], v[1]), v[2]);
    if (!isfinite(len) || len == 0)
        return FALSE;
    for (int i = 0; i < 3; ++i)
        v[i] /= len;
    return TRUE;
}

static void cross(float *out, const float *a, const float *b)
{
    for (int i = 0; i < 3; ++i) {
        int j = (i + 1) % 3, k = (i + 2) % 3;
        out[i] = a[j] * b[k] - a[k] * b[j];
    }
}

static gboolean triangle(Import *ctx, GpVertex v[3])
{
    GpScene *s = ctx->scene;
    if (cancelled(ctx) || ++ctx->triangles > MAX_VERTICES / 3)
        return FALSE;
    float a[3], b[3], normal[3];
    for (int i = 0; i < 3; ++i) {
        a[i] = v[1].position[i] - v[0].position[i];
        b[i] = v[2].position[i] - v[0].position[i];
    }
    cross(normal, a, b);
    if (!normalize(normal))
        return TRUE; /* Ignore zero-area triangles. */
    for (int i = 0; i < 3; ++i) {
        if (!normalize(v[i].normal))
            memcpy(v[i].normal, normal, sizeof normal);
        if (!isfinite(v[i].uv[0]) || !isfinite(v[i].uv[1]))
            return FALSE;
        for (int j = 0; j < 3; ++j) {
            float x = v[i].position[j];
            if (!isfinite(x) || fabsf(x) > 1e12f)
                return FALSE;
            s->min[j] = MIN(s->min[j], x);
            s->max[j] = MAX(s->max[j], x);
        }
    }
    if (s->n_vertices == ctx->capacity) {
        ctx->capacity = MIN(MAX_VERTICES, MAX(768u, ctx->capacity * 2));
        s->vertices = g_renew(GpVertex, s->vertices, ctx->capacity);
    }
    memcpy(s->vertices + s->n_vertices, v, sizeof(GpVertex) * 3);
    s->n_vertices += 3;
    s->meshes[s->n_meshes - 1].count += 3;
    return TRUE;
}

static char *word(char **line)
{
    while (g_ascii_isspace(**line))
        ++*line;
    if (!**line || **line == '#')
        return NULL;
    char *start = *line;
    while (**line && !g_ascii_isspace(**line))
        ++*line;
    if (**line)
        *(*line)++ = 0;
    return start;
}

static gboolean vector(char **line, float *p)
{
    for (int i = 0; i < 3; ++i) {
        char *token = word(line), *end;
        if (!token)
            return FALSE;
        p[i] = g_ascii_strtod(token, &end);
        if (*end || !isfinite(p[i]))
            return FALSE;
    }
    return TRUE;
}

static gboolean obj(Import *ctx, char *data)
{
    g_autoptr(GArray) points = g_array_new(FALSE, FALSE, sizeof(GpVertex));
    new_mesh(ctx);
    char *line;
    while ((line = strsep(&data, "\n"))) {
        if (cancelled(ctx))
            return FALSE;
        char *key = word(&line);
        if (!key)
            continue;
        if (!strcmp(key, "v")) {
            GpVertex v = {0};
            if (points->len >= MAX_VERTICES || !vector(&line, v.position))
                return FALSE;
            g_array_append_val(points, v);
        } else if (!strcmp(key, "f")) {
            guint n = 0;
            GpVertex v[3];
            char *token;
            while ((token = word(&line))) {
                char *end;
                gint64 idx = g_ascii_strtoll(token, &end, 10);
                if (!idx || (*end && *end != '/') || idx > points->len ||
                    idx < -(gint64)points->len)
                    return FALSE;
                idx = idx < 0 ? points->len + idx : idx - 1;
                v[MIN(n, 2u)] = g_array_index(points, GpVertex, idx);
                if (++n >= 3) {
                    if (!triangle(ctx, v))
                        return FALSE;
                    v[1] = v[2];
                }
            }
            if (n < 3)
                return FALSE;
        }
        /* OBJ materials are deliberately not resolved. */
    }
    return TRUE;
}

static guint32 little32(const guint8 *p)
{
    guint32 x;
    memcpy(&x, p, sizeof x);
    return GUINT32_FROM_LE(x);
}

static gboolean stl(Import *ctx, guint8 *data, gsize len)
{
    new_mesh(ctx);
    GpVertex v[3] = {0};
    if (len >= 84 && 84 + 50ull * little32(data + 80) == len) {
        if (little32(data + 80) > MAX_VERTICES / 3)
            return FALSE;
        for (gsize pos = 84; pos < len; pos += 50) {
            for (int j = 0; j < 9; ++j) {
                guint32 bits = little32(data + pos + 12 + j * 4);
                memcpy(&v[j / 3].position[j % 3], &bits, sizeof bits);
            }
            if (!triangle(ctx, v))
                return FALSE;
        }
        return TRUE;
    }
    if (memchr(data, 0, len))
        return FALSE;
    static const char *keys[] = {"solid", "facet", "outer", "vertex", "vertex",
                                  "vertex", "endloop", "endfacet"};
    guint state = 0;
    char *text = (char *)data, *line;
    while ((line = strsep(&text, "\n"))) {
        if (cancelled(ctx))
            return FALSE;
        char *key = word(&line);
        if (!key)
            continue;
        if (state == 1 && !strcmp(key, "endsolid"))
            return TRUE;
        if (strcmp(key, keys[state]))
            return FALSE;
        if (state >= 3 && state <= 5 && !vector(&line, v[state - 3].position))
            return FALSE;
        if (++state == G_N_ELEMENTS(keys)) {
            if (!triangle(ctx, v))
                return FALSE;
            memset(v, 0, sizeof v);
            state = 1;
        }
    }
    return FALSE;
}

static void *budget_alloc(void *user, cgltf_size n)
{
    Import *ctx = user;
    if (n > ctx->alloc_left || cancelled(ctx))
        return NULL;
    ctx->alloc_left -= n;
    return g_try_malloc(MAX(n, 1u));
}

static void budget_free(void *user, void *p)
{
    (void)user;
    g_free(p);
}

/* cgltf parses metadata only. Never pass model URIs to its filesystem API. */
static gboolean allowed(const char *uri)
{
    if (!uri || g_str_has_prefix(uri, "data:"))
        return TRUE;
    g_autofree char *name = g_uri_unescape_string(uri, "/\\:?#");
    return name && *name && !strpbrk(name, "/\\:?#") && name[0] != '.';
}

static guint8 *resource(Import *ctx, const char *uri, gsize *len)
{
    if (!g_str_has_prefix(uri, "data:")) {
        g_autofree char *name = g_uri_unescape_string(uri, NULL);
        return read_local(ctx, ctx->dir, name, len);
    }
    const char *data = strstr(uri, ";base64,");
    if (!data || strlen(data + 8) / 4 * 3 > ctx->bytes_left)
        return NULL;
    guint8 *bytes = g_base64_decode(data + 8, len);
    ctx->bytes_left -= *len;
    return bytes;
}

static void image_size(GdkPixbufLoader *loader, int width, int height, gpointer user)
{
    guint *pixels = user;
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 ||
        (guint64)width * height > *pixels) {
        *pixels = 0;
        gdk_pixbuf_loader_set_size(loader, 1, 1);
    } else {
        *pixels = width * height;
    }
}

static gboolean load_image(Import *ctx, cgltf_image *img, GdkPixbuf **out)
{
    g_autofree guint8 *external = NULL;
    const guint8 *data = NULL;
    gsize len = 0;
    if (img->uri) {
        data = external = resource(ctx, img->uri, &len);
    } else if (img->buffer_view) {
        data = cgltf_buffer_view_data(img->buffer_view);
        len = img->buffer_view->size;
    }
    if (!data || len < 8)
        return TRUE;
    const char *type = !memcmp(data, "\x89PNG\r\n\x1a\n", 8) ? "png" :
                       !memcmp(data, "\xff\xd8\xff", 3) ? "jpeg" : NULL;
    if (!type)
        return TRUE;
    g_autoptr(GdkPixbufLoader) loader = gdk_pixbuf_loader_new_with_type(type, NULL);
    if (!loader)
        return TRUE;
    guint pixels = ctx->pixels_left;
    g_signal_connect(loader, "size-prepared", G_CALLBACK(image_size), &pixels);
    gboolean ok = TRUE;
    for (gsize pos = 0; pos < len && ok && pixels; pos += 16384)
        ok = !cancelled(ctx) && gdk_pixbuf_loader_write(loader, data + pos,
                                                       MIN(16384u, len - pos), NULL);
    ok = gdk_pixbuf_loader_close(loader, NULL) && ok;
    if (!pixels || cancelled(ctx))
        return FALSE;
    GdkPixbuf *pix = gdk_pixbuf_loader_get_pixbuf(loader);
    if (ok && pix) {
        ctx->pixels_left -= pixels;
        *out = g_object_ref(pix);
    }
    return TRUE;
}

static gboolean prepare(Import *ctx, cgltf_data *d)
{
    if (!d->asset.version || strcmp(d->asset.version, "2.0") ||
        d->images_count > MAX_IMAGES || d->buffers_count > 64 ||
        d->nodes_count > MAX_NODES || d->extensions_required_count)
        return FALSE;
    for (gsize i = 0; i < d->images_count; ++i)
        if (!allowed(d->images[i].uri))
            return FALSE;
    for (gsize i = 0; i < d->buffers_count; ++i) {
        cgltf_buffer *b = &d->buffers[i];
        if (!allowed(b->uri) || !b->size || b->size > MAX_BYTES)
            return FALSE;
        if (b->uri) {
            gsize len;
            b->data = resource(ctx, b->uri, &len);
            b->data_free_method = cgltf_data_free_method_memory_free;
            if (!b->data || len < b->size)
                return FALSE;
        } else {
            if (i || !d->bin || b->size > d->bin_size)
                return FALSE;
            b->data = (void *)d->bin;
        }
    }
    /* Bound offsets and strides before any typed pointer arithmetic. */
    for (gsize i = 0; i < d->buffer_views_count; ++i) {
        cgltf_buffer_view *v = &d->buffer_views[i];
        if (!v->buffer || v->has_meshopt_compression || v->offset > v->buffer->size ||
            v->size > v->buffer->size - v->offset)
            return FALSE;
    }
    for (gsize i = 0; i < d->accessors_count; ++i) {
        const cgltf_accessor *a = &d->accessors[i];
        const cgltf_buffer_view *v = a->buffer_view;
        gsize element = cgltf_calc_size(a->type, a->component_type);
        gsize align = cgltf_component_size(a->component_type);
        if (!v || a->is_sparse || !element || !align || !a->count ||
            a->offset > v->size || element > v->size - a->offset ||
            a->stride < element || a->stride > 252 || a->stride % align ||
            (v->offset + a->offset) % align ||
            a->count - 1 > (v->size - a->offset - element) / a->stride)
            return FALSE;
    }
    return TRUE;
}

static gboolean primitive(Import *ctx, const cgltf_data *d, const cgltf_primitive *p,
                          const float matrix[16])
{
    if (p->type != cgltf_primitive_type_triangles || p->has_draco_mesh_compression)
        return FALSE;
    const cgltf_accessor *pos = cgltf_find_accessor(p, cgltf_attribute_type_position, 0);
    const cgltf_accessor *normal = cgltf_find_accessor(p, cgltf_attribute_type_normal, 0);
    const cgltf_accessor *uv = cgltf_find_accessor(p, cgltf_attribute_type_texcoord, 0);
    const cgltf_accessor *idx = p->indices;
    if (!pos || pos->type != cgltf_type_vec3 ||
        (normal && (normal->type != cgltf_type_vec3 || normal->count != pos->count)) ||
        (uv && (uv->type != cgltf_type_vec2 || uv->count != pos->count)) ||
        (idx && (idx->type != cgltf_type_scalar ||
            (idx->component_type != cgltf_component_type_r_8u &&
             idx->component_type != cgltf_component_type_r_16u &&
             idx->component_type != cgltf_component_type_r_32u))))
        return FALSE;
    gsize count = idx ? idx->count : pos->count;
    if (count % 3 || count > MAX_VERTICES - ctx->scene->n_vertices)
        return FALSE;
    GpMesh *mesh = new_mesh(ctx);
    if (!mesh)
        return FALSE;
    if (p->material && p->material->has_pbr_metallic_roughness) {
        const cgltf_pbr_metallic_roughness *mat = &p->material->pbr_metallic_roughness;
        for (int i = 0; i < 4; ++i) {
            if (!isfinite(mat->base_color_factor[i]))
                return FALSE;
            mesh->color[i] = CLAMP(mat->base_color_factor[i], 0, 1);
        }
        cgltf_texture *tex = mat->base_color_texture.texture;
        if (uv && tex && tex->image) {
            gsize index = tex->image - d->images;
            if (!ctx->tried[index] && !load_image(ctx, tex->image, &ctx->images[index]))
                return FALSE;
            ctx->tried[index] = TRUE;
            g_set_object(&mesh->texture, ctx->images[index]);
        }
    }
    /* Cofactors implement inverse transpose up to scale. Reverse winding
     * for reflections so generated and supplied normals stay consistent. */
    float cof[3][3];
    for (int i = 0; i < 3; ++i)
        cross(cof[i], matrix + 4*((i+1)%3), matrix + 4*((i+2)%3));
    gboolean reflected = matrix[0]*cof[0][0] + matrix[1]*cof[0][1] +
                         matrix[2]*cof[0][2] < 0;
    for (gsize i = 0; i < count; i += 3) {
        GpVertex v[3] = {0};
        for (guint j = 0; j < 3; ++j) {
            gsize k = i + (reflected && j ? 3 - j : j);
            if (idx)
                k = cgltf_accessor_read_index(idx, k);
            float xyz[3], n[3] = {0};
            if (k >= pos->count || !cgltf_accessor_read_float(pos, k, xyz, 3) ||
                (uv && !cgltf_accessor_read_float(uv, k, v[j].uv, 2)) ||
                (normal && !cgltf_accessor_read_float(normal, k, n, 3)))
                return FALSE;
            for (int r = 0; r < 3; ++r) {
                v[j].position[r] = matrix[12+r];
                for (int c = 0; c < 3; ++c) {
                    v[j].position[r] += xyz[c] * matrix[4*c+r];
                    v[j].normal[r] += n[c] * cof[c][r] * (reflected ? -1 : 1);
                }
            }
        }
        if (!triangle(ctx, v))
            return FALSE;
    }
    return TRUE;
}

static gboolean visit(Import *ctx, cgltf_data *d, cgltf_node *node, guint depth)
{
    if (depth > 64 || ++ctx->nodes > MAX_NODES || cancelled(ctx))
        return FALSE;
    if (node->mesh) {
        float matrix[16];
        cgltf_node_transform_world(node, matrix);
        for (gsize i = 0; i < node->mesh->primitives_count; ++i)
            if (!primitive(ctx, d, &node->mesh->primitives[i], matrix))
                return FALSE;
    }
    for (gsize i = 0; i < node->children_count; ++i)
        if (!visit(ctx, d, node->children[i], depth + 1))
            return FALSE;
    return TRUE;
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(cgltf_data, cgltf_free)

static gboolean gltf(Import *ctx, guint8 *data, gsize len, gboolean binary)
{
    cgltf_options opt = {
        .memory = { budget_alloc, budget_free, ctx },
        .type = binary ? cgltf_file_type_glb : cgltf_file_type_gltf
    };
    g_autoptr(cgltf_data) d = NULL;
    if (cgltf_parse(&opt, data, len, &d) != cgltf_result_success || !prepare(ctx, d))
        return FALSE;
    if (d->scenes_count) {
        cgltf_scene *scene = d->scene ? d->scene : &d->scenes[0];
        for (gsize i = 0; i < scene->nodes_count; ++i)
            if (scene->nodes[i]->parent || !visit(ctx, d, scene->nodes[i], 0))
                return FALSE;
    } else {
        for (gsize i = 0; i < d->nodes_count; ++i)
            if (!d->nodes[i].parent && !visit(ctx, d, &d->nodes[i], 0))
                return FALSE;
    }
    return TRUE;
}

GpScene *gp_scene_load(const char *path, GCancellable *cancel, GError **error)
{
    g_return_val_if_fail(path, NULL);
    if (g_cancellable_set_error_if_cancelled(cancel, error))
        return NULL;
    g_autofree char *folder = g_path_get_dirname(path);
    g_autofree char *name = g_path_get_basename(path);
    Import ctx = { .cancel = cancel, .bytes_left = MAX_BYTES, .alloc_left = MAX_BYTES,
        .pixels_left = MAX_PIXELS, .dir = open(folder, O_DIRECTORY | O_CLOEXEC | O_PATH) };
    gsize len;
    g_autofree guint8 *data = read_local(&ctx, ctx.dir, name, &len);
    GpScene *scene = ctx.scene = g_new0(GpScene, 1);
    scene->meshes = g_new0(GpMesh, MAX_MESHES);
    for (int i = 0; i < 3; ++i) {
        scene->min[i] = G_MAXFLOAT;
        scene->max[i] = -G_MAXFLOAT;
    }
    gboolean ok = FALSE;
    const char *ext = strrchr(name, '.');
    if (data && len >= 4 && !memcmp(data, "glTF", 4))
        ok = gltf(&ctx, data, len, TRUE);
    else if (data && ext && !g_ascii_strcasecmp(ext, ".gltf"))
        ok = gltf(&ctx, data, len, FALSE);
    else if (data && ext && !g_ascii_strcasecmp(ext, ".obj") && !memchr(data, 0, len))
        ok = obj(&ctx, (char *)data);
    else if (data && ext && !g_ascii_strcasecmp(ext, ".stl"))
        ok = stl(&ctx, data, len);
    if (ctx.dir >= 0)
        close(ctx.dir);
    for (guint i = 0; i < MAX_IMAGES; ++i)
        g_clear_object(&ctx.images[i]);
    gboolean stopped = g_cancellable_set_error_if_cancelled(cancel, error);
    if (stopped || !ok || !scene->n_vertices) {
        if (!stopped)
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                "The model is unreadable, exceeds size limits or uses blocked resources.");
        gp_scene_free(scene);
        return NULL;
    }
    return scene;
}
