#define _GNU_SOURCE

#include "sim7600/platform.h"
#include "sim7600/ports.h"

#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int helper_canon(void *ctx, const char *path, char *out, size_t n) {
    char resolved[PATH_MAX];
    size_t len;
    (void)ctx;
    if (path == NULL || out == NULL || n == 0) {
        return -1;
    }
    if (realpath(path, resolved) == NULL) {
        return -1;
    }
    len = strlen(resolved);
    if (len + 1 > n) {
        return -1;
    }
    memcpy(out, resolved, len + 1);
    return 0;
}

static int write_disable(const char *dir, char bit) {
    char path[SIM_PATH_MAX];
    size_t n;
    int fd;
    ssize_t wrote;
    n = strlen(dir);
    if (n + 9 > sizeof path) {
        return -1;
    }
    memcpy(path, dir, n);
    memcpy(path + n, "/disable", 9);
    fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    wrote = write(fd, &bit, 1);
    if (wrote != 1 || close(fd) != 0) {
        if (wrote != 1) {
            close(fd);
        }
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    platform io;
    posix_state *st;
    char canon[SIM_PATH_MAX];
    if (argc != 2) {
        return 1;
    }
    st = posix_state_new();
    if (st == NULL) {
        return 1;
    }
    platform_posix_init(&io, st);
    io.canon_path = helper_canon;
    if (usb_cycle_allowed(&io, argv[1]) != SIM_OK || helper_canon(NULL, argv[1], canon, sizeof canon) != 0) {
        posix_state_free(st);
        return 1;
    }
    if (write_disable(canon, '1') != 0) {
        posix_state_free(st);
        return 1;
    }
    (void)sleep(12);
    if (write_disable(canon, '0') != 0) {
        posix_state_free(st);
        return 1;
    }
    posix_state_free(st);
    return 0;
}
