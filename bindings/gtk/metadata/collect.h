#pragma once
#include <gio/gio.h>
#include <json-glib/json-glib.h>
#include <string.h>

typedef struct {
    char *section, *key, *value;
} Field;
typedef struct {
    GCancellable *cancel;
    char *uri, *mime;
    GPtrArray *rows;
} Meta;

static void field_free(gpointer data) {
    Field *f = data;
    g_free(f->section); g_free(f->key); g_free(f->value); g_free(f);
}
static void meta_free(gpointer data) {
    Meta *m = data;
    g_ptr_array_unref(m->rows);
    g_free(m->mime); g_free(m->uri); g_free(m);
}

static char *display_string(const char *s, gsize limit) {
    g_autofree char *clean = g_utf8_make_valid(s, strnlen(s, limit * 4 + 1));
    g_strstrip(g_strdelimit(clean, "\r\n\t", ' '));
    if ((gsize)g_utf8_strlen(clean, -1) <= limit) return g_steal_pointer(&clean);
    *g_utf8_offset_to_pointer(clean, limit) = 0;
    return g_strconcat(clean, "…", NULL);
}

static void meta_add(Meta *m, const char *section, const char *label, const char *value) {
    if (!value || !*value || m->rows->len >= 256 || g_cancellable_is_cancelled(m->cancel)) return;
    Field *f = g_new(Field, 1);
    f->section = display_string(section, 72);
    f->key = display_string(label, 96);
    g_autoptr(GDateTime) stamp = NULL;
    if (!strcmp(label,"Created") || !strcmp(label,"Modified"))
        stamp = g_date_time_new_from_iso8601(value,NULL);
    if (stamp) {
        g_autoptr(GDateTime) local = g_date_time_to_local(stamp);
        f->value = g_date_time_format(local,"%d/%m/%Y · %H:%M:%S");
    } else f->value = display_string(value, 1024);
    g_ptr_array_add(m->rows, f);
}

#include "models.h"
#include "images.h"
#include "media.h"

static void add_date(Meta *m, GFileInfo *info, const char *key, const char *label) {
    if (!g_file_info_has_attribute(info, key)) return;
    g_autoptr(GDateTime) date = g_date_time_new_from_unix_local(g_file_info_get_attribute_uint64(info, key));
    if (!date) return;
    g_autofree char *value = g_date_time_format(date, "%d/%m/%Y · %H:%M:%S");
    meta_add(m, "Dates", label, value);
}

static void collect(Meta *m) {
    g_autofree char *host = NULL;
    g_autofree char *path = g_filename_from_uri(m->uri, &host, NULL);
    if (!path || (host && *host && g_ascii_strcasecmp(host,"localhost"))) return;
    g_autoptr(GFile) file = g_file_new_for_path(path);
    g_autoptr(GFileInfo) info = g_file_query_info(file,
        "standard::*,time::*,owner::*,unix::*,access::*,metadata::*,selinux::*",
        G_FILE_QUERY_INFO_NONE, m->cancel, NULL);
    if (!info) return;
    if (g_file_info_get_file_type(info) == G_FILE_TYPE_REGULAR) {
        meta_models(path, m);
        meta_images(path, m->mime, m);
        meta_media(path, m->mime, m);
    }
    add_date(m, info, "time::created", "Created");
    add_date(m, info, "time::modified", "Modified");
    add_date(m, info, "time::access", "Last accessed");
    add_date(m, info, "time::changed", "Attributes changed");
    meta_add(m,"Access","Owner",g_file_info_get_attribute_string(info,"owner::user"));
    meta_add(m,"Access","Group",g_file_info_get_attribute_string(info,"owner::group"));
    guint mode = g_file_info_get_attribute_uint32(info,"unix::mode");
    g_autofree char *rights = g_strdup_printf("%04o",mode & 07777);
    meta_add(m,"Access","Permissions",rights);
    g_autofree char *allocated = g_format_size_full(g_file_info_get_attribute_uint64(info,"standard::allocated-size"),G_FORMAT_SIZE_LONG_FORMAT);
    meta_add(m,"Storage","Size on disk",allocated);
    const char *attrs[][2] = {{"unix::inode","Inode"},{"unix::device","Device"},
        {"unix::nlink","Hard links"},{"standard::symlink-target","Link target"},
        {"selinux::context","SELinux"}};
    for (guint i = 0; i < G_N_ELEMENTS(attrs); i++) {
        g_autofree char *v = g_file_info_get_attribute_as_string(info,attrs[i][0]);
        meta_add(m,"Storage",attrs[i][1],v);
    }
    g_auto(GStrv) keys = g_file_info_list_attributes(info,"metadata");
    for (guint i=0; keys && keys[i]; ++i) {
        g_autofree char *v = g_file_info_get_attribute_as_string(info, keys[i]);
        meta_add(m,"Desktop",keys[i]+10,v);
    }
}
