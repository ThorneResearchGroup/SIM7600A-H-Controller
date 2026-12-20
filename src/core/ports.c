#define _POSIX_C_SOURCE 200112L

#include "sim7600/ports.h"

#include "sim7600/log.h"
#include "sim7600/str.h"

#include <osmocom/core/talloc.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#if defined(__has_include)
#if __has_include(<valgrind/valgrind.h>) && (defined(__x86_64__) || defined(__amd64__))
#include <valgrind/valgrind.h>
#define SIM_VALGRIND_CLO 1
#endif
#endif

/* The thread context is a talloc block. Valgrind calls it possibly lost. */
static void release_osmo_ctx(void) __attribute__((destructor));
static void release_osmo_ctx(void) {
    (void)talloc_free(osmo_ctx);
    osmo_ctx = NULL;
}

#if defined(SIM_VALGRIND_CLO)
/* GLib session-bus threads stay possibly lost. Still fail a definite leak. */
static void report_definite_leaks_only(void) __attribute__((constructor));
static void report_definite_leaks_only(void) {
    const char *opt = "--errors-for-leak-kinds=definite";
    (void)VALGRIND_DO_CLIENT_REQUEST_EXPR(0, VG_USERREQ__CLO_CHANGE, opt, 0, 0, 0, 0);
}
#endif

enum { PORT_SCAN_DEVICES = 128, PORT_SCAN_CHILDREN = 64 };

static int field_is(const char *text, const char *want) {
    size_t n;
    size_t i;
    n = strlen(want);
    for (i = 0; i < n; i++) {
        char c = text[i];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != want[i]) {
            return 0;
        }
    }
    return text[n] == '\0' || text[n] == '\n' || text[n] == '\r';
}

static int parse_iface(const char *text) {
    char *end = NULL;
    long value;
    if (text[0] == '\0') {
        return -1;
    }
    errno = 0;
    value = strtol(text, &end, 16);
    if (errno != 0) {
        return -1;
    }
    if (end == text) {
        return -1;
    }
    if (value < 0 || value > 255) {
        return -1;
    }
    if (*end != '\0' && *end != '\n' && *end != '\r') {
        return -1;
    }
    return (int)value;
}

static int join_path(char *out, size_t n, const char *a, const char *b, const char *c) {
    size_t la;
    size_t lb;
    size_t lc;
    size_t need;
    la = strlen(a);
    lb = strlen(b);
    lc = c == NULL ? 0 : strlen(c);
    need = la + 1 + lb + 1;
    if (c != NULL) {
        need += lc + 1;
    }
    if (need > n) {
        return -1;
    }
    memcpy(out, a, la);
    out[la] = '/';
    memcpy(out + la + 1, b, lb);
    if (c == NULL) {
        out[la + 1 + lb] = '\0';
        return 0;
    }
    out[la + 1 + lb] = '/';
    memcpy(out + la + 1 + lb + 1, c, lc);
    out[la + 1 + lb + 1 + lc] = '\0';
    return 0;
}

static void add_node(port_scan *out, const char *dev, int iface, const char *usb) {
    char path[SIM_PATH_MAX];
    if (out->n >= PORT_SLOTS) {
        return;
    }
    join_path(path, sizeof path, "/dev", dev, NULL);
    sim_copy(out->nodes[out->n].path, SIM_PATH_MAX, path);
    sim_copy(out->nodes[out->n].usb, sizeof out->nodes[out->n].usb, usb);
    out->nodes[out->n].iface = iface;
    out->n++;
}

static void strip_newline(char *text) {
    size_t n;
    n = strlen(text);
    while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r')) {
        text[--n] = '\0';
    }
}

typedef struct {
    char name[64];
    char vendor[32];
    char product[32];
    int match;
} usb_seen;

static char logged_match[64];
static int logged_nodes = -1;

static void log_usb_id(const char *name, const char *vendor, const char *product, int match) {
    char line[192];
    sim_fmt(line, sizeof line, "usb %s vendor=%s product=%s match=%d", name, vendor, product, match);
    log_debug(line);
}

