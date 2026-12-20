#define _GNU_SOURCE

#include "sim7600/session.h"

#include "sim7600/str.h"

#include <fcntl.h>
#include <gio/gio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SALT_N 16
#define HASH_N 32
#define FILE_N (SALT_N + HASH_N)

static int path_join(char *out, size_t n, const char *dir, const char *name) {
    if (dir == NULL || dir[0] == '\0') {
        return -1;
    }
    if (strlen(dir) + strlen(name) + 2 > n) {
        return -1;
    }
    sim_fmt(out, n, "%s/%s", dir, name);
    return 0;
}

static int same_bytes(const unsigned char *a, const unsigned char *b, int n) {
    unsigned diff = 0;
    int i;
    for (i = 0; i < n; i++) {
        diff |= (unsigned)a[i] ^ (unsigned)b[i];
    }
    return diff == 0;
}

static void digest(const unsigned char *salt, const char *password, unsigned char *out) {
    GChecksum *sum = g_checksum_new(G_CHECKSUM_SHA256);
    gsize n = HASH_N;
    g_checksum_update(sum, salt, SALT_N);
    g_checksum_update(sum, (const unsigned char *)password, strlen(password));
    g_checksum_get_digest(sum, out, &n);
    g_checksum_free(sum);
}

static int read_salt(unsigned char *salt) {
    const char *path = getenv("SIM7600_URANDOM"); /* NOLINT(concurrency-mt-unsafe): process-wide test hook */
    int fd;
    ssize_t n;
    if (path == NULL || path[0] == '\0') {
        path = "/dev/urandom";
    }
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    n = read(fd, salt, SALT_N);
    close(fd);
    return n == SALT_N ? 0 : -1;
}

static int write_exact(const char *path, const void *data, size_t n) {
    const char *force = getenv("SIM7600_WRITE_FAIL"); /* NOLINT(concurrency-mt-unsafe): process-wide test hook */
    const char *use = path;
    int fd;
    ssize_t w = -1;
    if (force != NULL && force[0] == 'a') {
        use = "/dev/full";
    }
    fd = open(use, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        w = write(fd, data, n);
        (void)fchmod(fd, 0600);
        close(fd);
    }
    return fd >= 0 && w == (ssize_t)n ? 0 : -1;
}

static int read_exact(const char *path, unsigned char *buf, size_t n) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t got = -1;
    if (fd >= 0) {
        got = read(fd, buf, n);
        close(fd);
    }
    return fd >= 0 && got == (ssize_t)n ? 0 : -1;
}

int remote_gate_has(const char *dir) {
    char path[SIM_PATH_MAX];
    struct stat st;
    if (path_join(path, sizeof path, dir, "remote-password") != 0) {
        return 0;
    }
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size != FILE_N) {
        return 0;
    }
    return 1;
}

int remote_gate_save(const char *dir, const char *password) {
    char path[SIM_PATH_MAX];
    unsigned char salt[SALT_N];
    unsigned char body[FILE_N];
    if (dir == NULL || dir[0] == '\0' || password == NULL || password[0] == '\0') {
        return 0;
    }
    if (path_join(path, sizeof path, dir, "remote-password") != 0) {
        return -1;
    }
    if (read_salt(salt) != 0) {
        return -1;
    }
    memcpy(body, salt, SALT_N);
    digest(salt, password, body + SALT_N);
    if (write_exact(path, body, FILE_N) != 0) {
        return -1;
    }
    return 1;
}

int remote_gate_check(const char *dir, const char *password) {
    char path[SIM_PATH_MAX];
    unsigned char body[FILE_N];
    unsigned char got[HASH_N];
    if (password == NULL || path_join(path, sizeof path, dir, "remote-password") != 0) {
        return 0;
    }
    if (read_exact(path, body, FILE_N) != 0) {
        return 0;
    }
    digest(body, password, got);
    return same_bytes(body + SALT_N, got, HASH_N);
}

static int ip_ok(const char *ip) {
    int i;
    if (ip == NULL || ip[0] == '\0') {
        return 0;
    }
    for (i = 0; ip[i] != '\0'; i++) {
        char c = ip[i];
        int digit = c >= '0' && c <= '9';
        int hex = (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        int sep = c == '.' || c == ':';
        if (!digit && !hex && !sep) {
            return 0;
        }
        if (i >= 64) {
            return 0;
        }
    }
    return 1;
}

static int pin_paths(const char *dir, const char *ip, char *folder, size_t folder_n, char *file, size_t file_n) {
    if (!ip_ok(ip) || path_join(folder, folder_n, dir, "remote-pins") != 0) {
        return -1;
    }
    if (path_join(file, file_n, folder, ip) != 0) {
        return -1;
    }
    return 0;
}

int remote_gate_pin_load(const char *dir, const char *ip, char *pem, size_t n) {
    char folder[SIM_PATH_MAX];
    char file[SIM_PATH_MAX];
    int fd;
    ssize_t got;
    if (pem == NULL || n < 2 || pin_paths(dir, ip, folder, sizeof folder, file, sizeof file) != 0) {
        return 0;
    }
    pem[0] = '\0';
    fd = open(file, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return 0;
    }
    got = read(fd, pem, n - 1);
    close(fd);
    if (got < 0) {
        pem[0] = '\0';
        return 0;
    }
    pem[got] = '\0';
    return pem[0] != '\0';
}

int remote_gate_pin_save(const char *dir, const char *ip, const char *pem) {
    char folder[SIM_PATH_MAX];
    char file[SIM_PATH_MAX];
    struct stat st;
    if (pem == NULL || pem[0] == '\0') {
        return -1;
    }
    if (pin_paths(dir, ip, folder, sizeof folder, file, sizeof file) != 0) {
        return -1;
    }
    if (mkdir(folder, 0700) != 0 && stat(folder, &st) != 0) {
        return -1;
    }
    if (chmod(folder, 0700) != 0) {
        return -1;
    }
    return write_exact(file, pem, strlen(pem));
}
