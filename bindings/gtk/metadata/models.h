#pragma once
#include <gio/gio.h>
#include <json-glib/json-glib.h>
#include <string.h>

/* Metadata only. Never resolve a URI, material library or texture reference.
 * Counts describe the file's declarations, before instancing or transforms. */
static void mm_number(Meta *m, const char *group, const char *key, guint64 value) {
    char text[32];
    g_snprintf(text, sizeof text, "%" G_GUINT64_FORMAT, value);
    meta_add(m, group, key, text);
}

static guint32 mm_le32(const guint8 *p) {
    guint32 value;
    memcpy(&value, p, sizeof value);
    return GUINT32_FROM_LE(value);
}

static JsonNode *mm_member(JsonObject *obj, const char *key) {
    return obj ? json_object_get_member(obj, key) : NULL;
}

static JsonObject *mm_object(JsonNode *node) {
    return node && JSON_NODE_HOLDS_OBJECT(node) ? json_node_get_object(node) : NULL;
}

static JsonArray *mm_array(JsonObject *obj, const char *key) {
    JsonNode *node = mm_member(obj, key);
    return node && JSON_NODE_HOLDS_ARRAY(node) ? json_node_get_array(node) : NULL;
}

static guint mm_len(JsonArray *array) {
    return array ? json_array_get_length(array) : 0;
}

static JsonObject *mm_item(JsonArray *array, guint index) {
    return index < mm_len(array) ? mm_object(json_array_get_element(array, index)) : NULL;
}

static const char *mm_string(JsonNode *node) {
    return node && json_node_get_value_type(node) == G_TYPE_STRING ? json_node_get_string(node) : NULL;
}

static guint mm_uint(JsonObject *obj, const char *name, guint fallback) {
    JsonNode *node = mm_member(obj, name);
    if (!node || json_node_get_value_type(node) != G_TYPE_INT64) return fallback;
    gint64 n = json_node_get_int(node);
    return n >= 0 && n < G_MAXUINT ? (guint)n : fallback;
}

/* Bound DOM amplification and nesting before allocating a JSON tree. */
static gboolean mm_json_budget(const char *data, gsize length) {
    gboolean quoted = FALSE;
    guint depth = 0, tokens = 0;
    for (gsize i = 0; i < length; i++) {
        char c = data[i];
        if (!c) return FALSE;
        if (quoted && c == '\\') { i++; continue; }
        if (c == '"') quoted = !quoted;
        if (quoted) continue;
        if (c == '{' || c == '[') {
            if (++depth > 48) return FALSE;
        } else if (c == '}' || c == ']') {
            if (!depth) return FALSE;
            depth--;
        } else if ((c == ',' || c == ':') && ++tokens > 65536) return FALSE;
    }
    return !depth && !quoted;
}

static void mm_geometry(Meta *m, JsonObject *root) {
    JsonArray *meshes = mm_array(root, "meshes");
    JsonArray *accessors = mm_array(root, "accessors");
    guint64 vertices = 0, triangles = 0, primitives = 0;
    gboolean known = TRUE;
    for (guint i = 0; i < mm_len(meshes); i++) {
        JsonArray *parts = mm_array(mm_item(meshes, i), "primitives");
        for (guint j = 0; j < mm_len(parts); j++) {
            if (g_cancellable_is_cancelled(m->cancel)) return;
            JsonObject *p = mm_item(parts, j);
            JsonObject *attr = mm_object(mm_member(p, "attributes"));
            guint pos = mm_uint(attr, "POSITION", G_MAXUINT);
            guint indices = mm_member(p,"indices") ? mm_uint(p, "indices", G_MAXUINT) : pos;
            guint n = mm_uint(mm_item(accessors, pos), "count", 0);
            guint count = mm_uint(mm_item(accessors, indices), "count", 0);
            guint mode = mm_uint(p, "mode", 4);
            primitives++;
            if (!n || !count || mode > 6) known = FALSE;
            vertices += n;
            if (mode == 4) triangles += count / 3;
            if ((mode == 5 || mode == 6) && count >= 3) triangles += count - 2;
        }
    }
    if (primitives) mm_number(m, "Geometry", "Primitives", primitives);
    if (primitives && known) {
        mm_number(m, "Geometry", "Vertices across primitives", vertices);
        mm_number(m, "Geometry", "Triangles", triangles);
    }
}

