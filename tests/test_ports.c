#define _XOPEN_SOURCE 700
#include <cmocka.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/config.h"
#include "sim7600/log.h"
#include "sim7600/ports.h"
#include "sim7600/session.h"
#include "sim7600/str.h"

#pragma message "zero-tty usb idle"

static void sim_copy_path(port_probe *rows, int i, const char *path, int iface, const char *usb);

typedef struct {
    const char *path;
    const char *body;
    const char *kids[12];
    int nkids;
    int missing;
    int huge;
} fs_ent;

typedef struct {
    const char *path;
    int open_rc;
    int bad_fd;
    const char *reads[6];
    int nreads;
    int read_i;
    int write_mode;
    char written[128];
    size_t written_n;
    int fd;
    int writes;
    int err;
} port_script;

static char usb_log_path[128];

typedef struct {
    fs_ent *fs;
    int nfs;
    port_script *ports;
    int nports;
    int next_fd;
    int list_fail;
} box;

static fs_ent *find_fs(box *b, const char *path) {
    int i;
    for (i = 0; i < b->nfs; i++) {
        if (strcmp(b->fs[i].path, path) == 0) {
            return &b->fs[i];
        }
    }
    return NULL;
}

static int fs_read(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    box *b = ctx;
    fs_ent *ent = find_fs(b, path);
    size_t len;
    if (ent == NULL || ent->missing) {
        return 1;
    }
    if (ent->huge) {
        *out = n;
        return 0;
    }
    len = strlen(ent->body);
    if (len >= n) {
        return -1;
    }
    memcpy(buf, ent->body, len);
    buf[len] = '\0';
    *out = len;
    return 0;
}

static int fs_list(void *ctx, const char *path, char names[][64], int max, int *count) {
    box *b = ctx;
    fs_ent *ent;
    int i;
    int n;
    if (b->list_fail && strcmp(path, "FAIL") == 0) {
        *count = 0;
        return -1;
    }
    ent = find_fs(b, path);
    if (ent == NULL) {
        *count = 0;
        return -1;
    }
    n = ent->nkids;
    if (n > max) {
        *count = max;
        return -1;
    }
    for (i = 0; i < n; i++) {
        strncpy(names[i], ent->kids[i], 63);
        names[i][63] = '\0';
    }
    *count = n;
    return 0;
}

static port_script *find_port(box *b, const char *path) {
    int i;
    for (i = 0; i < b->nports; i++) {
        if (strcmp(b->ports[i].path, path) == 0) {
            return &b->ports[i];
        }
    }
    return NULL;
}

static port_script *find_fd(box *b, int fd) {
    int i;
    for (i = 0; i < b->nports; i++) {
        if (b->ports[i].fd == fd) {
            return &b->ports[i];
        }
    }
    return NULL;
}

static int ser_open(void *ctx, const char *path, int baud, int *fd) {
    box *b = ctx;
    port_script *p = find_port(b, path);
    (void)baud;
    if (p == NULL || p->open_rc != 0) {
        if (p != NULL && p->err != 0) {
            errno = p->err;
        }
        return -1;
    }
    if (p->bad_fd) {
        *fd = -1;
        return 0;
    }
    p->fd = b->next_fd++;
    p->read_i = 0;
    *fd = p->fd;
    return 0;
}

static void ser_close(void *ctx, int fd) {
    (void)ctx;
    (void)fd;
}

static int ser_write(void *ctx, int fd, const void *data, size_t n) {
    box *b = ctx;
    port_script *p = find_fd(b, fd);
    size_t take = n;
    if (p == NULL) {
        return -1;
    }
    if (p->write_mode == 1) {
        return -1;
    }
    if (p->write_mode == 2) {
        return (int)n + 9;
    }
    if (p->write_mode == 3) {
        return 0;
    }
    if (p->write_mode == 5 && p->writes > 0) {
        return -1;
    }
    if (p->write_mode == 4 && n > 1) {
        take = 1;
    }
    if (p->written_n + take < sizeof p->written) {
        memcpy(p->written + p->written_n, data, take);
        p->written_n += take;
        p->written[p->written_n] = '\0';
    }
    p->writes++;
    return (int)take;
}

static int ser_read(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    box *b = ctx;
    port_script *p = find_fd(b, fd);
    const char *chunk;
    size_t len;
    (void)timeout_ms;
    if (p == NULL || p->read_i >= p->nreads) {
        return 0;
    }
    chunk = p->reads[p->read_i++];
    if (strcmp(chunk, "FAIL") == 0) {
        return -1;
    }
    if (strcmp(chunk, "BIG") == 0) {
        return (int)n + 4;
    }
    if (chunk[0] == '\0') {
        return 0;
    }
    len = strlen(chunk);
    if (len > n) {
        len = n;
    }
    memcpy(data, chunk, len);
    return (int)len;
}

static void bind_fs(box *b, platform *io) {
    memset(io, 0, sizeof *io);
    io->ctx = b;
    io->read_file = fs_read;
    io->list_dir = fs_list;
}

static void bind_ser(box *b, platform *io) {
    memset(io, 0, sizeof *io);
    io->ctx = b;
    io->serial_open = ser_open;
    io->serial_close = ser_close;
    io->serial_read = ser_read;
    io->serial_write = ser_write;
}

static void test_choose(void **state) {
    port_choice choice;
    port_probe rows[PORT_SLOTS + 1];
    int i;
    (void)state;
    ports_choose(NULL, 1, NULL);
    memset(&choice, 0x5a, sizeof choice);
    ports_choose(NULL, 1, &choice);
    assert_int_equal(choice.at[0], 0);
    memset(rows, 0, sizeof rows);
    ports_choose(rows, 0, &choice);
    assert_int_equal(choice.at[0], 0);
    assert_int_equal(choice.gnss[0], 0);
    assert_int_equal(choice.pcm[0], 0);
    assert_int_equal(choice.diag[0], 0);
    assert_int_equal(choice.netdev[0], 0);
    assert_int_equal(choice.usb[0], 0);
    ports_choose(rows, -1, &choice);
    assert_int_equal(choice.at[0], 0);
    assert_int_equal(choice.gnss[0], 0);
    assert_int_equal(choice.pcm[0], 0);
    assert_int_equal(choice.diag[0], 0);
    assert_int_equal(choice.netdev[0], 0);
    assert_int_equal(choice.usb[0], 0);
    sim_copy_path(rows, 0, "/dev/ttyUSB1", 3, "1-2");
    rows[0].at_ok = 1;
    sim_copy_path(rows, 1, "/dev/ttyUSB2", 2, "1-2");
    rows[1].at_ok = 1;
    rows[1].sim7600 = 1;
    sim_copy_path(rows, 2, "/dev/gnss", 1, "1-2");
    rows[2].nmea = 1;
    rows[2].sim7600 = 1;
    sim_copy_path(rows, 3, "/dev/ttyUSB5", 5, "1-2");
    sim_copy_path(rows, 4, "/dev/ttyUSB4", 4, "1-2");
    sim_copy_path(rows, 5, "", 9, "x");
    ports_choose(rows, 6, &choice);
    assert_string_equal(choice.at, "/dev/ttyUSB2");
    assert_string_equal(choice.gnss, "/dev/gnss");
    assert_string_equal(choice.pcm, "/dev/ttyUSB4");
    assert_string_equal(choice.diag, "/dev/ttyUSB1");
    assert_string_equal(choice.usb, "1-2");

    memset(rows, 0, sizeof rows);
    sim_copy_path(rows, 0, "/dev/a", 1, "");
    rows[0].at_ok = 1;
    sim_copy_path(rows, 1, "/dev/g", 1, "9-9");
    rows[1].nmea = 1;
    sim_copy_path(rows, 2, "/dev/p", 1, "9-9");
    sim_copy_path(rows, 3, "/dev/d", 2, "9-9");
    ports_choose(rows, 4, &choice);
    assert_string_equal(choice.at, "/dev/a");
    assert_string_equal(choice.pcm, "/dev/p");
    assert_string_equal(choice.diag, "/dev/d");
    assert_string_equal(choice.usb, "9-9");

    memset(rows, 0, sizeof rows);
    sim_copy_path(rows, 0, "/dev/only", 3, "u");
    ports_choose(rows, 1, &choice);
    assert_string_equal(choice.pcm, "/dev/only");
    assert_int_equal(choice.diag[0], 0);
    assert_int_equal(choice.at[0], 0);

    memset(rows, 0, sizeof rows);
    for (i = 0; i < PORT_SLOTS + 1; i++) {
        sim_copy_path(rows, i, "/dev/x", 1, "u");
        rows[i].at_ok = 1;
    }
    rows[PORT_SLOTS].sim7600 = 1;
    sim_copy_path(rows, PORT_SLOTS, "/dev/late", 4, "late");
    ports_choose(rows, PORT_SLOTS + 1, &choice);
    assert_string_equal(choice.at, "/dev/x");
}

static void sim_copy_path(port_probe *rows, int i, const char *path, int iface, const char *usb) {
    memset(&rows[i], 0, sizeof rows[i]);
    strncpy(rows[i].path, path, sizeof rows[i].path - 1);
    strncpy(rows[i].usb, usb, sizeof rows[i].usb - 1);
    rows[i].iface = iface;
}

