#pragma once
#include <gio/gio.h>
#include <json-glib/json-glib.h>
#include <errno.h>
#include <math.h>
#include <string.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

// Choose the demuxer before spawning. In particular never probe a playlist,
// an image sequence or a subtitle file as a container.
static const char *meta_container(const unsigned char *b) {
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
    if (!memcmp(b, "FORM", 4) && (!memcmp(b + 8, "AIFF", 4) || !memcmp(b + 8, "AIFC", 4)))
        return "aiff";
    if (b[0] == 255 && (b[1] & 0xf6) == 0xf0)
        return "aac";
    if (!memcmp(b, "ID3", 3) || (b[0] == 255 && (b[1] & 0xe0) == 0xe0))
        return "mp3";
    return NULL;
}

// The child sees read-only system libraries and a single local input, no
// desktop environment, home or network. ffprobe gets a seekable stdin.
static char *meta_probe(int fd, const char *format, GCancellable *cancel) {
    const char *args[64] = {"/usr/bin/prlimit",
                            "--as=805306368",
                            "--cpu=2",
                            "--core=0",
                            "--",
                            "/usr/bin/bwrap",
                            "--unshare-all",
                            "--die-with-parent",
                            "--new-session",
                            "--cap-drop",
                            "ALL",
                            "--clearenv",
                            "--ro-bind",
                            "/usr",
                            "/usr",
                            "--ro-bind-try",
                            "/etc/ld.so.cache",
                            "/etc/ld.so.cache",
                            "--symlink",
                            "usr/lib64",
                            "/lib64",
                            "--symlink",
                            "usr/lib",
                            "/lib"};
    const char *pdf[] = {"--ro-bind-fd",     "3",    "/input", "--remount-ro", "/",      "--",
                         "/usr/bin/pdfinfo", "-enc", "UTF-8",  "-isodates",    "/input", NULL};
    const char *media[] = {"--remount-ro",
                           "/",
                           "--",
                           "/usr/bin/ffprobe",
                           "-v",
                           "error",
                           "-protocol_whitelist",
                           "fd",
                           "-probesize",
                           "4194304",
                           "-analyzeduration",
                           "2000000",
                           "-threads",
                           "1",
                           "-f",
                           format,
                           "-i",
                           "fd:",
                           "-show_format",
                           "-show_streams",
                           "-of",
                           "json",
                           NULL};
    memcpy(args + g_strv_length((char **)args), format ? media : pdf,
           format ? sizeof media : sizeof pdf);
    GPid pid;
    int out, target = 3;
    const char *env[] = {NULL};
    if (!g_spawn_async_with_pipes_and_fds(
            "/", args, env, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL,
            format ? fd : -1, -1, -1, &fd, &target, format ? 0 : 1, &pid, NULL, &out, NULL, NULL))
        return NULL;
    gint64 deadline = g_get_monotonic_time() + 2500000;
    g_autoptr(GString) result = g_string_new(NULL);
    struct pollfd pipe = {.fd = out, .events = POLLIN};
    gboolean eof = FALSE;
    while (!g_cancellable_is_cancelled(cancel) && g_get_monotonic_time() < deadline) {
        if (eof) {
            int status;
            pid_t done = waitpid(pid, &status, WNOHANG);
            if (done == pid) {
                close(out);
                g_spawn_close_pid(pid);
                if (WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
                    g_utf8_validate(result->str, result->len, NULL))
                    return g_string_free(g_steal_pointer(&result), FALSE);
                return NULL;
            }
            if (done < 0 && errno != EINTR)
                break;
            g_usleep(2000);
            continue;
        }
        int polled = poll(&pipe, 1, 25);
        if (!polled || (polled < 0 && errno == EINTR))
            continue;
        if (polled < 0)
            break;
        char buf[8192];
        ssize_t n = read(out, buf, sizeof buf);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 || result->len + n > 256 * 1024)
            break;
        if (!n)
            eof = TRUE;
        else
            g_string_append_len(result, buf, n);
    }
    close(out);
    kill(pid, SIGKILL);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {
    }
    g_spawn_close_pid(pid);
    return NULL;
}

typedef struct {
    const char *key, *label, *suffix;
} MetaMediaField;

