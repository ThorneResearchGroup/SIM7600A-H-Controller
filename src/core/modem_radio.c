#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <string.h>

sim_status cfun_command(int online, char *out, size_t n) {
    const char *cmd;
    if (out == NULL || n == 0) {
        return SIM_ERR;
    }
    if (online == 1) {
        cmd = "AT+CFUN=1";
    } else if (online == 0) {
        cmd = "AT+CFUN=4";
    } else {
        return SIM_DENIED;
    }
    if (!copy_cmd(cmd, out, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

static sim_status prefixed_int(const char *line, const char *mark, int *value) {
    const char *p;
    char field[16];
    int parsed = 0;
    if (line == NULL || value == NULL || !sim_has(line, mark)) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, field, sizeof field) || !field_int(field, &parsed)) {
        return SIM_ERR;
    }
    *value = parsed;
    return SIM_OK;
}

sim_status cfun_line(const char *line, int *value) {
    return prefixed_int(line, "+CFUN:", value);
}

sim_status cnmp_command(int mode, char *out, size_t n) {
    char cmd[32];
    if (out == NULL || n == 0) {
        return SIM_ERR;
    }
    if (mode != 2 && mode != 13 && mode != 14 && mode != 38) {
        return SIM_DENIED;
    }
    sim_fmt(cmd, sizeof cmd, "AT+CNMP=%d", mode);
    if (!copy_cmd(cmd, out, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status cnmp_line(const char *line, int *mode) {
    return prefixed_int(line, "+CNMP:", mode);
}

sim_status cops_command(const char *digits, char *out, size_t n) {
    char cmd[48];
    if (out == NULL || n == 0) {
        return SIM_ERR;
    }
    if (digits == NULL || digits[0] == '\0') {
        if (!copy_cmd("AT+COPS=0", out, n)) {
            return SIM_ERR;
        }
        return SIM_OK;
    }
    if (!digits_span(digits, 5, 6)) {
        return SIM_DENIED;
    }
    sim_fmt(cmd, sizeof cmd, "AT+COPS=1,2,\"%s\"", digits);
    if (!copy_cmd(cmd, out, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status cpsi_line(const char *line, char *text, size_t n) {
    const char *p;
    size_t len;
    if (line == NULL || text == NULL || n == 0 || !sim_has(line, "+CPSI:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    len = strlen(p);
    if (len >= n) {
        return SIM_ERR;
    }
    memcpy(text, p, len + 1);
    return SIM_OK;
}

static int copy_digits(const char *text, size_t min_n, size_t max_n, char *out, size_t n) {
    size_t len = 0;
    if (text == NULL || out == NULL || n == 0) {
        return 0;
    }
    while (text[len] != '\0') {
        if (text[len] < '0' || text[len] > '9') {
            return 0;
        }
        len++;
        if (len > max_n) {
            return 0;
        }
    }
    if (len < min_n || len >= n) {
        return 0;
    }
    memcpy(out, text, len + 1);
    return 1;
}

sim_status ciccid_line(const char *line, char *digits, size_t n) {
    const char *p;
    char field[40];
    if (line == NULL || digits == NULL) {
        return SIM_ERR;
    }
    if (sim_has(line, "+CICCID:")) {
        p = after_colon(line);
        if (p == NULL || !next_field(&p, field, sizeof field)) {
            return SIM_ERR;
        }
        if (!copy_digits(field, 18, 31, digits, n)) {
            return SIM_ERR;
        }
        return SIM_OK;
    }
    if (!copy_digits(line, 18, 31, digits, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status cgsn_line(const char *line, char *imei, size_t n) {
    if (!copy_digits(line, 15, 15, imei, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status cclk_line(const char *line, char *clock, size_t n) {
    const char *p;
    char field[48];
    if (line == NULL || clock == NULL || n == 0 || !sim_has(line, "+CCLK:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || *p != '"') {
        return SIM_ERR;
    }
    if (!next_field(&p, field, sizeof field) || field[0] == '\0' || strlen(field) >= n) {
        return SIM_ERR;
    }
    sim_copy(clock, n, field);
    return SIM_OK;
}

sim_status cimi_line(const char *line, char *imsi, size_t n) {
    if (!copy_digits(line, 15, 15, imsi, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status csvm_line(const char *line, char *number, size_t n) {
    const char *p;
    char mode[16];
    char raw[SIM_NUM_MAX];
    char dial[SIM_CMD_LEN];
    int enabled = 0;
    if (line == NULL || number == NULL || n == 0 || !sim_has(line, "+CSVM:")) {
        return SIM_ERR;
    }
    number[0] = '\0';
    p = after_colon(line);
    if (p == NULL || !next_field(&p, mode, sizeof mode) || !next_field(&p, raw, sizeof raw)) {
        return SIM_ERR;
    }
    if (!field_int(mode, &enabled) || enabled != 1 || raw[0] == '\0') {
        return SIM_ERR;
    }
    if (dial_command(raw, dial, sizeof dial) != SIM_OK) {
        return SIM_ERR;
    }
    if (at_number(raw, number, n) != SIM_OK) {
        number[0] = '\0';
        return SIM_ERR;
    }
    return SIM_OK;
}
