#define _POSIX_C_SOURCE 200809L
#include "formats.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dlfcn.h>
#include <math.h>
#include <string.h>
#include <json-glib/json-glib.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#define TEXT_MAX (256u * 1024)
#define DOCUMENT_MAX (32u * 1024 * 1024)
#define OUTPUT_MAX (1024u * 1024)

enum Format { OTHER, MARKDOWN, CSV, JSON, PDF, FONT, ZIP, TAR, TGZ };

static enum Format identify(const char *path, const char *mime)
{
    g_autofree char *name = g_ascii_strdown(path, -1);
    if (!mime) mime = "";
    if (g_str_has_suffix(name, ".md") || g_str_has_suffix(name, ".markdown") ||
        !strcmp(mime, "text/markdown")) return MARKDOWN;
    if (g_str_has_suffix(name, ".csv") || !strcmp(mime, "text/csv")) return CSV;
    if (g_str_has_suffix(name, ".json") || !strcmp(mime, "application/json")) return JSON;
    if (g_str_has_suffix(name, ".pdf") || !strcmp(mime, "application/pdf")) return PDF;
    if (g_str_has_suffix(name, ".otf") || g_str_has_suffix(name, ".ttf") ||
        !strcmp(mime, "font/otf") || !strcmp(mime, "font/ttf")) return FONT;
    if (g_str_has_suffix(name, ".zip") || !strcmp(mime, "application/zip")) return ZIP;
    if (g_str_has_suffix(name, ".tgz") || g_str_has_suffix(name, ".tar.gz") ||
        !strcmp(mime, "application/x-compressed-tar")) return TGZ;
    if (g_str_has_suffix(name, ".tar") || !strcmp(mime, "application/x-tar")) return TAR;
    return OTHER;
}

static GByteArray *bounded_read(GInputStream *stream, guint limit, GCancellable *cancel)
{
    g_autoptr(GByteArray) bytes = g_byte_array_new();
    guint8 buf[16384];
    for (;;) {
        gssize n = g_input_stream_read(stream, buf, sizeof buf, cancel, NULL);
        if (n < 0 || bytes->len + n > limit) return NULL;
        if (!n) break;
        g_byte_array_append(bytes, buf, n);
    }
    if (!bytes->len) return NULL;
    return g_steal_pointer(&bytes);
}

/* Plain text only: never load HTML, media, scripts, or link targets. */
static char *markdown(char *source)
{
    g_autoptr(GString) out = g_string_new(NULL);
    gboolean code = FALSE;
    char *line;
    while (source) {
        line = source;
        source = strchr(line, '\n');
        if (source) *source++ = 0;
        g_strchomp(line);
        if (g_str_has_prefix(line, "```")) {
            code = !code;
            continue;
        }
        if (code) {
            g_string_append(out, "    ");
        } else {
            gsize depth = strspn(line, "#");
            if (depth && depth <= 6 && line[depth] == ' ') {
                line += depth + 1;
                if (out->len) g_string_append_c(out, '\n');
            } else if ((*line == '-' || *line == '*' || *line == '+') && line[1] == ' ') {
                g_string_append(out, "  •  ");
                line += 2;
            } else if (g_str_has_prefix(line, "> ")) {
                g_string_append(out, "  │  ");
                line += 2;
            }
        }
        g_string_append(out, line);
        if (source) g_string_append_c(out, '\n');
        if (out->len > OUTPUT_MAX) return NULL;
    }
    return g_string_free(g_steal_pointer(&out), FALSE);
}

static char *pretty_json(const char *source)
{
    g_autoptr(JsonParser) parser = json_parser_new();
#if JSON_CHECK_VERSION(1, 10, 0)
    json_parser_set_strict(parser, TRUE);
#endif
    if (!json_parser_load_from_data(parser, source, -1, NULL) || !json_parser_get_root(parser))
        return NULL;
    g_autoptr(JsonGenerator) generator = json_generator_new();
    json_generator_set_root(generator, json_parser_get_root(parser));
    json_generator_set_pretty(generator, TRUE);
    json_generator_set_indent(generator, 2);
    gsize length;
    g_autofree char *data = json_generator_to_data(generator, &length);
    return data && length <= OUTPUT_MAX ? g_steal_pointer(&data) : NULL;
}

