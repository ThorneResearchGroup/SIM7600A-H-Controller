#include "sim7600/cli.h"

#include "sim7600/str.h"

#include <string.h>

static void fail(cli_opts *out, const char *message) {
    sim_copy(out->error, sizeof out->error, message);
}

static int parse_baud(const char *text, int *baud) {
    long value = 0;
    size_t i;
    if (text[0] == '\0') {
        return -1;
    }
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] < '0') {
            return -1;
        }
        if (text[i] > '9') {
            return -1;
        }
        value = value * 10 + (text[i] - '0');
        if (value > 4000000) {
            return -1;
        }
    }
    if (value <= 0) {
        return -1;
    }
    *baud = (int)value;
    return 0;
}

static int bad_port(const char *text) {
    size_t n = strlen(text);
    size_t i;
    if (n == 0) {
        return 1;
    }
    if (n >= SIM_PATH_MAX) {
        return 1;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c < 0x20) {
            return 1;
        }
        if (c == 0x7f) {
            return 1;
        }
    }
    return 0;
}

static int has_prefix(const char *arg, const char *prefix, const char **rest) {
    size_t n = strlen(prefix);
    size_t i;
    for (i = 0; i < n; i++) {
        if (arg[i] != prefix[i]) {
            return 0;
        }
    }
    *rest = arg + n;
    return 1;
}

sim_status cli_parse(int argc, char **argv, unsigned uid, cli_opts *out) {
    int i;
    if (out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    if (uid == 0) {
        fail(out, "refusing to run as root");
        return SIM_ERR;
    }
    if (argv == NULL) {
        fail(out, "missing arguments");
        return SIM_ERR;
    }
    if (argc < 1) {
        fail(out, "missing arguments");
        return SIM_ERR;
    }
    for (i = 1; i < argc; i++) {
        const char *rest = NULL;
        if (argv[i] == NULL) {
            fail(out, "missing arguments");
            return SIM_ERR;
        }
        if (sim_eq(argv[i], "--help")) {
            out->help = 1;
            continue;
        }
        if (sim_eq(argv[i], "--version")) {
            out->version = 1;
            continue;
        }
        if (sim_eq(argv[i], "--port")) {
            if (i + 1 >= argc) {
                fail(out, "missing port");
                return SIM_ERR;
            }
            i++;
            if (argv[i] == NULL) {
                fail(out, "invalid port");
                return SIM_ERR;
            }
            if (bad_port(argv[i])) {
                fail(out, "invalid port");
                return SIM_ERR;
            }
            sim_copy(out->port, sizeof out->port, argv[i]);
            continue;
        }
        if (has_prefix(argv[i], "--port=", &rest)) {
            if (bad_port(rest)) {
                fail(out, "invalid port");
                return SIM_ERR;
            }
            sim_copy(out->port, sizeof out->port, rest);
            continue;
        }
        if (sim_eq(argv[i], "--baud")) {
            int baud = 0;
            if (i + 1 >= argc) {
                fail(out, "missing baud");
                return SIM_ERR;
            }
            i++;
            if (argv[i] == NULL) {
                fail(out, "invalid baud");
                return SIM_ERR;
            }
            if (parse_baud(argv[i], &baud) != 0) {
                fail(out, "invalid baud");
                return SIM_ERR;
            }
            out->baud = baud;
            continue;
        }
        if (has_prefix(argv[i], "--baud=", &rest)) {
            int baud = 0;
            if (parse_baud(rest, &baud) != 0) {
                fail(out, "invalid baud");
                return SIM_ERR;
            }
            out->baud = baud;
            continue;
        }
        fail(out, "unknown argument");
        return SIM_ERR;
    }
    return SIM_OK;
}
