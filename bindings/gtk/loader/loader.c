#include "loader.h"
#include <string.h>

#define TEXT_LIMIT (1024u * 1024)
#define TEXT_PREFIX (64u * 1024)
#define IMAGE_LIMIT (32u * 1024 * 1024)
#define PIXEL_LIMIT 16000000
#define SIDE_LIMIT 16384

void gp_result_free(GpResult *r)
{
    if (!r)
        return;
    g_free(r->uri);
    g_free(r->name);
    g_free(r->mime);
    g_free(r->error);
    g_free(r->text);
    g_clear_object(&r->texture);
    g_clear_object(&r->pdf);
    g_free(r);
}

#include "image.h"
#include "documents.h"

static gboolean is_text(const char *s, gsize len)
{
    if (!g_utf8_validate(s, len, NULL))
        return FALSE;
    for (gsize i = 0; i < len; ++i)
        if (((guchar)s[i] < 32 && !strchr("\t\n\r\f", s[i])) || s[i] == 127)
            return FALSE;
    return TRUE;
}

static void read_content(GpResult *r, const char *path, GInputStream *stream, GCancellable *cancel,
                         GError **error)
{
    guint8 buf[16384];
    gsize n;
    if (!g_input_stream_read_all(stream, buf, sizeof buf, &n, cancel, error))
        return;
    int image = 0;
    if (n >= 8 && !memcmp(buf, "\x89PNG\r\n\x1a\n", 8))
        image = 2;
    else if (n >= 3 && !memcmp(buf, "\xff\xd8\xff", 3))
        image = 3;

    gboolean uncertain;
    g_autofree char *type = image ? NULL : g_content_type_guess(NULL, buf, n, &uncertain);
    if (image || !uncertain) {
        g_free(r->mime);
        r->mime = image ? g_strdup(image == 2 ? "image/png" : "image/jpeg")
                        : g_content_type_get_mime_type(type);
    }
    if (!image) {
        const char *suffix = strrchr(r->name, '.');
        g_autofree char *ext = g_ascii_strdown(suffix ? suffix : "", -1);
        gboolean riff = n >= 12 && !memcmp(buf, "RIFF", 4);
        gboolean mp4 = n >= 12 && !memcmp(buf + 4, "ftyp", 4);
        gboolean ogg = n >= 4 && !memcmp(buf, "OggS", 4);
        if (!strcmp(ext, ".glb") || !strcmp(ext, ".gltf") ||
            !strcmp(ext, ".obj") || !strcmp(ext, ".stl")) {
            r->kind = 6;
        } else if ((mp4 && (!strcmp(ext, ".m4a") || !memcmp(buf + 8, "M4A ", 4))) ||
                   (riff && !memcmp(buf + 8, "WAVE", 4)) ||
                   (ogg && strcmp(ext, ".ogv")) ||
                   (n >= 4 && (!memcmp(buf, "fLaC", 4) || !memcmp(buf, "ID3", 3))) ||
                   (n >= 2 && buf[0] == 255 && (buf[1] & 224) == 224 &&
                    (!strcmp(ext, ".mp3") || !strcmp(ext, ".aac")))) {
            r->kind = 5;
        } else if ((mp4 && (g_str_has_prefix(r->mime, "video/") ||
                            !strcmp(ext, ".mov") || !strcmp(ext, ".mp4") || !strcmp(ext, ".m4v"))) ||
                   (riff && !memcmp(buf + 8, "AVI ", 4)) || ogg ||
                   (n >= 4 && !memcmp(buf, "\x1a\x45\xdf\xa3", 4))) {
            r->kind = 4;
        }
        if (r->kind || document_preview(r, path, ext, cancel)) return;
    }
    if (!image && memchr(buf, 0, n))
        return;
    // A large log should cost only a few reads, regardless of its total size.
    guint limit = image ? IMAGE_LIMIT : r->size > TEXT_LIMIT ? TEXT_PREFIX : TEXT_LIMIT;
    g_autoptr(GByteArray) bytes = g_byte_array_new();
    while (n) {
        /* Recheck the actual byte count in case the file grew after stat. */
        if (image && (r->size > limit || bytes->len + n > limit)) {
            r->error = g_strdup("The image exceeds the 32 MiB preview limit.");
            return;
        }
        if (!image && bytes->len + n > limit) {
            g_byte_array_append(bytes, buf, limit - bytes->len);
            r->partial = TRUE;
            break;
        }
        g_byte_array_append(bytes, buf, n);
        if (!g_input_stream_read_all(stream, buf, MIN(sizeof buf, limit + 1 - bytes->len),
                                     &n, cancel, error))
            return;
    }
    if (image) {
        decode_image(r, image, bytes, cancel);
    } else {
        if (r->partial) {
            const char *end;
            const char *start = (const char *)bytes->data;
            if (!g_utf8_validate(start, bytes->len, &end)) {
                // A code point split by the read limit is the only allowed incomplete sequence.
                gsize remaining = bytes->len - (end - start);
                if (remaining > 3 || g_utf8_get_char_validated(end, remaining) != (gunichar)-2)
                    return;
                g_byte_array_set_size(bytes, end - start);
            }
        }
        g_byte_array_append(bytes, (const guint8 *)"", 1);
        const char *s = (const char *)bytes->data;
        if (!is_text(s, bytes->len - 1) || g_str_has_prefix(s, "%PDF-"))
            return;
        r->kind = 1;
        r->text = g_strdup(s + (g_str_has_prefix(s, "\xef\xbb\xbf") ? 3 : 0));
    }
}

