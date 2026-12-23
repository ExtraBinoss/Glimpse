#define _GNU_SOURCE
#include "host.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <seccomp.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define INPUT_LIMIT 65536
#define OUTPUT_LIMIT 4096
#define DEADLINE_US 800000
#define VERSION "GPX/1\n"
#define RESULT "GPX/1 OK\n"

static gboolean owned(int fd, gboolean directory)
{
    struct stat s;
    return fd >= 0 && !fstat(fd, &s) &&
        (directory ? S_ISDIR(s.st_mode) : S_ISREG(s.st_mode)) &&
        s.st_uid == geteuid() && !(s.st_mode & 0022);
}

static gboolean matches(int dir, const char *id, const char *mime)
{
    int fd = openat(dir, "manifest.ini", O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return FALSE;
    char data[4097];
    ssize_t n = owned(fd, FALSE) ? read(fd, data, sizeof data) : -1;
    close(fd);
    if (n <= 0 || n >= (ssize_t)sizeof data || !g_utf8_validate(data, n, NULL))
        return FALSE;
    g_autoptr(GKeyFile) key = g_key_file_new();
    if (!g_key_file_load_from_data(key, data, n, G_KEY_FILE_NONE, NULL))
        return FALSE;
    g_autofree char *name = g_key_file_get_string(key, "Extension", "Id", NULL);
    g_autofree char *permissions = g_key_file_get_string(key, "Extension", "Permissions", NULL);
    g_autofree char *actions = g_key_file_get_string(key, "Extension", "Actions", NULL);
    g_auto(GStrv) types = g_key_file_get_string_list(key, "Extension", "MimeTypes", NULL, NULL);
    return !g_strcmp0(name, id) && !g_strcmp0(permissions, "read-prefix") &&
        !g_strcmp0(actions, "thumbnail+metadata") &&
        g_key_file_get_integer(key, "Extension", "Manifest", NULL) == 1 &&
        g_key_file_get_integer(key, "Extension", "Protocol", NULL) == 1 &&
        g_key_file_get_boolean(key, "Extension", "Enabled", NULL) &&
        types && g_strv_contains((const gchar *const *)types, mime);
}

/* No socket, process creation, signals to other processes, mount, ptrace,
 * device control or namespace changes. openat sees only the read-only root. */
static int make_filter(void)
{
    const int allowed[] = {
        SCMP_SYS(execve), SCMP_SYS(read), SCMP_SYS(write), SCMP_SYS(close),
        SCMP_SYS(exit_group), SCMP_SYS(exit), SCMP_SYS(rt_sigreturn),
        SCMP_SYS(openat), SCMP_SYS(newfstatat), SCMP_SYS(fstat), SCMP_SYS(access),
        SCMP_SYS(pread64), SCMP_SYS(mmap), SCMP_SYS(mprotect), SCMP_SYS(munmap),
        SCMP_SYS(brk), SCMP_SYS(arch_prctl), SCMP_SYS(set_tid_address),
        SCMP_SYS(set_robust_list), SCMP_SYS(rseq), SCMP_SYS(getrandom),
    };
    int fd = memfd_create("glimpse-filter", MFD_CLOEXEC);
    if (fd < 0)
        return -1;
    scmp_filter_ctx filter = seccomp_init(SCMP_ACT_ERRNO(EPERM));
    if (filter) {
        for (size_t i = 0; i < G_N_ELEMENTS(allowed); i++)
            if (seccomp_rule_add(filter, SCMP_ACT_ALLOW, allowed[i], 0))
                goto fail;
        if (!seccomp_export_bpf(filter, fd) && lseek(fd, 0, SEEK_SET) == 0) {
            seccomp_release(filter);
            return fd;
        }
    }
fail:
    if (filter)
        seccomp_release(filter);
    close(fd);
    return -1;
}

static gboolean start(int program, GPid *pid, int *channel)
{
    int filter = make_filter();
    if (filter < 0)
        return FALSE;
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)) {
        close(filter);
        return FALSE;
    }
    const char *args[] = {
        "/usr/bin/prlimit", "--as=134217728", "--cpu=1", "--core=0", "--",
        "/usr/bin/bwrap", "--unshare-all", "--unshare-user", "--unshare-net", "--disable-userns",
        "--as-pid-1", "--die-with-parent", "--new-session", "--cap-drop", "ALL", "--clearenv",
        "--ro-bind", "/usr/lib64/ld-linux-x86-64.so.2", "/lib64/ld-linux-x86-64.so.2",
        "--ro-bind", "/usr/lib64/libc.so.6", "/lib64/libc.so.6",
        "--ro-bind-fd", "3", "/preview", "--remount-ro", "/", "--chdir", "/",
        "--seccomp", "4", "--", "/preview", NULL,
    };
    const char *env[] = { NULL };
    int sources[] = { program, filter }, targets[] = { 3, 4 };
    gboolean ok = g_spawn_async_with_pipes_and_fds("/", args, env,
        G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL,
        pair[1], pair[1], -1, sources, targets, 2, pid, NULL, NULL, NULL, NULL);
    close(filter);
    close(pair[1]);
    if (ok)
        *channel = pair[0];
    else
        close(pair[0]);
    return ok;
}