static void test_scan(void **state) {
    static fs_ent tree[] = {
        {"/sys", NULL, {"1-1", "2-1:1.0", "1-2", "1-9", "1-3", "usb1"}, 6, 0, 0},
        {"/sys/1-1/idVendor", "1234\n", {0}, 0, 0, 0},
        {"/sys/1-1/idProduct", "5678\n", {0}, 0, 0, 0},
        {"/sys/1-9/idVendor", "1e0e\n", {0}, 0, 0, 0},
        {"/sys/1-9/idProduct", "9002\n", {0}, 0, 0, 0},
        {"/sys/1-2/idVendor", "1E0E\n", {0}, 0, 0, 0},
        {"/sys/1-2/idProduct", "9001\r\n", {0}, 0, 0, 0},
        {"/sys/1-2", NULL, {"idVendor", "1-2:1.0", "1-2:1.1", "1-2:1.2", "1-2:1.4", "power"}, 6, 0, 0},
        {"/sys/1-2/1-2:1.0/bInterfaceNumber", "00\n", {0}, 0, 0, 0},
        {"/sys/1-2/1-2:1.0", NULL, {"tty"}, 1, 0, 0},
        {"/sys/1-2/1-2:1.0/tty", NULL, {"ttyUSB0", "ep"}, 2, 0, 0},
        {"/sys/1-2/1-2:1.1/bInterfaceNumber", "02", {0}, 0, 0, 0},
        {"/sys/1-2/1-2:1.1", NULL, {"ttyUSB1", "ep"}, 2, 0, 0},
        {"/sys/1-2/1-2:1.2/bInterfaceNumber", "", {0}, 0, 0, 0},
        {"/sys/1-2/1-2:1.2", NULL, {"tty", "net"}, 2, 0, 0},
        {"/sys/1-2/1-2:1.2/tty", NULL, {"ttyUSB2", ""}, 2, 0, 0},
        {"/sys/1-2/1-2:1.2/net", NULL, {"wwan0", "extra0"}, 2, 0, 0},
        {"/sys/1-2/1-2:1.4", NULL, {"ttyUSB4"}, 1, 0, 0},
        {"/sys/1-3/idVendor", "1e0e\n", {0}, 0, 0, 0},
        {"/sys/1-3/idProduct", "9001\n", {0}, 0, 0, 0},
        {"/sys/1-3", NULL, {"1-3:1.0"}, 1, 0, 0},
        {"/sys/1-3/1-3:1.0", NULL, {"ttyUSB9"}, 1, 0, 0},
    };
    box b;
    platform io;
    port_scan scan;
    char long_root[500];
    fs_ent long_tree[1];
    (void)state;
    memset(&b, 0, sizeof b);
    b.fs = tree;
    b.nfs = (int)(sizeof tree / sizeof tree[0]);
    bind_fs(&b, &io);
    assert_int_equal(ports_scan(NULL, "/sys", &scan), SIM_ERR);
    assert_int_equal(ports_scan(&io, NULL, &scan), SIM_ERR);
    assert_int_equal(ports_scan(&io, "", &scan), SIM_ERR);
    assert_int_equal(ports_scan(&io, "/sys", NULL), SIM_ERR);
    io.list_dir = NULL;
    assert_int_equal(ports_scan(&io, "/sys", &scan), SIM_ERR);
    io.list_dir = fs_list;
    b.list_fail = 1;
    assert_int_equal(ports_scan(&io, "FAIL", &scan), SIM_ERR);
    b.list_fail = 0;
    assert_int_equal(ports_scan(&io, "/sys", &scan), SIM_OK);
    assert_string_equal(scan.usb, "1-2");
    assert_string_equal(scan.netdev, "wwan0");
    assert_int_equal(scan.n, 4);
    assert_string_equal(scan.nodes[0].path, "/dev/ttyUSB0");
    assert_int_equal(scan.nodes[0].iface, 0);
    assert_string_equal(scan.nodes[1].path, "/dev/ttyUSB1");
    assert_int_equal(scan.nodes[1].iface, 2);
    assert_string_equal(scan.nodes[2].path, "/dev/ttyUSB2");
    assert_int_equal(scan.nodes[2].iface, -1);
    assert_string_equal(scan.nodes[3].path, "/dev/ttyUSB4");
    assert_int_equal(scan.nodes[3].iface, -1);
    assert_string_equal(scan.nodes[0].usb, "1-2");

    memset(long_root, 'p', sizeof long_root - 1);
    long_root[sizeof long_root - 1] = '\0';
    long_tree[0].path = long_root;
    long_tree[0].body = NULL;
    long_tree[0].kids[0] = "1-2";
    long_tree[0].nkids = 1;
    long_tree[0].missing = 0;
    long_tree[0].huge = 0;
    b.fs = long_tree;
    b.nfs = 1;
    assert_int_equal(ports_scan(&io, long_root, &scan), SIM_OK);
    assert_int_equal(scan.n, 0);
    assert_int_equal(scan.usb[0], 0);
}

static void test_scan_edges(void **state) {
    static fs_ent edge[] = {
        {"/e", NULL, {"nov", "nop", "hug", "junk", "nul"}, 5, 0, 0},
        {"/e/nop/idVendor", "abcd\n", {0}, 0, 0, 0},
        {"/e/hug/idVendor", "", {0}, 0, 0, 1},
        {"/e/junk/idVendor", "1e0eX", {0}, 0, 0, 0},
        {"/e/junk/idProduct", "9001", {0}, 0, 0, 0},
        {"/e/nul/idVendor", "1e0e", {0}, 0, 0, 0},
        {"/e/nul/idProduct", "9001", {0}, 0, 0, 0},
        {"/e/nul", NULL, {"nul:1.0", "nul:1.1", "nul:1.2", "nul:1.3", "nul:1.4", "nul:1.5", "nul:1.6", "nul:1.7", "nul:1.8"}, 9, 0, 0},
        {"/e/nul/nul:1.0/bInterfaceNumber", "\n", {0}, 0, 0, 0},
        {"/e/nul/nul:1.0", NULL, {"ep", "ttyUSB0"}, 2, 0, 0},
        {"/e/nul/nul:1.1/bInterfaceNumber", "-1", {0}, 0, 0, 0},
        {"/e/nul/nul:1.1", NULL, {"ttyUSB1"}, 1, 0, 0},
        {"/e/nul/nul:1.2/bInterfaceNumber", "100", {0}, 0, 0, 0},
        {"/e/nul/nul:1.2", NULL, {"ttyUSB2"}, 1, 0, 0},
        {"/e/nul/nul:1.3/bInterfaceNumber", "02\r", {0}, 0, 0, 0},
        {"/e/nul/nul:1.3", NULL, {"ttyUSB3"}, 1, 0, 0},
        {"/e/nul/nul:1.4/bInterfaceNumber", "02x", {0}, 0, 0, 0},
        {"/e/nul/nul:1.4", NULL, {"ttyUSB4"}, 1, 0, 0},
        {"/e/nul/nul:1.5/bInterfaceNumber", "10000000000000000000", {0}, 0, 0, 0},
        {"/e/nul/nul:1.5", NULL, {"ttyUSB5"}, 1, 0, 0},
        {"/e/nul/nul:1.7", NULL, {"tty", "net"}, 2, 0, 0},
        {"/e/nul/nul:1.8", NULL, {"tty"}, 1, 0, 0},
        {"/e/nul/nul:1.8/tty", NULL, {"ttyUSB6", "ttyUSB7", "ttyUSB8", "ttyUSB9", "ttyUSBa", ""}, 6, 0, 0},
    };
    char root[512];
    char vendor[512];
    char product[512];
    char device[512];
    char iface[520];
    char long_name[64];
    char short_name[48];
    char wide[512];
    fs_ent ents[5];
    fs_ent one;
    fs_ent lone;
    box b;
    platform io;
    port_scan scan;
    int n;
    (void)state;

    memset(&b, 0, sizeof b);
    b.fs = edge;
    b.nfs = (int)(sizeof edge / sizeof edge[0]);
    bind_fs(&b, &io);
    io.read_file = NULL;
    assert_int_equal(ports_scan(&io, "/e", &scan), SIM_OK);
    assert_int_equal(scan.n, 0);
    io.read_file = fs_read;
    assert_int_equal(ports_scan(&io, "/e", &scan), SIM_OK);
    assert_string_equal(scan.usb, "nul");
    assert_int_equal(scan.n, 8);
    assert_string_equal(scan.nodes[0].path, "/dev/ttyUSB0");
    assert_int_equal(scan.nodes[3].iface, 2);
    assert_string_equal(scan.nodes[7].path, "/dev/ttyUSB7");

    memset(&lone, 0, sizeof lone);
    memset(wide, 'a', 499);
    wide[499] = '\0';
    lone.path = wide;
    lone.kids[0] = "zz";
    lone.nkids = 1;
    b.fs = &lone;
    b.nfs = 1;
    assert_int_equal(ports_scan(&io, wide, &scan), SIM_OK);
    assert_int_equal(scan.n, 0);
    assert_int_equal(scan.usb[0], 0);

    memset(root, 'b', 460);
    root[460] = '\0';
    memset(long_name, 'y', 63);
    long_name[0] = 'L';
    long_name[1] = ':';
    long_name[63] = '\0';
    memset(short_name, 'c', 45);
    short_name[0] = 'i';
    short_name[1] = ':';
    short_name[45] = '\0';
    n = snprintf(vendor, sizeof vendor, "%s/m2/idVendor", root);
    assert_true(n > 0 && (size_t)n < sizeof vendor);
    n = snprintf(product, sizeof product, "%s/m2/idProduct", root);
    assert_true(n > 0 && (size_t)n < sizeof product);
    n = snprintf(device, sizeof device, "%s/m2", root);
    assert_true(n > 0 && (size_t)n < sizeof device);
    n = snprintf(iface, sizeof iface, "%s/%s", device, short_name);
    assert_true(n > 0 && (size_t)n < sizeof iface);
    memset(ents, 0, sizeof ents);
    ents[0].path = root;
    ents[0].kids[0] = "m2";
    ents[0].nkids = 1;
    ents[1].path = vendor;
    ents[1].body = "1e0e\n";
    ents[2].path = product;
    ents[2].body = "9001\n";
    ents[3].path = device;
    ents[3].kids[0] = long_name;
    ents[3].kids[1] = short_name;
    ents[3].nkids = 2;
    ents[4].path = iface;
    ents[4].kids[0] = "tty";
    ents[4].kids[1] = "net";
    ents[4].nkids = 2;
    b.fs = ents;
    b.nfs = 5;
    assert_int_equal(ports_scan(&io, root, &scan), SIM_OK);
    assert_string_equal(scan.usb, "m2");
    assert_int_equal(scan.n, 0);

    memset(&one, 0, sizeof one);
    one.path = "/z";
    one.kids[0] = "1-1";
    one.nkids = 1;
    b.fs = &one;
    b.nfs = 1;
    assert_int_equal(ports_scan(&io, "/z", &scan), SIM_OK);
    assert_int_equal(scan.n, 0);
    {
        static fs_ent gone[] = {
            {"/m", NULL, {"1-4"}, 1, 0, 0},
            {"/m/1-4/idVendor", "1e0e\n", {0}, 0, 0, 0},
            {"/m/1-4/idProduct", "9001\n", {0}, 0, 0, 0},
        };
        b.fs = gone;
        b.nfs = 3;
        assert_int_equal(ports_scan(&io, "/m", &scan), SIM_OK);
        assert_string_equal(scan.usb, "1-4");
        assert_int_equal(scan.n, 0);
    }
}

typedef struct {
    int root_max;
    int child_max;
} wide_box;

static int wide_read(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    const char *body = NULL;
    size_t len;
    (void)ctx;
    if (strcmp(path, "/w/d39/idVendor") == 0 || strcmp(path, "/w/d39/idProduct") == 0) {
        body = strcmp(path, "/w/d39/idVendor") == 0 ? "1e0e\n" : "9001\n";
    } else if (strcmp(path, "/w/d39/i39:1.0/bInterfaceNumber") == 0) {
        body = "02\n";
    } else if (strncmp(path, "/w/d", 4) == 0 && strstr(path, "/idVendor") != NULL) {
        body = "0000\n";
    } else if (strstr(path, "/idProduct") != NULL) {
        body = "0000\n";
    } else {
        return 1;
    }
    len = strlen(body);
    if (len >= n) {
        return -1;
    }
    memcpy(buf, body, len);
    buf[len] = '\0';
    *out = len;
    return 0;
}