static void meta_pdf(const char *text, Meta *m) {
    const MetaMediaField fields[] = {
        {"Title", "Title", NULL},           {"Author", "Author", NULL},
        {"Subject", "Subject", NULL},         {"Keywords", "Keywords", NULL},
        {"Creator", "Creator", NULL},   {"Producer", "Producer", NULL},
        {"CreationDate", "Created", NULL}, {"ModDate", "Modified", NULL},
        {"Pages", "Pages", NULL},           {"Page size", "Page size", NULL},
        {"Page rot", "Rotation", "°"},      {"PDF version", "Version", NULL},
        {"Tagged", "Tagged", NULL},         {"Encrypted", "Encrypted", NULL},
        {"JavaScript", "JavaScript", NULL}, {"Form", "Form", NULL},
        {"Optimized", "Optimized", NULL}};
    g_auto(GStrv) lines = g_strsplit(text, "\n", 96);
    for (int i = 0; lines[i]; i++) {
        char *sep = strchr(lines[i], ':');
        if (!sep)
            continue;
        *sep = 0;
        char *value = g_strstrip(sep + 1);
        for (size_t j = 0; j < G_N_ELEMENTS(fields); j++) {
            if (strcmp(lines[i], fields[j].key) || !*value)
                continue;
            const char *display = value;
            if (strcmp(lines[i], "Title") && strcmp(lines[i], "Author") &&
                strcmp(lines[i], "Subject") && strcmp(lines[i], "Keywords") &&
                strcmp(lines[i], "Producer") && strcmp(lines[i], "Creator")) {
                if (!strcmp(value, "yes"))
                    display = "Yes";
                if (!strcmp(value, "no"))
                    display = "No";
                if (!strcmp(value, "none"))
                    display = "None";
            }
            g_autofree char *full = g_strconcat(display, fields[j].suffix, NULL);
            meta_add(m, "PDF", fields[j].label, full);
        }
    }
}

static void meta_fields(Meta *m, const char *group, JsonObject *obj, const MetaMediaField *fields) {
    if (!obj)
        return;
    for (; fields->key; fields++) {
        JsonNode *node = json_object_get_member(obj, fields->key);
        if (!node || !JSON_NODE_HOLDS_VALUE(node))
            continue;
        g_autofree char *raw = json_node_get_value_type(node) == G_TYPE_STRING
                                   ? json_node_dup_string(node)
                                   : json_to_string(node, FALSE);
        if (!raw || !*raw || !strcmp(raw, "N/A") || !strcmp(raw, "0/0") || !strcmp(raw, "unknown"))
            continue;
        if (!strcmp(raw, "[0][0][0][0]") ||
            (!strcmp(fields->key, "language") && !strcmp(raw, "und")))
            continue;
        g_autofree char *formatted = NULL;
        if (!strcmp(fields->key, "duration")) {
            double seconds = g_ascii_strtod(raw, NULL);
            if (seconds >= 0 && seconds < G_MAXINT) {
                gint64 ms = (gint64)(seconds * 1000 + .5);
                int n = (int)(ms / 1000);
                formatted = g_strdup_printf("%02d:%02d:%02d.%03d", n / 3600, n / 60 % 60, n % 60,
                                            (int)(ms % 1000));
            }
        } else if (!strcmp(fields->key, "avg_frame_rate")) {
            char *end = NULL;
            double n = g_ascii_strtod(raw, &end);
            double d = *end == '/' ? g_ascii_strtod(end + 1, NULL) : 1;
            if (d > 0 && n > 0 && isfinite(n / d))
                formatted = g_strdup_printf("%.6g fps", n / d);
        }
        if (!formatted)
            formatted = g_strconcat(raw, fields->suffix, NULL);
        meta_add(m, group, fields->label, formatted);
    }
}