static void mm_gltf(Meta *m, const char *data, gsize length, gboolean binary) {
    if (!mm_json_budget(data, length)) return;
    g_autoptr(JsonParser) parser = json_parser_new();
    json_parser_set_strict(parser, TRUE);
    if (!json_parser_load_from_data(parser, data, length, NULL)) return;
    JsonObject *root = mm_object(json_parser_get_root(parser));
    JsonObject *asset = mm_object(mm_member(root, "asset"));
    const char *version = mm_string(mm_member(asset, "version"));
    if (!version || g_cancellable_is_cancelled(m->cancel)) return;
    meta_add(m, "3D model", "Format", binary ? "GLB" : "glTF");
    meta_add(m, "3D model", "glTF version", version);
    const char *generator = mm_string(mm_member(asset, "generator"));
    const char *rights = mm_string(mm_member(asset, "copyright"));
    if (generator) meta_add(m, "3D model", "Generator", generator);
    if (rights) meta_add(m, "3D model", "Copyright", rights);
    JsonArray *scenes = mm_array(root, "scenes");
    const char *name = mm_string(mm_member(mm_item(scenes, mm_uint(root, "scene", G_MAXUINT)), "name"));
    if (name) meta_add(m, "3D model", "Default scene", name);
    static const struct { const char *key, *label; } fields[] = {
        {"scenes","Scenes"}, {"nodes","Nodes"}, {"meshes","Meshes"},
        {"animations","Animations"}, {"skins","Skins"}, {"cameras","Cameras"},
        {"materials","Materials"}, {"textures","Textures"}, {"images","Images"},
        {"buffers","Buffers"}, {"accessors","Accessors"}
    };
    for (guint i=0; i<G_N_ELEMENTS(fields); i++) {
        guint n = mm_len(mm_array(root,fields[i].key));
        if (n) mm_number(m, i < 6 ? "3D model" : "3D resources", fields[i].label, n);
    }
    mm_geometry(m, root);
    guint64 bytes = 0;
    guint external = 0;
    for (int kind=0; kind<2; kind++) {
        JsonArray *items = mm_array(root,kind ? "images" : "buffers");
        for (guint i=0; i<mm_len(items); i++) {
            if (g_cancellable_is_cancelled(m->cancel)) return;
            JsonObject *obj = mm_item(items,i);
            const char *uri = mm_string(mm_member(obj, "uri"));
            if (uri && g_ascii_strncasecmp(uri, "data:", 5)) external++;
            if (!kind) bytes += mm_uint(obj, "byteLength", 0);
        }
    }
    if (bytes) {
        g_autofree char *size = g_format_size_full(bytes, G_FORMAT_SIZE_IEC_UNITS);
        meta_add(m, "3D resources", "Buffer size", size);
    }
    if (external) mm_number(m, "3D resources", "External references", external);
    JsonArray *extensions = mm_array(root, "extensionsUsed");
    g_autoptr(GString) list = g_string_new(NULL);
    for (guint i=0; i<mm_len(extensions) && list->len<512; i++) {
        const char *ext = mm_string(json_array_get_element(extensions,i));
        if (!ext || !*ext || strlen(ext)>128) continue;
        if (list->len) g_string_append(list,", ");
        g_string_append(list,ext);
    }
    if (list->len) meta_add(m,"3D resources","Extensions",list->str);
}

