#pragma once
#include <epoxy/gl.h>
#include "../import/scene.h"
#include "camera.h"
#include "geometry.h"

typedef struct {
    GLuint program, vao, vbo, ebo;
    GHashTable *textures;
    GLint rotation, projection, center, radius, color, textured, wire;
} Renderer;

static const char vertex_src[] =
    "#version 330 core\n"
    "layout(location=0) in vec3 position;"
    "layout(location=1) in vec3 normal;"
    "layout(location=2) in vec2 uv;"
    "uniform mat3 rotation;"
    "uniform vec4 projection;"
    "uniform vec3 center;"
    "uniform float radius;"
    "out vec3 N, V; out vec2 texcoord;"
    "void main(){"
    " vec3 p = rotation * ((position-center)/radius);"
    " float d = 3.0 - p.z;"
    " gl_Position = vec4(p.xy*projection.xy + d*projection.zw, 1.5*d-2.5, d);"
    " V = vec3(-p.xy,d); N = rotation*normal; texcoord = uv;"
    "}";

static const char fragment_src[] =
    "#version 330 core\n"
    "in vec3 N,V; in vec2 texcoord;"
    "out vec4 outColor;"
    "uniform vec4 color;"
    "uniform sampler2D imageMap;"
    "uniform bool textured, wire;"
    "void main(){"
    " vec4 base = color;"
    " if(textured) base *= texture(imageMap, texcoord);"
    " if(base.a < 0.1) discard;"
    " vec3 v = normalize(V);"
    " vec3 n = dot(N,N) > 1e-8 ? normalize(N) : vec3(0,0,1);"
    " if(dot(n,v)<0.0) n = -n;"
    // Three camera-relative white softboxes. Keep light energy scalar to
    // preserve a neutral grey axis through shading and highlight compression.
    " vec3 key = normalize(vec3(-.72,.92,.78));"
    " vec3 fill = normalize(vec3(.85,.18,.62));"
    " vec3 back = normalize(vec3(.48,.75,-.78));"
    " vec3 light = max(vec3(dot(n,key),dot(n,fill),dot(n,back)),vec3(0));"
    " float ambient = .32 + .045*n.y;"
    " float diffuse = ambient + dot(light,vec3(.65,.34,.44));"
    " if(wire){ outColor = vec4(vec3(.55 + .4*diffuse),1); return; }"
    " float gloss = .21*pow(max(dot(n,normalize(v+key)),0.),36.)"
    "             + .07*pow(max(dot(n,normalize(v+fill)),0.),24.)"
    "             + .32*pow(max(dot(n,normalize(v+back)),0.),48.);"
    // A broad white ceiling reflection and floor bounce reveal dark finishes
    // without replacing the base colour or lifting every black texel equally.
    " vec3 reflection = reflect(-v,n);"
    " float ceiling = smoothstep(-.18,.92,reflection.y);"
    " float edge = 1.-clamp(dot(n,v),0.,1.);"
    " float studio = .009 + .048*ceiling + .11*edge*edge + .012*max(-n.y,0.);"
    " vec3 rgb = base.rgb*diffuse + gloss + studio;"
    " float peak = max(rgb.r,max(rgb.g,rgb.b));"
    " if(peak>.8) rgb *= (1.-.2*exp(-5.*(peak-.8)))/peak;"
    // The texture sampler decodes sRGB to linear. Encode for GTK's surface.
    " vec3 srgb = mix(12.92*rgb,1.055*pow(rgb,vec3(1./2.4))-.055,"
    "                 greaterThan(rgb,vec3(.0031308)));"
    " outColor = vec4(srgb,1);"
    "}";

static void delete_texture(gpointer data) {
    GLuint id = GPOINTER_TO_UINT(data);
    glDeleteTextures(1, &id);
}

static void renderer_clear(Renderer *r) {
    g_clear_pointer(&r->textures, g_hash_table_unref);
    if (r->ebo) glDeleteBuffers(1, &r->ebo);
    if (r->vbo) glDeleteBuffers(1, &r->vbo);
    if (r->vao) glDeleteVertexArrays(1, &r->vao);
    if (r->program) glDeleteProgram(r->program);
    *r = (Renderer){0};
}

static gboolean attach_shader(GLuint program, GLenum kind, const char *src) {
    GLuint shader = glCreateShader(kind);
    glShaderSource(shader, 1, &src, NULL);
    glCompileShader(shader);
    GLint ok;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) glAttachShader(program, shader);
    else {
        char log[1024] = {0};
        glGetShaderInfoLog(shader, sizeof log, NULL, log);
        g_debug("Glimpse GL: %s", log);
    }
    glDeleteShader(shader);
    return ok;
}