/* Quoted fields may span lines and contain doubled quotes. Values stay literal. */
static char *table(const char *source)
{
    g_autoptr(GString) out = g_string_new(NULL);
    const char *p = source;
    char separator = ',';
    gboolean quoted = FALSE;
    for (; *p && *p != '\n'; p++) {
        if (*p == '"') quoted = !quoted;
        if (!quoted && (*p == ';' || *p == ',')) {
            separator = *p;
            break;
        }
    }
    p = source;
    guint rows = 0, columns = 0;
    while (*p) {
        guint fields = 0;
        for (;;) {
            if (++fields > 128) return NULL;
            if (fields > 1) g_string_append(out, "  │  ");
            if (*p == '"') {
                p++;
                while (*p) {
                    if (*p == '"' && p[1] != '"') break;
                    if (*p == '"') p++;
                    if (*p == '\n') g_string_append(out, " ↵ ");
                    else if (*p != '\r') g_string_append_c(out, *p);
                    p++;
                }
                if (*p != '"') return NULL;
                p++;
            } else {
                while (*p && *p != separator && *p != '\r' && *p != '\n') {
                    if (*p == '"') return NULL;
                    g_string_append_c(out, *p++);
                }
            }
            if (*p != separator) break;
            p++;
        }
        if (*p && *p != '\r' && *p != '\n') return NULL;
        if (*p == '\r') p++;
        if (*p == '\n') p++;
        if (!rows) columns = fields;
        if (fields != columns || ++rows > 4096 || out->len > OUTPUT_MAX) return NULL;
        g_string_append_c(out, '\n');
    }
    return rows ? g_string_free(g_steal_pointer(&out), FALSE) : NULL;
}

/* These optional system libraries may be installed without their development files.
 * Keep modules resident: Poppler registers GObject classes for the process lifetime. */
static void *module(gsize *slot, const char *name)
{
    if (g_once_init_enter(slot)) {
        void *lib = dlopen(name, RTLD_LOCAL | RTLD_NOW);
        g_once_init_leave(slot, lib ? (gsize)lib : 1);
    }
    return *slot == 1 ? NULL : (void *)*slot;
}

#define RESOLVE(result, symbol, ...) \
    result (*symbol)(__VA_ARGS__) = (result (*)(__VA_ARGS__))dlsym(lib, #symbol); \
    if (!symbol) return NULL

typedef struct archive Archive;
typedef struct archive_entry Entry;

static char *listing(GByteArray *data, gboolean zip, GCancellable *cancel)
{
    static gsize handle;
    void *lib = module(&handle, "libarchive.so.13");
    if (!lib) return NULL;
    RESOLVE(Archive *, archive_read_new, void);
    RESOLVE(int, archive_read_support_format_zip_seekable, Archive *);
    RESOLVE(int, archive_read_support_format_tar, Archive *);
    RESOLVE(int, archive_read_open_memory, Archive *, const void *, size_t);
    RESOLVE(int, archive_read_next_header, Archive *, Entry **);
    RESOLVE(const char *, archive_entry_pathname, Entry *);
    RESOLVE(int, archive_read_free, Archive *);
    Archive *reader = archive_read_new();
    if (!reader) return NULL;
    g_autoptr(GString) out = g_string_new(NULL);
    int status = zip ? archive_read_support_format_zip_seekable(reader)
                     : archive_read_support_format_tar(reader);
    gboolean complete = FALSE;
    if (!status && !archive_read_open_memory(reader, data->data, data->len)) {
        for (guint i = 0; !g_cancellable_is_cancelled(cancel); i++) {
            Entry *entry;
            status = archive_read_next_header(reader, &entry);
            if (status == 1) { // ARCHIVE_EOF
                complete = TRUE;
                break;
            }
            if (status) break;
            if (i == 512 || out->len > 64000) {
                g_string_append(out, "… Partial listing\n");
                complete = TRUE;
                break;
            }
            const char *name = archive_entry_pathname(entry);
            if (!name) break;
            g_autofree char *safe = g_utf8_make_valid(name, -1);
            for (char *p = safe; *p; p++)
                if (g_ascii_iscntrl(*p)) *p = ' ';
            g_string_append_printf(out, "%s\n", g_utf8_strlen(safe, -1) > 512 ?
                                   "… File name too long" : safe);
        }
    }
    archive_read_free(reader);
    if (!complete) return NULL;
    if (!out->len) g_string_append(out, "Empty archive");
    return g_string_free(g_steal_pointer(&out), FALSE);
}

static cairo_t *white_canvas(cairo_surface_t *surface)
{
    cairo_t *cr = cairo_create(surface);
    cairo_surface_destroy(surface);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.12);
    return cr;
}