static int wide_list(void *ctx, const char *path, char names[][64], int max, int *count) {
    wide_box *seen = ctx;
    int i;
    if (strcmp(path, "/w") == 0) {
        seen->root_max = max;
        if (max < 40) {
            *count = max;
            return -1;
        }
        for (i = 0; i < 40; i++) {
            snprintf(names[i], 64, "d%02d", i);
        }
        *count = 40;
        return 0;
    }
    if (strcmp(path, "/w/d39") == 0) {
        if (max > seen->child_max) {
            seen->child_max = max;
        }
        if (max < 40) {
            *count = max;
            return -1;
        }
        for (i = 0; i < 39; i++) {
            snprintf(names[i], 64, "c%02d", i);
        }
        snprintf(names[39], 64, "i39:1.0");
        *count = 40;
        return 0;
    }
    if (strcmp(path, "/w/d39/i39:1.0") == 0) {
        if (max > seen->child_max) {
            seen->child_max = max;
        }
        if (max < 1) {
            *count = max;
            return -1;
        }
        snprintf(names[0], 64, "ttyUSB0");
        *count = 1;
        return 0;
    }
    *count = 0;
    return -1;
}

static int trunc_read(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    const char *body = NULL;
    size_t len;
    (void)ctx;
    if (strcmp(path, "/t/dev/idVendor") == 0) {
        body = "1e0e\n";
    } else if (strcmp(path, "/t/dev/idProduct") == 0) {
        body = "9001\n";
    } else {
        return 1;
    }
    len = strlen(body);
    if (len >= n) {
        return -1;
    }
    memcpy(buf, body, len);
    buf[len] = '\0';
    *out = len;
    return 0;
}

static int trunc_list(void *ctx, const char *path, char names[][64], int max, int *count) {
    (void)ctx;
    if (strcmp(path, "/t") == 0) {
        if (max < 1) {
            *count = max;
            return -1;
        }
        snprintf(names[0], 64, "dev");
        *count = 1;
        return 0;
    }
    if (strcmp(path, "/t/dev") == 0) {
        *count = max;
        return -1;
    }
    *count = 0;
    return -1;
}

static void test_scan_wide(void **state) {
    wide_box seen;
    platform io;
    port_scan scan;
    (void)state;
    memset(&seen, 0, sizeof seen);
    memset(&io, 0, sizeof io);
    io.ctx = &seen;
    io.read_file = wide_read;
    io.list_dir = wide_list;
    assert_int_equal(ports_scan(&io, "/w", &scan), SIM_OK);
    assert_int_equal(scan.n, 1);
    assert_string_equal(scan.usb, "d39");
    assert_string_equal(scan.nodes[0].path, "/dev/ttyUSB0");
    assert_int_equal(scan.nodes[0].iface, 2);
    assert_true(seen.root_max >= 128);
    assert_true(seen.child_max >= 64);

    memset(&io, 0, sizeof io);
    io.read_file = trunc_read;
    io.list_dir = trunc_list;
    assert_int_equal(ports_scan(&io, "/t", &scan), SIM_ERR);
}

static void test_classify(void **state) {
    box b;
    platform io;
    port_node nodes[PORT_SLOTS + 1];
    port_script ports[8];
    port_choice choice;
    int i;
    (void)state;
    memset(&b, 0, sizeof b);
    memset(nodes, 0, sizeof nodes);
    memset(ports, 0, sizeof ports);
    bind_ser(&b, &io);
    assert_int_equal(ports_classify(NULL, nodes, 1, 115200, &choice), SIM_ERR);
    assert_int_equal(ports_classify(&io, nodes, 1, 0, &choice), SIM_ERR);
    assert_int_equal(ports_classify(&io, nodes, -1, 115200, &choice), SIM_ERR);
    assert_int_equal(ports_classify(&io, nodes, 1, 115200, NULL), SIM_ERR);
    assert_int_equal(ports_classify(&io, NULL, 0, 115200, &choice), SIM_OK);
    assert_int_equal(ports_classify(&io, NULL, 2, 115200, &choice), SIM_OK);
    io.serial_read = NULL;
    strncpy(nodes[0].path, "/dev/ttyUSB0", sizeof nodes[0].path - 1);
    assert_int_equal(ports_classify(&io, nodes, 1, 115200, &choice), SIM_ERR);
    io.serial_close = NULL;
    io.serial_read = ser_read;
    assert_int_equal(ports_classify(&io, nodes, 1, 115200, &choice), SIM_ERR);
    io.serial_write = NULL;
    io.serial_close = ser_close;
    assert_int_equal(ports_classify(&io, nodes, 1, 115200, &choice), SIM_ERR);
    io.serial_open = NULL;
    io.serial_write = ser_write;
    assert_int_equal(ports_classify(&io, nodes, 1, 115200, &choice), SIM_ERR);
    io.serial_open = ser_open;

    strncpy(nodes[0].path, "/dev/nmea0", sizeof nodes[0].path - 1);
    nodes[0].iface = 1;
    strncpy(nodes[0].usb, "1-2", sizeof nodes[0].usb - 1);
    strncpy(nodes[1].path, "/dev/at", sizeof nodes[1].path - 1);
    nodes[1].iface = 2;
    strncpy(nodes[1].usb, "1-2", sizeof nodes[1].usb - 1);
    strncpy(nodes[2].path, "/dev/other", sizeof nodes[2].path - 1);
    nodes[2].iface = 3;
    strncpy(nodes[3].path, "/dev/pcm", sizeof nodes[3].path - 1);
    nodes[3].iface = 4;
    strncpy(nodes[4].path, "/dev/diag", sizeof nodes[4].path - 1);
    nodes[4].iface = 5;
    ports[0].path = "/dev/nmea0";
    ports[0].reads[0] = "$GPGGA,1*00";
    ports[0].nreads = 1;
    ports[1].path = "/dev/at";
    ports[1].reads[0] = "";
    ports[1].reads[1] = "\r\nOK\r\n";
    ports[1].reads[2] = "\r\nSIM7600A-H\r\n";
    ports[1].nreads = 3;
    ports[1].write_mode = 4;
    ports[2].path = "/dev/other";
    ports[2].reads[0] = "HELLO";
    ports[2].reads[1] = "\r\nOK\r\n";
    ports[2].reads[2] = "\r\nQUALCOMM\r\n";
    ports[2].nreads = 3;
    ports[3].path = "/dev/pcm";
    ports[3].reads[0] = "";
    ports[3].reads[1] = "";
    ports[3].nreads = 2;
    ports[4].path = "/dev/diag";
    ports[4].reads[0] = "";
    ports[4].reads[1] = "ERROR";
    ports[4].nreads = 2;
    b.ports = ports;
    b.nports = 5;
    assert_int_equal(ports_classify(&io, nodes, 5, 115200, &choice), SIM_OK);
    assert_string_equal(choice.at, "/dev/at");
    assert_string_equal(choice.gnss, "/dev/nmea0");
    assert_string_equal(choice.pcm, "/dev/pcm");
    assert_string_equal(choice.diag, "/dev/other");
    assert_int_equal(ports[0].written_n, 0);
    assert_non_null(strstr(ports[1].written, "AT\r"));
    {
        const char *sentences[] = {"$GNGGA,1", "$GLGSV,1", "$BDGSV,1"};
        int s;
        for (s = 0; s < 3; s++) {
            memset(nodes, 0, sizeof nodes);
            memset(ports, 0, sizeof ports);
            strncpy(nodes[0].path, "/dev/n", sizeof nodes[0].path - 1);
            ports[0].path = "/dev/n";
            ports[0].reads[0] = sentences[s];
            ports[0].nreads = 1;
            b.ports = ports;
            b.nports = 1;
            b.next_fd = 20;
            assert_int_equal(ports_classify(&io, nodes, 1, 115200, &choice), SIM_OK);
            assert_string_equal(choice.gnss, "/dev/n");
            assert_int_equal(choice.at[0], 0);
        }
    }

    memset(ports, 0, sizeof ports);
    memset(nodes, 0, sizeof nodes);
    strncpy(nodes[0].path, "/dev/badopen", sizeof nodes[0].path - 1);
    strncpy(nodes[1].path, "/dev/badfd", sizeof nodes[1].path - 1);
    nodes[2].path[0] = '\0';
    strncpy(nodes[3].path, "/dev/wfail", sizeof nodes[3].path - 1);
    strncpy(nodes[4].path, "/dev/whuge", sizeof nodes[4].path - 1);
    strncpy(nodes[5].path, "/dev/wzero", sizeof nodes[5].path - 1);
    strncpy(nodes[6].path, "/dev/rfail", sizeof nodes[6].path - 1);
    strncpy(nodes[7].path, "/dev/rbig", sizeof nodes[7].path - 1);
    ports[0].path = "/dev/badopen";
    ports[0].open_rc = -1;
    ports[1].path = "/dev/badfd";
    ports[1].bad_fd = 1;
    ports[2].path = "/dev/unused";
    ports[3].path = "/dev/wfail";
    ports[3].reads[0] = "";
    ports[3].nreads = 1;
    ports[3].write_mode = 1;
    ports[4].path = "/dev/whuge";
    ports[4].reads[0] = "";
    ports[4].nreads = 1;
    ports[4].write_mode = 2;
    ports[5].path = "/dev/wzero";
    ports[5].reads[0] = "";
    ports[5].nreads = 1;
    ports[5].write_mode = 3;
    ports[6].path = "/dev/rfail";
    ports[6].reads[0] = "FAIL";
    ports[6].nreads = 1;
    ports[7].path = "/dev/rbig";
    ports[7].reads[0] = "BIG";
    ports[7].reads[1] = "";
    ports[7].nreads = 2;
    b.ports = ports;
    b.nports = 8;
    b.next_fd = 1;
    assert_int_equal(ports_classify(&io, nodes, 8, 115200, &choice), SIM_OK);
    assert_int_equal(choice.at[0], 0);

    memset(nodes, 0, sizeof nodes);
    memset(ports, 0, sizeof ports);
    strncpy(nodes[0].path, "/dev/cgmmw", sizeof nodes[0].path - 1);
    strncpy(nodes[1].path, "/dev/cgmmr", sizeof nodes[1].path - 1);
    ports[0].path = "/dev/cgmmw";
    ports[0].reads[0] = "";
    ports[0].reads[1] = "OK";
    ports[0].nreads = 2;
    ports[0].write_mode = 5;
    ports[1].path = "/dev/cgmmr";
    ports[1].reads[0] = "";
    ports[1].reads[1] = "OK";
    ports[1].reads[2] = "";
    ports[1].nreads = 3;
    b.ports = ports;
    b.nports = 2;
    b.next_fd = 1;
    assert_int_equal(ports_classify(&io, nodes, 2, 115200, &choice), SIM_OK);
    assert_string_equal(choice.at, "/dev/cgmmw");

    memset(nodes, 0, sizeof nodes);
    memset(ports, 0, sizeof ports);
    for (i = 0; i < PORT_SLOTS + 1; i++) {
        snprintf(nodes[i].path, sizeof nodes[i].path, "/dev/p%d", i);
        nodes[i].iface = i == PORT_SLOTS ? 4 : 1;
    }
    ports[0].path = "/dev/p0";
    ports[0].reads[0] = "";
    ports[0].reads[1] = "OK";
    ports[0].reads[2] = "NOPE";
    ports[0].nreads = 3;
    b.ports = ports;
    b.nports = 1;
    b.next_fd = 1;
    assert_int_equal(ports_classify(&io, nodes, PORT_SLOTS + 1, 115200, &choice), SIM_OK);
    assert_string_equal(choice.at, "/dev/p0");
    assert_string_equal(choice.pcm, "/dev/p1");
}

