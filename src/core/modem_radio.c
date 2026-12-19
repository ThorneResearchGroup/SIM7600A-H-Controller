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

static int starts_with(const char *text, const char *prefix) {
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

static int manual_clean(const char *text) {
    size_t i;
    if (strncmp(text, "AT", 2) != 0) {
        return 0;
    }
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\r' || text[i] == '\n' || text[i] == ';') {
            return 0;
        }
    }
    return 1;
}

static int manual_danger(const char *text) {
    static const char *marks[] = {"AT+CRESET", "AT+CMGD", "AT+FSDEL", "AT+FSRMDIR", "AT+CPIN=", "AT+CPWD", NULL};
    int i;
    for (i = 0; marks[i] != NULL; i++) {
        if (starts_with(text, marks[i])) {
            return 1;
        }
    }
    return 0;
}

static sim_status emit_manual(const char *cmd, int confirmed, char *out, size_t n) {
    if (!copy_cmd(cmd, out, n)) {
        return SIM_ERR;
    }
    if (manual_danger(cmd) && confirmed != 1) {
        return SIM_CONFIRM;
    }
    return SIM_OK;
}

static const char *manual_default(const char *family) {
    static const struct {
        const char *name;
        const char *command;
    } rows[] = {
        {"stk", "AT+STK?"},
        {"filesystem", "AT+FSLS"},
        {"tts", "AT+CTTS?"},
        {"record", "AT+CREC?"},
        {"ssl", "AT+CSSLCFG?"},
        {"sleep", "AT+CSCLK?"},
        {"band", "AT+CNBP?"},
        {"firmware", "AT+CGMR"},
    };
    size_t i;
    for (i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        if (sim_eq(family, rows[i].name)) {
            return rows[i].command;
        }
    }
    return NULL;
}

static int allowed_text(const char *family, const char *text) {
    static const struct {
        const char *family;
        const char *prefix;
    } rows[] = {
        {"stk", "AT+STK"},       {"stk", "AT+STGI"},      {"stk", "AT+STGR"},  {"stk", "AT+STIN"},
        {"filesystem", "AT+FS"}, {"filesystem", "AT+CFTRAN"}, {"filesystem", "AT+CFS"},
        {"tts", "AT+CTTS"},      {"tts", "AT+CDTAM"},
        {"record", "AT+CREC"},
        {"ssl", "AT+CSSL"},      {"ssl", "AT+CCHSSL"},
        {"sleep", "AT+CSCLK"},
        {"band", "AT+CNBP"},
        {"firmware", "AT+CGMR"},
    };
    size_t i;
    for (i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        if (sim_eq(family, rows[i].family) && starts_with(text, rows[i].prefix)) {
            return 1;
        }
    }
    return 0;
}

static sim_status manual_network(const char *text, int confirmed, char *out, size_t n) {
    char cmd[SIM_CMD_LEN];
    const char *num;
    int mode = 0;
    sim_status st;
    if (text == NULL || text[0] == '\0' || sim_eq(text, "AT+CNMP?")) {
        return emit_manual("AT+CNMP?", confirmed, out, n);
    }
    if (manual_danger(text) && manual_clean(text)) {
        return emit_manual(text, confirmed, out, n);
    }
    num = text;
    if (starts_with(text, "AT+CNMP=")) {
        num = text + 8;
    }
    if (!field_int(num, &mode)) {
        return SIM_DENIED;
    }
    st = cnmp_command(mode, cmd, sizeof cmd);
    if (st != SIM_OK) {
        return st;
    }
    return emit_manual(cmd, confirmed, out, n);
}

static sim_status manual_clock(const char *text, int confirmed, char *out, size_t n) {
    char parsed[48];
    if (text != NULL && sim_has(text, "+CCLK:")) {
        if (cclk_line(text, parsed, sizeof parsed) != SIM_OK) {
            return SIM_ERR;
        }
        return emit_manual("AT+CCLK?", confirmed, out, n);
    }
    if (text != NULL && text[0] != '\0' && !sim_eq(text, "AT+CCLK?")) {
        if (manual_danger(text) && manual_clean(text)) {
            return emit_manual(text, confirmed, out, n);
        }
        return SIM_DENIED;
    }
    return emit_manual("AT+CCLK?", confirmed, out, n);
}

sim_status manual_family(const char *family, const char *text, int confirmed, char *out, size_t n) {
    const char *cmd;
    if (out == NULL || n == 0) {
        return SIM_ERR;
    }
    out[0] = '\0';
    if (sim_eq(family, "network")) {
        return manual_network(text, confirmed, out, n);
    }
    if (sim_eq(family, "clock")) {
        return manual_clock(text, confirmed, out, n);
    }
    cmd = manual_default(family);
    if (cmd == NULL) {
        return SIM_UNSUPPORTED;
    }
    if (text != NULL && text[0] != '\0') {
        if (sim_eq(family, "firmware") && sim_has(text, "CGMM")) {
            return SIM_DENIED;
        }
        if (!manual_clean(text)) {
            return SIM_DENIED;
        }
        if (!allowed_text(family, text) && !manual_danger(text)) {
            return SIM_DENIED;
        }
        cmd = text;
    }
    return emit_manual(cmd, confirmed, out, n);
}
