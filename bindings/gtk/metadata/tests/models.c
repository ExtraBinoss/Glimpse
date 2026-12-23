#include <gio/gio.h>
typedef struct {
    GCancellable *cancel;
    GHashTable *values;
} Meta;

static void meta_add(Meta *m,const char *group,const char *key,const char *value) {
    g_assert(group && *group);
    g_hash_table_replace(m->values,g_strdup(key),g_strdup(value));
}
#include "../models.h"

static void scan(Meta *m, const char *path, const char *format) {
    g_hash_table_remove_all(m->values);
    meta_models(path,m);
    if (!format) g_assert_cmpuint(g_hash_table_size(m->values),==,0);
    else g_assert_cmpstr(g_hash_table_lookup(m->values,"Format"),==,format);
}

int main(void) {
    Meta m = { g_cancellable_new(), g_hash_table_new_full(g_str_hash,g_str_equal,g_free,g_free) };
    scan(&m,"triangle.glb","GLB");
    g_assert_cmpstr(g_hash_table_lookup(m.values,"Triangles"),==,"1");
    g_assert_cmpstr(g_hash_table_lookup(m.values,"Nodes"),==,"2");
    g_assert_cmpstr(g_hash_table_lookup(m.values,"Textures"),==,"1");
    scan(&m,"broken.glb",NULL);
    scan(&m,"remote.gltf","glTF");
    g_assert_cmpstr(g_hash_table_lookup(m.values,"External references"),==,"1");
    scan(&m,"inline.gltf","glTF");
    g_assert_null(g_hash_table_lookup(m.values,"External references"));
    scan(&m,"triangle.obj","Wavefront OBJ");
    g_assert_cmpstr(g_hash_table_lookup(m.values,"Vertices"),==,"3");
    scan(&m,"oversize.obj",NULL);
    scan(&m,"triangle.stl","Binary STL");
    scan(&m,"broken.stl",NULL);
    scan(&m,"ascii.stl","ASCII STL");
    scan(&m,"deep.gltf",NULL);
    scan(&m,"oversize.gltf",NULL);
    scan(&m,"types.gltf","glTF");
    scan(&m,"strips.GLTF","glTF");
    g_assert_cmpstr(g_hash_table_lookup(m.values,"Triangles"),==,"6");
    g_assert_cmpstr(g_hash_table_lookup(m.values,"Default scene"),==,"Café");
    g_assert_cmpstr(g_hash_table_lookup(m.values,"Generator"),==,"Test");
    g_assert_cmpstr(g_hash_table_lookup(m.values,"Extensions"),==,"TEST_light");
    g_cancellable_cancel(m.cancel);
    scan(&m,"triangle.glb",NULL);
    g_hash_table_unref(m.values);
    g_object_unref(m.cancel);
    g_print("3D metadata OK\n");
}
