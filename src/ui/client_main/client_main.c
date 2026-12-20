#define _GNU_SOURCE

#include "app.h"

#include "sim7600/str.h"

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void *messenger_bus_open(void) {
    const char *addr = getenv("SIM7600_BUS_ADDRESS");
    GError *err = NULL;
    GDBusConnection *bus;
    if (addr != NULL && addr[0] != '\0') {
        bus = g_dbus_connection_new_for_address_sync(
            addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL,
            &err);
        g_clear_error(&err);
        return bus;
    }
    bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &err);
    g_clear_error(&err);
    return bus;
}

int client_audio(platform *io);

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

static int client_read_file(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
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

static int client_write_file(void *ctx, const char *path, const void *data, size_t n, int mode) {
    char tmp[SIM_PATH_MAX];
    size_t len;
    int fd;
    (void)ctx;
    if (path == NULL || (data == NULL && n > 0)) {
        return -1;
    }
    len = strlen(path);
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

static int client_mkdirs(void *ctx, const char *path, int mode) {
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

int main(void) {
    app_config cfg;
    platform io;
    char *gtk_argv[2];
    const char *home;
    int rc;

    home = getenv("HOME");
    if (home == NULL || home[0] == '\0') {
        fprintf(stderr, "HOME is not set\n");
        return 1;
    }
    config_init(&cfg);
    if (config_set_paths(&cfg, home, getenv("XDG_CONFIG_HOME"), getenv("XDG_DATA_HOME")) != SIM_OK) {
        fprintf(stderr, "Could not build the configuration paths\n");
        return 1;
    }
    if (client_audio(&io) != 0) {
        fprintf(stderr, "Could not start the platform layer\n");
        return 1;
    }
    io.read_file = client_read_file;
    io.write_file = client_write_file;
    io.mkdirs = client_mkdirs;
    if (io.mkdirs(io.ctx, cfg.config_dir, 0700) != 0) {
        fprintf(stderr, "Could not create the configuration directory\n");
        free(io.ctx);
        return 1;
    }
    if (config_load(&cfg, &io, cfg.config_path) != SIM_OK) {
        fprintf(stderr, "Could not read the configuration. Continuing with defaults.\n");
    }
    app_note_file_modem(cfg.port, cfg.baud);
    gtk_argv[0] = "sim7600-messenger-client";
    gtk_argv[1] = NULL;
    rc = app_run(1, gtk_argv, NULL, &cfg, &io);
    if (io.pcm_close != NULL) {
        io.pcm_close(io.ctx);
    }
    free(io.ctx);
    return rc;
}