static GFile *local_file(const char *input)
{
    const char *scheme = g_uri_peek_scheme(input);
    if (!scheme)
        return g_file_new_for_path(input);
    if (g_ascii_strcasecmp(scheme, "file"))
        return NULL;
    /* On Unix g_file_is_native alone also accepts file://other-host/… */
    g_autofree char *host = NULL;
    g_autofree char *path = g_filename_from_uri(input, &host, NULL);
    if (!path || (host && *host && g_ascii_strcasecmp(host, "localhost")))
        return NULL;
    return g_file_new_for_path(path);
}

static void load_file(GpResult *r, GCancellable *cancel)
{
    g_autoptr(GFile) file = local_file(r->uri);
    r->mime = g_strdup("application/octet-stream");
    r->size = -1;
    if (!file) {
        r->name = g_filename_display_basename(r->uri);
        r->error = g_strdup("Cannot preview a remote or invalid URI.");
        return;
    }
    g_free(r->uri);
    r->uri = g_file_get_uri(file);
    g_autofree char *path = g_file_get_path(file);
    r->name = g_filename_display_basename(path);
    g_autoptr(GError) error = NULL;
    g_autoptr(GFileInfo) info = g_file_query_info(file,
        "standard::type,standard::size,standard::fast-content-type",
        G_FILE_QUERY_INFO_NONE, cancel, &error);
    if (info) {
        const char *type = g_file_info_get_attribute_string(info,
            G_FILE_ATTRIBUTE_STANDARD_FAST_CONTENT_TYPE);
        if (type) {
            g_free(r->mime);
            r->mime = g_content_type_get_mime_type(type);
        }
        if (g_file_info_get_file_type(info) != G_FILE_TYPE_REGULAR) {
            r->error = g_strdup("Only regular files can be previewed.");
            return;
        }
        if (g_file_info_has_attribute(info, G_FILE_ATTRIBUTE_STANDARD_SIZE))
            r->size = g_file_info_get_size(info);
        g_autoptr(GFileInputStream) stream = g_file_read(file, cancel, &error);
        if (stream) {
            read_content(r, path, G_INPUT_STREAM(stream), cancel, &error);
            if (!error && !r->error && !r->kind && !g_cancellable_is_cancelled(cancel))
                extension_preview(r, path, cancel);
            g_input_stream_close(G_INPUT_STREAM(stream), NULL, NULL);
        }
    }
    if (error)
        r->error = g_strdup(error->message);
}

/* Only the main thread touches these two slots. Never enqueue a backlog of
 * obsolete decodes, even when a codec cannot stop mid-call. */
static GCancellable *active;
static GpResult *pending;

static void worker(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    (void)source;
    load_file(data, cancel);
    g_task_return_boolean(task, TRUE);
}

static void start_pending(void);

static void finished(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    (void)data;
    GTask *task = G_TASK(result);
    GpResult *r = g_task_get_task_data(task);
    gboolean deliver = g_task_propagate_boolean(task, NULL);
    g_clear_object(&active);
    if (deliver)
        gp_loaded(r);
    else
        gp_result_free(r);
    start_pending();
}

static void start_pending(void)
{
    if (active || !pending)
        return;
    active = g_cancellable_new();
    g_autoptr(GTask) task = g_task_new(NULL, active, finished, NULL);
    g_task_set_task_data(task, g_steal_pointer(&pending), NULL);
    g_task_run_in_thread(task, worker);
}

void gp_cancel(void)
{
    g_cancellable_cancel(active);
    g_clear_pointer(&pending, gp_result_free);
}

void gp_load(const char *uri_or_path, guint64 id)
{
    g_return_if_fail(uri_or_path != NULL);
    gp_cancel();
    pending = g_new0(GpResult, 1);
    pending->id = id;
    pending->uri = g_strdup(uri_or_path);
    start_pending();
}
