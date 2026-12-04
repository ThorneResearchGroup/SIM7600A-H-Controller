#include "sim7600/log.h"

#include "sim7600/str.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static int is_key_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

static int starts_key(const char *text, const char *key) {
    size_t n = strlen(key);
    size_t i;
    for (i = 0; i < n; i++) {
        char c = text[i];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != key[i]) {
            return 0;
        }
    }
    return text[n] == '=' || text[n] == ':';
}

void log_redact(const char *in, char *out, size_t out_n) {
    static const char *keys[] = {"password", "authorization", "pin", "puk", NULL};
    size_t i = 0;
    size_t o = 0;
    if (out == NULL || out_n == 0) {
        return;
    }
    if (in == NULL) {
        out[0] = '\0';
        return;
    }
    while (in[i] != '\0' && o + 1 < out_n) {
        int matched = 0;
        int k;
        if (i == 0 || !is_key_char((char)tolower((unsigned char)in[i - 1]))) {
            for (k = 0; keys[k] != NULL; k++) {
                if (starts_key(in + i, keys[k])) {
                    size_t n = strlen(keys[k]);
                    size_t t;
                    matched = 1;
                    for (t = 0; t < n && o + 1 < out_n; t++) {
                        out[o++] = in[i++];
                    }
                    if (o + 1 < out_n) {
                        out[o++] = in[i++];
                    }
                    while (in[i] == ' ' && o + 1 < out_n) {
                        out[o++] = in[i++];
                    }
                    while (in[i] != '\0' && in[i] != '\n') {
                        i++;
                    }
                    if (o + 3 < out_n) {
                        out[o++] = '*';
                        out[o++] = '*';
                        out[o++] = '*';
                    }
                    break;
                }
            }
        }
        if (!matched) {
            out[o++] = in[i++];
        }
    }
    out[o] = '\0';
}

int log_should_rotate(int64_t size) {
    return size >= SIM_LOG_LIMIT;
}

void log_sms_line(const char *peer, size_t length, char *out, size_t out_n) {
    if (out == NULL || out_n == 0) {
        return;
    }
    if (peer == NULL) {
        peer = "";
    }
    sim_fmt(out, out_n, "SMS peer=%s len=%zu", peer, length);
}

static const platform *bound_io;
static char bound_path[SIM_PATH_MAX];

void log_bind(const platform *io, const char *path) {
    if (io == NULL || path == NULL || path[0] == '\0') {
        bound_io = NULL;
        bound_path[0] = '\0';
        return;
    }
    bound_io = io;
    sim_copy(bound_path, sizeof bound_path, path);
}

void log_debug(const char *msg) {
    char redacted[1024];
    char line[1200];
    if (bound_io == NULL || bound_path[0] == '\0' || msg == NULL) {
        return;
    }
    log_redact(msg, redacted, sizeof redacted);
    sim_fmt(line, sizeof line, "debug %s\n", redacted);
    if (fputs(line, stderr) >= 0) {
        fflush(stderr);
    }
    (void)log_append(bound_io, bound_path, "debug", redacted);
}

sim_status log_append(const platform *io, const char *path, const char *level, const char *msg) {
    char redacted[1024];
    char line[1200];
    char rotated[SIM_PATH_MAX];
    int64_t size = 0;
    if (io == NULL || io->append_file == NULL || io->file_size == NULL || io->rename_path == NULL) {
        return SIM_ERR;
    }
    if (path == NULL || level == NULL || msg == NULL) {
        return SIM_ERR;
    }
    log_redact(msg, redacted, sizeof redacted);
    sim_fmt(line, sizeof line, "%s %s\n", level, redacted);
    if (io->file_size(io->ctx, path, &size) == 0 && log_should_rotate(size)) {
        if (strlen(path) + 3 >= sizeof rotated) {
            return SIM_ERR;
        }
        sim_fmt(rotated, sizeof rotated, "%s.1", path);
        if (io->rename_path(io->ctx, path, rotated) != 0) {
            return SIM_ERR;
        }
    }
    if (io->append_file(io->ctx, path, line, strlen(line), 0600) != 0) {
        return SIM_ERR;
    }
    return SIM_OK;
}