static void log_scan_nodes(int count) {
    char line[64];
    sim_fmt(line, sizeof line, "usb scan nodes=%d", count);
    log_debug(line);
}

static void log_tty_open(const char *path, int iface, int ok, int err) {
    char line[SIM_PATH_MAX + 160];
    char errbuf[128];
    if (ok) {
        sim_fmt(line, sizeof line, "tty %s iface=%d open=ok", path, iface);
    } else {
        if (strerror_r(err, errbuf, sizeof errbuf) != 0) {
            sim_copy(errbuf, sizeof errbuf, "unknown");
        }
        sim_fmt(line, sizeof line, "tty %s iface=%d open=fail errno=%s", path, iface, errbuf);
    }
    log_debug(line);
}

static void log_tty_skip(const char *path) {
    char line[SIM_PATH_MAX + 64];
    sim_fmt(line, sizeof line, "tty %s iface=4 open=skipped", path);
    log_debug(line);
}

static void log_probe(const char *path, int at_ok, int sim7600, int nmea) {
    char line[SIM_PATH_MAX + 64];
    sim_fmt(line, sizeof line, "probe %s at=%d sim7600=%d nmea=%d", path, at_ok ? 1 : 0, sim7600 ? 1 : 0, nmea ? 1 : 0);
    log_debug(line);
}

static void log_choice(const port_choice *choice) {
    char line[(SIM_PATH_MAX * 3) + 32];
    sim_fmt(line, sizeof line, "choice at=%s gnss=%s pcm=%s", choice->at, choice->gnss, choice->pcm);
    log_debug(line);
}

static int read_text(const platform *io, const char *path, char *buf, size_t n) {
    size_t got = 0;
    if (io->read_file == NULL) {
        return -1;
    }
    if (io->read_file(io->ctx, path, buf, n, &got) != 0) {
        return -1;
    }
    if (got >= n) {
        return -1;
    }
    buf[got] = '\0';
    return 0;
}

static int listing_truncated(int rc, int count, int max) {
    return rc != 0 && count >= max;
}

static int take_tty_or_net(const platform *io, port_scan *out, const char *iface_path, int iface, const char *usb) {
    char names[PORT_SCAN_CHILDREN][64];
    char nested[PORT_SCAN_CHILDREN][64];
    char child[SIM_PATH_MAX];
    int count = 0;
    int i;
    if (io->list_dir(io->ctx, iface_path, names, PORT_SCAN_CHILDREN, &count) != 0) {
        return listing_truncated(1, count, PORT_SCAN_CHILDREN) ? -1 : 0;
    }
    for (i = 0; i < count; i++) {
        int subcount = 0;
        int s;
        if (sim_eq(names[i], "tty") || sim_eq(names[i], "net")) {
            if (join_path(child, sizeof child, iface_path, names[i], NULL) != 0) {
                continue;
            }
            if (io->list_dir(io->ctx, child, nested, PORT_SCAN_CHILDREN, &subcount) != 0) {
                if (listing_truncated(1, subcount, PORT_SCAN_CHILDREN)) {
                    return -1;
                }
                continue;
            }
            for (s = 0; s < subcount; s++) {
                if (sim_eq(names[i], "net")) {
                    if (out->netdev[0] == '\0') {
                        sim_copy(out->netdev, sizeof out->netdev, nested[s]);
                    }
                } else if (strncmp(nested[s], "tty", 3) == 0) {
                    add_node(out, nested[s], iface, usb);
                }
            }
        } else if (strncmp(names[i], "tty", 3) == 0) {
            add_node(out, names[i], iface, usb);
        }
    }
    return 0;
}