static void test_ports_pcm_unopened(void **state) {
    box b;
    platform io;
    port_node nodes[2];
    port_script ports[2];
    port_choice choice;
    (void)state;
    memset(&b, 0, sizeof b);
    memset(nodes, 0, sizeof nodes);
    memset(ports, 0, sizeof ports);
    bind_ser(&b, &io);
    strncpy(nodes[0].path, "/dev/pcm", sizeof nodes[0].path - 1);
    nodes[0].iface = 4;
    strncpy(nodes[0].usb, "1-2", sizeof nodes[0].usb - 1);
    strncpy(nodes[1].path, "/dev/at", sizeof nodes[1].path - 1);
    nodes[1].iface = 2;
    strncpy(nodes[1].usb, "1-2", sizeof nodes[1].usb - 1);
    ports[0].path = "/dev/pcm";
    ports[1].path = "/dev/at";
    ports[1].reads[0] = "";
    ports[1].reads[1] = "\r\nOK\r\n";
    ports[1].reads[2] = "\r\nSIM7600\r\n";
    ports[1].nreads = 3;
    b.ports = ports;
    b.nports = 2;
    b.next_fd = 20;
    assert_int_equal(ports_classify(&io, nodes, 2, 115200, &choice), SIM_OK);
    assert_int_equal(ports[0].fd, 0);
    assert_int_not_equal(ports[1].fd, 0);
    assert_string_equal(choice.pcm, "/dev/pcm");
    assert_string_equal(choice.at, "/dev/at");
}

