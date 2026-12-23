#pragma once
#include "../import/scene.h"
#include <string.h>
#include <math.h>

enum { BLOCK_VERTICES = 96*3 };
typedef struct {
    float center[3], half[3];
} Bounds;

/* The importer emits triangle lists for all formats. Keep the material
 * ranges intact but fold repeated, identical vertices in the worker.
 * Indices refer to the compact vertex buffer. If indices is NULL, all
 * original vertices remain and the ranges can be drawn directly. */
typedef struct {
    GpScene *scene;
    guint *indices;
    guint elements;
    Bounds *bounds;
    float center[3], radius;
} Geometry;

static void geometry_free(gpointer data) {
    Geometry *g = data;
    gp_scene_free(g->scene);
    g_free(g->indices);
    g_free(g->bounds);
    g_free(g);
}

/* Adjacent triangles usually share vertices. Collisions in this bounded
 * lookup table only cost reuse, never merge UV seams or split normals. */
static guint vertex_slot(const GpVertex *v) {
    guint bits[3];
    memcpy(bits,v->position,sizeof bits);
    return (bits[0]*73856093u ^ bits[1]*19349663u ^ bits[2]*83492791u) >> 18;
}

static Geometry *geometry_prepare(GpScene *scene, GCancellable *cancelled) {
    Geometry *g = g_new0(Geometry,1);
    g->scene = scene;
    for (int j=0; j<3; j++) g->center[j] = ((double)scene->max[j]+scene->min[j])*.5;
    GpVertex *vertices = scene->vertices;
    g_autofree guint *cache = NULL;
    if (scene->n_vertices >= 3072) {
        cache = g_new0(guint,16384);
        g->indices = g_new(guint,scene->n_vertices);
    }
    guint count = 0;
    g->elements = scene->n_vertices;
    double radius2 = 0;
    for (guint i=0; i<scene->n_vertices; i++) {
        if ((i & 4095u) == 0 && g_cancellable_is_cancelled(cancelled)) {
            geometry_free(g);
            return NULL;
        }
        GpVertex *v = vertices+i;
        if (cache) {
            guint *slot = &cache[vertex_slot(v)];
            if (*slot && !memcmp(vertices+(*slot-1),v,sizeof *v)) {
                g->indices[i] = *slot-1;
                continue;
            }
            *slot = count+1;
            g->indices[i] = count;
            // Each write is at or behind the current read cursor.
            if (i != count) vertices[count] = *v;
        }
        count++;
        double x = v->position[0]-g->center[0], y = v->position[1]-g->center[1],
               z = v->position[2]-g->center[2];
        radius2 = MAX(radius2,x*x+y*y+z*z);
    }
    g->radius = radius2 > 0 ? sqrt(radius2) : 1;
    if (count == scene->n_vertices) g_clear_pointer(&g->indices,g_free);
    else scene->vertices = g_renew(GpVertex,vertices,count);
    scene->n_vertices = count;

    // Consecutive triangle groups often cover a small part of a large model.
    // Conservative boxes also work with unindexed meshes and material seams.
    if (g->elements >= BLOCK_VERTICES*32) {
        g->bounds = g_new(Bounds,(g->elements+BLOCK_VERTICES-1)/BLOCK_VERTICES);
        for (guint start=0; start<g->elements; start+=BLOCK_VERTICES) {
            if (g_cancellable_is_cancelled(cancelled)) {
                geometry_free(g);
                return NULL;
            }
            float lo[3] = {G_MAXFLOAT,G_MAXFLOAT,G_MAXFLOAT};
            float hi[3] = {-G_MAXFLOAT,-G_MAXFLOAT,-G_MAXFLOAT};
            guint end = MIN(start+BLOCK_VERTICES,g->elements);
            for (guint i=start; i<end; i++) {
                float *p = scene->vertices[g->indices ? g->indices[i] : i].position;
                for (int j=0; j<3; j++) {
                    lo[j] = MIN(lo[j],p[j]);
                    hi[j] = MAX(hi[j],p[j]);
                }
            }
            Bounds *b = g->bounds+start/BLOCK_VERTICES;
            for (int j=0; j<3; j++) {
                float low = (lo[j]-g->center[j])/g->radius;
                float high = (hi[j]-g->center[j])/g->radius;
                b->center[j] = (high+low)*.5f;
                b->half[j] = (high-low)*.5f;
            }
        }
    }
    return g;
}

typedef struct {
    float normal[3], extent[3], offset;
} ClipPlane;

/* Transform left, right, bottom and top clip planes into object space once.
 * w = 3 - z and clipXY = rotatedXY * scale + w * offset. */
static void clip_planes(ClipPlane planes[4], const float rotation[9], const float projection[4]) {
    for (int i=0; i<4; i++) {
        int axis = i/2;
        float sign = i%2 ? -1.f : 1.f;
        float bias = 1.f + sign*projection[axis+2];
        planes[i].offset = 3.f*bias;
        for (int j=0; j<3; j++) {
            float a = sign*projection[axis]*rotation[3*j+axis] - bias*rotation[3*j+2];
            planes[i].normal[j] = a;
            planes[i].extent[j] = fabsf(a);
        }
    }
}

static gboolean in_view(const Bounds *b, const ClipPlane planes[4]) {
    for (int i=0; i<4; i++) {
        float distance = planes[i].offset;
        for (int j=0; j<3; j++)
            distance += b->center[j]*planes[i].normal[j] + b->half[j]*planes[i].extent[j];
        if (distance < -.001f) return FALSE;
    }
    return TRUE;
}
