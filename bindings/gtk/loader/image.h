#pragma once
static void check_size(GdkPixbufLoader *loader, int width, int height, gpointer data)
{
    gboolean *rejected = data;
    if (width <= 0 || height <= 0 || width > SIDE_LIMIT || height > SIDE_LIMIT ||
        (gint64)width * height > PIXEL_LIMIT) {
        *rejected = TRUE;
        gdk_pixbuf_loader_set_size(loader, 1, 1);
    }
}

/* Some decoders return a partial image at EOF. Require an end marker,
 * allowing trailing data such as the video in a motion photo. */
static gboolean has_end_marker(int kind, const GByteArray *bytes)
{
    const char *marker = kind == 2 ? "IEND\xae\x42\x60\x82" : "\xff\xd9";
    guint len = kind == 2 ? 8 : 2;
    if (bytes->len < len) return FALSE;
    const guint8 *last = bytes->data + bytes->len - len;
    if (!memcmp(last, marker, len)) return TRUE;
    /* A motion photo can have megabytes of video after the image. */
    const guint8 *p = bytes->data;
    while (p < last) {
        p = memchr(p, (guint8)marker[0], last - p);
        if (!p) break;
        if (!memcmp(p, marker, len)) return TRUE;
        p++;
    }
    return FALSE;
}

static void decode_image(GpResult *r, int kind, GByteArray *bytes, GCancellable *cancel)
{
    g_autoptr(GError) error = NULL;
    if (g_cancellable_is_cancelled(cancel)) return;
    if (!has_end_marker(kind, bytes)) {
        r->error = g_strdup("The image is incomplete.");
        return;
    }
    g_autoptr(GdkPixbufLoader) loader =
        gdk_pixbuf_loader_new_with_type(kind == 2 ? "png" : "jpeg", &error);
    gboolean rejected = FALSE;
    if (loader) {
        g_signal_connect(loader, "size-prepared", G_CALLBACK(check_size), &rejected);
        const guint chunk = 128 * 1024;
        for (guint pos = 0; pos < bytes->len; pos += chunk) {
            if (g_cancellable_is_cancelled(cancel) ||
                !gdk_pixbuf_loader_write(loader, bytes->data + pos,
                                         MIN(chunk, bytes->len - pos), &error) ||
                rejected)
                break;
        }
        gdk_pixbuf_loader_close(loader, error ? NULL : &error);
    }
    if (g_cancellable_is_cancelled(cancel))
        return;
    if (rejected) {
        r->error = g_strdup("Image previews are limited to 16 megapixels and 16,384 pixels per side.");
    } else if (error) {
        r->error = g_strdup(error->message);
    } else {
        GdkPixbuf *pixbuf = gdk_pixbuf_loader_get_pixbuf(loader);
        if (!pixbuf) {
            r->error = g_strdup("Cannot read this image.");
            return;
        }
        const char *orientation = gdk_pixbuf_get_option(pixbuf, "orientation");
        g_autoptr(GdkPixbuf) oriented = orientation && strcmp(orientation, "1")
            ? gdk_pixbuf_apply_embedded_orientation(pixbuf) : g_object_ref(pixbuf);
        if (g_cancellable_is_cancelled(cancel)) return;
        GdkMemoryFormat format = gdk_pixbuf_get_has_alpha(oriented)
                               ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8;
        /* The decoder is closed. Hold its final buffer for the texture lifetime
         * instead of copying mutable pixbufs into a second pixel allocation. */
        g_autoptr(GBytes) pixels = g_bytes_new_with_free_func(
            gdk_pixbuf_read_pixels(oriented), gdk_pixbuf_get_byte_length(oriented),
            g_object_unref, g_object_ref(oriented));
        r->texture = gdk_memory_texture_new(gdk_pixbuf_get_width(oriented),
            gdk_pixbuf_get_height(oriented), format, pixels,
            gdk_pixbuf_get_rowstride(oriented));
        r->kind = kind;
    }
}