static void meta_streams(const char *text, Meta *m) {
    static const MetaMediaField file[] = {{"format_long_name", "Container", NULL},
                                          {"duration", "Duration", " s"},
                                          {"bit_rate", "Overall bitrate", " bit/s"},
                                          {"nb_streams", "Tracks", NULL},
                                          {0}};
    static const MetaMediaField stream[] = {{"codec_long_name", "Codec", NULL},
                                            {"profile", "Profile", NULL},
                                            {"duration", "Duration", " s"},
                                            {"time_base", "Time base", NULL},
                                            {"sample_aspect_ratio", "Pixel aspect ratio", NULL},
                                            {"codec_tag_string", "Codec tag", NULL},
                                            {"width", "Width", " px"},
                                            {"height", "Height", " px"},
                                            {"display_aspect_ratio", "Display aspect ratio", NULL},
                                            {"avg_frame_rate", "Frame rate", " fps"},
                                            {"pix_fmt", "Pixel format", NULL},
                                            {"color_space", "Color space", NULL},
                                            {"color_primaries", "Color primaries", NULL},
                                            {"color_transfer", "Transfer function", NULL},
                                            {"color_range", "Color range", NULL},
                                            {"field_order", "Interlacing", NULL},
                                            {"sample_fmt", "Sample format", NULL},
                                            {"sample_rate", "Sample rate", " Hz"},
                                            {"channels", "Channels", NULL},
                                            {"channel_layout", "Channel layout", NULL},
                                            {"bits_per_raw_sample", "Bit depth", " bits"},
                                            {"bit_rate", "Bitrate", " bit/s"},

                                            {0}};
    static const MetaMediaField tags[] = {{"title", "Title", NULL},
                                          {"artist", "Artist", NULL},
                                          {"album", "Album", NULL},
                                          {"album_artist", "Album artist", NULL},
                                          {"composer", "Composer", NULL},
                                          {"genre", "Genre", NULL},
                                          {"date", "Date", NULL},
                                          {"track", "Track", NULL},
                                          {"disc", "Disc", NULL},
                                          {"comment", "Comment", NULL},
                                          {"copyright", "Copyright", NULL},
                                          {"encoder", "Encoder", NULL},
                                          {"language", "Language", NULL},
                                          {"creation_time", "Created", NULL},
                                          {0}};
    g_autoptr(JsonParser) parser = json_parser_new();
    if (!json_parser_load_from_data(parser, text, -1, NULL))
        return;
    JsonNode *data = json_parser_get_root(parser);
    if (!data || !JSON_NODE_HOLDS_OBJECT(data))
        return;
    JsonObject *root = json_node_get_object(data);
    if (!json_object_has_member(root, "format") || !json_object_has_member(root, "streams"))
        return;
    JsonObject *format = json_object_get_object_member(root, "format");
    if (format) {
        meta_fields(m, "Media", format, file);
        meta_fields(m, "Media",
                    json_object_has_member(format, "tags")
                        ? json_object_get_object_member(format, "tags")
                        : NULL,
                    tags);
    }
    JsonArray *tracks = json_object_get_array_member(root, "streams");
    if (!tracks)
        return;
    for (guint i = 0; i < MIN(16u, json_array_get_length(tracks)); i++) {
        JsonObject *obj = json_array_get_object_element(tracks, i);
        const char *type = json_object_get_string_member_with_default(obj, "codec_type", "");
        const char *kind = !strcmp(type, "video")      ? "Video"
                           : !strcmp(type, "audio")    ? "Audio"
                           : !strcmp(type, "subtitle") ? "Subtitles"
                                                       : "Stream";
        g_autofree char *group = g_strdup_printf("%s · %u", kind, i + 1);
        meta_fields(m, group, obj, stream);
        if (!strcmp(type, "video")) {
            const MetaMediaField frames[] = {{"nb_frames", "Frames", NULL}, {0}};
            meta_fields(m, group, obj, frames);
        }
        meta_fields(m, group,
                    json_object_has_member(obj, "tags") ? json_object_get_object_member(obj, "tags")
                                                        : NULL,
                    tags);
    }
}

static void meta_media(const char *path, const char *mime, Meta *m) {
    if (!path || !mime || g_cancellable_is_cancelled(m->cancel))
        return;
    gboolean pdf = !strcmp(mime, "application/pdf");
    if (!pdf && !g_str_has_prefix(mime, "audio/") && !g_str_has_prefix(mime, "video/") &&
        strcmp(mime, "application/ogg"))
        return;
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return;
    struct stat st;
    unsigned char b[16];
    g_autofree char *text = NULL;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && pread(fd, b, sizeof b, 0) == sizeof b) {
        const char *format = meta_container(b);
        if (pdf ? !memcmp(b, "%PDF-", 5) : format != NULL)
            text = meta_probe(fd, pdf ? NULL : format, m->cancel);
    }
    close(fd);
    if (!text || g_cancellable_is_cancelled(m->cancel))
        return;
    if (pdf)
        meta_pdf(text, m);
    else
        meta_streams(text, m);
}
