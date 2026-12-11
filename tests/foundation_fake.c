#define _XOPEN_SOURCE 700
#include <cmocka.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/chime.h"
#include "sim7600/config.h"
#include "sim7600/log.h"
#include "sim7600/mms.h"
#include "sim7600/session.h"
#include "sim7600/pdu.h"
#include "sim7600/sms.h"
#include "sim7600/str.h"
#include "sim7600/text.h"
#include "sim7600/store.h"
#include "sim7600/wav.h"

#include "foundation_fake.h"

int64_t fake_mono(void *ctx) {
    (void)ctx;
    return 0;
}

void fake_iso(void *ctx, char *buf, size_t n) {
    (void)ctx;
    sim_copy(buf, n, "2026-01-01T00:00:00Z");
}

int fake_read(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    fake_io *io = ctx;
    (void)path;
    if (io->read_rc != 0) {
        return io->read_rc;
    }
    if (io->force_got > 0) {
        size_t m = io->file_len;
        if (m >= n) {
            m = n > 0 ? n - 1 : 0;
        }
        if (m > 0) {
            memcpy(buf, io->file, m);
        }
        *out = io->force_got;
        return 0;
    }
    if (io->file_len >= n) {
        return -1;
    }
    memcpy(buf, io->file, io->file_len);
    *out = io->file_len;
    return 0;
}

int fake_write(void *ctx, const char *path, const void *data, size_t n, int mode) {
    fake_io *io = ctx;
    (void)path;
    if (io->write_fail) {
        return -1;
    }
    io->write_mode = mode;
    if (n >= sizeof io->file) {
        return -1;
    }
    memcpy(io->file, data, n);
    io->file_len = n;
    io->file[n] = '\0';
    return 0;
}

int fake_append(void *ctx, const char *path, const void *data, size_t n, int mode) {
    fake_io *io = ctx;
    (void)path;
    (void)mode;
    if (io->write_fail) {
        return -1;
    }
    if (io->appends + n >= sizeof io->appended) {
        return -1;
    }
    memcpy(io->appended + io->appends, data, n);
    io->appends += (int)n;
    return 0;
}

int fake_mkdir(void *ctx, const char *path, int mode) {
    fake_io *io = ctx;
    (void)path;
    if (io->mkdir_fail) {
        return -1;
    }
    io->mkdir_mode = mode;
    return 0;
}

int fake_rename(void *ctx, const char *from, const char *to) {
    fake_io *io = ctx;
    (void)from;
    (void)to;
    return io->rename_fail ? -1 : 0;
}

int fake_size(void *ctx, const char *path, int64_t *out) {
    fake_io *io = ctx;
    (void)path;
    if (io->size_rc != 0) {
        return io->size_rc;
    }
    *out = io->size;
    return 0;
}

int unused_serial(void *ctx, const char *path, int baud, int *fd) {
    (void)ctx;
    (void)path;
    (void)baud;
    (void)fd;
    return -1;
}

void unused_close(void *ctx, int fd) {
    (void)ctx;
    (void)fd;
}

int unused_sw(void *ctx, int fd, const void *data, size_t n) {
    (void)ctx;
    (void)fd;
    (void)data;
    (void)n;
    return -1;
}

int unused_sr(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    (void)ctx;
    (void)fd;
    (void)data;
    (void)n;
    (void)timeout_ms;
    return -1;
}

int unused_list(void *ctx, const char *path, char names[][64], int max, int *count) {
    (void)ctx;
    (void)path;
    (void)names;
    (void)max;
    (void)count;
    return -1;
}

int unused_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    (void)ctx;
    (void)argv;
    (void)pid;
    (void)out_fd;
    return -1;
}

int unused_readfd(void *ctx, int fd, char *buf, size_t n) {
    (void)ctx;
    (void)fd;
    (void)buf;
    (void)n;
    return -1;
}

int unused_sig(void *ctx, int pid, int sig) {
    (void)ctx;
    (void)pid;
    (void)sig;
    return -1;
}

int unused_wait(void *ctx, int pid, int timeout_ms, int *status) {
    (void)ctx;
    (void)pid;
    (void)timeout_ms;
    (void)status;
    return -1;
}

int unused_pcm(void *ctx, const char *playback, const char *capture, int rate_hz) {
    (void)ctx;
    (void)playback;
    (void)capture;
    (void)rate_hz;
    return -1;
}

int unused_pcm_io(void *ctx, const void *data, size_t n) {
    (void)ctx;
    (void)data;
    (void)n;
    return -1;
}

int unused_pcm_in(void *ctx, void *data, size_t n) {
    (void)ctx;
    (void)data;
    (void)n;
    return -1;
}

void unused_pcm_close(void *ctx) {
    (void)ctx;
}

platform make_platform(fake_io *io) {
    platform p;
    memset(&p, 0, sizeof p);
    p.ctx = io;
    p.mono_ms = fake_mono;
    p.iso_utc = fake_iso;
    p.serial_open = unused_serial;
    p.serial_close = unused_close;
    p.serial_write = unused_sw;
    p.serial_read = unused_sr;
    p.read_file = fake_read;
    p.write_file = fake_write;
    p.append_file = fake_append;
    p.mkdirs = fake_mkdir;
    p.rename_path = fake_rename;
    p.file_size = fake_size;
    p.list_dir = unused_list;
    p.spawn = unused_spawn;
    p.read_fd = unused_readfd;
    p.signal_pid = unused_sig;
    p.wait_pid = unused_wait;
    p.pcm_open = unused_pcm;
    p.pcm_write = unused_pcm_io;
    p.pcm_read = unused_pcm_in;
    p.pcm_close = unused_pcm_close;
    return p;
}

