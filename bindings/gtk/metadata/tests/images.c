#include <gio/gio.h>
typedef struct { GCancellable *cancel; GHashTable *values; } Meta;
static void meta_add(Meta *m, const char *group, const char *key, const char *value) {
    g_assert_true(g_utf8_validate(value, -1, NULL));
    g_hash_table_replace(m->values, g_strconcat(group, "/", key, NULL), g_strdup(value));
}
#include "../images.h"
#define CHECK(key, value) g_assert_cmpstr(g_hash_table_lookup(m.values, key), ==, value)
int main(void) {
    Meta m = {g_cancellable_new(), g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free)};
    void *lib = dlopen("libexif.so.12", RTLD_LOCAL | RTLD_LAZY);
    for (int i = 0; i < 2; ++i) {
        meta_images(i ? "photo.jpg" : "photo.png", i ? "image/jpeg" : "image/png", &m);
        CHECK("Image/Dimensions", "320 × 180 px");
        CHECK("Image/Aspect ratio", "16:9");
        if (lib) {
            CHECK("EXIF/Manufacturer", "Glimpse");
            CHECK("EXIF/Camera model", "Studio");
            CHECK("EXIF/Date taken", "2026:03:09 13:15:00");
            CHECK("EXIF/ISO speed", "400");
        }
        if (i) CHECK("Image/Encoding", "Progressive");
        else CHECK("Image/Title", "Café");
        g_hash_table_remove_all(m.values);
    }
    if (lib) dlclose(lib);
    meta_images("photo.gif", "image/gif", &m);
    CHECK("Image/Dimensions", "320 × 180 px");
    g_hash_table_remove_all(m.values);
    meta_images("cut", "image/jpeg", &m);
    CHECK("Image/Dimensions", NULL);
    meta_images("utf8", "text/plain", &m);
    CHECK("Text/Encoding", "UTF-8 with BOM");
    CHECK("Text/Lines", "2");
    CHECK("Text/Words", "4");
    CHECK("Text/Line endings", "CRLF");
    meta_images("utf16", "text/plain", &m);
    CHECK("Text/Encoding", "UTF-16LE");
    CHECK("Text/Lines", "1");
    meta_images("large", "text/plain", &m);
    CHECK("Text/Characters", "1048575");
    CHECK("Text/Statistics", "First MiB only");
    g_hash_table_remove_all(m.values);
    meta_images("binary", "text/plain", &m);
    g_cancellable_cancel(m.cancel);
    meta_images("photo.png", "image/png", &m);
    g_assert_cmpuint(g_hash_table_size(m.values), ==, 0);
    g_object_unref(m.cancel);
    g_hash_table_unref(m.values);
    g_print("Metadata OK (libexif %s)\n", lib ? "enabled" : "unavailable");
}