sim_status ports_scan(const platform *io, const char *sysfs, port_scan *out) {
    char devices[PORT_SCAN_DEVICES][64];
    usb_seen seen[PORT_SCAN_DEVICES];
    int seen_n = 0;
    int count = 0;
    int i;
    if (out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    if (io == NULL || sysfs == NULL || sysfs[0] == '\0' || io->list_dir == NULL) {
        return SIM_ERR;
    }
    if (io->list_dir(io->ctx, sysfs, devices, PORT_SCAN_DEVICES, &count) != 0) {
        return SIM_ERR;
    }
    for (i = 0; i < count; i++) {
        char vendor_path[SIM_PATH_MAX];
        char product_path[SIM_PATH_MAX];
        char dev_path[SIM_PATH_MAX];
        char vendor[32];
        char product[32];
        char children[PORT_SCAN_CHILDREN][64];
        int children_n = 0;
        int c;
        if (strchr(devices[i], ':') != NULL) {
            continue;
        }
        if (join_path(vendor_path, sizeof vendor_path, sysfs, devices[i], "idVendor") != 0) {
            continue;
        }
        if (join_path(product_path, sizeof product_path, sysfs, devices[i], "idProduct") != 0) {
            continue;
        }
        if (read_text(io, vendor_path, vendor, sizeof vendor) != 0) {
            continue;
        }
        if (read_text(io, product_path, product, sizeof product) != 0) {
            continue;
        }
        strip_newline(vendor);
        strip_newline(product);
        sim_copy(seen[seen_n].name, sizeof seen[seen_n].name, devices[i]);
        sim_copy(seen[seen_n].vendor, sizeof seen[seen_n].vendor, vendor);
        sim_copy(seen[seen_n].product, sizeof seen[seen_n].product, product);
        seen[seen_n].match = field_is(vendor, "1e0e") && field_is(product, "9001");
        seen_n++;
        if (!seen[seen_n - 1].match) {
            continue;
        }
        if (out->usb[0] != '\0') {
            continue;
        }
        sim_copy(out->usb, sizeof out->usb, devices[i]);
        dev_path[0] = '\0';
        join_path(dev_path, sizeof dev_path, sysfs, devices[i], NULL);
        if (io->list_dir(io->ctx, dev_path, children, PORT_SCAN_CHILDREN, &children_n) != 0) {
            if (listing_truncated(1, children_n, PORT_SCAN_CHILDREN)) {
                return SIM_ERR;
            }
            continue;
        }
        for (c = 0; c < children_n; c++) {
            char iface_path[SIM_PATH_MAX];
            char iface_file[SIM_PATH_MAX];
            char iface_text[32];
            int iface = -1;
            if (strchr(children[c], ':') == NULL) {
                continue;
            }
            if (join_path(iface_path, sizeof iface_path, dev_path, children[c], NULL) != 0) {
                continue;
            }
            if (join_path(iface_file, sizeof iface_file, iface_path, "bInterfaceNumber", NULL) == 0 &&
                read_text(io, iface_file, iface_text, sizeof iface_text) == 0) {
                iface = parse_iface(iface_text);
            }
            if (take_tty_or_net(io, out, iface_path, iface, devices[i]) != 0) {
                return SIM_ERR;
            }
        }
    }
    if (strcmp(out->usb, logged_match) != 0 || out->n != logged_nodes) {
        int row;
        size_t nlen = strlen(out->usb);
        memcpy(logged_match, out->usb, nlen + 1);
        logged_nodes = out->n;
        for (row = 0; row < seen_n; row++) {
            log_usb_id(seen[row].name, seen[row].vendor, seen[row].product, seen[row].match);
        }
        log_scan_nodes(out->n);
    }
    return SIM_OK;
}

static void copy_slot(port_choice *out, char *dest, const port_probe *row) {
    sim_copy(dest, SIM_PATH_MAX, row->path);
    if (out->usb[0] == '\0') {
        sim_copy(out->usb, sizeof out->usb, row->usb);
    }
}

void ports_choose(const port_probe *rows, int n, port_choice *out) {
    int at = -1;
    int gnss = -1;
    int leftovers[PORT_SLOTS];
    int left_n = 0;
    int pcm_i = -1;
    int i;
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    if (rows == NULL || n <= 0) {
        return;
    }
    for (i = 0; i < n && i < PORT_SLOTS; i++) {
        if (rows[i].path[0] == '\0' || !rows[i].at_ok) {
            continue;
        }
        if (at < 0) {
            at = i;
        }
        if (rows[i].sim7600) {
            at = i;
            break;
        }
    }
    for (i = 0; i < n && i < PORT_SLOTS; i++) {
        if (rows[i].path[0] == '\0' || i == at || !rows[i].nmea) {
            continue;
        }
        gnss = i;
        break;
    }
    for (i = 0; i < n && i < PORT_SLOTS; i++) {
        if (rows[i].path[0] == '\0' || i == at || i == gnss) {
            continue;
        }
        leftovers[left_n++] = i;
    }
    for (i = 0; i < left_n; i++) {
        if (rows[leftovers[i]].iface == 4) {
            pcm_i = i;
            break;
        }
    }
    if (pcm_i < 0 && left_n > 0) {
        pcm_i = 0;
    }
    if (at >= 0) {
        copy_slot(out, out->at, &rows[at]);
    }
    if (gnss >= 0) {
        copy_slot(out, out->gnss, &rows[gnss]);
    }
    if (pcm_i >= 0) {
        copy_slot(out, out->pcm, &rows[leftovers[pcm_i]]);
        for (i = 0; i < left_n; i++) {
            if (i == pcm_i) {
                continue;
            }
            copy_slot(out, out->diag, &rows[leftovers[i]]);
            break;
        }
    }
}

static int saw_nmea(const char *text) {
    if (sim_has(text, "$GP")) {
        return 1;
    }
    if (sim_has(text, "$GN")) {
        return 1;
    }
    if (sim_has(text, "$GL")) {
        return 1;
    }
    if (sim_has(text, "$BD")) {
        return 1;
    }
    return 0;
}

static sim_status write_all(const platform *io, int fd, const char *data) {
    size_t len = strlen(data);
    size_t off = 0;
    while (off < len) {
        int wrote = io->serial_write(io->ctx, fd, data + off, len - off);
        if (wrote < 0 || (size_t)wrote > len - off) {
            return SIM_ERR;
        }
        if (wrote == 0) {
            return SIM_ERR;
        }
        off += (size_t)wrote;
    }
    return SIM_OK;
}

static int read_some(const platform *io, int fd, char *buf, size_t n) {
    int got = io->serial_read(io->ctx, fd, buf, n - 1, 50);
    if (got < 0 || (size_t)got >= n) {
        return -1;
    }
    buf[got] = '\0';
    return got;
}

static int grant_tty_path(const char *path) {
    const char *rest;
    int digits;
    if (path == NULL) {
        return 0;
    }
    if (strncmp(path, "/dev/ttyUSB", 11) != 0 && strncmp(path, "/dev/ttyACM", 11) != 0) {
        return 0;
    }
    rest = path + 11;
    digits = 0;
    while (rest[digits] >= '0' && rest[digits] <= '9') {
        digits++;
        if (digits > 3) {
            return 0;
        }
    }
    return digits >= 1 && rest[digits] == '\0';
}

static int script_add(char *dst, size_t cap, size_t *used, const char *text) {
    size_t len = strlen(text);
    if (*used >= cap || len >= cap - *used) {
        return -1;
    }
    memcpy(dst + *used, text, len);
    *used += len;
    dst[*used] = '\0';
    return 0;
}

static void grant_close(const platform *io, int fd) {
    if (fd >= 0 && io->close_fd != NULL) {
        io->close_fd(io->ctx, fd);
    }
}

sim_status ports_grant(const platform *io, const port_node *nodes, int n) {
    static const char rule[] =
        "SUBSYSTEM==\"tty\", ATTRS{idVendor}==\"1e0e\", ATTRS{idProduct}==\"9001\", "
        "GROUP=\"plugdev\", MODE=\"0660\"";
    char script[4096];
    char *argv[6];
    size_t used = 0;
    int i;
    int accepted = 0;
    int pid = -1;
    int fd = -1;
    int status = 1;
    if (n < 0 || (n > 0 && nodes == NULL)) {
        return SIM_ERR;
    }
    for (i = 0; i < n; i++) {
        if (grant_tty_path(nodes[i].path)) {
            accepted = 1;
            break;
        }
    }
    if (!accepted) {
        return SIM_ERR;
    }
    if (io == NULL || io->spawn == NULL || io->wait_pid == NULL) {
        return SIM_ERR;
    }
    script[0] = '\0';
    if (script_add(script, sizeof script, &used, "set -e\nprintf '%s\\n' '") != 0 ||
        script_add(script, sizeof script, &used, rule) != 0 ||
        script_add(script, sizeof script, &used, "' > /etc/udev/rules.d/80-sim7600-messenger.rules\n") != 0 ||
        script_add(script, sizeof script, &used, "udevadm control --reload-rules || true\n") != 0) {
        return SIM_ERR;
    }
    for (i = 0; i < n; i++) {
        if (!grant_tty_path(nodes[i].path)) {
            continue;
        }
        if (script_add(script, sizeof script, &used, "chgrp plugdev ") != 0 ||
            script_add(script, sizeof script, &used, nodes[i].path) != 0 ||
            script_add(script, sizeof script, &used, "\nchmod 0660 ") != 0 ||
            script_add(script, sizeof script, &used, nodes[i].path) != 0 ||
            script_add(script, sizeof script, &used, "\n") != 0) {
            return SIM_ERR;
        }
    }
    argv[0] = "sudo";
    argv[1] = "-n";
    argv[2] = "sh";
    argv[3] = "-c";
    argv[4] = script;
    argv[5] = NULL;
    if (io->spawn(io->ctx, argv, &pid, &fd) != 0 || pid < 0) {
        grant_close(io, fd);
        return SIM_ERR;
    }
    if (io->wait_pid(io->ctx, pid, 5000, &status) != 0 || status != 0) {
        grant_close(io, fd);
        return SIM_ERR;
    }
    grant_close(io, fd);
    return SIM_OK;
}

sim_status ports_classify(const platform *io, const port_node *nodes, int n, int baud, port_choice *out) {
    port_probe probes[PORT_SLOTS];
    int limit;
    int i;
    int denied = 0;
    if (out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    if (io == NULL || baud <= 0) {
        return SIM_ERR;
    }
    if (n < 0) {
        return SIM_ERR;
    }
    if (n == 0 || nodes == NULL) {
        return SIM_OK;
    }
    if (io->serial_open == NULL || io->serial_close == NULL || io->serial_read == NULL || io->serial_write == NULL) {
        return SIM_ERR;
    }
    limit = n > PORT_SLOTS ? PORT_SLOTS : n;
    memset(probes, 0, sizeof probes);
    for (i = 0; i < limit; i++) {
        char buf[128];
        int fd = -1;
        int open_rc;
        int open_err;
        sim_copy(probes[i].path, sizeof probes[i].path, nodes[i].path);
        sim_copy(probes[i].usb, sizeof probes[i].usb, nodes[i].usb);
        probes[i].iface = nodes[i].iface;
        if (nodes[i].path[0] == '\0') {
            continue;
        }
        if (nodes[i].iface == 4) {
            log_tty_skip(nodes[i].path);
            continue;
        }
        errno = 0;
        open_rc = io->serial_open(io->ctx, nodes[i].path, baud, &fd);
        open_err = errno;
        if (open_rc != 0 || fd < 0) {
            log_tty_open(nodes[i].path, nodes[i].iface, 0, open_err);
            if (open_rc != 0 && open_err == EACCES) {
                denied = 1;
            }
            continue;
        }
        log_tty_open(nodes[i].path, nodes[i].iface, 1, 0);
        if (read_some(io, fd, buf, sizeof buf) > 0 && saw_nmea(buf)) {
            probes[i].nmea = 1;
            io->serial_close(io->ctx, fd);
            log_probe(probes[i].path, probes[i].at_ok, probes[i].sim7600, probes[i].nmea);
            continue;
        }
        if (write_all(io, fd, "AT\r") == SIM_OK && read_some(io, fd, buf, sizeof buf) > 0 && sim_has(buf, "OK")) {
            probes[i].at_ok = 1;
            if (write_all(io, fd, "AT+CGMM\r") == SIM_OK && read_some(io, fd, buf, sizeof buf) > 0 &&
                sim_has(buf, "SIM7600")) {
                probes[i].sim7600 = 1;
            }
        }
        io->serial_close(io->ctx, fd);
        log_probe(probes[i].path, probes[i].at_ok, probes[i].sim7600, probes[i].nmea);
    }
    ports_choose(probes, limit, out);
    log_choice(out);
    if (out->at[0] == '\0' && denied) {
        return SIM_DENIED;
    }
    return SIM_OK;
}

static int usb_hub_name(const char *usb_name, char *hub, size_t hub_n) {
    const char *dot;
    const char *p;
    size_t hlen;
    if (usb_name == NULL || usb_name[0] == '\0' || hub == NULL || hub_n == 0) {
        return -1;
    }
    dot = strrchr(usb_name, '.');
    if (dot == NULL || dot[1] == '\0') {
        return -1;
    }
    for (p = dot + 1; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            return -1;
        }
    }
    hlen = (size_t)(dot - usb_name);
    if (hlen + 1 > hub_n) {
        return -1;
    }
    memcpy(hub, usb_name, hlen);
    hub[hlen] = '\0';
    return 0;
}

static const char *path_base(const char *path) {
    const char *slash;
    if (path == NULL) {
        return "";
    }
    slash = strrchr(path, '/');
    if (slash == NULL || slash[1] == '\0') {
        return path;
    }
    return slash + 1;
}

static int child_is_hub_port(const char *hub, const char *name) {
    size_t hlen;
    size_t i;
    hlen = strlen(hub);
    if (strncmp(name, hub, hlen) != 0 || strncmp(name + hlen, "-port", 5) != 0) {
        return 0;
    }
    if (name[hlen + 5] == '\0') {
        return 0;
    }
    for (i = hlen + 5; name[i] != '\0'; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return 0;
        }
    }
    return 1;
}

