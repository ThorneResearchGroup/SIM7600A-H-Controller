#define _XOPEN_SOURCE 700

#include <cmocka.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/pdu.h"
#include "sim7600/session.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include "session_fake.h"

static int inhibit_list(void *ctx, const char *path, char names[][64], int max, int *count) {
    fake_io *fake = ctx;
    char dev[SIM_PATH_MAX];
    char iface[SIM_PATH_MAX];
    if (path == NULL || names == NULL || count == NULL || max < 1 || fake->scan_usb[0] == '\0') {
        return -1;
    }
    *count = 0;
    snprintf(dev, sizeof dev, "/sys/bus/usb/devices/%s", fake->scan_usb);
    snprintf(iface, sizeof iface, "/sys/bus/usb/devices/%s/%s:1.2", fake->scan_usb, fake->scan_usb);
    if (strcmp(path, "/sys/bus/usb/devices") == 0) {
        sim_copy(names[0], 64, fake->scan_usb);
        *count = 1;
        return 0;
    }
    if (strcmp(path, dev) == 0) {
        size_t ulen = strlen(fake->scan_usb);
        if (ulen + 5 > 64) {
            return -1;
        }
        memcpy(names[0], fake->scan_usb, ulen);
        memcpy(names[0] + ulen, ":1.2", 5);
        *count = 1;
        return 0;
    }
    if (strcmp(path, iface) == 0) {
        sim_copy(names[0], 64, "ttyUSB2");
        *count = 1;
        return 0;
    }
    return -1;
}

static int inhibit_read(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    fake_io *fake = ctx;
    char vendor[SIM_PATH_MAX];
    char product[SIM_PATH_MAX];
    const char *text = NULL;
    size_t len;
    if (path == NULL || buf == NULL || out == NULL || n < 2) {
        return -1;
    }
    snprintf(vendor, sizeof vendor, "/sys/bus/usb/devices/%s/idVendor", fake->scan_usb);
    snprintf(product, sizeof product, "/sys/bus/usb/devices/%s/idProduct", fake->scan_usb);
    if (strcmp(path, vendor) == 0) {
        text = "1e0e\n";
    } else if (strcmp(path, product) == 0) {
        text = "9001\n";
    } else {
        return -1;
    }
    len = strlen(text);
    if (len >= n) {
        return -1;
    }
    memcpy(buf, text, len + 1);
    *out = len;
    return 0;
}

static int inhibit_canon(void *ctx, const char *path, char *out, size_t n) {
    fake_io *fake = ctx;
    if (fake->canon_fail) {
        return -1;
    }
    if (path != NULL && strcmp(path, "/sys/bus/usb/devices/3-10") == 0) {
        sim_copy(out, n, "/sys/devices/pci0000:80/0000:80:14.0/usb3/3-10");
        return 0;
    }
    return -1;
}

static int atreset_open(void *ctx, const char *path, int baud, int *fd) {
    fake_io *fake = ctx;
    fake->opens++;
    return fake_open(ctx, path, baud, fd);
}

static int atreset_write(void *ctx, int fd, const void *data, size_t n) {
    fake_io *fake = ctx;
    (void)fd;
    if (n > 0 && memchr(data, '\r', n) != NULL) {
        fake->at_wrote = 1;
    }
    return (int)n;
}

static int atreset_read(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    fake_io *fake = ctx;
    const char *ok = "\r\nOK\r\n";
    size_t len = strlen(ok);
    (void)fd;
    (void)timeout_ms;
    if (!fake->at_wrote) {
        return 0;
    }
    fake->at_wrote = 0;
    fake->at_answer_n++;
    if (fake->at_silent || fake->at_answer_n == 1) {
        return 0;
    }
    if (n < len) {
        return 0;
    }
    memcpy(data, ok, len);
    if (fake->at_answer_n == 2) {
        sim_copy(fake->first_ok, sizeof fake->first_ok, ok);
        fake->opens_at_ok = fake->opens;
    }
    return (int)len;
}

static int atreset_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    fake_io *fake = ctx;
    int i;
    if (fake->spawn_lines < 6 && argv != NULL) {
        char *dst = fake->spawn_line[fake->spawn_lines];
        size_t used = 0;
        dst[0] = '\0';
        for (i = 0; argv[i] != NULL; i++) {
            size_t len = strlen(argv[i]);
            if (used != 0 && used + 1 < SIM_PATH_MAX) {
                dst[used++] = ' ';
            }
            if (used + len >= SIM_PATH_MAX) {
                break;
            }
            memcpy(dst + used, argv[i], len);
            used += len;
            dst[used] = '\0';
        }
        fake->spawn_lines++;
    }
    if (argv != NULL) {
        for (i = 0; argv[i] != NULL; i++) {
            if (strcmp(argv[i], "--reset") == 0) {
                fake->reset_n++;
            }
        }
    }
    return fake_spawn(ctx, argv, pid, out_fd);
}

