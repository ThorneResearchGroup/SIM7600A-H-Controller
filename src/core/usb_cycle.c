#include "sim7600/ports.h"

#include "sim7600/str.h"

#include <signal.h>
#include <string.h>

#ifndef SIM7600_USB_CYCLE_HELPER
#define SIM7600_USB_CYCLE_HELPER "/usr/local/libexec/sim7600-usb-cycle"
#endif

enum { USB_CYCLE_WAIT_MS = 20000, USB_CYCLE_GAP_MS = 30000 };

int usb_cycle_due(int64_t now_ms, int64_t last_ms) {
    if (last_ms == 0) {
        return 1;
    }
    if (last_ms < 0 || now_ms <= 0) {
        return 0;
    }
    if (now_ms < last_ms) {
        return 1;
    }
    if (now_ms - last_ms >= USB_CYCLE_GAP_MS) {
        return 1;
    }
    return 0;
}

static int path_components_ok(const char *path) {
    const char *p;
    if (path == NULL || path[0] != '/') {
        return 0;
    }
    p = path;
    while (*p != '\0') {
        const char *start;
        size_t n;
        if (*p != '/') {
            return 0;
        }
        p++;
        if (*p == '\0') {
            return 1;
        }
        start = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        n = (size_t)(p - start);
        if (n == 0) {
            return 0;
        }
        if (n == 1 && start[0] == '.') {
            return 0;
        }
        if (n == 2 && start[0] == '.' && start[1] == '.') {
            return 0;
        }
    }
    return 1;
}

static int port_name_ok(const char *name) {
    size_t n;
    size_t i;
    n = strlen(name);
    i = n;
    while (i > 0 && name[i - 1] >= '0' && name[i - 1] <= '9') {
        i--;
    }
    if (i == n || i < 6) {
        return 0;
    }
    return memcmp(name + (i - 5), "-port", 5) == 0;
}

static int split_port(const char *path, char *iface, size_t iface_n, char *name, size_t name_n) {
    static const char prefix[] = "/sys/bus/usb/devices/";
    const char *rest;
    const char *slash;
    size_t a;
    size_t b;
    if (!path_components_ok(path) || strncmp(path, prefix, sizeof prefix - 1) != 0) {
        return -1;
    }
    rest = path + (sizeof prefix - 1);
    slash = strchr(rest, '/');
    if (slash == NULL || slash == rest || strchr(slash + 1, '/') != NULL) {
        return -1;
    }
    a = (size_t)(slash - rest);
    b = strlen(slash + 1);
    if (b == 0 || a + 1 > iface_n || b + 1 > name_n) {
        return -1;
    }
    memcpy(iface, rest, a);
    iface[a] = '\0';
    memcpy(name, slash + 1, b + 1);
    if (strchr(iface, ':') == NULL || !port_name_ok(name)) {
        return -1;
    }
    return 0;
}

static const char *final_component(const char *path) {
    const char *slash = strrchr(path, '/');
    if (slash == NULL || slash[1] == '\0') {
        return path;
    }
    return slash + 1;
}

static int read_id(const platform *io, const char *dir, const char *leaf, char *out, size_t out_n) {
    char path[SIM_PATH_MAX];
    char buf[32];
    size_t got = 0;
    size_t dlen;
    size_t llen;
    dlen = strlen(dir);
    llen = strlen(leaf);
    if (io->read_file == NULL || dlen + 1 + llen + 1 > sizeof path || out_n == 0) {
        return -1;
    }
    memcpy(path, dir, dlen);
    path[dlen] = '/';
    memcpy(path + dlen + 1, leaf, llen + 1);
    if (io->read_file(io->ctx, path, buf, sizeof buf, &got) != 0 || got >= sizeof buf) {
        return -1;
    }
    buf[got] = '\0';
    if (got > 0 && buf[got - 1] == '\n') {
        buf[--got] = '\0';
    }
    if (got + 1 > out_n) {
        return -1;
    }
    memcpy(out, buf, got + 1);
    return 0;
}

sim_status usb_cycle_allowed(const platform *io, const char *port_dir) {
    char iface[SIM_PATH_MAX];
    char name[SIM_PATH_MAX];
    char canon[SIM_PATH_MAX];
    char devcanon[SIM_PATH_MAX];
    char vendor[16];
    char product[16];
    char dev_path[SIM_PATH_MAX];
    size_t clen;
    if (io == NULL || port_dir == NULL || io->canon_path == NULL || io->read_file == NULL) {
        return SIM_ERR;
    }
    if (split_port(port_dir, iface, sizeof iface, name, sizeof name) != 0) {
        return SIM_ERR;
    }
    memset(canon, 0, sizeof canon);
    if (io->canon_path(io->ctx, port_dir, canon, sizeof canon) != 0 || strncmp(canon, "/sys/", 5) != 0) {
        return SIM_ERR;
    }
    if (strcmp(final_component(canon), name) != 0) {
        return SIM_ERR;
    }
    clen = strlen(canon);
    if (clen + 9 > sizeof dev_path) {
        return SIM_ERR;
    }
    memcpy(dev_path, canon, clen);
    memcpy(dev_path + clen, "/disable", 9);
    {
        char byte[8];
        size_t got = 0;
        if (io->read_file(io->ctx, dev_path, byte, sizeof byte, &got) != 0) {
            return SIM_ERR;
        }
    }
    memcpy(dev_path + clen, "/device", 8);
    memset(devcanon, 0, sizeof devcanon);
    if (io->canon_path(io->ctx, dev_path, devcanon, sizeof devcanon) != 0 || devcanon[0] == '\0') {
        return SIM_OK;
    }
    if (read_id(io, devcanon, "idVendor", vendor, sizeof vendor) != 0 ||
        read_id(io, devcanon, "idProduct", product, sizeof product) != 0) {
        return SIM_ERR;
    }
    if (strcmp(vendor, "1e0e") != 0 || strcmp(product, "9001") != 0) {
        return SIM_ERR;
    }
    return SIM_OK;
}