static gboolean active(GCancellable *cancel, gint64 until)
{
    return !g_cancellable_is_cancelled(cancel) && g_get_monotonic_time() < until;
}

/* Wait for version echo before sharing any content. The entire exchange,
 * including process termination, has one deadline. */
static gboolean exchange(int fd, const guint8 *input, size_t size, char *reply,
                         GCancellable *cancel, gint64 until)
{
    const char hello[] = VERSION;
    size_t written = 0, received = 0;
    gboolean ready = FALSE, eof = FALSE;
    while (active(cancel, until)) {
        const guint8 *bytes = ready ? input : (const guint8 *)hello;
        size_t count = ready ? size : sizeof hello - 1;
        if (ready && written == count && !eof) {
            if (shutdown(fd, SHUT_WR))
                return FALSE;
            eof = TRUE;
        }
        struct pollfd p = {fd, written < count ? POLLOUT : POLLIN, 0};
        int rc = poll(&p, 1, 10);
        if (!rc || (rc < 0 && errno == EINTR))
            continue;
        if (rc < 0)
            return FALSE;
        if (written < count) {
            ssize_t n = send(fd, bytes + written, count - written, MSG_DONTWAIT | MSG_NOSIGNAL);
            if (n <= 0)
                return FALSE;
            written += n;
            continue;
        }
        ssize_t n = recv(fd, reply + received, OUTPUT_LIMIT + 1 - received, MSG_DONTWAIT);
        if (n < 0)
            return FALSE;
        if (!n)
            return ready && received > strlen(RESULT) &&
                !memcmp(reply, RESULT, strlen(RESULT)) &&
                g_utf8_validate(reply, received, NULL);
        received += n;
        if (received > OUTPUT_LIMIT)
            return FALSE;
        if (!ready) {
            if (received > sizeof hello - 1 || memcmp(reply, hello, received))
                return FALSE;
            if (received == sizeof hello - 1) {
                ready = TRUE;
                written = received = 0;
            }
        }
    }
    return FALSE;
}

static char *run(int program, const char *path, GCancellable *cancel)
{
    int file = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (file < 0)
        return NULL;
    struct stat s;
    guint8 prefix[INPUT_LIMIT];
    ssize_t len = !fstat(file, &s) && S_ISREG(s.st_mode) ? read(file, prefix, sizeof prefix) : -1;
    close(file);
    if (len < 0 || g_cancellable_is_cancelled(cancel))
        return NULL;

    GPid pid;
    int channel;
    gint64 until = g_get_monotonic_time() + DEADLINE_US;
    if (!start(program, &pid, &channel))
        return NULL;
    char reply[OUTPUT_LIMIT + 1] = {0};
    gboolean ok = exchange(channel, prefix, len, reply, cancel, until);
    close(channel);
    int status;
    while (ok && active(cancel, until)) {
        pid_t finished = waitpid(pid, &status, WNOHANG);
        if (finished == pid) {
            g_spawn_close_pid(pid);
            if (!WIFEXITED(status) || WEXITSTATUS(status))
                return NULL;
            const char *body = reply + strlen(RESULT);
            for (const char *p = body; *p; p = g_utf8_next_char(p)) {
                gunichar c = g_utf8_get_char(p);
                if (c != '\n' && !g_unichar_isprint(c))
                    return NULL;
            }
            return g_strdup(body);
        }
        if (finished < 0 && errno != EINTR)
            return NULL;
        g_usleep(1000);
    }
    kill(pid, SIGKILL);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
    g_spawn_close_pid(pid);
    return NULL;
}

char *gp_extension_preview(const char *path, const char *mime, GCancellable *cancel)
{
    if (!path || !mime || g_cancellable_is_cancelled(cancel))
        return NULL;
    g_autofree char *root = g_build_filename(g_get_user_config_dir(), "glimpse", "extensions", NULL);
    int base = open(root, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (base < 0)
        return NULL;
    char *result = NULL;
    DIR *entries = owned(base, TRUE) ? fdopendir(base) : NULL;
    if (entries) {
        g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func(g_free);
        guint seen = 0;
        struct dirent *entry;
        while ((entry = readdir(entries))) {
            const char *id = entry->d_name;
            if (id[0] == '.')
                continue;
            if (++seen > 32)
                goto done;
            if (strlen(id) <= 64 && g_ascii_isalnum(id[0]) &&
                strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") == strlen(id))
                g_ptr_array_add(names, g_strdup(id));
        }
        g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
        for (guint i = 0; i < names->len && !g_cancellable_is_cancelled(cancel); i++) {
            const char *id = g_ptr_array_index(names, i);
            int dir = openat(base, id, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (dir < 0)
                continue;
            if (!owned(dir, TRUE) || !matches(dir, id, mime)) {
                close(dir);
                continue;
            }
            int program = openat(dir, "preview", O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
            close(dir);
            if (program >= 0) {
                if (owned(program, FALSE))
                    result = run(program, path, cancel);
                close(program);
            }
            break;
        }
    }
done:
    if (entries)
        closedir(entries);
    else
        close(base);
    return result;
}
