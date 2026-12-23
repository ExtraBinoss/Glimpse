#define _GNU_SOURCE
#include "file.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static gboolean failure(GError **error, const char *message) {
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, message);
    return FALSE;
}

char *ge_read(const char *path, GError **error) {
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        failure(error, errno == ELOOP ? "Open the symbolic link’s target directly." : g_strerror(errno));
        return NULL;
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        failure(error, "Choose a regular file.");
        return NULL;
    }
    g_autofree char *buffer = g_malloc(GE_MAX_BYTES + 1);
    size_t n = 0;
    while (n <= GE_MAX_BYTES) {
        ssize_t size = read(fd, buffer + n, GE_MAX_BYTES + 1 - n);
        if (size < 0 && errno == EINTR) continue;
        if (size < 0) {
            failure(error, g_strerror(errno));
            close(fd);
            return NULL;
        }
        if (!size) break;
        n += size;
    }
    close(fd);
    if (n > GE_MAX_BYTES) {
        failure(error, "Editing is limited to 1 MiB.");
        return NULL;
    }
    buffer[n] = 0;
    if (!g_utf8_validate(buffer, n, NULL)) {
        failure(error, "This file does not contain valid UTF-8 text.");
        return NULL;
    }
    for (size_t i = 0; i < n; ++i) {
        if (((guchar)buffer[i] < 32 && !strchr("\r\n\t\f", buffer[i])) || buffer[i] == 127) {
            failure(error, "Unsupported binary format.");
            return NULL;
        }
    }
    return g_steal_pointer(&buffer);
}

gboolean ge_write(const char *path, const char *baseline, const char *bytes, GError **error) {
    size_t n = strlen(bytes);
    if (n > GE_MAX_BYTES) return failure(error, "Editing is limited to 1 MiB.");
    struct stat original;
    if (baseline) {
        if (lstat(path, &original) || !S_ISREG(original.st_mode) || original.st_nlink != 1)
            return failure(error, "The file is missing or linked. Use Save As.");
        if (!(original.st_mode & 0222) || access(path, W_OK) || original.st_uid != geteuid() ||
            original.st_mode & (S_ISUID | S_ISGID))
            return failure(error, "This file is protected. Use Save As.");
    }
    g_autofree char *dir = g_path_get_dirname(path);
    g_autofree char *tmp = g_build_filename(dir, ".glimpse-XXXXXX", NULL);
    int fd = g_mkstemp_full(tmp, O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) return failure(error, g_strerror(errno));
    size_t pos = 0;
    while (pos < n) {
        ssize_t wrote = write(fd, bytes + pos, n - pos);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) goto failed;
        pos += wrote;
    }
    if (baseline && (fchown(fd, -1, original.st_gid) || fchmod(fd, original.st_mode & 0777)))
        goto failed;
    if (fsync(fd)) goto failed;
    int result = close(fd);
    fd = -1;
    if (result) goto failed;

    // Check just before replacing, including changes made while writing the temporary file.
    if (baseline) {
        struct stat now;
        g_autofree char *disk = ge_read(path, NULL);
        if (g_strcmp0(baseline, disk) || lstat(path, &now) ||
            original.st_dev != now.st_dev || original.st_ino != now.st_ino ||
            original.st_ctim.tv_sec != now.st_ctim.tv_sec ||
            original.st_ctim.tv_nsec != now.st_ctim.tv_nsec) {
            unlink(tmp);
            return failure(error, "The file changed on disk. Save a copy under a different name.");
        }
        if (rename(tmp, path) == 0) return TRUE;
    } else if (renameat2(AT_FDCWD, tmp, AT_FDCWD, path, RENAME_NOREPLACE) == 0) {
        return TRUE;
    }
failed:
    failure(error, g_strerror(errno));
    if (fd >= 0) close(fd);
    unlink(tmp);
    return FALSE;
}