static int state_file(char *out, size_t n, const char *data_dir) {
    size_t len;
    if (data_dir == NULL || data_dir[0] == '\0' || out == NULL || n == 0) {
        return -1;
    }
    len = strlen(data_dir);
    if (len + 10 > n) {
        return -1;
    }
    memcpy(out, data_dir, len);
    memcpy(out + len, "/usb-port", 10);
    return 0;
}

sim_status usb_port_remember(const platform *io, const char *data_dir, const char *port_dir) {
    char file[SIM_PATH_MAX];
    char body[SIM_PATH_MAX];
    size_t len;
    if (io == NULL || io->write_file == NULL || port_dir == NULL || port_dir[0] == '\0') {
        return SIM_ERR;
    }
    len = strlen(port_dir);
    if (len + 2 > sizeof body || state_file(file, sizeof file, data_dir) != 0) {
        return SIM_ERR;
    }
    memcpy(body, port_dir, len);
    body[len] = '\n';
    if (io->write_file(io->ctx, file, body, len + 1, 0600) != 0) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status usb_port_recall(const platform *io, const char *data_dir, char *out, size_t out_n) {
    char file[SIM_PATH_MAX];
    char buf[SIM_PATH_MAX];
    size_t got = 0;
    if (io == NULL || io->read_file == NULL || out == NULL || out_n == 0) {
        return SIM_ERR;
    }
    if (state_file(file, sizeof file, data_dir) != 0) {
        return SIM_ERR;
    }
    if (io->read_file(io->ctx, file, buf, sizeof buf, &got) != 0 || got >= sizeof buf) {
        return SIM_ERR;
    }
    buf[got] = '\0';
    if (got > 0 && buf[got - 1] == '\n') {
        buf[--got] = '\0';
    }
    if (got == 0 || memchr(buf, '\n', got) != NULL || got + 1 > out_n) {
        return SIM_ERR;
    }
    memcpy(out, buf, got + 1);
    return SIM_OK;
}

static void cycle_stop(const platform *io, int pid, int fd) {
    if (fd >= 0 && io->close_fd != NULL) {
        io->close_fd(io->ctx, fd);
    }
    if (pid > 0 && io->signal_pid != NULL) {
        io->signal_pid(io->ctx, pid, SIGTERM);
    }
}

sim_status usb_cycle_spawn(const platform *io, const char *port_dir) {
    char *argv[5];
    int pid = -1;
    int fd = -1;
    int status = 1;
    if (io == NULL || io->spawn == NULL || io->wait_pid == NULL || port_dir == NULL || port_dir[0] == '\0') {
        return SIM_ERR;
    }
    argv[0] = "sudo";
    argv[1] = "-n";
    argv[2] = SIM7600_USB_CYCLE_HELPER;
    argv[3] = (char *)port_dir;
    argv[4] = NULL;
    if (io->spawn(io->ctx, argv, &pid, &fd) != 0 || pid <= 0 || fd < 0) {
        cycle_stop(io, pid, fd);
        return SIM_ERR;
    }
    if (io->wait_pid(io->ctx, pid, USB_CYCLE_WAIT_MS, &status) != 0 || status != 0) {
        cycle_stop(io, pid, fd);
        return SIM_ERR;
    }
    if (io->close_fd != NULL) {
        io->close_fd(io->ctx, fd);
    }
    return SIM_OK;
}

sim_status usb_recover(const platform *io, const char *data_dir, const char *usb_name, int64_t now_ms, int64_t *last_ms,
                       char *port_out, size_t port_n) {
    char port[SIM_PATH_MAX];
    int found = 0;
    if (io == NULL || last_ms == NULL) {
        return SIM_ERR;
    }
    port[0] = '\0';
    if (usb_name != NULL && usb_name[0] != '\0' &&
        ports_modem_hub_port(io, "/sys/bus/usb/devices", usb_name, port, sizeof port) == SIM_OK) {
        found = 1;
        (void)usb_port_remember(io, data_dir, port);
    }
    if (!found && usb_port_recall(io, data_dir, port, sizeof port) != SIM_OK) {
        return SIM_ERR;
    }
    if (!usb_cycle_due(now_ms, *last_ms) || usb_cycle_allowed(io, port) != SIM_OK) {
        return SIM_ERR;
    }
    if (now_ms > 0) {
        *last_ms = now_ms;
    } else {
        *last_ms = -1;
    }
    if (usb_cycle_spawn(io, port) != SIM_OK) {
        return SIM_ERR;
    }
    if (port_out != NULL && port_n > 0) {
        sim_copy(port_out, port_n, port);
    }
    return SIM_OK;
}
