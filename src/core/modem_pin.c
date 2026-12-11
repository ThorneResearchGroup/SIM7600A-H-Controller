#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <stdlib.h>
#include <string.h>

sim_status pin_command(const char *pin, char *out, size_t n) {
    char q[32];
    if (pin == NULL || out == NULL) {
        return SIM_ERR;
    }
    if (strlen(pin) < 4 || strlen(pin) > 8) {
        return SIM_DENIED;
    }
    if (at_number(pin, q, sizeof q) != SIM_OK && pin[0] != '\0') {
        size_t i;
        for (i = 0; pin[i] != '\0'; i++) {
            if (pin[i] < '0' || pin[i] > '9') {
                return SIM_DENIED;
            }
        }
    }
    {
        size_t i;
        for (i = 0; pin[i] != '\0'; i++) {
            if (pin[i] < '0' || pin[i] > '9') {
                return SIM_DENIED;
            }
        }
    }
    if (quoted_copy(pin, q, sizeof q) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(out, n, "AT+CPIN=%s", q);
    return SIM_OK;
}

sim_status puk_command(const char *puk, const char *next_pin, char *out, size_t n) {
    char qp[32];
    char qn[32];
    size_t i;
    if (puk == NULL || next_pin == NULL || out == NULL) {
        return SIM_ERR;
    }
    if (strlen(puk) != 8 || strlen(next_pin) < 4 || strlen(next_pin) > 8) {
        return SIM_DENIED;
    }
    for (i = 0; puk[i] != '\0'; i++) {
        if (puk[i] < '0' || puk[i] > '9') {
            return SIM_DENIED;
        }
    }
    for (i = 0; next_pin[i] != '\0'; i++) {
        if (next_pin[i] < '0' || next_pin[i] > '9') {
            return SIM_DENIED;
        }
    }
    if (quoted_copy(puk, qp, sizeof qp) != 0 || quoted_copy(next_pin, qn, sizeof qn) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(out, n, "AT+CPIN=%s,%s", qp, qn);
    return SIM_OK;
}

int pin_kind(const char *line) {
    if (line == NULL) {
        return SIM_ERR;
    }
    if (sim_has(line, "READY")) {
        return SIM_OK;
    }
    if (sim_has(line, "SIM PUK")) {
        return SIM_PUK;
    }
    if (sim_has(line, "SIM PIN")) {
        return SIM_PIN;
    }
    return SIM_ERR;
}

sim_status pin_attempts(const char *line, int *pin_left, int *puk_left) {
    const char *p;
    char a[16];
    char b[16];
    char *end = NULL;
    long first;
    long second;
    if (line == NULL || pin_left == NULL || puk_left == NULL) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    if (!next_field(&p, a, sizeof a) || !next_field(&p, b, sizeof b)) {
        return SIM_ERR;
    }
    first = strtol(a, &end, 10);
    if (end == a || *end != '\0' || first < 0 || first > 10) {
        return SIM_ERR;
    }
    end = NULL;
    second = strtol(b, &end, 10);
    if (end == b || *end != '\0' || second < 0 || second > 10) {
        return SIM_ERR;
    }
    *pin_left = (int)first;
    *puk_left = (int)second;
    return SIM_OK;
}
