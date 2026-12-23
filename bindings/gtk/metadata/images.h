#pragma once

#include <dlfcn.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <sys/stat.h>
#include <unistd.h>

/* Metadata only. Never invoke an image decoder for the properties panel. */
static guint32 mi_be32(const guint8 *p) {
    guint32 n;
    memcpy(&n, p, sizeof n);
    return GUINT32_FROM_BE(n);
}

static guint mi_be16(const guint8 *p) {
    return p[0]*256u + p[1];
}

static void mi_number(Meta *m, const char *group, const char *key, guint n) {
    char value[24];
    g_snprintf(value, sizeof value, "%u", n);
    meta_add(m, group, key, value);
}

static void mi_dimensions(Meta *m, guint w, guint h, guint bits) {
    if (!w || !h) return;
    char value[64];
    g_snprintf(value, sizeof value, "%u × %u px", w, h);
    meta_add(m, "Image", "Dimensions", value);
    g_snprintf(value, sizeof value, "%.2f MP", (double)w*h/1e6);
    meta_add(m, "Image", "Megapixels", value);
    guint a = w, b = h;
    while (b) { guint r = a%b; a = b; b = r; }
    g_snprintf(value, sizeof value, "%u:%u", w/a, h/a);
    meta_add(m, "Image", "Aspect ratio", value);
    if (bits) {
        g_snprintf(value, sizeof value, "%u bits per channel", bits);
        meta_add(m, "Image", "Bit depth", value);
    }
}

/* Optional libexif.so.12 ABI. Keep the opaque objects and callbacks local to
 * the worker, and do not manufacture default tags for absent fields. */
typedef struct {
    Meta *meta;
    int (*ifd)(void *);
    void *(*entry)(void *, int);
    const char *(*value)(void *, char *, unsigned int);
} MiExif;

static void mi_tags(void *content, void *user) {
    MiExif *api = user;
    int ifd = api->ifd(content);
    if (ifd != 0 && ifd != 2 && ifd != 3) return; // Skip thumbnails and interoperability.
    static const struct { int tag; const char *label; } fields[] = {
        {0x010f, "Manufacturer"}, {0x0110, "Camera model"}, {0x0112, "Orientation"},
        {0x0131, "Software"}, {0x0132, "Date modified"}, {0x013b, "Artist"},
        {0x8298, "Copyright"}, {0x010e, "Description"}, {0x9003, "Date taken"},
        {0x9004, "Date digitized"}, {0xa434, "Lens"}, {0xa433, "Lens manufacturer"},
        {0x829a, "Exposure time"}, {0x829d, "Aperture"}, {0x8827, "ISO speed"},
        {0x920a, "Focal length"}, {0xa405, "35 mm equivalent"}, {0x9204, "Exposure compensation"},
        {0x8822, "Exposure program"}, {0x9207, "Metering mode"}, {0x9209, "Flash"},
        {0xa403, "White balance"}, {0xa001, "Color space"},
        {0x011a, "Horizontal resolution"}, {0x011b, "Vertical resolution"},
        {0x0128, "Resolution unit"}, {1, "North / South"}, {2, "Latitude"},
        {3, "East / West"}, {4, "Longitude"}, {5, "Altitude reference"},
        {6, "Altitude"}, {0x1d, "GPS date"}
    };
    for (guint i = 0; i < G_N_ELEMENTS(fields); ++i) {
        if (g_cancellable_is_cancelled(api->meta->cancel)) return;
        if ((ifd == 3) != (fields[i].tag < 256)) continue;
        void *entry = api->entry(content, fields[i].tag);
        char value[512] = {0};
        if (entry && api->value(entry, value, sizeof value) && *value) {
            g_autofree char *text = g_utf8_make_valid(value, -1);
            meta_add(api->meta, ifd == 3 ? "GPS" : "EXIF", fields[i].label, g_strstrip(text));
        }
    }
}