static gboolean upload_texture(GHashTable *textures, GdkPixbuf *pix) {
    if (!pix || g_hash_table_contains(textures, pix)) return TRUE;
    int width = gdk_pixbuf_get_width(pix), height = gdk_pixbuf_get_height(pix);
    int channels = gdk_pixbuf_get_n_channels(pix);
    int stride = gdk_pixbuf_get_rowstride(pix);
    GLuint id;
    glGenTextures(1, &id);
    g_hash_table_insert(textures, pix, GUINT_TO_POINTER(id));
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    const guint8 *pixels = gdk_pixbuf_read_pixels(pix);
    GLenum format = channels == 4 ? GL_RGBA : GL_RGB;
    /* A pixbuf can be a view into a larger image, with arbitrary rowstride. */
    // Ordinary RGB pixbufs have four-byte-aligned rows. Upload them in one
    // transfer, even when width * channels is not a multiple of four.
    gboolean padded = stride == ((width*channels+3) & ~3);
    glPixelStorei(GL_UNPACK_ALIGNMENT, padded ? 4 : 1);
    if (padded || stride == width*channels) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, width, height, 0, format, GL_UNSIGNED_BYTE, pixels);
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, width, height, 0, format, GL_UNSIGNED_BYTE, NULL);
        for (int y = 0; y < height; y++)
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y, width, 1, format, GL_UNSIGNED_BYTE, pixels+(gsize)y*stride);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    return glGetError() == GL_NO_ERROR;
}

static gboolean renderer_init(Renderer *r, const Geometry *geometry) {
    const GpScene *s = geometry->scene;
    r->program = glCreateProgram();
    if (!attach_shader(r->program, GL_VERTEX_SHADER, vertex_src) ||
        !attach_shader(r->program, GL_FRAGMENT_SHADER, fragment_src)) return FALSE;
    glLinkProgram(r->program);
    GLint ok;
    glGetProgramiv(r->program, GL_LINK_STATUS, &ok);
    if (!ok) return FALSE;
    r->rotation = glGetUniformLocation(r->program, "rotation");
    r->projection = glGetUniformLocation(r->program, "projection");
    r->center = glGetUniformLocation(r->program, "center");
    r->radius = glGetUniformLocation(r->program, "radius");
    r->wire = glGetUniformLocation(r->program, "wire");
    r->color = glGetUniformLocation(r->program, "color");
    r->textured = glGetUniformLocation(r->program, "textured");
    glUseProgram(r->program);
    glUniform3fv(r->center, 1, geometry->center);
    glUniform1f(r->radius, geometry->radius);
    glUseProgram(0);
    glGenVertexArrays(1, &r->vao);
    glBindVertexArray(r->vao);
    if (geometry->indices) {
        glGenBuffers(1, &r->ebo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, r->ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(guint)*geometry->elements, geometry->indices, GL_STATIC_DRAW);
    }
    glGenBuffers(1, &r->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(GpVertex)*s->n_vertices, s->vertices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpVertex), (void*)offsetof(GpVertex, position));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GpVertex), (void*)offsetof(GpVertex, normal));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(GpVertex), (void*)offsetof(GpVertex, uv));
    for (int i=0; i<3; i++) glEnableVertexAttribArray(i);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    r->textures = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, delete_texture);
    glActiveTexture(GL_TEXTURE0);
    for (guint i=0; i<s->n_meshes; i++)
        if (!upload_texture(r->textures, s->meshes[i].texture)) return FALSE;
    return glGetError() == GL_NO_ERROR;
}

static void draw_range(const Renderer *r, guint first, guint count) {
    if (r->ebo) glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, (void*)(sizeof(guint)*first));
    else glDrawArrays(GL_TRIANGLES, first, count);
}

static void draw_visible(const Renderer *r, const Geometry *geometry, const GpMesh *mesh,
                         const ClipPlane *planes) {
    if (!planes || mesh->count < BLOCK_VERTICES*8) {
        draw_range(r,mesh->first,mesh->count);
        return;
    }
    // Merge consecutive blocks into runs. Bound CPU submission even for
    // unordered geometry by drawing the remaining tail after 64 runs.
    guint end = mesh->first+mesh->count;
    guint first = mesh->first, runs = 0;
    for (guint i=first; i<end && runs<64;) {
        guint block = i/BLOCK_VERTICES;
        guint next = MIN(end,(block+1)*BLOCK_VERTICES);
        if (!in_view(geometry->bounds+block,planes)) {
            if (first < i) {
                draw_range(r,first,i-first);
                runs++;
            }
            first = next;
        }
        i = next;
    }
    if (first<end) draw_range(r,first,end-first);
}

static void renderer_draw(const Renderer *r, const Geometry *geometry, const Camera *c, int w, int h) {
    const GpScene *s = geometry->scene;
    float rotation[9], projection[4];
    camera_rotation(c, rotation);
    camera_projection(c, w, h, projection);
    ClipPlane planes[4];
    gboolean cull = geometry->bounds && (c->zoom>1.2 || fabs(c->x)>w*.15 || fabs(c->y)>h*.15);
    if (cull) clip_planes(planes, rotation, projection);
    glUseProgram(r->program);
    glUniformMatrix3fv(r->rotation, 1, GL_FALSE, rotation);
    glUniform4fv(r->projection, 1, projection);
    glUniform1i(r->wire, c->wire);
    glEnable(GL_DEPTH_TEST);
    glBindVertexArray(r->vao);
    glActiveTexture(GL_TEXTURE0);
    if (c->wire) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    for (guint i=0; i<s->n_meshes; i++) {
        const GpMesh *m = s->meshes+i;
        GLuint tex = GPOINTER_TO_UINT(g_hash_table_lookup(r->textures, m->texture));
        glBindTexture(GL_TEXTURE_2D, tex);
        glUniform1i(r->textured, tex != 0);
        glUniform4fv(r->color, 1, m->color);
        draw_visible(r, geometry, m, cull ? planes : NULL);
    }
    if (c->wire) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    glDisable(GL_DEPTH_TEST);
}
