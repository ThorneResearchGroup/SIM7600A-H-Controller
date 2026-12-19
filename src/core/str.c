#include "sim7600/str.h"

#include <stdio.h>
#include <string.h>

void sim_copy(char *dst, size_t n, const char *src) {
    size_t i;
    if (dst == NULL || n == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    for (i = 0; i + 1 < n && src[i] != '\0'; i++) {
        dst[i] = src[i];
    }
    dst[i] = '\0';
}

void sim_fmt(char *dst, size_t n, const char *fmt, ...) {
    va_list ap;
    if (dst == NULL || n == 0 || fmt == NULL) {
        return;
    }
    va_start(ap, fmt);
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
#endif
    (void)vsnprintf(dst, n, fmt, ap);
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
    va_end(ap);
}

int sim_eq(const char *a, const char *b) {
    if (a == NULL || b == NULL) {
        return 0;
    }
    return strcmp(a, b) == 0;
}

int sim_has(const char *hay, const char *needle) {
    if (hay == NULL || needle == NULL) {
        return 0;
    }
    return strstr(hay, needle) != NULL;
}

void sim_lower(char *s) {
    size_t i;
    if (s == NULL) {
        return;
    }
    for (i = 0; s[i] != '\0'; i++) {
        if (s[i] >= 'A' && s[i] <= 'Z') {
            s[i] = (char)(s[i] - 'A' + 'a');
        }
    }
}

void cmd_list_init(cmd_list *list) {
    if (list == NULL) {
        return;
    }
    memset(list, 0, sizeof(*list));
    list->prompt = -1;
}

sim_status cmd_add(cmd_list *list, const char *cmd) {
    size_t len;
    if (list == NULL || cmd == NULL) {
        return SIM_ERR;
    }
    len = strlen(cmd);
    if (list->n >= SIM_CMDS || len == 0 || len >= SIM_CMD_LEN) {
        sim_copy(list->error, sizeof list->error, "Command list is full");
        return SIM_ERR;
    }
    sim_copy(list->cmd[list->n], SIM_CMD_LEN, cmd);
    list->n++;
    return SIM_OK;
}