static void mi_exif(Meta *m, const guint8 *data, guint size) {
    if (size < 14 || size > 65536 || memcmp(data, "Exif\0\0", 6)) return;
    void *lib = dlopen("libexif.so.12", RTLD_LOCAL | RTLD_LAZY);
    if (!lib) return;
    void *(*create)(void) = dlsym(lib, "exif_data_new");
    void (*unset)(void *, int) = dlsym(lib, "exif_data_unset_option");
    void (*load)(void *, const guint8 *, unsigned) = dlsym(lib, "exif_data_load_data");
    void (*each)(void *, void (*)(void *, void *), void *) = dlsym(lib, "exif_data_foreach_content");
    void (*release)(void *) = dlsym(lib, "exif_data_unref");
    MiExif api = {m, dlsym(lib, "exif_content_get_ifd"), dlsym(lib, "exif_content_get_entry"),
                  dlsym(lib, "exif_entry_get_value")};
    if (create && unset && load && each && release && api.ifd && api.entry && api.value) {
        void *exif = create();
        if (exif) {
            unset(exif, 2); // EXIF_DATA_OPTION_FOLLOW_SPECIFICATION
            load(exif, data, size);
            each(exif, mi_tags, &api);
            release(exif);
        }
    }
    dlclose(lib);
}

static void mi_png(Meta *m, const guint8 *p, gsize n) {
    if (n < 33 || mi_be32(p+8) != 13 || memcmp(p+12, "IHDR", 4)) return;
    meta_add(m, "Image", "Format", "PNG");
    mi_dimensions(m, mi_be32(p+16), mi_be32(p+20), p[24]);
    const char *models[] = {"Grayscale", NULL, "RGB", "Palette", "Grayscale + alpha", NULL, "RGB + alpha"};
    if (p[25] < G_N_ELEMENTS(models) && models[p[25]])
        meta_add(m, "Image", "Color model", models[p[25]]);
    meta_add(m, "Image", "Interlacing", p[28] ? "Adam7" : "No");
    gboolean exif = FALSE;
    guint notes = 0;
    for (gsize i = 33; i + 12 <= n && !g_cancellable_is_cancelled(m->cancel);) {
        guint size = mi_be32(p+i);
        const guint8 *tag = p+i+4, *v = p+i+8;
        if (size > n-i-12) break;
        if (!memcmp(tag, "eXIf", 4) && !exif && size <= 65530) {
            g_autofree guint8 *buffer = g_malloc(size+6);
            memcpy(buffer, "Exif\0\0", 6);
            memcpy(buffer+6, v, size);
            mi_exif(m, buffer, size+6);
            exif = TRUE;
        } else if (notes < 16 && !memcmp(tag, "tEXt", 4) && size <= 4096) {
            const guint8 *split = memchr(v, 0, size);
            if (split && split > v && split-v <= 79 && split+1 < v+size) {
                g_autofree char *key = g_convert((const char *)v, split-v, "UTF-8", "ISO-8859-1", NULL,NULL,NULL);
                g_autofree char *text = g_convert((const char *)split+1, v+size-split-1, "UTF-8", "ISO-8859-1", NULL,NULL,NULL);
                if (key && text) meta_add(m, "Image", key, text);
                ++notes;
            }
        } else if (size == 9 && !memcmp(tag, "pHYs", 4) && v[8] == 1) {
            char dpi[64];
            g_snprintf(dpi, sizeof dpi, "%.1f × %.1f dpi", mi_be32(v)*.0254, mi_be32(v+4)*.0254);
            meta_add(m, "Image", "Resolution", dpi);
        } else if (!memcmp(tag, "sRGB", 4)) {
            meta_add(m, "Image", "Profile", "sRGB");
        } else if (size == 8 && !memcmp(tag, "acTL", 4)) {
            mi_number(m, "Image", "Animation frames", mi_be32(v));
        } else if (!memcmp(tag, "IEND", 4)) break;
        i += size + 12;
    }
}

static void mi_jpeg(Meta *m, const guint8 *p, gsize n) {
    gboolean exif = FALSE;
    meta_add(m, "Image", "Format", "JPEG");
    for (gsize i = 2; i + 4 <= n && p[i] == 0xff && !g_cancellable_is_cancelled(m->cancel);) {
        guint tag = p[i+1];
        if (tag == 0xff) { ++i; continue; }
        if (tag == 0xda || tag == 0xd9) break;
        guint len = mi_be16(p+i+2);
        if (len < 2 || len > n-i-2) break;
        const guint8 *v = p+i+4;
        if (tag == 0xe1 && !exif && len >= 16 && !memcmp(v, "Exif\0\0", 6)) {
            mi_exif(m, v, len-2);
            exif = TRUE;
        } else if (tag >= 0xc0 && tag <= 0xcf && tag != 0xc4 && tag != 0xc8 && tag != 0xcc && len >= 8) {
            mi_dimensions(m, mi_be16(v+3), mi_be16(v+1), v[0]);
            mi_number(m, "Image", "Components", v[5]);
            meta_add(m, "Image", "Encoding", tag == 0xc2 ? "Progressive" : "Sequential");
        } else if (tag == 0xe2 && len >= 16 && !memcmp(v, "ICC_PROFILE\0", 12) && v[12] == 1) {
            meta_add(m, "Image", "ICC profile", "Embedded");
        }
        i += len + 2;
    }
}

