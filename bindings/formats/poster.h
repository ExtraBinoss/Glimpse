#pragma once

// Large one-page print exports can spend tens of seconds in Poppler's
// colour conversion. Use a confined, preview-resolution rasterizer when
// available. Poppler remains the path for ordinary and multi-page files.
static void poster_close(gpointer data)
{
    close(GPOINTER_TO_INT(data));
}

static GdkTexture *poster_rasterize(int fd, int width, int height, GCancellable *cancel)
{
    int input = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    if (input < 0) return NULL;
    g_autoptr(GSubprocessLauncher) launch = g_subprocess_launcher_new(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
    g_subprocess_launcher_set_environ(launch, (char *[]){NULL});
    g_subprocess_launcher_set_cwd(launch, "/");
    g_subprocess_launcher_take_fd(launch, input, 3);
    g_autofree char *geometry = g_strdup_printf("-g%dx%d", width, height);
    g_autoptr(GSubprocess) child = g_subprocess_launcher_spawn(launch, NULL,
        "/usr/bin/prlimit", "--as=805306368", "--cpu=12:12", "--core=0", "--",
        "/usr/bin/timeout", "-k", "1", "15",
        "/usr/bin/bwrap", "--unshare-all", "--die-with-parent", "--new-session",
        "--cap-drop", "ALL", "--clearenv", "--ro-bind", "/usr", "/usr",
        "--symlink", "usr/lib64", "/lib64", "--symlink", "usr/lib", "/lib",
        "--dev", "/dev", "--size", "67108864", "--tmpfs", "/tmp",
        "--ro-bind-fd", "3", "/input.pdf", "--remount-ro", "/", "--",
        "/usr/bin/gs", "-q", "-dSAFER", "-dBATCH", "-dNOPAUSE", "-dUseFastColor=true",
        "-sDEVICE=ppmraw", "-dFirstPage=1", "-dLastPage=1", "-dPDFFitPage",
        "-dTextAlphaBits=4", "-dGraphicsAlphaBits=4", geometry, "-sOutputFile=-", "/input.pdf", NULL);
    if (!child) return NULL;
    gsize pixels = (gsize)width*height*3;
    g_autoptr(GByteArray) output = bounded_read(g_subprocess_get_stdout_pipe(child), pixels+256, cancel);
    if (!output || !g_subprocess_wait_check(child,cancel,NULL)) {
        g_subprocess_force_exit(child);
        return NULL;
    }
    // Accept only an exact P6 frame with the requested geometry.
    if (output->len <= pixels+4 || memcmp(output->data,"P6\n#",4)) return NULL;
    gsize header = output->len-pixels;
    const guint8 *nl = memchr(output->data+4,'\n',header-4);
    g_autofree char *expected = g_strdup_printf("\n%d %d\n255\n",width,height);
    if (!nl || (gsize)(output->data+header-nl) != strlen(expected) ||
        memcmp(nl,expected,strlen(expected))) return NULL;
    g_autoptr(GBytes) raw = g_byte_array_free_to_bytes(g_steal_pointer(&output));
    g_autoptr(GBytes) rgb = g_bytes_new_from_bytes(raw,header,pixels);
    return gdk_memory_texture_new(width,height,GDK_MEMORY_R8G8B8,rgb,width*3);
}

// One immutable RGB preview (at most 12 MiB) for a quick return in Files.
// Always reopen and check the actual descriptor. No path or PDF is retained.
static GMutex poster_lock;
static GdkTexture *last_poster;
static struct stat last_version;
static gint64 poster_deadline;

static gboolean poster_same(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_size == b->st_size &&
           a->st_mtim.tv_sec == b->st_mtim.tv_sec && a->st_mtim.tv_nsec == b->st_mtim.tv_nsec &&
           a->st_ctim.tv_sec == b->st_ctim.tv_sec && a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
}

static gboolean poster_expire(gpointer unused)
{
    (void)unused;
    g_mutex_lock(&poster_lock);
    gboolean keep = g_get_monotonic_time() < poster_deadline;
    if (!keep) g_clear_object(&last_poster);
    g_mutex_unlock(&poster_lock);
    return keep;
}

static GdkTexture *poster_preview(int fd, int width, int height, GCancellable *cancel)
{
    struct stat before, after;
    if (fstat(fd, &before) || g_cancellable_is_cancelled(cancel)) return NULL;
    g_mutex_lock(&poster_lock);
    GdkTexture *hit = NULL;
    if (last_poster && g_get_monotonic_time() < poster_deadline &&
        poster_same(&before, &last_version) && gdk_texture_get_width(last_poster) == width &&
        gdk_texture_get_height(last_poster) == height)
        hit = g_object_ref(last_poster);
    g_mutex_unlock(&poster_lock);
    if (hit) return hit;

    GdkTexture *result = poster_rasterize(fd, width, height, cancel);
    if (result && !fstat(fd, &after) && poster_same(&before, &after) &&
        !g_cancellable_is_cancelled(cancel)) {
        g_mutex_lock(&poster_lock);
        if (!last_poster) g_timeout_add_seconds(5, poster_expire, NULL);
        last_version = after;
        poster_deadline = g_get_monotonic_time() + 60 * G_USEC_PER_SEC;
        g_set_object(&last_poster, result);
        g_mutex_unlock(&poster_lock);
    }
    return result;
}
