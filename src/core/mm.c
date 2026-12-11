#include "sim7600/mm.h"

#include <libmm-glib.h>
#include <string.h>

enum {
    MM_SIGINT = 2,
    MM_SIGTERM = 15,
    MM_SIGKILL = 9,
    MM_READ_CAP = 32
};

static int has_phrase(const char *text, const char *key) {
    size_t n;
    size_t i;
    if (text == NULL || key == NULL) {
        return 0;
    }
    n = strlen(key);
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

int mm_inhibited(const char *text) {
    return has_phrase(text, "successfully inhibited");
}

int mm_reset_ok(const char *text) {
    return has_phrase(text, "successfully reset");
}

sim_status mm_argv(int which, const char *device, char *arg, size_t arg_n, char **argv, int argv_n) {
    (void)which;
    (void)device;
    (void)arg;
    (void)arg_n;
    (void)argv;
    (void)argv_n;
    return SIM_ERR;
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

static int pull_until(const platform *io, int fd, char *buf, size_t cap, int (*hit)(const char *)) {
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
        if (hit(buf)) {
            return 1;
        }
    }
    return 0;
}

sim_status mm_claim(const platform *io, const char *device, mm_lease *out) {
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
    out->held = 1;
    return SIM_OK;
}

sim_status mm_reset(const platform *io) {
    int which;
    if (io == NULL) {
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
        char *argv[7];
        char buf[1024];
        int pid = -1;
        int fd = -1;
        if (which == 0) {
            argv[0] = "mmcli";
            argv[1] = "-m";
            argv[2] = "any";
            argv[3] = "--reset";
            argv[4] = NULL;
        } else {
            argv[0] = "sudo";
            argv[1] = "-n";
            argv[2] = "mmcli";
            argv[3] = "-m";
            argv[4] = "any";
            argv[5] = "--reset";
            argv[6] = NULL;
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
        if (pull_until(io, fd, buf, sizeof buf, mm_reset_ok)) {
            stop_process(io, pid, fd);
            return SIM_OK;
        }
        stop_process(io, pid, fd);
    }
    return SIM_ERR;
}

void mm_release(const platform *io, mm_lease *lease) {
    int fd;
    if (lease == NULL) {
        return;
    }
    if (lease->held == 0) {
        return;
    }
    fd = lease->fd;
    lease->held = 0;
    lease->pid = -1;
    lease->fd = -1;
    if (io == NULL) {
        return;
    }
    if (fd < 0) {
        return;
    }
    if (io->close_fd == NULL) {
        return;
    }
    io->close_fd(io->ctx, fd);
}

static sim_status keep_text(char *dst, size_t dst_n, const char *src) {
    size_t len;
    if (src == NULL || src[0] == '\0' || dst == NULL || dst_n == 0) {
        return SIM_ERR;
    }
    len = strlen(src);
    if (len + 1 > dst_n) {
        return SIM_ERR;
    }
    memcpy(dst, src, len + 1);
    return SIM_OK;
}

const char *mm_registration_label(int state) {
    if (state == MM_MODEM_3GPP_REGISTRATION_STATE_HOME) {
        return "home";
    }
    if (state == MM_MODEM_3GPP_REGISTRATION_STATE_ROAMING) {
        return "roaming";
    }
    return "unknown";
}

unsigned mm_signal_percent(unsigned quality) {
    if (quality > 100) {
        return 100;
    }
    return quality;
}

sim_status mm_sms_fields(const char *number, const char *text, const char **number_out, const char **text_out) {
    static char number_keep[SIM_BODY_MAX];
    static char text_keep[SIM_BODY_MAX];
    MMSmsProperties *props;
    const char *got_number;
    const char *got_text;
    if (number == NULL || number[0] == '\0' || text == NULL || text[0] == '\0') {
        return SIM_ERR;
    }
    if (number_out == NULL || text_out == NULL) {
        return SIM_ERR;
    }
    props = mm_sms_properties_new();
    if (props == NULL) {
        return SIM_ERR;
    }
    mm_sms_properties_set_number(props, number);
    mm_sms_properties_set_text(props, text);
    got_number = mm_sms_properties_get_number(props);
    got_text = mm_sms_properties_get_text(props);
    if (keep_text(number_keep, sizeof number_keep, got_number) != SIM_OK ||
        keep_text(text_keep, sizeof text_keep, got_text) != SIM_OK) {
        g_object_unref(props);
        return SIM_ERR;
    }
    g_object_unref(props);
    *number_out = number_keep;
    *text_out = text_keep;
    return SIM_OK;
}

sim_status mm_bearer_apn(const char *apn, const char **apn_out) {
    static char apn_keep[SIM_PATH_MAX];
    MMBearerProperties *props;
    const char *got;
    if (apn == NULL || apn[0] == '\0' || apn_out == NULL) {
        return SIM_ERR;
    }
    props = mm_bearer_properties_new();
    if (props == NULL) {
        return SIM_ERR;
    }
    mm_bearer_properties_set_apn(props, apn);
    got = mm_bearer_properties_get_apn(props);
    if (keep_text(apn_keep, sizeof apn_keep, got) != SIM_OK) {
        g_object_unref(props);
        return SIM_ERR;
    }
    g_object_unref(props);
    *apn_out = apn_keep;
    return SIM_OK;
}