static cairo_t *canvas(int width, int height)
{
    return white_canvas(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height));
}

static void release_canvas(gpointer surface)
{
    cairo_surface_destroy(surface);
}

static GdkTexture *finish(cairo_t *cr)
{
    cairo_surface_t *surface = cairo_get_target(cr);
    cairo_surface_flush(surface);
    GdkTexture *texture = NULL;
    if (!cairo_status(cr) && !cairo_surface_status(surface)) {
        int stride = cairo_image_surface_get_stride(surface);
        int height = cairo_image_surface_get_height(surface);
        int width = cairo_image_surface_get_width(surface);
        g_autoptr(GBytes) bytes = g_bytes_new_with_free_func(
            cairo_image_surface_get_data(surface), (gsize)stride * height,
            release_canvas, cairo_surface_reference(surface));
        texture = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
        g_object_set_data_full(G_OBJECT(texture),"glimpse-pixels",cairo_surface_reference(surface),release_canvas);
    }
    cairo_destroy(cr);
    return texture;
}

#include "poster.h"

typedef struct _PopplerDocument PopplerDocument;
typedef struct _PopplerPage PopplerPage;

static void *poppler(void)
{
    static gsize handle;
    return module(&handle, "libpoppler-glib.so.8");
}

GObject *gp_pdf_open(const char *path, GCancellable *cancel, int *pages)
{
    *pages = 0;
    if (!path || g_cancellable_is_cancelled(cancel)) return NULL;
    void *lib = poppler();
    if (!lib) return NULL;
    RESOLVE(PopplerDocument *, poppler_document_new_from_fd, int, const char *, GError **);
    RESOLVE(int, poppler_document_get_n_pages, PopplerDocument *);

    // Poppler takes ownership, even on failure. A regular descriptor gives it
    // random access to the cross-reference table and individual page objects.
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) return NULL;
    if (fd == STDIN_FILENO) {
        int copy = fcntl(fd, F_DUPFD_CLOEXEC, 3);
        close(fd);
        if (copy < 0) return NULL;
        fd = copy;
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 5 ||
        g_cancellable_is_cancelled(cancel)) {
        close(fd);
        return NULL;
    }
    int poster = st.st_size > DOCUMENT_MAX ? fcntl(fd,F_DUPFD_CLOEXEC,3) : -1;
    PopplerDocument *doc = poppler_document_new_from_fd(fd, NULL, NULL);
    if (!doc) {
        if (poster >= 0) close(poster);
        return NULL;
    }
    int count = poppler_document_get_n_pages(doc);
    if (poster >= 0) {
        if (count == 1) g_object_set_data_full(G_OBJECT(doc),"poster-fd",GINT_TO_POINTER(poster),poster_close);
        else close(poster);
    }
    if (count < 1 || g_cancellable_is_cancelled(cancel)) {
        g_object_unref(doc);
        return NULL;
    }
    *pages = count;
    return G_OBJECT(doc);
}

/* The host serializes requests per document. Keep the four most recently
 * rendered pages within 32 MiB, sharing their immutable textures with GTK. */
typedef struct {
    int index;
    GdkTexture *texture;
} PdfSlot;

typedef struct {
    PdfSlot slots[4]; // Most recently used first.
    guint count;
    gsize bytes;
} PdfCache;

static void pdf_cache_free(gpointer data)
{
    PdfCache *cache = data;
    for (guint i = 0; i < cache->count; ++i)
        g_object_unref(cache->slots[i].texture);
    g_free(cache);
}

static cairo_t *pdf_canvas(PdfCache *cache, int w, int h)
{
    cairo_surface_t *reusable = NULL;
    while (cache->count == G_N_ELEMENTS(cache->slots) ||
           cache->bytes + (gsize)w*h*4 > 32u*1024*1024) {
        GdkTexture *old = cache->slots[--cache->count].texture;
        int width = gdk_texture_get_width(old), height = gdk_texture_get_height(old);
        cache->bytes -= (gsize)width*height*4;
        if (!reusable && width == w && height == h)
            reusable = cairo_surface_reference(g_object_get_data(G_OBJECT(old), "glimpse-pixels"));
        g_object_unref(old);
    }
    // Never paint into a buffer still held by a texture, a GBytes or a lens.
    if (reusable && cairo_surface_get_reference_count(reusable) == 1)
        return white_canvas(reusable);
    g_clear_pointer(&reusable, cairo_surface_destroy);
    return canvas(w, h);
}