static int log_file_append(void *ctx, const char *path, const void *data, size_t n, int mode) {
    FILE *f;
    (void)ctx;
    (void)mode;
    f = fopen(path, "ab");
    if (f == NULL) {
        return -1;
    }
    if (fwrite(data, 1, n, f) != n) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

static int log_file_size(void *ctx, const char *path, int64_t *out) {
    FILE *f;
    long n;
    (void)ctx;
    f = fopen(path, "rb");
    if (f == NULL) {
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    n = ftell(f);
    fclose(f);
    if (n < 0) {
        return -1;
    }
    *out = (int64_t)n;
    return 0;
}

static int log_file_rename(void *ctx, const char *from, const char *to) {
    (void)ctx;
    (void)from;
    (void)to;
    return -1;
}

static int clear_log_sink(void **state) {
    (void)state;
    log_bind(NULL, NULL);
    if (usb_log_path[0] != '\0') {
        remove(usb_log_path);
        usb_log_path[0] = '\0';
    }
    return 0;
}

static void test_ports_usb_log(void **state) {
    static fs_ent tree[] = {
        {"/sys", NULL, {"other", "hat"}, 2, 0, 0},
        {"/sys/other/idVendor", "1234\n", {0}, 0, 0, 0},
        {"/sys/other/idProduct", "5678\n", {0}, 0, 0, 0},
        {"/sys/hat/idVendor", "1e0e\n", {0}, 0, 0, 0},
        {"/sys/hat/idProduct", "9001\n", {0}, 0, 0, 0},
        {"/sys/hat", NULL, {"hat:1.2"}, 1, 0, 0},
        {"/sys/hat/hat:1.2", NULL, {"ttyUSB2"}, 1, 0, 0},
    };
    const char *path = "/tmp/sim7600-ports-usb-log.txt";
    char buf[4096];
    box b;
    platform io;
    port_scan scan;
    port_script port;
    port_choice choice;
    sim_status scan_rc = SIM_ERR;
    sim_status class_rc = SIM_ERR;
    FILE *f;
    size_t got = 0;
    (void)state;
    memset(&b, 0, sizeof b);
    memset(&port, 0, sizeof port);
    memset(&scan, 0, sizeof scan);
    memset(buf, 0, sizeof buf);
    b.fs = tree;
    b.nfs = (int)(sizeof tree / sizeof tree[0]);
    bind_ser(&b, &io);
    io.read_file = fs_read;
    io.list_dir = fs_list;
    io.append_file = log_file_append;
    io.file_size = log_file_size;
    io.rename_path = log_file_rename;
    remove(path);
    strncpy(usb_log_path, path, sizeof usb_log_path - 1);
    usb_log_path[sizeof usb_log_path - 1] = '\0';
    log_bind(&io, usb_log_path);
    scan_rc = ports_scan(&io, "/sys", &scan);
    if (scan_rc == SIM_OK && scan.n >= 1) {
        port.path = scan.nodes[0].path;
        port.open_rc = -1;
        port.err = EBUSY;
        b.ports = &port;
        b.nports = 1;
        class_rc = ports_classify(&io, scan.nodes, 1, 115200, &choice);
    }
    f = fopen(usb_log_path, "rb");
    if (f != NULL) {
        got = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
    }
    buf[got] = '\0';
    log_bind(NULL, NULL);
    remove(usb_log_path);
    usb_log_path[0] = '\0';
    assert_int_equal(scan_rc, SIM_OK);
    assert_int_equal(class_rc, SIM_OK);
    assert_non_null(strstr(buf, "vendor=1e0e product=9001 match=1"));
    assert_non_null(strstr(buf, "open=fail errno=Device or resource busy"));
    assert_non_null(strstr(buf, "usb scan nodes="));
}

static void test_ports_debug_stderr(void **state) {
    const char *err_path = "/tmp/sim7600-ports-debug-stderr.txt";
    const char *log_path = "/tmp/sim7600-ports-debug-file.txt";
    char buf[4096];
    box b;
    platform io;
    FILE *cap;
    int saved = -1;
    int redirected = 0;
    size_t got = 0;
    (void)state;
    memset(&b, 0, sizeof b);
    memset(buf, 0, sizeof buf);
    bind_ser(&b, &io);
    io.append_file = log_file_append;
    io.file_size = log_file_size;
    io.rename_path = log_file_rename;
    remove(err_path);
    remove(log_path);
    strncpy(usb_log_path, log_path, sizeof usb_log_path - 1);
    usb_log_path[sizeof usb_log_path - 1] = '\0';
    fflush(stderr);
    saved = dup(fileno(stderr));
    cap = fopen(err_path, "w");
    if (saved >= 0 && cap != NULL && dup2(fileno(cap), fileno(stderr)) == fileno(stderr)) {
        redirected = 1;
    }
    if (cap != NULL) {
        fclose(cap);
    }
    if (redirected) {
        log_debug("PIN: 1234");
        log_bind(&io, usb_log_path);
        log_debug("hello");
        log_debug("PIN: 1234");
        log_debug(NULL);
        fflush(stderr);
    }
    if (saved >= 0) {
        if (redirected) {
            dup2(saved, fileno(stderr));
        }
        close(saved);
    }
    cap = fopen(err_path, "rb");
    if (cap != NULL) {
        got = fread(buf, 1, sizeof buf - 1, cap);
        fclose(cap);
    }
    buf[got] = '\0';
    remove(err_path);
    log_bind(NULL, NULL);
    remove(log_path);
    usb_log_path[0] = '\0';
    assert_int_equal(redirected, 1);
    assert_non_null(strstr(buf, "debug hello"));
    assert_null(strstr(buf, "1234"));
}

typedef struct {
    int spawn_calls;
    int spawn_rc;
    int wait_calls;
    int wait_rc;
    int wait_status;
    int argv_n;
    int pid_out;
    int fd_out;
    int closes;
    char arg[6][32];
    char script[4096];
} grant_box;

static int grant_spawn(void *ctx, char *const argv[], int *pid, int *fd) {
    grant_box *b = ctx;
    int i;
    b->spawn_calls++;
    b->argv_n = 0;
    b->script[0] = '\0';
    for (i = 0; i < 6; i++) {
        b->arg[i][0] = '\0';
    }
    if (argv == NULL) {
        return -1;
    }
    for (i = 0; argv[i] != NULL && i < 6; i++) {
        strncpy(b->arg[i], argv[i], sizeof b->arg[i] - 1);
        b->arg[i][sizeof b->arg[i] - 1] = '\0';
        b->argv_n++;
    }
    if (b->argv_n >= 5 && argv[4] != NULL) {
        strncpy(b->script, argv[4], sizeof b->script - 1);
        b->script[sizeof b->script - 1] = '\0';
    }
    *pid = b->pid_out != 0 ? b->pid_out : 42;
    *fd = b->fd_out != 0 ? b->fd_out : 7;
    return b->spawn_rc;
}

static int grant_wait(void *ctx, int pid, int timeout_ms, int *status) {
    grant_box *b = ctx;
    (void)pid;
    (void)timeout_ms;
    b->wait_calls++;
    if (status != NULL) {
        *status = b->wait_status;
    }
    return b->wait_rc;
}

static void grant_close_fd(void *ctx, int fd) {
    grant_box *b = ctx;
    (void)fd;
    b->closes++;
}

static void bind_grant(grant_box *b, platform *io) {
    memset(io, 0, sizeof *io);
    io->ctx = b;
    io->spawn = grant_spawn;
    io->wait_pid = grant_wait;
    io->close_fd = grant_close_fd;
}

static void node_set(port_node *node, const char *path, int iface) {
    memset(node, 0, sizeof *node);
    strncpy(node->path, path, sizeof node->path - 1);
    node->iface = iface;
}

static void test_port_grant(void **state) {
    static const char rule[] =
        "SUBSYSTEM==\"tty\", ATTRS{idVendor}==\"1e0e\", ATTRS{idProduct}==\"9001\", GROUP=\"plugdev\", MODE=\"0660\"";
    box b;
    grant_box g;
    platform io;
    port_node nodes[4];
    port_script ports[2];
    port_choice choice;
    (void)state;
    memset(&b, 0, sizeof b);
    memset(nodes, 0, sizeof nodes);
    memset(ports, 0, sizeof ports);
    bind_ser(&b, &io);
    node_set(&nodes[0], "/dev/ttyUSB0", 1);
    node_set(&nodes[1], "/dev/ttyUSB2", 2);
    ports[0].path = "/dev/ttyUSB0";
    ports[0].open_rc = -1;
    ports[0].err = EACCES;
    ports[1].path = "/dev/ttyUSB2";
    ports[1].reads[0] = "";
    ports[1].reads[1] = "OK";
    ports[1].nreads = 2;
    b.ports = ports;
    b.nports = 2;
    b.next_fd = 3;
    assert_int_equal(ports_classify(&io, nodes, 2, 115200, &choice), SIM_OK);
    assert_string_equal(choice.at, "/dev/ttyUSB2");

    memset(nodes, 0, sizeof nodes);
    memset(ports, 0, sizeof ports);
    node_set(&nodes[0], "/dev/ttyUSB2", 2);
    ports[0].path = "/dev/ttyUSB2";
    ports[0].open_rc = -1;
    ports[0].err = EACCES;
    b.ports = ports;
    b.nports = 1;
    b.next_fd = 3;
    assert_int_equal(ports_classify(&io, nodes, 1, 115200, &choice), SIM_DENIED);
    assert_int_equal(choice.at[0], 0);

    ports[0].err = EIO;
    assert_int_equal(ports_classify(&io, nodes, 1, 115200, &choice), SIM_OK);
    assert_int_equal(choice.at[0], 0);

    memset(&g, 0, sizeof g);
    memset(nodes, 0, sizeof nodes);
    bind_grant(&g, &io);
    node_set(&nodes[0], "/dev/ttyUSB2", 2);
    node_set(&nodes[1], "/tmp/evil-node", 1);
    node_set(&nodes[2], "/dev/ttyUSB4", 4);
    node_set(&nodes[3], "/dev/ttyUSB1234", 3);
    assert_int_equal(ports_grant(&io, nodes, 4), SIM_OK);
    assert_int_equal(g.spawn_calls, 1);
    assert_int_equal(g.wait_calls, 1);
    assert_int_equal(g.argv_n, 5);
    assert_string_equal(g.arg[0], "sudo");
    assert_string_equal(g.arg[1], "-n");
    assert_string_equal(g.arg[2], "sh");
    assert_string_equal(g.arg[3], "-c");
    assert_non_null(strstr(g.script, rule));
    assert_non_null(strstr(g.script, "/etc/udev/rules.d/80-sim7600-messenger.rules"));
    assert_non_null(strstr(g.script, "udevadm control --reload-rules || true"));
    assert_non_null(strstr(g.script, "chgrp plugdev /dev/ttyUSB2"));
    assert_non_null(strstr(g.script, "chmod 0660 /dev/ttyUSB2"));
    assert_non_null(strstr(g.script, "chgrp plugdev /dev/ttyUSB4"));
    assert_null(strstr(g.script, "/tmp/evil-node"));
    assert_null(strstr(g.script, "/dev/ttyUSB1234"));
    assert_int_equal(g.closes, 1);

    memset(&g, 0, sizeof g);
    bind_grant(&g, &io);
    node_set(&nodes[0], "/dev/ttyACM12", 1);
    node_set(&nodes[1], "/dev/ttyS0", 2);
    assert_int_equal(ports_grant(&io, nodes, 2), SIM_OK);
    assert_non_null(strstr(g.script, "chgrp plugdev /dev/ttyACM12"));
    assert_null(strstr(g.script, "/dev/ttyS0"));

    memset(&g, 0, sizeof g);
    bind_grant(&g, &io);
    node_set(&nodes[0], "/dev/ttyS0", 1);
    node_set(&nodes[1], "/dev/ttyUSB", 2);
    node_set(&nodes[2], "/dev/ttyusb2", 3);
    assert_int_equal(ports_grant(&io, nodes, 3), SIM_ERR);
    assert_int_equal(g.spawn_calls, 0);
    node_set(&nodes[0], "/dev/ttyUSB2", 2);
    assert_int_equal(ports_grant(NULL, nodes, 1), SIM_ERR);
    assert_int_equal(ports_grant(&io, NULL, 1), SIM_ERR);
    assert_int_equal(ports_grant(&io, nodes, -1), SIM_ERR);
    assert_int_equal(ports_grant(&io, nodes, 0), SIM_ERR);
    io.spawn = NULL;
    node_set(&nodes[0], "/dev/ttyUSB2", 2);
    assert_int_equal(ports_grant(&io, nodes, 1), SIM_ERR);
    io.spawn = grant_spawn;
    io.wait_pid = NULL;
    assert_int_equal(ports_grant(&io, nodes, 1), SIM_ERR);
    assert_int_equal(g.spawn_calls, 0);
    io.wait_pid = grant_wait;
    g.spawn_rc = -1;
    assert_int_equal(ports_grant(&io, nodes, 1), SIM_ERR);
    assert_int_equal(g.spawn_calls, 1);
    assert_int_equal(g.wait_calls, 0);
    g.spawn_rc = 0;
    g.pid_out = -1;
    assert_int_equal(ports_grant(&io, nodes, 1), SIM_ERR);
    g.pid_out = 0;
    g.wait_rc = -1;
    assert_int_equal(ports_grant(&io, nodes, 1), SIM_ERR);
    g.wait_rc = 0;
    g.wait_status = 1;
    assert_int_equal(ports_grant(&io, nodes, 1), SIM_ERR);
    printf("port-grant plugdev /dev/ttyUSB2\n");
}

#define HUB_DIR "/sys/bus/usb/devices/3-10:1.0"
#define PORT1 "/sys/bus/usb/devices/3-10:1.0/3-10-port1"
#define PORT3 "/sys/bus/usb/devices/3-10:1.0/3-10-port3"
#define CANON1 "/sys/devices/pci0000:80/0000:80:14.0/usb3/3-10/3-10:1.0/3-10-port1"

typedef struct {
    const char *path;
    const char *kids[6];
    int nkids;
    const char *canon;
} hub_ent;

typedef struct {
    hub_ent *ents;
    int n;
} hub_box;

static hub_ent *hub_ent_of(hub_box *b, const char *path) {
    int i;
    for (i = 0; i < b->n; i++) {
        if (strcmp(b->ents[i].path, path) == 0) {
            return &b->ents[i];
        }
    }
    return NULL;
}

static int hub_list(void *ctx, const char *path, char names[][64], int max, int *count) {
    hub_box *b = ctx;
    hub_ent *ent = hub_ent_of(b, path);
    int i;
    if (ent == NULL || ent->nkids > max) {
        *count = 0;
        return -1;
    }
    for (i = 0; i < ent->nkids; i++) {
        strncpy(names[i], ent->kids[i], 63);
        names[i][63] = '\0';
    }
    *count = ent->nkids;
    return 0;
}

static int hub_canon(void *ctx, const char *path, char *out, size_t n) {
    hub_box *b = ctx;
    hub_ent *ent = hub_ent_of(b, path);
    size_t len;
    if (ent == NULL || ent->canon == NULL) {
        return -1;
    }
    len = strlen(ent->canon);
    if (len + 1 > n) {
        return -1;
    }
    memcpy(out, ent->canon, len + 1);
    return 0;
}

static void test_modem_hub_port(void **state) {
    hub_ent ents[4];
    hub_box b;
    platform io;
    char out[SIM_PATH_MAX];
    (void)state;
    memset(ents, 0, sizeof ents);
    ents[0].path = HUB_DIR;
    ents[0].kids[0] = "3-10-port3";
    ents[0].kids[1] = "3-10-port";
    ents[0].kids[2] = "3-10-port1";
    ents[0].kids[3] = "note";
    ents[0].nkids = 4;
    ents[1].path = "/sys/bus/usb/devices/3-10:1.0/3-10-port3/device";
    ents[1].canon = "/sys/devices/pci0000:80/0000:80:14.0/usb3/3-10/4-2.1";
    ents[2].path = "/sys/bus/usb/devices/3-10:1.0/3-10-port1/device";
    ents[2].canon = "/sys/devices/pci0000:80/0000:80:14.0/usb3/3-10/3-10.1";
    ents[3].path = "/sys/bus/usb/devices/3-10:1.0/3-10-port2/device";
    b.ents = ents;
    b.n = 4;
    memset(&io, 0, sizeof io);
    io.ctx = &b;
    io.list_dir = hub_list;
    io.canon_path = hub_canon;
    assert_int_equal(ports_modem_hub_port(NULL, HUB_DIR, "3-10.1", out, sizeof out), SIM_ERR);
    assert_int_equal(ports_modem_hub_port(&io, NULL, "3-10.1", out, sizeof out), SIM_ERR);
    assert_int_equal(ports_modem_hub_port(&io, "/sys/bus/usb/devices", NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(ports_modem_hub_port(&io, "/sys/bus/usb/devices", "3-10.1", NULL, sizeof out), SIM_ERR);
    assert_int_equal(ports_modem_hub_port(&io, "/sys/bus/usb/devices", "", out, sizeof out), SIM_ERR);
    assert_int_equal(ports_modem_hub_port(&io, "/sys/bus/usb/devices", "3-10", out, sizeof out), SIM_ERR);
    assert_int_equal(ports_modem_hub_port(&io, "/sys/bus/usb/devices", "3-10.", out, sizeof out), SIM_ERR);
    assert_int_equal(ports_modem_hub_port(&io, "/sys/bus/usb/devices", "3-10.1a", out, sizeof out), SIM_ERR);
    assert_int_equal(ports_modem_hub_port(&io, "/sys/bus/usb/devices", "3-10.1", out, 4), SIM_ERR);
    assert_int_equal(ports_modem_hub_port(&io, "/sys/bus/usb/devices", "3-10.1", out, sizeof out), SIM_OK);
    assert_string_equal(out, PORT1);
    assert_null(strstr(out, "port3"));
    ents[2].canon = NULL;
    assert_int_equal(ports_modem_hub_port(&io, "/sys/bus/usb/devices", "3-10.1", out, sizeof out), SIM_ERR);
    printf("usb cycle\n");
}

static void test_usb_cycle_due(void **state) {
    (void)state;
    assert_int_equal(usb_cycle_due(0, 0), 1);
    assert_int_equal(usb_cycle_due(-5, 0), 1);
    assert_int_equal(usb_cycle_due(1000, 0), 1);
    assert_int_equal(usb_cycle_due(1000, -1), 0);
    assert_int_equal(usb_cycle_due(-4, -2), 0);
    assert_int_equal(usb_cycle_due(0, 1000), 0);
    assert_int_equal(usb_cycle_due(-1, 1000), 0);
    assert_int_equal(usb_cycle_due(500, 1000), 1);
    assert_int_equal(usb_cycle_due(31000, 1000), 1);
    assert_int_equal(usb_cycle_due(30999, 1000), 0);
    assert_int_equal(usb_cycle_due(1000, 1000), 0);
}

typedef struct {
    const char *from;
    const char *to;
    const char *read_path[6];
    const char *read_body[6];
    int nreads;
    char file[SIM_PATH_MAX];
    char body[SIM_PATH_MAX];
    size_t body_n;
    int file_set;
    int mode;
    int write_rc;
    int spawns;
    int spawn_rc;
    int pid;
    int fd;
    int waits;
    int wait_rc;
    int wait_status;
    int signals;
    int last_sig;
    int closes;
    char arg[5][SIM_PATH_MAX];
    int argc;
} cyc_box;

static int copy_out(char *out, size_t n, const char *text) {
    size_t len = strlen(text);
    if (len + 1 > n) {
        return -1;
    }
    memcpy(out, text, len + 1);
    return 0;
}

static int cyc_canon(void *ctx, const char *path, char *out, size_t n) {
    cyc_box *b = ctx;
    if (strcmp(path, PORT1) == 0) {
        if (b->to == NULL) {
            return -1;
        }
        if (strcmp(b->to, "missing") == 0) {
            return copy_out(out, n, CANON1);
        }
        return copy_out(out, n, b->to);
    }
    if (strcmp(path, CANON1 "/device") == 0) {
        if (b->to == NULL || strcmp(b->to, CANON1) != 0) {
            return -1;
        }
        return copy_out(out, n, "/sys/bus/usb/devices/3-10.1");
    }
    return -1;
}

static int cyc_read(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    cyc_box *b = ctx;
    int i;
    if (b->file_set && strcmp(path, b->file) == 0) {
        if (b->body_n >= n) {
            return -1;
        }
        memcpy(buf, b->body, b->body_n);
        buf[b->body_n] = '\0';
        *out = b->body_n;
        return 0;
    }
    for (i = 0; i < b->nreads; i++) {
        size_t len;
        if (strcmp(path, b->read_path[i]) != 0) {
            continue;
        }
        len = strlen(b->read_body[i]);
        if (len >= n) {
            return -1;
        }
        memcpy(buf, b->read_body[i], len);
        buf[len] = '\0';
        *out = len;
        return 0;
    }
    return 1;
}

static int cyc_write(void *ctx, const char *path, const void *data, size_t n, int mode) {
    cyc_box *b = ctx;
    if (b->write_rc != 0) {
        return b->write_rc;
    }
    if (n >= sizeof b->body) {
        return -1;
    }
    memcpy(b->file, path, strlen(path) + 1);
    memcpy(b->body, data, n);
    b->body_n = n;
    b->body[n] = '\0';
    b->mode = mode;
    b->file_set = 1;
    return 0;
}

static void bind_cyc(cyc_box *b, platform *io) {
    memset(io, 0, sizeof *io);
    io->ctx = b;
    io->canon_path = cyc_canon;
    io->read_file = cyc_read;
    io->write_file = cyc_write;
}

static void arm_ids(cyc_box *b, const char *vendor, const char *product) {
    b->from = PORT1;
    b->to = CANON1;
    b->read_path[0] = CANON1 "/disable";
    b->read_body[0] = "0\n";
    b->read_path[1] = "/sys/bus/usb/devices/3-10.1/idVendor";
    b->read_body[1] = vendor;
    b->read_path[2] = "/sys/bus/usb/devices/3-10.1/idProduct";
    b->read_body[2] = product;
    b->nreads = 3;
}

static void test_usb_cycle_allowed(void **state) {
    cyc_box b;
    platform io;
    (void)state;
    memset(&b, 0, sizeof b);
    arm_ids(&b, "1e0e\n", "9001\n");
    bind_cyc(&b, &io);
    assert_int_equal(usb_cycle_allowed(NULL, PORT1), SIM_ERR);
    assert_int_equal(usb_cycle_allowed(&io, NULL), SIM_ERR);
    assert_int_equal(usb_cycle_allowed(&io, "3-10-port1"), SIM_ERR);
    assert_int_equal(usb_cycle_allowed(&io, "/sys/bus/usb/devices/../3-10:1.0/3-10-port1"), SIM_ERR);
    assert_int_equal(usb_cycle_allowed(&io, "/sys/bus/usb/devices/./3-10:1.0/3-10-port1"), SIM_ERR);
    assert_int_equal(usb_cycle_allowed(&io, "/sys/bus/usb/devices/3-10/3-10-port1"), SIM_ERR);
    assert_int_equal(usb_cycle_allowed(&io, "/sys/bus/usb/devices/3-10:1.0/port1"), SIM_ERR);
    assert_int_equal(usb_cycle_allowed(&io, "/sys/bus/usb/devices/3-10:1.0/3-10-port1/extra"), SIM_ERR);
    assert_int_equal(usb_cycle_allowed(&io, "/etc/3-10:1.0/3-10-port1"), SIM_ERR);
    assert_int_equal(usb_cycle_allowed(&io, PORT1), SIM_OK);
    b.to = "missing";
    assert_int_equal(usb_cycle_allowed(&io, PORT1), SIM_OK);
    b.to = "/etc/3-10-port1";
    assert_int_equal(usb_cycle_allowed(&io, PORT1), SIM_ERR);
    b.to = "/sys/devices/other";
    assert_int_equal(usb_cycle_allowed(&io, PORT1), SIM_ERR);
    b.to = NULL;
    assert_int_equal(usb_cycle_allowed(&io, PORT1), SIM_ERR);
    arm_ids(&b, "18d1\n", "9001\n");
    assert_int_equal(usb_cycle_allowed(&io, PORT1), SIM_ERR);
    arm_ids(&b, "1e0e\n", "abcd\n");
    assert_int_equal(usb_cycle_allowed(&io, PORT1), SIM_ERR);
    arm_ids(&b, "1e0e\n\n", "9001\n");
    assert_int_equal(usb_cycle_allowed(&io, PORT1), SIM_ERR);
    b.nreads = 1;
    b.to = CANON1;
    assert_int_equal(usb_cycle_allowed(&io, PORT1), SIM_ERR);
}

static void test_usb_port_store(void **state) {
    cyc_box b;
    platform io;
    char out[SIM_PATH_MAX];
    char long_dir[SIM_PATH_MAX];
    (void)state;
    memset(&b, 0, sizeof b);
    bind_cyc(&b, &io);
    assert_int_equal(usb_port_remember(NULL, "/tmp/sim", PORT1), SIM_ERR);
    assert_int_equal(usb_port_remember(&io, "", PORT1), SIM_ERR);
    assert_int_equal(usb_port_remember(&io, "/tmp/sim", ""), SIM_ERR);
    memset(long_dir, 'a', sizeof long_dir - 1);
    long_dir[sizeof long_dir - 1] = '\0';
    assert_int_equal(usb_port_remember(&io, long_dir, PORT1), SIM_ERR);
    memset(out, 'b', sizeof out - 1);
    out[sizeof out - 1] = '\0';
    assert_int_equal(usb_port_remember(&io, "/tmp/sim", out), SIM_ERR);
    assert_int_equal(usb_port_remember(&io, "/tmp/sim", PORT1), SIM_OK);
    assert_int_equal(b.mode, 0600);
    assert_string_equal(b.file, "/tmp/sim/usb-port");
    assert_int_equal(b.body_n, strlen(PORT1) + 1);
    assert_memory_equal(b.body, PORT1 "\n", strlen(PORT1) + 1);
    assert_int_equal(usb_port_recall(&io, "/tmp/sim", out, sizeof out), SIM_OK);
    assert_string_equal(out, PORT1);
    b.file_set = 0;
    assert_int_equal(usb_port_recall(&io, "/tmp/sim", out, sizeof out), SIM_ERR);
    assert_int_equal(usb_port_recall(&io, "", out, sizeof out), SIM_ERR);
    memcpy(b.body, "\n", 2);
    b.body_n = 1;
    b.file_set = 1;
    assert_int_equal(usb_port_recall(&io, "/tmp/sim", out, sizeof out), SIM_ERR);
    memcpy(b.body, "a\nb\n", 5);
    b.body_n = 4;
    assert_int_equal(usb_port_recall(&io, "/tmp/sim", out, sizeof out), SIM_ERR);
}

static int cyc_spawn(void *ctx, char *const argv[], int *pid, int *fd) {
    cyc_box *b = ctx;
    int i;
    b->spawns++;
    b->argc = 0;
    for (i = 0; argv != NULL && argv[i] != NULL && i < 5; i++) {
        strncpy(b->arg[i], argv[i], sizeof b->arg[i] - 1);
        b->arg[i][sizeof b->arg[i] - 1] = '\0';
        b->argc++;
    }
    if (b->spawn_rc != 0) {
        return b->spawn_rc;
    }
    *pid = b->pid != 0 ? b->pid : 42;
    *fd = b->fd != 0 ? b->fd : 7;
    return 0;
}

static int cyc_wait(void *ctx, int pid, int timeout_ms, int *status) {
    cyc_box *b = ctx;
    (void)pid;
    (void)timeout_ms;
    b->waits++;
    if (status != NULL) {
        *status = b->wait_status;
    }
    return b->wait_rc;
}

static void cyc_close(void *ctx, int fd) {
    cyc_box *b = ctx;
    (void)fd;
    b->closes++;
}

static int cyc_signal(void *ctx, int pid, int sig) {
    cyc_box *b = ctx;
    (void)pid;
    b->signals++;
    b->last_sig = sig;
    return 0;
}

static void test_usb_cycle_spawn(void **state) {
    cyc_box b;
    platform io;
    (void)state;
    memset(&b, 0, sizeof b);
    bind_cyc(&b, &io);
    io.spawn = cyc_spawn;
    io.wait_pid = cyc_wait;
    io.close_fd = cyc_close;
    io.signal_pid = cyc_signal;
    assert_int_equal(usb_cycle_spawn(&io, PORT1), SIM_OK);
    assert_int_equal(b.spawns, 1);
    assert_int_equal(b.argc, 4);
    assert_string_equal(b.arg[0], "sudo");
    assert_string_equal(b.arg[1], "-n");
    assert_string_equal(b.arg[2], "/usr/local/libexec/sim7600-usb-cycle");
    assert_string_equal(b.arg[2], SIM7600_USB_CYCLE_HELPER);
    assert_string_equal(b.arg[3], PORT1);
    assert_int_equal(b.waits, 1);
    assert_int_equal(b.signals, 0);
    assert_int_equal(b.closes, 1);
    b.spawn_rc = -1;
    assert_int_equal(usb_cycle_spawn(&io, PORT1), SIM_ERR);
    assert_int_equal(b.signals, 0);
    b.spawn_rc = 0;
    b.pid = -1;
    b.fd = 7;
    assert_int_equal(usb_cycle_spawn(&io, PORT1), SIM_ERR);
    assert_int_equal(b.signals, 0);
    b.pid = 9;
    b.fd = -1;
    assert_int_equal(usb_cycle_spawn(&io, PORT1), SIM_ERR);
    assert_int_equal(b.signals, 1);
    assert_int_equal(b.last_sig, SIGTERM);
    b.fd = 4;
    b.wait_status = 1;
    assert_int_equal(usb_cycle_spawn(&io, PORT1), SIM_ERR);
    assert_int_equal(b.signals, 2);
    assert_int_equal(b.closes, 3);
}

static void test_usb_recover_gate(void **state) {
    cyc_box b;
    platform io;
    int64_t last = 1000;
    char out[SIM_PATH_MAX];
    (void)state;
    memset(&b, 0, sizeof b);
    arm_ids(&b, "1e0e\n", "9001\n");
    bind_cyc(&b, &io);
    io.spawn = cyc_spawn;
    io.wait_pid = cyc_wait;
    io.close_fd = cyc_close;
    io.signal_pid = cyc_signal;
    assert_int_equal(usb_recover(&io, "/tmp/sim", "3-10.1", 2000, NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(usb_recover(&io, "/tmp/sim", "", 40000, &last, out, sizeof out), SIM_ERR);
    assert_int_equal(last, 1000);
    assert_int_equal(b.spawns, 0);
    memcpy(b.body, PORT1 "\n", strlen(PORT1) + 1);
    b.body_n = strlen(PORT1) + 1;
    memcpy(b.file, "/tmp/sim/usb-port", sizeof "/tmp/sim/usb-port");
    b.file_set = 1;
    assert_int_equal(usb_recover(&io, "/tmp/sim", "", 2000, &last, out, sizeof out), SIM_ERR);
    assert_int_equal(last, 1000);
    assert_int_equal(b.spawns, 0);
    b.to = "/sys/devices/other";
    assert_int_equal(usb_recover(&io, "/tmp/sim", "", 40000, &last, out, sizeof out), SIM_ERR);
    assert_int_equal(last, 1000);
    b.to = CANON1;
    b.spawn_rc = -1;
    assert_int_equal(usb_recover(&io, "/tmp/sim", "", 40000, &last, out, sizeof out), SIM_ERR);
    assert_int_equal(last, 40000);
    assert_int_equal(b.spawns, 1);
    b.spawn_rc = 0;
    last = 0;
    out[0] = '\0';
    assert_int_equal(usb_recover(&io, "/tmp/sim", "", 1000, &last, out, sizeof out), SIM_OK);
    assert_int_equal(last, 1000);
    assert_string_equal(out, PORT1);
    assert_string_equal(b.arg[3], PORT1);
}

typedef struct {
    int64_t now;
    int device_on;
    int helper_spawns;
    int opens_after;
    int give_ok;
    int answer_at;
    int identify;
    int hide_tty;
    int read_i;
    int spawn_n;
    char saved[64];
    char data_dir[SIM_PATH_MAX];
    char spawn_line[12][SIM_PATH_MAX];
    char helper_arg[5][SIM_PATH_MAX];
    int helper_argc;
} sess_box;

static int64_t sess_now(void *ctx) {
    sess_box *b = ctx;
    int64_t now = b->now;
    if (!b->device_on) {
        b->now += 20000;
    }
    return now;
}

static int sess_open(void *ctx, const char *path, int baud, int *fd) {
    sess_box *b = ctx;
    (void)baud;
    b->read_i = 0;
    b->give_ok = 0;
    if (b->answer_at || (b->helper_spawns > 0 && b->opens_after == 0)) {
        b->give_ok = 1;
    }
    if (b->helper_spawns > 0) {
        b->opens_after++;
    }
    strncpy(b->saved, path, sizeof b->saved - 1);
    b->saved[sizeof b->saved - 1] = '\0';
    *fd = 4;
    return 0;
}

static void sess_close(void *ctx, int fd) {
    (void)ctx;
    (void)fd;
}

static int sess_write_ser(void *ctx, int fd, const void *data, size_t n) {
    (void)ctx;
    (void)fd;
    (void)data;
    return (int)n;
}

static int sess_read_ser(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    sess_box *b = ctx;
    const char *ok = "\r\nOK\r\n";
    size_t len = strlen(ok);
    (void)fd;
    (void)timeout_ms;
    if (!b->give_ok) {
        return 0;
    }
    b->read_i++;
    if (b->identify && b->read_i == 3) {
        const char *id = "\r\nSIM7600\r\n";
        size_t idlen = strlen(id);
        if (idlen > n) {
            return 0;
        }
        memcpy(data, id, idlen);
        return (int)idlen;
    }
    if (b->read_i != 2 || len > n) {
        return 0;
    }
    memcpy(data, ok, len);
    return (int)len;
}

static int sess_list(void *ctx, const char *path, char names[][64], int max, int *count) {
    sess_box *b = ctx;
    if (max < 1) {
        return -1;
    }
    *count = 0;
    if (strcmp(path, "/sys/bus/usb/devices") == 0) {
        if (!b->device_on) {
            return 0;
        }
        strncpy(names[0], "3-10.1", 63);
        *count = 1;
        return 0;
    }
    if (strcmp(path, "/sys/bus/usb/devices/3-10.1") == 0) {
        strncpy(names[0], "3-10.1:1.2", 63);
        *count = 1;
        return 0;
    }
    if (strcmp(path, "/sys/bus/usb/devices/3-10.1/3-10.1:1.2") == 0) {
        if (b->hide_tty) {
            *count = 0;
            return 0;
        }
        strncpy(names[0], "ttyUSB2", 63);
        *count = 1;
        return 0;
    }
    if (strcmp(path, HUB_DIR) == 0) {
        if (max < 4) {
            return -1;
        }
        strncpy(names[0], "3-10-port3", 63);
        strncpy(names[1], "3-10-port", 63);
        strncpy(names[2], "3-10-port1", 63);
        strncpy(names[3], "note", 63);
        *count = 4;
        return 0;
    }
    return -1;
}

static int sess_read(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    sess_box *b = ctx;
    const char *text = NULL;
    size_t len;
    if (strcmp(path, "/sys/bus/usb/devices/3-10.1/idVendor") == 0) {
        text = "1e0e\n";
    } else if (strcmp(path, "/sys/bus/usb/devices/3-10.1/idProduct") == 0) {
        text = "9001\n";
    } else if (strcmp(path, CANON1 "/disable") == 0) {
        text = "0\n";
    } else if (b->data_dir[0] != '\0' && strncmp(path, b->data_dir, strlen(b->data_dir)) == 0) {
        FILE *file = fopen(path, "rb");
        size_t got;
        if (file == NULL) {
            return 1;
        }
        got = fread(buf, 1, n - 1, file);
        fclose(file);
        buf[got] = '\0';
        *out = got;
        return 0;
    } else {
        return 1;
    }
    len = strlen(text);
    if (len >= n) {
        return -1;
    }
    memcpy(buf, text, len);
    buf[len] = '\0';
    *out = len;
    return 0;
}

static int sess_write(void *ctx, const char *path, const void *data, size_t n, int mode) {
    int fd;
    int rc = 0;
    ssize_t wrote;
    (void)ctx;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -1;
    }
    wrote = write(fd, data, n);
    if (wrote < 0 || (size_t)wrote != n || fchmod(fd, (mode_t)mode) != 0) {
        rc = -1;
    }
    if (close(fd) != 0) {
        rc = -1;
    }
    return rc;
}

static int sess_canon(void *ctx, const char *path, char *out, size_t n) {
    sess_box *b = ctx;
    const char *to = NULL;
    size_t len;
    if (strcmp(path, PORT1) == 0) {
        to = CANON1;
    } else if (strcmp(path, PORT1 "/device") == 0 || strcmp(path, CANON1 "/device") == 0) {
        if (!b->device_on) {
            return -1;
        }
        to = "/sys/bus/usb/devices/3-10.1";
    } else if (strcmp(path, PORT3 "/device") == 0) {
        to = "/sys/bus/usb/devices/4-2.1";
    }
    if (to == NULL) {
        return -1;
    }
    len = strlen(to);
    if (len + 1 > n) {
        return -1;
    }
    memcpy(out, to, len + 1);
    return 0;
}

static int sess_spawn(void *ctx, char *const argv[], int *pid, int *fd) {
    sess_box *b = ctx;
    size_t used = 0;
    int i;
    if (b->spawn_n < 12 && argv != NULL) {
        b->spawn_line[b->spawn_n][0] = '\0';
        for (i = 0; argv[i] != NULL; i++) {
            size_t len = strlen(argv[i]);
            if (used != 0 && used + 1 < SIM_PATH_MAX) {
                b->spawn_line[b->spawn_n][used++] = ' ';
            }
            if (used + len >= SIM_PATH_MAX) {
                break;
            }
            memcpy(b->spawn_line[b->spawn_n] + used, argv[i], len);
            used += len;
            b->spawn_line[b->spawn_n][used] = '\0';
        }
        b->spawn_n++;
    }
    if (argv != NULL && argv[0] != NULL && strcmp(argv[0], "sudo") == 0 && argv[2] != NULL &&
        strcmp(argv[2], "/usr/local/libexec/sim7600-usb-cycle") == 0) {
        b->helper_argc = 0;
        for (i = 0; argv[i] != NULL && i < 5; i++) {
            strncpy(b->helper_arg[i], argv[i], SIM_PATH_MAX - 1);
            b->helper_arg[i][SIM_PATH_MAX - 1] = '\0';
            b->helper_argc++;
        }
        b->helper_spawns++;
    }
    *pid = 42;
    *fd = 7;
    return 0;
}

static int sess_read_fd(void *ctx, int fd, char *buf, size_t n) {
    const char *msg = "successfully reset\n";
    size_t len = strlen(msg);
    (void)ctx;
    (void)fd;
    if (len > n) {
        len = n;
    }
    memcpy(buf, msg, len);
    return (int)len;
}

static int sess_signal(void *ctx, int pid, int sig) {
    (void)ctx;
    (void)pid;
    (void)sig;
    return 0;
}

static int sess_wait(void *ctx, int pid, int timeout_ms, int *status) {
    (void)ctx;
    (void)pid;
    (void)timeout_ms;
    if (status != NULL) {
        *status = 0;
    }
    return 0;
}

static void test_session_usb_cycle(void **state) {
    sess_box sess;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    char dir[] = "/tmp/sim7600-usbport-XXXXXX";
    char file[SIM_PATH_MAX];
    char body[SIM_PATH_MAX];
    FILE *saved;
    int i;
    int saw_port3 = 0;
    (void)state;
    assert_non_null(mkdtemp(dir));
    memset(&sess, 0, sizeof sess);
    sess.now = 1000;
    sess.device_on = 1;
    strncpy(sess.data_dir, dir, sizeof sess.data_dir - 1);
    memset(&io, 0, sizeof io);
    io.ctx = &sess;
    io.mono_ms = sess_now;
    io.serial_open = sess_open;
    io.serial_close = sess_close;
    io.serial_write = sess_write_ser;
    io.serial_read = sess_read_ser;
    io.list_dir = sess_list;
    io.read_file = sess_read;
    io.write_file = sess_write;
    io.canon_path = sess_canon;
    io.spawn = sess_spawn;
    io.read_fd = sess_read_fd;
    io.signal_pid = sess_signal;
    io.wait_pid = sess_wait;
    io.close_fd = sess_close;
    config_init(&cfg);
    cfg.port[0] = '\0';
    strncpy(cfg.data_dir, dir, sizeof cfg.data_dir - 1);
    modem = session_new(&io, &cfg, NULL);
    assert_non_null(modem);
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    assert_string_equal(sess.saved, "/dev/ttyUSB2");
    assert_int_equal(sess.helper_spawns, 1);
    assert_int_equal(sess.helper_argc, 4);
    assert_string_equal(sess.helper_arg[0], "sudo");
    assert_string_equal(sess.helper_arg[1], "-n");
    assert_string_equal(sess.helper_arg[2], "/usr/local/libexec/sim7600-usb-cycle");
    assert_string_equal(sess.helper_arg[3], PORT1);
    for (i = 0; i < sess.spawn_n; i++) {
        if (strstr(sess.spawn_line[i], "3-10-port3") != NULL) {
            saw_port3 = 1;
        }
    }
    assert_int_equal(saw_port3, 0);
    snprintf(file, sizeof file, "%s/usb-port", dir);
    saved = fopen(file, "rb");
    assert_non_null(saved);
    assert_non_null(fgets(body, sizeof body, saved));
    fclose(saved);
    assert_string_equal(body, PORT1 "\n");
    sess.now = 7000;
    session_poll(modem, &ev);
    sess.now = 2000;
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    assert_int_equal(sess.helper_spawns, 1);
    session_info_copy(modem, &info);
    assert_string_equal(info.error, "No AT port found");
    sess.now = 40000;
    sess.device_on = 0;
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    assert_int_equal(sess.helper_spawns, 1);
    sess.now = 1000 + 300000;
    sess.device_on = 0;
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    assert_int_equal(sess.helper_spawns, 2);
    assert_string_equal(sess.helper_arg[3], PORT1);
    saw_port3 = 0;
    for (i = 0; i < sess.spawn_n; i++) {
        if (strstr(sess.spawn_line[i], "3-10-port3") != NULL) {
            saw_port3 = 1;
        }
    }
    assert_int_equal(saw_port3, 0);
    session_free(modem);
    remove(file);
    rmdir(dir);
}

static void wire_sess(sess_box *sess, platform *io) {
    memset(io, 0, sizeof *io);
    io->ctx = sess;
    io->mono_ms = sess_now;
    io->serial_open = sess_open;
    io->serial_close = sess_close;
    io->serial_write = sess_write_ser;
    io->serial_read = sess_read_ser;
    io->list_dir = sess_list;
    io->read_file = sess_read;
    io->write_file = sess_write;
    io->canon_path = sess_canon;
    io->spawn = sess_spawn;
    io->read_fd = sess_read_fd;
    io->signal_pid = sess_signal;
    io->wait_pid = sess_wait;
    io->close_fd = sess_close;
}

static session *boot_modem(sess_box *sess, platform *io, app_config *cfg, char *dir) {
    assert_non_null(mkdtemp(dir));
    memset(sess, 0, sizeof *sess);
    sess->now = 100000000;
    sess->device_on = 1;
    strncpy(sess->data_dir, dir, sizeof sess->data_dir - 1);
    wire_sess(sess, io);
    config_init(cfg);
    cfg->port[0] = '\0';
    strncpy(cfg->data_dir, dir, sizeof cfg->data_dir - 1);
    return session_new(io, cfg, NULL);
}

static void poll_start(session *modem) {
    sim_request req;
    session_event ev;
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
}

static void test_enumerating_usb(void **state) {
    sess_box sess;
    platform io;
    app_config cfg;
    session *modem;
    session_info info;
    char absent[] = "/tmp/sim7600-absent-XXXXXX";
    char idle[] = "/tmp/sim7600-idle-XXXXXX";
    char chosen[] = "/tmp/sim7600-chosen-XXXXXX";
    (void)state;
    modem = boot_modem(&sess, &io, &cfg, absent);
    assert_non_null(modem);
    sess.device_on = 0;
    poll_start(modem);
    assert_int_equal(sess.helper_spawns, 0);
    assert_int_equal(sess.spawn_n, 0);
    session_free(modem);
    rmdir(absent);

    modem = boot_modem(&sess, &io, &cfg, idle);
    assert_non_null(modem);
    sess.hide_tty = 1;
    poll_start(modem);
    session_info_copy(modem, &info);
    assert_int_equal(sess.helper_spawns, 0);
    assert_int_equal(sess.spawn_n, 0);
    assert_string_equal(info.error, "No AT port found");
    printf("zero-tty usb idle\n");
    fflush(stdout);
    session_free(modem);
    rmdir(idle);

    modem = boot_modem(&sess, &io, &cfg, chosen);
    assert_non_null(modem);
    sess.answer_at = 1;
    sess.identify = 1;
    poll_start(modem);
    assert_int_equal(sess.helper_spawns, 0);
    assert_int_equal(sess.spawn_n, 0);
    assert_string_equal(sess.saved, "/dev/ttyUSB2");
    session_free(modem);
    rmdir(chosen);
}

static int count_text(const char *hay, const char *needle) {
    int n = 0;
    const char *p = hay;
    size_t len;
    if (hay == NULL || needle == NULL) {
        return 0;
    }
    len = strlen(needle);
    if (len == 0) {
        return 0;
    }
    while ((p = strstr(p, needle)) != NULL) {
        n++;
        p += len;
    }
    return n;
}

static void test_scan_log_repeat(void **state) {
    static fs_ent tree[] = {
        {"/q", NULL, {"q1", "zz"}, 2, 0, 0},
        {"/q/zz/idVendor", "1234\n", {0}, 0, 0, 0},
        {"/q/zz/idProduct", "5678\n", {0}, 0, 0, 0},
        {"/q/q1/idVendor", "1e0e\n", {0}, 0, 0, 0},
        {"/q/q1/idProduct", "9001\n", {0}, 0, 0, 0},
        {"/q/q1", NULL, {"q1:1.2"}, 1, 0, 0},
        {"/q/q1/q1:1.2", NULL, {"ttyUSB2"}, 1, 0, 0},
    };
    const char *path = "/tmp/sim7600-ports-scan-repeat.txt";
    char buf[4096];
    box b;
    platform io;
    port_scan scan;
    int first;
    int changed;
    int again;
    (void)state;
    memset(&b, 0, sizeof b);
    memset(buf, 0, sizeof buf);
    b.fs = tree;
    b.nfs = (int)(sizeof tree / sizeof tree[0]);
    bind_fs(&b, &io);
    io.append_file = log_file_append;
    io.file_size = log_file_size;
    io.rename_path = log_file_rename;
    remove(path);
    strncpy(usb_log_path, path, sizeof usb_log_path - 1);
    usb_log_path[sizeof usb_log_path - 1] = '\0';
    log_bind(&io, usb_log_path);
    assert_int_equal(ports_scan(&io, "/q", &scan), SIM_OK);
    assert_string_equal(scan.usb, "q1");
    assert_int_equal(scan.n, 1);
    {
        FILE *f = fopen(path, "rb");
        size_t got = 0;
        assert_non_null(f);
        got = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[got] = '\0';
    }
    first = count_text(buf, "debug usb ");
    assert_true(first >= 2);
    tree[6].nkids = 0;
    assert_int_equal(ports_scan(&io, "/q", &scan), SIM_OK);
    assert_string_equal(scan.usb, "q1");
    assert_int_equal(scan.n, 0);
    {
        FILE *f = fopen(path, "rb");
        size_t got = 0;
        assert_non_null(f);
        got = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[got] = '\0';
    }
    changed = count_text(buf, "debug usb ");
    assert_true(changed > first);
    assert_int_equal(ports_scan(&io, "/q", &scan), SIM_OK);
    assert_string_equal(scan.usb, "q1");
    assert_int_equal(scan.n, 0);
    {
        FILE *f = fopen(path, "rb");
        size_t got = 0;
        assert_non_null(f);
        got = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[got] = '\0';
    }
    again = count_text(buf, "debug usb ");
    assert_int_equal(again, changed);
    log_bind(NULL, NULL);
    remove(path);
    usb_log_path[0] = '\0';
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_choose),
        cmocka_unit_test(test_scan),
        cmocka_unit_test(test_scan_edges),
        cmocka_unit_test(test_scan_wide),
        cmocka_unit_test(test_classify),
        cmocka_unit_test(test_ports_pcm_unopened),
        cmocka_unit_test_teardown(test_ports_usb_log, clear_log_sink),
        cmocka_unit_test_teardown(test_ports_debug_stderr, clear_log_sink),
        cmocka_unit_test(test_port_grant),
        cmocka_unit_test(test_modem_hub_port),
        cmocka_unit_test(test_usb_cycle_due),
        cmocka_unit_test(test_usb_cycle_allowed),
        cmocka_unit_test(test_usb_port_store),
        cmocka_unit_test(test_usb_cycle_spawn),
        cmocka_unit_test(test_usb_recover_gate),
        cmocka_unit_test_teardown(test_scan_log_repeat, clear_log_sink),
        cmocka_unit_test(test_enumerating_usb),
        cmocka_unit_test(test_session_usb_cycle),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