sim_status ports_modem_hub_port(const platform *io, const char *sysfs, const char *usb_name, char *out, size_t out_n) {
    char hub[SIM_PATH_MAX];
    char iface_name[SIM_PATH_MAX];
    char dir[SIM_PATH_MAX];
    char names[PORT_SCAN_CHILDREN][64];
    int count = 0;
    int i;
    size_t hlen;
    size_t slen;
    if (io == NULL || sysfs == NULL || usb_name == NULL || out == NULL || out_n == 0) {
        return SIM_ERR;
    }
    if (usb_hub_name(usb_name, hub, sizeof hub) != 0) {
        return SIM_ERR;
    }
    if (io->list_dir == NULL) {
        return SIM_ERR;
    }
    hlen = strlen(hub);
    slen = strlen(sysfs);
    if (hlen + 5 > sizeof iface_name || slen + 1 + hlen + 5 > sizeof dir) {
        return SIM_ERR;
    }
    memcpy(iface_name, hub, hlen);
    memcpy(iface_name + hlen, ":1.0", 5);
    if (join_path(dir, sizeof dir, sysfs, iface_name, NULL) != 0) {
        return SIM_ERR;
    }
    if (io->list_dir(io->ctx, dir, names, PORT_SCAN_CHILDREN, &count) != 0) {
        return SIM_ERR;
    }
    for (i = 0; i < count; i++) {
        char dev[SIM_PATH_MAX];
        char canon[SIM_PATH_MAX];
        if (!child_is_hub_port(hub, names[i])) {
            continue;
        }
        if (join_path(dev, sizeof dev, dir, names[i], "device") != 0) {
            continue;
        }
        if (io->canon_path == NULL) {
            continue;
        }
        memset(canon, 0, sizeof canon);
        if (io->canon_path(io->ctx, dev, canon, sizeof canon) != 0 || canon[0] == '\0') {
            continue;
        }
        if (strcmp(path_base(canon), usb_name) != 0) {
            continue;
        }
        if (join_path(out, out_n, dir, names[i], NULL) != 0) {
            return SIM_ERR;
        }
        return SIM_OK;
    }
    return SIM_ERR;
}
