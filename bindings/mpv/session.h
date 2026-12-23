#pragma once
#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <mpv/client.h>
#include <mpv/render_gl.h>
#include <mpv/stream_cb.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <unistd.h>

// One session owns exactly one input descriptor. No filenames or user-controlled
// strings are ever passed to mpv's loadfile command.
typedef struct {
    mpv_handle *core;
    mpv_render_context *render;
    int fd, wake;
    off_t size;
    gboolean trace, direct_mov;
} GpSession;

typedef struct {
    GpSession *session;
    off_t offset;
} GpStream;

static int64_t stream_read(void *data, char *bytes, uint64_t count) {
    GpStream *stream = data;
    GpSession *s = stream->session;
    count = MIN(count, (uint64_t)(s->size - stream->offset));
    ssize_t n;
    do {
        n = pread(s->fd, bytes, MIN(count, 1024 * 1024), stream->offset);
    } while (n < 0 && errno == EINTR);
    if (n > 0)
        stream->offset += n;
    return n;
}

static int64_t stream_seek(void *data, int64_t offset) {
    GpStream *stream = data;
    if (offset < 0 || offset > stream->session->size)
        return MPV_ERROR_GENERIC;
    stream->offset = offset;
    return offset;
}

static int64_t stream_size(void *data) { return ((GpStream *)data)->session->size; }

static int stream_open(void *data, char *uri, mpv_stream_cb_info *info) {
    if (strcmp(uri, "glimpse://media"))
        return MPV_ERROR_LOADING_FAILED;
    GpStream *stream = g_new0(GpStream, 1);
    stream->session = data;
    *info = (mpv_stream_cb_info){.cookie = stream,
                                 .read_fn = stream_read,
                                 .seek_fn = stream_seek,
                                 .size_fn = stream_size,
                                 .close_fn = g_free};
    return 0;
}

