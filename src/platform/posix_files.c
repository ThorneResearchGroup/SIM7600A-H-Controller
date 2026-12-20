#define _GNU_SOURCE

#include "posix_internal.h"

int posix_read_file(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    int fd;
    struct stat st;
    ssize_t got;
    char extra;
    (void)ctx;
    if (path == NULL || buf == NULL || out == NULL || n < 2) {
        return -1;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return errno == ENOENT ? 1 : -1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return -1;
    }
    got = read(fd, buf, n - 1);
    if (got < 0) {
        close(fd);
        return -1;
    }
    /* Sysfs reports st_size as a page even when the attribute text is short. */
    if ((size_t)got == n - 1) {
        ssize_t more = read(fd, &extra, 1);
        if (more != 0) {
            close(fd);
            return -1;
        }
    }
    close(fd);
    buf[got] = '\0';
    *out = (size_t)got;
    return 0;
}

static int write_all_fd(int fd, const void *data, size_t n) {
    const char *bytes = data;
    size_t off = 0;
    while (off < n) {
        ssize_t wrote = write(fd, bytes + off, n - off);
        if (wrote < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (wrote == 0) {
            return -1;
        }
        off += (size_t)wrote;
    }
    return 0;
}

int posix_write_file(void *ctx, const char *path, const void *data, size_t n, int mode) {
    char tmp[SIM_PATH_MAX];
    size_t len;
    int fd;
    (void)ctx;
    if (path == NULL || (data == NULL && n > 0)) {
        return -1;
    }
    len = strlen(path);
    /* Keep the previous bytes until the replacement is fully written. */
    if (len + 8 > sizeof tmp) {
        return -1;
    }
    memcpy(tmp, path, len);
    memcpy(tmp + len, ".XXXXXX", 8);
    fd = mkostemp(tmp, O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    if (fchmod(fd, (mode_t)mode) != 0 || write_all_fd(fd, data, n) != 0) {
        close(fd);
        unlink(tmp);
        return -1;
    }
    if (close(fd) != 0) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int posix_append_file(void *ctx, const char *path, const void *data, size_t n, int mode) {
    int fd;
    (void)ctx;
    if (path == NULL || (data == NULL && n > 0)) {
        return -1;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -1;
    }
    if (fchmod(fd, (mode_t)mode) != 0 || write_all_fd(fd, data, n) != 0) {
        close(fd);
        return -1;
    }
    if (close(fd) != 0) {
        return -1;
    }
    return 0;
}

static int ensure_dir(const char *path, int mode) {
    struct stat st;
    if (mkdir(path, (mode_t)mode) == 0) {
        return 0;
    }
    if (errno != EEXIST) {
        return -1;
    }
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
        return -1;
    }
    return 0;
}

int posix_mkdirs(void *ctx, const char *path, int mode) {
    char tmp[SIM_PATH_MAX];
    size_t i;
    size_t len;
    (void)ctx;
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    len = strlen(path);
    if (len >= sizeof tmp) {
        return -1;
    }
    memcpy(tmp, path, len + 1);
    for (i = 1; tmp[i] != '\0'; i++) {
        if (tmp[i] != '/') {
            continue;
        }
        tmp[i] = '\0';
        if (tmp[0] != '\0' && ensure_dir(tmp, mode) != 0) {
            return -1;
        }
        tmp[i] = '/';
    }
    return ensure_dir(tmp, mode);
}

int posix_rename(void *ctx, const char *from, const char *to) {
    (void)ctx;
    if (from == NULL || to == NULL) {
        return -1;
    }
    return rename(from, to) == 0 ? 0 : -1;
}

int posix_file_size(void *ctx, const char *path, int64_t *out) {
    struct stat st;
    (void)ctx;
    if (path == NULL || out == NULL) {
        return -1;
    }
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    *out = (int64_t)st.st_size;
    return 0;
}

int posix_list_dir(void *ctx, const char *path, char names[][64], int max, int *count) {
    DIR *dir;
    struct dirent *ent;
    (void)ctx;
    if (path == NULL || names == NULL || count == NULL || max <= 0) {
        return -1;
    }
    *count = 0;
    dir = opendir(path);
    if (dir == NULL) {
        return -1;
    }
    while ((ent = readdir(dir)) != NULL) { // NOLINT(concurrency-mt-unsafe): keeps one DIR for the calling thread
        size_t n;
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        n = strlen(ent->d_name);
        if (n == 0 || n >= 64) {
            continue;
        }
        if (*count >= max) {
            closedir(dir);
            return -1;
        }
        memcpy(names[*count], ent->d_name, n + 1);
        (*count)++;
    }
    closedir(dir);
    return 0;
}

int posix_canon_path(void *ctx, const char *path, char *out, size_t n) {
    char *resolved;
    size_t len;
    (void)ctx;
    if (path == NULL || out == NULL || n == 0) {
        return -1;
    }
    resolved = realpath(path, NULL);
    if (resolved == NULL) {
        return -1;
    }
    len = strlen(resolved);
    if (len + 1 > n) {
        free(resolved);
        return -1;
    }
    memcpy(out, resolved, len + 1);
    free(resolved);
    return 0;
}