GdkTexture *gp_pdf_render(GObject *pdf, int index, GCancellable *cancel)
{
    if (!pdf || index < 0 || g_cancellable_is_cancelled(cancel)) return NULL;
    PdfCache *cache = g_object_get_data(pdf, "glimpse-pdf-cache");
    for (guint i = 0; cache && i < cache->count; ++i) {
        PdfSlot hit = cache->slots[i];
        if (hit.index != index) continue;
        memmove(cache->slots+1, cache->slots, i * sizeof hit);
        cache->slots[0] = hit;
        return g_object_ref(hit.texture);
    }
    void *lib = poppler();
    if (!lib) return NULL;
    RESOLVE(int, poppler_document_get_n_pages, PopplerDocument *);
    RESOLVE(PopplerPage *, poppler_document_get_page, PopplerDocument *, int);
    RESOLVE(void, poppler_page_get_size, PopplerPage *, double *, double *);
    RESOLVE(void, poppler_page_render, PopplerPage *, cairo_t *);
    PopplerDocument *doc = (PopplerDocument *)pdf;
    if (index >= poppler_document_get_n_pages(doc)) return NULL;
    if (!cache) {
        cache = g_new0(PdfCache, 1);
        g_object_set_data_full(pdf, "glimpse-pdf-cache", cache, pdf_cache_free);
    }
    PopplerPage *page = poppler_document_get_page(doc, index);
    if (!page) return NULL;
    double w = 0, h = 0;
    poppler_page_get_size(page, &w, &h);
    GdkTexture *result = NULL;
    if (w >= 1 && h >= 1 && w <= 100000 && h <= 100000 &&
        !g_cancellable_is_cancelled(cancel)) {
        double scale = MIN(2.0, 2048.0 / MAX(w, h));
        int width = MIN(2048, (int)ceil(w*scale)), height = MIN(2048, (int)ceil(h*scale));
        int fd = GPOINTER_TO_INT(g_object_get_data(pdf,"poster-fd"));
        if (fd > 0) {
            result = poster_preview(fd,width,height,cancel);
            if (result || g_cancellable_is_cancelled(cancel)) {
                g_object_unref(page);
                return result;
            }
        }
        cairo_t *cr = pdf_canvas(cache, width, height);
        cairo_scale(cr, scale, scale);
        if (!cairo_status(cr)) poppler_page_render(page, cr);
        if (g_cancellable_is_cancelled(cancel)) cairo_destroy(cr);
        else result = finish(cr);
        if (result) {
            memmove(cache->slots+1, cache->slots, cache->count * sizeof(PdfSlot));
            cache->slots[0] = (PdfSlot){index, g_object_ref(result)};
            cache->count++;
            cache->bytes += (gsize)width*height*4;
        }
    }
    g_object_unref(page);
    return result;
}

/* Render masks directly so Cairo's scaled-font cache never retains the input file. */
static gboolean specimen_line(cairo_t *cr, FT_Face face, const char *line,
                              int pixels, int baseline)
{
    if (FT_Set_Pixel_Sizes(face, 0, pixels)) return FALSE;
    const int flags = FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP;
    double width = 0;
    for (const char *p = line; *p; p = g_utf8_next_char(p)) {
        if (FT_Load_Char(face, g_utf8_get_char(p), flags)) return FALSE;
        width += face->glyph->advance.x / 64.0;
    }
    cairo_save(cr);
    cairo_translate(cr, 85, baseline);
    if (width > 1170) cairo_scale(cr, 1170 / width, 1170 / width);
    double x = 0;
    for (const char *p = line; *p; p = g_utf8_next_char(p)) {
        if (FT_Load_Char(face, g_utf8_get_char(p), flags | FT_LOAD_RENDER)) return FALSE;
        FT_GlyphSlot slot = face->glyph;
        FT_Bitmap bitmap = slot->bitmap;
        if (bitmap.width && bitmap.rows) {
            if (bitmap.pixel_mode != FT_PIXEL_MODE_GRAY || bitmap.width > 2048 ||
                bitmap.rows > 2048) return FALSE;
            cairo_surface_t *mask = cairo_image_surface_create(CAIRO_FORMAT_A8,
                                                               bitmap.width, bitmap.rows);
            if (cairo_surface_status(mask)) {
                cairo_surface_destroy(mask);
                return FALSE;
            }
            guint8 *dst = cairo_image_surface_get_data(mask);
            int stride = cairo_image_surface_get_stride(mask);
            for (int row = 0; row < (int)bitmap.rows; row++)
                memcpy(dst + row * stride, bitmap.buffer + row * bitmap.pitch, bitmap.width);
            cairo_surface_mark_dirty(mask);
            cairo_mask_surface(cr, mask, x + slot->bitmap_left, -slot->bitmap_top);
            cairo_surface_destroy(mask);
        }
        x += slot->advance.x / 64.0;
    }
    cairo_restore(cr);
    return TRUE;
}