static void mm_text(Meta *m, char *data, gsize length, gboolean stl) {
    if (memchr(data,0,length)) return;
    guint vertices=0, normals=0, faces=0, objects=0, uv=0;
    char *end = data + length;
    for (char *p=data; p<end;) {
        if (g_cancellable_is_cancelled(m->cancel)) return;
        char *line = p;
        p = memchr(line,'\n',end-line);
        if (p) *p++ = 0;
        else p = end;
        while (g_ascii_isspace(*line)) line++;
        if (stl) {
            if (!strncmp(line,"facet",5) && g_ascii_isspace(line[5])) faces++;
            if (!strncmp(line,"vertex",6) && g_ascii_isspace(line[6])) vertices++;
        } else if (*line && g_ascii_isspace(line[1])) {
            if (*line == 'v') vertices++;
            if (*line == 'f') faces++;
            if (*line == 'o') objects++;
        } else if (*line == 'v' && line[1] && g_ascii_isspace(line[2])) {
            if (line[1] == 'n') normals++;
            if (line[1] == 't') uv++;
        }
    }
    if (!vertices || (stl && (!faces || vertices != 3*faces))) return;
    meta_add(m, "3D model", "Format", stl ? "ASCII STL" : "Wavefront OBJ");
    if (objects) mm_number(m, "3D model", "Objects", objects);
    mm_number(m, "Geometry", "Vertices", vertices);
    if (faces) mm_number(m, "Geometry", stl ? "Triangles" : "Faces", faces);
    if (normals) mm_number(m,"Geometry","Normals",normals);
    if (uv) mm_number(m,"Geometry","UV coordinates",uv);
}

static void meta_models(const char *path, Meta *m) {
    const char *ext = strrchr(path,'.');
    if (!ext || g_cancellable_is_cancelled(m->cancel)) return;
    gboolean glb = !g_ascii_strcasecmp(ext,".glb");
    gboolean gltf = !g_ascii_strcasecmp(ext,".gltf");
    gboolean stl = !g_ascii_strcasecmp(ext,".stl");
    if (!glb && !gltf && !stl && g_ascii_strcasecmp(ext,".obj")) return;
    g_autoptr(GFile) file = g_file_new_for_path(path);
    g_autoptr(GFileInfo) info = g_file_query_info(file,"standard::type,standard::size",
        G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,m->cancel,NULL);
    if (!info || g_file_info_get_file_type(info) != G_FILE_TYPE_REGULAR) return;
    goffset length = g_file_info_get_size(info);
    if (length <= 0) return;
    g_autoptr(GFileInputStream) stream = g_file_read(file,m->cancel,NULL);
    if (!stream) return;
    GInputStream *in = G_INPUT_STREAM(stream);
    guint8 header[84];
    gsize got = 0;
    if (glb) {
        if (length < 20 || !g_input_stream_read_all(in,header,20,&got,m->cancel,NULL) ||
            got != 20 || memcmp(header,"glTF",4) || mm_le32(header+4) != 2 ||
            mm_le32(header+8) != length || memcmp(header+16,"JSON",4)) return;
        guint32 chunk = mm_le32(header+12);
        if (!chunk || (chunk & 3) || chunk > length-20) return;
        length = chunk;
    } else if (stl && length >= 84) {
        if (!g_input_stream_read_all(in,header,84,&got,m->cancel,NULL) || got != 84) return;
        guint32 triangles = mm_le32(header+80);
        if (length == 84 + 50*(goffset)triangles) {
            meta_add(m,"3D model","Format","Binary STL");
            mm_number(m,"Geometry","Triangles",triangles);
            return;
        }
        if (!g_seekable_seek(G_SEEKABLE(stream),0,G_SEEK_SET,m->cancel,NULL)) return;
    }
    if (length > (glb || gltf ? 2 : 16)*1024*1024) return;
    g_autofree char *data = g_malloc(length+1);
    if (!g_input_stream_read_all(in,data,length,&got,m->cancel,NULL) || got != (gsize)length) return;
    data[got] = 0;
    if (glb || gltf) mm_gltf(m,data,got,glb);
    else mm_text(m,data,got,stl);
}
