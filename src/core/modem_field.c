#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

const char *after_colon(const char *line) {
    const char *p;
    if (line == NULL) {
        return NULL;
    }
    p = strchr(line, ':');
    if (p == NULL) {
        return NULL;
    }
    p++;
    while (*p == ' ') {
        p++;
    }
    return p;
}

int next_field(const char **cursor, char *out, size_t n) {
    const char *s;
    size_t o = 0;
    int quoted = 0;
    if (cursor == NULL || *cursor == NULL || out == NULL || n == 0) {
        return 0;
    }
    s = *cursor;
    if (*s == '\0') {
        out[0] = '\0';
        return 0;
    }
    if (*s == '"') {
        quoted = 1;
        s++;
    }
    while (*s != '\0') {
        if (quoted && *s == '"') {
            break;
        }
        if (!quoted && *s == ',') {
            break;
        }
        if (o + 1 < n) {
            out[o++] = *s;
        }
        s++;
    }
    out[o] = '\0';
    if (quoted && *s == '"') {
        s++;
    }
    if (*s == ',') {
        s++;
    }
    *cursor = s;
    return 1;
}

int quoted_copy(const char *in, char *out, size_t n) {
    char q[SIM_CMD_LEN];
    if (at_quote(in == NULL ? "" : in, q, sizeof q) != SIM_OK) {
        return -1;
    }
    if (strlen(q) >= n) {
        return -1;
    }
    sim_copy(out, n, q);
    return 0;
}

int copy_cmd(const char *cmd, char *out, size_t n) {
    if (cmd == NULL || out == NULL || n == 0 || strlen(cmd) >= n) {
        return 0;
    }
    sim_copy(out, n, cmd);
    return 1;
}

int digits_span(const char *text, size_t min_n, size_t max_n) {
    size_t i;
    if (text == NULL) {
        return 0;
    }
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
        if (i >= max_n) {
            return 0;
        }
    }
    return i >= min_n && i <= max_n;
}

int field_int(const char *text, int *out) {
    char *end = NULL;
    long value;
    if (text == NULL || text[0] == '\0' || out == NULL) {
        return 0;
    }
    errno = 0;
    value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno == ERANGE) {
        return 0;
    }
    if (value > (long)INT_MAX || value < (long)INT_MIN) {
        return 0;
    }
    *out = (int)value;
    return 1;
}