static GdkTexture *specimen(GByteArray *data)
{
    FT_Library library;
    if (FT_Init_FreeType(&library)) return NULL;
    FT_Face face;
    GdkTexture *texture = NULL;
    if (!FT_New_Memory_Face(library, data->data, data->len, 0, &face)) {
        cairo_t *cr = canvas(1344, 800);
        if (FT_IS_SCALABLE(face) &&
            specimen_line(cr, face, "Aa  Éé", 248, 310) &&
            specimen_line(cr, face, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", 64, 471) &&
            specimen_line(cr, face, "abcdefghijklmnopqrstuvwxyz", 64, 577) &&
            specimen_line(cr, face, "0123456789  “See you soon!”", 64, 683))
            texture = finish(cr);
        else
            cairo_destroy(cr);
        FT_Done_Face(face);
    }
    FT_Done_FreeType(library);
    return texture;
}

gboolean gp_format_preview(const char *path, const char *mime, GCancellable *cancel,
                           char **text, GdkTexture **texture)
{
    *text = NULL;
    *texture = NULL;
    if (!path || g_cancellable_is_cancelled(cancel)) return FALSE;
    enum Format format = identify(path, mime);
    if (format == OTHER) return FALSE;
    if (format == PDF) {
        int pages;
        g_autoptr(GObject) doc = gp_pdf_open(path, cancel, &pages);
        *texture = gp_pdf_render(doc, 0, cancel);
        return *texture != NULL;
    }
    guint limit = format <= JSON ? TEXT_MAX : DOCUMENT_MAX;
    g_autoptr(GFile) file = g_file_new_for_path(path);
    g_autoptr(GFileInfo) info = g_file_query_info(file, "standard::type,standard::size",
                                                  G_FILE_QUERY_INFO_NONE, cancel, NULL);
    if (!info || g_file_info_get_file_type(info) != G_FILE_TYPE_REGULAR ||
        g_file_info_get_size(info) > limit) return FALSE;
    g_autoptr(GFileInputStream) stream = g_file_read(file, cancel, NULL);
    if (!stream) return FALSE;
    g_autoptr(GByteArray) bytes = bounded_read(G_INPUT_STREAM(stream), limit, cancel);
    if (!bytes || g_cancellable_is_cancelled(cancel)) return FALSE;
    if (format <= JSON) {
        if (!g_utf8_validate((const char *)bytes->data, bytes->len, NULL)) return FALSE;
        g_byte_array_append(bytes, (const guint8 *)"", 1);
        char *source = (char *)bytes->data;
        if (g_str_has_prefix(source, "\xef\xbb\xbf")) source += 3;
        if (format == MARKDOWN) *text = markdown(source);
        if (format == CSV) *text = table(source);
        if (format == JSON) *text = pretty_json(source);
    } else if (format == FONT) {
        *texture = specimen(bytes);
    } else if (format == TGZ) {
        g_autoptr(GInputStream) raw = g_memory_input_stream_new_from_data(bytes->data, bytes->len, NULL);
        g_autoptr(GZlibDecompressor) gzip = g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_GZIP);
        g_autoptr(GInputStream) input = g_converter_input_stream_new(raw, G_CONVERTER(gzip));
        g_autoptr(GByteArray) expanded = bounded_read(input, DOCUMENT_MAX, cancel);
        if (expanded) *text = listing(expanded, FALSE, cancel);
    } else {
        *text = listing(bytes, format == ZIP, cancel);
    }
    if (g_cancellable_is_cancelled(cancel)) {
        g_clear_pointer(text, g_free);
        g_clear_object(texture);
    }
    return *text || *texture;
}