// Pin the container parser, including for misleading extensions. In particular
// never send playlists, HLS manifests or arbitrary protocols to an auto-prober.
static const char *container_format(int fd) {
    unsigned char b[16];
    if (pread(fd, b, sizeof b, 0) != sizeof b)
        return NULL;
    if (!memcmp(b + 4, "ftyp", 4) || !memcmp(b + 4, "moov", 4))
        return "mov";
    if (!memcmp(b, "\x1a\x45\xdf\xa3", 4))
        return "matroska";
    if (!memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WAVE", 4))
        return "wav";
    if (!memcmp(b, "RIFF", 4) && !memcmp(b + 8, "AVI ", 4))
        return "avi";
    if (!memcmp(b, "fLaC", 4))
        return "flac";
    if (!memcmp(b, "OggS", 4))
        return "ogg";
    if (b[0] == 255 && (b[1] & 0xf6) == 0xf0)
        return "aac";
    if (!memcmp(b, "ID3", 3) || (b[0] == 255 && (b[1] & 0xe0) == 0xe0))
        return "mp3";
    return NULL;
}

// mpv calls this from its own threads. Never enter GTK or mpv here.
static void session_wakeup(void *data) {
    GpSession *s = data;
    uint64_t one = 1;
    while (write(s->wake, &one, sizeof one) < 0 && errno == EINTR) {
    }
}

// Trace the file lifetime independently of the cached renderer lifetime.
static void session_close_file(GpSession *s) {
    if (s->fd < 0) return;
    close(s->fd);
    s->fd = -1;
    s->size = 0;
    if (s->trace) g_printerr("mpv: stopped\n");
}

static void session_destroy(GpSession *s) {
    if (!s)
        return;
    if (s->core) {
        mpv_set_wakeup_callback(s->core, NULL, NULL);
        if (s->render) {
            mpv_render_context_set_update_callback(s->render, NULL, NULL);
            mpv_render_context_free(s->render);
        }
        mpv_terminate_destroy(s->core);
    }
    session_close_file(s);
    if (s->wake >= 0)
        close(s->wake);

    g_free(s);
}

// Select VAAPI directly only for a single Intel render node. This avoids
// probing CUDA and unrelated GL interop drivers on the GTK thread.
// Keep mpv's normal device selection on hybrid and unrecognised machines.
static gboolean single_intel_gpu(void) {
    g_autoptr(GDir) devices = g_dir_open("/sys/class/drm", 0, NULL);
    if (!devices)
        return FALSE;
    gboolean found = FALSE;
    const char *node;
    while ((node = g_dir_read_name(devices))) {
        if (!g_str_has_prefix(node, "renderD"))
            continue;
        if (found)
            return FALSE;
        g_autofree char *path = g_build_filename("/sys/class/drm", node, "device", "vendor", NULL);
        g_autofree char *vendor = NULL;
        if (!g_file_get_contents(path, &vendor, NULL, NULL) || strcmp(g_strstrip(vendor), "0x8086"))
            return FALSE;
        found = TRUE;
    }
    return found;
}

static GpSession *session_create(const char *path, gboolean audio, gboolean wayland,
                                 gboolean can_reuse) {
    if (!path || !*path || strstr(path, "://"))
        return NULL;
    GpSession *s = g_new0(GpSession, 1);
    s->wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    s->fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat st;
    if (s->wake < 0 || s->fd < 0 || fstat(s->fd, &st) || !S_ISREG(st.st_mode))
        goto fail;
    s->size = st.st_size;
    const char *format = container_format(s->fd);
    if (!format)
        goto fail;
    // A compatible idle renderer was available on the GTK thread. Only transfer
    // the newly verified descriptor; no worker touches the retained GL context.
    if (can_reuse && !audio && !strcmp(format, "mov"))
        return s;
    s->trace = g_strcmp0(g_getenv("GLIMPSE_MPV_TRACE"), "1") == 0;
    s->core = mpv_create();
    if (!s->core)
        goto fail;
    gboolean silent = g_strcmp0(g_getenv("GLIMPSE_MPV_SILENT"), "1") == 0;
    gboolean software = g_strcmp0(g_getenv("GLIMPSE_MPV_SOFTWARE"), "1") == 0;
    gboolean intel = !audio && !software && single_intel_gpu();
    s->direct_mov = intel && wayland && !strcmp(format, "mov");
    const char *hwdec = software ? "no" : intel ? "vaapi-copy" : "auto-safe";
    if (s->direct_mov) hwdec = "vaapi,vaapi-copy";
    const char *interop = s->direct_mov ? "vaapi" : (intel || software) ? "no" : "";
    const char *opts[][2] = {{"config", "no"},
                             {"load-scripts", "no"},
                             {"ytdl", "no"},
                             {"osc", "no"},
                             {"input-default-bindings", "no"},
                             {"input-vo-keyboard", "no"},
                             {"autoload-files", "no"},
                             {"access-references", "no"},
                             {"ordered-chapters", "no"},
                             {"embeddedfonts", "no"},
                             {"load-unsafe-playlists", "no"},
                             {"demuxer", "lavf"},
                             {"demuxer-lavf-format", format},
                             {"demuxer-lavf-o", "protocol_whitelist=glimpse"},
                             {"cache", "no"},
                             {"demuxer-max-bytes", "32MiB"},
                             {"demuxer-max-back-bytes", "8MiB"},
                             {"vd-lavc-threads", "4"},
                             {"hwdec", hwdec},
                             {"gpu-hwdec-interop", interop},
                             {"video-timing-offset", "0"},
                             {"vo", "libmpv"},
                             {"vid", audio ? "no" : "auto"},
                             {"keep-open", "yes"},
                             {"volume", "80"},
                             {"osd-level", "0"},
                             {"ao", silent ? "null" : ""}};
    for (size_t i = 0; i < G_N_ELEMENTS(opts); ++i) {
        if (!*opts[i][1])
            continue;
        int result = mpv_set_option_string(s->core, opts[i][0], opts[i][1]);
        if (result < 0) {
            g_warning("mpv option %s: %s", opts[i][0], mpv_error_string(result));
            goto fail;
        }
    }
    if (mpv_initialize(s->core) < 0 || mpv_stream_cb_add_ro(s->core, "glimpse", s, stream_open) < 0)
        goto fail;
    mpv_set_wakeup_callback(s->core, session_wakeup, s);
    return s;
fail:
    session_destroy(s);
    return NULL;
}

static void session_set(GpSession *s, const char *property, const char *value) {
    if (!s)
        return;
    const char *command[] = {"set", property, value, NULL};
    mpv_command_async(s->core, 0, command);
}

static void session_number(GpSession *s, const char *property, double value) {
    if (s)
        mpv_set_property_async(s->core, 0, property, MPV_FORMAT_DOUBLE, &value);
}

// END_FILE is emitted only after unloading. Never reuse a session whose
// demuxer still owns the file or whose stop could not complete promptly.
static gboolean session_park(GpSession *s) {
    if (!s->direct_mov) return FALSE;
    mpv_unobserve_property(s->core, 0);
    const char *command[] = {"stop", NULL};
    if (mpv_command_async(s->core, 0, command) < 0) return FALSE;
    gint64 deadline = g_get_monotonic_time() + 12000;
    while (g_get_monotonic_time() < deadline) {
        mpv_event *ev = mpv_wait_event(s->core, .001);
        if (ev->event_id != MPV_EVENT_END_FILE) continue;
        if (((mpv_event_end_file *)ev->data)->reason != MPV_END_FILE_REASON_STOP) return FALSE;
        session_close_file(s);
        session_set(s, "speed", "1");
        session_set(s, "volume", "80");
        session_set(s, "pause", "no");
        session_set(s, "aid", "auto");
        session_set(s, "sid", "auto");
        return TRUE;
    }
    return FALSE;
}