static int atreset_read_fd(void *ctx, int fd, char *buf, size_t n) {
    fake_io *fake = ctx;
    const char *msg = "successfully inhibited\n";
    size_t len;
    (void)fd;
    if (fake->spawn_lines > 0 && strstr(fake->spawn_line[fake->spawn_lines - 1], "--reset") != NULL) {
        msg = "successfully reset\n";
    }
    len = strlen(msg);
    if (len > n) {
        len = n;
    }
    memcpy(buf, msg, len);
    return (int)len;
}

static int inhibit_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    fake_io *fake = ctx;
    int i;
    fake->seq++;
    if (fake->spawn_n == 0) {
        fake->spawn_seq = fake->seq;
    }
    if (fake->spawn_n < 4 && argv != NULL) {
        fake->spawn_arg[fake->spawn_n][0] = '\0';
        for (i = 0; argv[i] != NULL; i++) {
            if (strncmp(argv[i], "--inhibit-device=", 17) == 0) {
                sim_copy(fake->spawn_arg[fake->spawn_n], sizeof fake->spawn_arg[0], argv[i]);
                break;
            }
        }
    }
    if (fake->spawn_n < 4) {
        fake->spawn_n++;
    }
    return fake_spawn(ctx, argv, pid, out_fd);
}

static int inhibit_open(void *ctx, const char *path, int baud, int *fd) {
    fake_io *fake = ctx;
    int i;
    fake->seq++;
    if (fake->open_ok == 0) {
        fake->open_seq = fake->seq;
    }
    fake->open_ok++;
    for (i = 0; i < fake->spawn_n; i++) {
        if (strstr(fake->spawn_arg[i], "--inhibit-device=") != NULL) {
            fake->open_fail++;
            return -1;
        }
    }
    return fake_open(ctx, path, baud, fd);
}

static void drive_inhibit(const char *usb, int mode) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    int i;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    sim_copy(fake.scan_usb, sizeof fake.scan_usb, usb);
    fake.canon_fail = mode == 2;
    arm_platform(&io, &fake);
    io.list_dir = inhibit_list;
    io.read_file = inhibit_read;
    io.serial_open = inhibit_open;
    io.spawn = inhibit_spawn;
    io.canon_path = mode == 0 ? NULL : inhibit_canon;
    config_init(&cfg);
    cfg.port[0] = '\0';
    modem = session_new(&io, &cfg, NULL);
    assert_non_null(modem);
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    assert_int_equal(fake.spawn_n, 0);
    for (i = 0; i < fake.spawn_n; i++) {
        assert_null(strstr(fake.spawn_arg[i], "--inhibit-device="));
        assert_null(strstr(fake.spawn_arg[i], "mmcli"));
    }
    assert_true(fake.open_ok >= 1);
    assert_string_equal(fake.saved_port, "/dev/ttyUSB2");
    session_free(modem);
}

void test_session_inhibit_canonical(void **state) {
    char *usb1;
    char *live;
    const char *missing = "3-10";
    char uid[SIM_PATH_MAX];
    (void)state;
    drive_inhibit("3-10", 1);
    drive_inhibit("3-10", 2);
    live = realpath("/sys/bus/usb/devices/3-10", NULL);
    if (live != NULL) {
        missing = "sim7600-missing";
        free(live);
    }
    snprintf(uid, sizeof uid, "/sys/bus/usb/devices/%s", missing);
    assert_null(realpath(uid, NULL));
    drive_inhibit(missing, 0);
    usb1 = realpath("/sys/bus/usb/devices/usb1", NULL);
    assert_non_null(usb1);
    assert_true(strcmp(usb1, "/sys/bus/usb/devices/usb1") != 0);
    drive_inhibit("usb1", 0);
    free(usb1);
}

void test_session_at_reset(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    int resets;
    int saw;
    int i;
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    sim_copy(fake.scan_usb, sizeof fake.scan_usb, "3-10");
    arm_platform(&io, &fake);
    io.list_dir = inhibit_list;
    io.read_file = inhibit_read;
    io.serial_open = atreset_open;
    io.serial_write = atreset_write;
    io.serial_read = atreset_read;
    io.spawn = atreset_spawn;
    io.read_fd = atreset_read_fd;
    io.canon_path = inhibit_canon;
    config_init(&cfg);
    cfg.port[0] = '\0';
    modem = session_new(&io, &cfg, NULL);
    assert_non_null(modem);
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    saw = 0;
    for (i = 0; i < fake.spawn_lines; i++) {
        if (strstr(fake.spawn_line[i], "--reset") != NULL) {
            saw = 1;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(fake.reset_n, 1);
    assert_string_equal(fake.first_ok, "\r\nOK\r\n");
    assert_true(fake.opens > fake.opens_at_ok);
    assert_string_equal(fake.saved_port, "/dev/ttyUSB2");
    resets = fake.reset_n;
    fake.at_silent = 1;
    fake.now = 100000;
    session_poll(modem, &ev);
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    assert_int_equal(fake.reset_n, resets);
    printf("at reset\n");
    fflush(stdout);
    session_free(modem);
}
