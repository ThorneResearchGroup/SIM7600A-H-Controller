#define _XOPEN_SOURCE 700
#include <cmocka.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "sim7600/log.h"
#include "sim7600/ports.h"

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
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