static void mi_text(Meta *m, const guint8 *data, gsize n, gboolean partial) {
    const char *encoding = "UTF-8";
    const char *p = (const char *)data;
    g_autofree char *converted = NULL;
    if (n >= 2 && (mi_be16(data) == 0xfffe || mi_be16(data) == 0xfeff)) {
        encoding = data[0] == 0xff ? "UTF-16LE" : "UTF-16BE";
        converted = g_convert(p+2, n-2, "UTF-8", encoding, NULL, &n, NULL);
        if (!converted) return;
        p = converted;
    } else if (n >= 3 && !memcmp(data, "\xef\xbb\xbf", 3)) {
        encoding = "UTF-8 with BOM";
        p += 3;
        n -= 3;
    }
    const char *end;
    if (!g_utf8_validate(p, n, &end) &&
        (!partial || g_utf8_get_char_validated(end, p+n-end) != (gunichar)-2)) return;
    guint words = 0, characters = 0, lines = 0, endings = 0;
    gboolean in_word = FALSE;
    for (const char *q = p; q < end; q = g_utf8_next_char(q)) {
        if (!(characters % 4096) && g_cancellable_is_cancelled(m->cancel)) return;
        gunichar c = g_utf8_get_char(q);
        if (c < 32 && !g_unichar_isspace(c)) return;
        ++characters;
        gboolean word = !g_unichar_isspace(c);
        if (word && !in_word) ++words;
        in_word = word;
        if (c == '\r') {
            ++lines;
            endings |= q+1 < end && q[1] == '\n' ? 2 : 4;
        } else if (c == '\n' && (q == p || q[-1] != '\r')) {
            ++lines;
            endings |= 1;
        }
    }
    if (end > p && end[-1] != '\r' && end[-1] != '\n') ++lines;
    if (partial) meta_add(m, "Text", "Statistics", "First MiB only");
    meta_add(m, "Text", "Encoding", encoding);
    mi_number(m, "Text", "Lines", lines);
    mi_number(m, "Text", "Words", words);
    mi_number(m, "Text", "Characters", characters);
    if (endings) meta_add(m, "Text", "Line endings",
        endings == 1 ? "LF" : endings == 2 ? "CRLF" : endings == 4 ? "CR" : "Mixed");
}

static void meta_images(const char *path, const char *mime, Meta *m) {
    if (!path || !mime || g_cancellable_is_cancelled(m->cancel)) return;
    gboolean text = g_str_has_prefix(mime, "text/") || g_str_has_suffix(mime, "+json") ||
        g_str_has_suffix(mime, "+xml") || !strcmp(mime, "application/json") ||
        !strcmp(mime, "application/xml") || !strcmp(mime, "application/javascript") ||
        !strcmp(mime, "application/x-empty") || !strcmp(mime, "application/octet-stream");
    if (!text && !g_str_has_prefix(mime, "image/")) return;
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) return;
    struct stat st;
    const gsize limit = 1024*1024;
    g_autofree guint8 *bytes = NULL;
    gsize n = 0;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        bytes = g_malloc(limit);
        while (n < limit && !g_cancellable_is_cancelled(m->cancel)) {
            ssize_t count = read(fd, bytes+n, MIN(limit-n, 65536u));
            if (count < 0) g_clear_pointer(&bytes, g_free);
            if (count <= 0) break;
            n += count;
        }
    }
    close(fd);
    if (!bytes || g_cancellable_is_cancelled(m->cancel)) return;
    if (n >= 8 && !memcmp(bytes, "\x89PNG\r\n\x1a\n", 8))
        mi_png(m, bytes, n);
    else if (n >= 3 && !memcmp(bytes, "\xff\xd8\xff", 3))
        mi_jpeg(m, bytes, n);
    else if (n >= 10 && (!memcmp(bytes, "GIF87a", 6) || !memcmp(bytes, "GIF89a", 6)))
        mi_dimensions(m, bytes[6]+256*bytes[7], bytes[8]+256*bytes[9], 0);
    else if (text) mi_text(m, bytes, n, st.st_size > (gint64)n);
}
