#include "sim7600/mm.h"

#include <string.h>

enum {
    MM_SIGINT = 2,
    MM_SIGTERM = 15,
    MM_SIGKILL = 9,
    MM_READ_CAP = 32
};

int mm_inhibited(const char *text) {
    static const char key[] = "successfully inhibited";
    size_t n = sizeof key - 1;
    size_t i;
    if (text == NULL) {
        return 0;
    }
    for (i = 0; text[i] != '\0'; i++) {
        size_t k;
        for (k = 0; k < n; k++) {
            char c = text[i + k];
            if (c >= 'A' && c <= 'Z') {
                c = (char)(c - 'A' + 'a');
            }
            if (c != key[k]) {
                break;
            }
        }
        if (k == n) {
            return 1;
        }
    }
    return 0;
}

sim_status mm_argv(int which, const char *device, char *arg, size_t arg_n, char **argv, int argv_n) {
    size_t prefix = sizeof "--inhibit-device=" - 1;
    size_t len;
    int need = 5;
    if (arg == NULL) {
        return SIM_ERR;
    }
    if (argv == NULL) {
        return SIM_ERR;
    }
    if (arg_n == 0) {
        return SIM_ERR;
    }
    if (device == NULL) {
        return SIM_ERR;
    }
    if (device[0] == '\0') {
        return SIM_ERR;
    }
    if (which != 0) {
        if (which != 1) {
            return SIM_ERR;
        }
    }
    if (which == 0) {
        need = 3;
    }
    if (argv_n < need) {
        return SIM_ERR;
    }
    len = strlen(device);
    if (len + prefix + 1 > arg_n) {
        return SIM_ERR;
    }
    memcpy(arg, "--inhibit-device=", prefix);
    memcpy(arg + prefix, device, len + 1);
    if (which == 0) {
        argv[0] = "mmcli";
        argv[1] = arg;
        argv[2] = NULL;
        return SIM_OK;
    }
    argv[0] = "sudo";
    argv[1] = "-n";
    argv[2] = "mmcli";
    argv[3] = arg;
    argv[4] = NULL;
    return SIM_OK;
}

static void stop_process(const platform *io, int pid, int fd) {
    int status = 0;
    if (fd >= 0) {
        if (io->close_fd != NULL) {
            io->close_fd(io->ctx, fd);
        }
    }
    if (pid < 0) {
        return;
    }
    if (io->signal_pid == NULL) {
        return;
    }
    io->signal_pid(io->ctx, pid, MM_SIGINT);
    if (io->wait_pid == NULL) {
        return;
    }
    if (io->wait_pid(io->ctx, pid, 2000, &status) == 0) {
        return;
    }
    io->signal_pid(io->ctx, pid, MM_SIGTERM);
    if (io->wait_pid(io->ctx, pid, 1000, &status) == 0) {
        return;
    }
    io->signal_pid(io->ctx, pid, MM_SIGKILL);
    io->wait_pid(io->ctx, pid, 1000, &status);
}

static int pull_until(const platform *io, int fd, char *buf, size_t cap) {
    size_t n = 0;
    int reads = 0;
    buf[0] = '\0';
    while (n + 1 < cap && reads < MM_READ_CAP) {
        size_t space = cap - 1 - n;
        int got = io->read_fd(io->ctx, fd, buf + n, space);
        reads++;
        if (got < 0) {
            return 0;
        }
        if (got == 0) {
            return 0;
        }
        if ((size_t)got > space) {
            return 0;
        }
        n += (size_t)got;
        buf[n] = '\0';
        if (mm_inhibited(buf)) {
            return 1;
        }
    }
    return 0;
}

sim_status mm_claim(const platform *io, const char *device, mm_lease *out) {
    int which;
    if (out == NULL) {
        return SIM_ERR;
    }
    out->pid = -1;
    out->fd = -1;
    out->held = 0;
    if (io == NULL) {
        return SIM_ERR;
    }
    if (device == NULL) {
        return SIM_ERR;
    }
    if (device[0] == '\0') {
        return SIM_ERR;
    }
    if (io->spawn == NULL) {
        return SIM_ERR;
    }
    if (io->read_fd == NULL) {
        return SIM_ERR;
    }
    if (io->signal_pid == NULL) {
        return SIM_ERR;
    }
    if (io->wait_pid == NULL) {
        return SIM_ERR;
    }
    for (which = 0; which < 2; which++) {
        char arg[sizeof "--inhibit-device=" - 1 + SIM_PATH_MAX];
        char *argv[5];
        char buf[1024];
        int pid = -1;
        int fd = -1;
        if (mm_argv(which, device, arg, sizeof arg, argv, 5) != SIM_OK) {
            return SIM_ERR;
        }
        if (io->spawn(io->ctx, (char *const *)argv, &pid, &fd) != 0) {
            stop_process(io, pid, fd);
            continue;
        }
        if (pid < 0) {
            stop_process(io, pid, fd);
            continue;
        }
        if (fd < 0) {
            stop_process(io, pid, fd);
            continue;
        }
        if (pull_until(io, fd, buf, sizeof buf)) {
            out->pid = pid;
            out->fd = fd;
            out->held = 1;
            return SIM_OK;
        }
        stop_process(io, pid, fd);
    }
    return SIM_ERR;
}

void mm_release(const platform *io, mm_lease *lease) {
    int pid;
    int fd;
    if (lease == NULL) {
        return;
    }
    if (lease->held == 0) {
        return;
    }
    pid = lease->pid;
    fd = lease->fd;
    lease->held = 0;
    lease->pid = -1;
    lease->fd = -1;
    if (io == NULL) {
        return;
    }
    stop_process(io, pid, fd);
}
