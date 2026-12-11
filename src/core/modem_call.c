#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <string.h>

sim_status dial_command(const char *number, char *out, size_t n) {
    char norm[SIM_NUM_MAX];
    if (at_number(number, norm, sizeof norm) != SIM_OK) {
        return SIM_DENIED;
    }
    sim_fmt(out, n, "ATD%s;", norm);
    return SIM_OK;
}

sim_status answer_command(char *out, size_t n) {
    if (out == NULL || n < 4) {
        return SIM_ERR;
    }
    sim_copy(out, n, "ATA");
    return SIM_OK;
}

sim_status hangup_command(char *out, size_t n) {
    if (out == NULL || n < 8) {
        return SIM_ERR;
    }
    sim_copy(out, n, "AT+CHUP");
    return SIM_OK;
}

sim_status dtmf_command(const char *tone, char *out, size_t n) {
    char key;
    if (tone == NULL || tone[0] == '\0' || tone[1] != '\0') {
        return SIM_DENIED;
    }
    key = tone[0];
    if (!((key >= '0' && key <= '9') || key == '*' || key == '#')) {
        return SIM_DENIED;
    }
    if (out == NULL || n < 11) {
        return SIM_ERR;
    }
    sim_fmt(out, n, "AT+VTS=\"%c\"", key);
    return SIM_OK;
}

static sim_status on_off_command(int on, const char *prefix, char *out, size_t n) {
    char cmd[32];
    if (on != 0 && on != 1) {
        return SIM_DENIED;
    }
    if (prefix == NULL || out == NULL) {
        return SIM_ERR;
    }
    sim_fmt(cmd, sizeof cmd, "%s=%d", prefix, on);
    if (strlen(cmd) >= n) {
        return SIM_ERR;
    }
    sim_copy(out, n, cmd);
    return SIM_OK;
}

sim_status mute_command(int on, char *out, size_t n) {
    return on_off_command(on, "AT+CMUT", out, n);
}

sim_status speaker_mute_command(int on, char *out, size_t n) {
    return on_off_command(on, "AT+VMUTE", out, n);
}

sim_status hold_command(int action, char *out, size_t n) {
    char cmd[16];
    if (action < 0 || action > 4) {
        return SIM_DENIED;
    }
    if (out == NULL) {
        return SIM_ERR;
    }
    sim_fmt(cmd, sizeof cmd, "AT+CHLD=%d", action);
    if (strlen(cmd) >= n) {
        return SIM_ERR;
    }
    sim_copy(out, n, cmd);
    return SIM_OK;
}

static int facility_ok(const char *facility) {
    return sim_eq(facility, "AO") || sim_eq(facility, "AI") || sim_eq(facility, "OI");
}

sim_status ccfc_command(int reason, int mode, const char *number, char *out, size_t n) {
    char norm[SIM_NUM_MAX];
    char cmd[96];
    int type;
    if (out == NULL || n == 0) {
        return SIM_ERR;
    }
    if (reason < 0 || reason > 2) {
        return SIM_DENIED;
    }
    if (mode == 0 || mode == 2) {
        sim_fmt(cmd, sizeof cmd, "AT+CCFC=%d,%d", reason, mode);
    } else if (mode == 3) {
        if (number == NULL || at_number(number, norm, sizeof norm) != SIM_OK) {
            return SIM_DENIED;
        }
        type = norm[0] == '+' ? 145 : 129;
        sim_fmt(cmd, sizeof cmd, "AT+CCFC=%d,3,\"%s\",%d", reason, norm, type);
    } else {
        return SIM_DENIED;
    }
    if (!copy_cmd(cmd, out, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status clck_command(const char *facility, int mode, const char *password, char *out, size_t n) {
    char qfac[16];
    char qpass[24];
    char cmd[64];
    if (out == NULL || n == 0) {
        return SIM_ERR;
    }
    if (!facility_ok(facility) || (mode != 0 && mode != 1 && mode != 2)) {
        return SIM_DENIED;
    }
    if (quoted_copy(facility, qfac, sizeof qfac) != 0) {
        return SIM_DENIED;
    }
    if (mode == 2) {
        sim_fmt(cmd, sizeof cmd, "AT+CLCK=%s,2", qfac);
    } else {
        if (!digits_span(password, 4, 8) || quoted_copy(password, qpass, sizeof qpass) != 0) {
            return SIM_DENIED;
        }
        sim_fmt(cmd, sizeof cmd, "AT+CLCK=%s,%d,%s", qfac, mode, qpass);
    }
    if (!copy_cmd(cmd, out, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status clir_command(int nval, char *out, size_t n) {
    char cmd[16];
    if (out == NULL || n == 0) {
        return SIM_ERR;
    }
    if (nval < 0 || nval > 2) {
        return SIM_DENIED;
    }
    sim_fmt(cmd, sizeof cmd, "AT+CLIR=%d", nval);
    if (!copy_cmd(cmd, out, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status ccwa_service_command(int on, char *out, size_t n) {
    const char *cmd;
    if (out == NULL || n == 0) {
        return SIM_ERR;
    }
    if (on == 1) {
        cmd = "AT+CCWA=1,1,1";
    } else if (on == 0) {
        cmd = "AT+CCWA=1,0,1";
    } else {
        return SIM_DENIED;
    }
    if (!copy_cmd(cmd, out, n)) {
        return SIM_ERR;
    }
    return SIM_OK;
}

int call_is_ring(const char *line) {
    if (line == NULL) {
        return 0;
    }
    if (sim_eq(line, "RING")) {
        return 1;
    }
    if (sim_has(line, "+CRING:")) {
        return 1;
    }
    return 0;
}

int call_voice(const char *line) {
    if (line == NULL) {
        return 0;
    }
    if (strncmp(line, "VOICE CALL: BEGIN", 17) == 0) {
        return 1;
    }
    if (strncmp(line, "VOICE CALL: END", 15) == 0) {
        return 2;
    }
    return 0;
}

sim_status call_clip(const char *line, char *number, size_t n) {
    const char *p;
    char field[SIM_NUM_MAX];
    if (!sim_has(line, "+CLIP:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, field, sizeof field)) {
        return SIM_ERR;
    }
    return number_normalize(field, number, n);
}

static sim_status quoted_number_line(const char *line, const char *mark, char *number, size_t n) {
    const char *p;
    char field[SIM_NUM_MAX];
    if (!sim_has(line, mark)) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, field, sizeof field)) {
        return SIM_ERR;
    }
    return number_normalize(field, number, n);
}

sim_status call_waiting_line(const char *line, char *number, size_t n) {
    return quoted_number_line(line, "+CCWA:", number, n);
}

sim_status ccfc_line(const char *line, int *status, char *number, size_t number_n) {
    const char *p;
    char a[16];
    char b[16];
    char raw[SIM_NUM_MAX];
    int st = 0;
    int cls = 0;
    if (line == NULL || status == NULL || number == NULL || number_n == 0 || !sim_has(line, "+CCFC:")) {
        return SIM_ERR;
    }
    number[0] = '\0';
    p = after_colon(line);
    if (p == NULL || !next_field(&p, a, sizeof a) || !next_field(&p, b, sizeof b)) {
        return SIM_ERR;
    }
    if (!field_int(a, &st) || !field_int(b, &cls)) {
        return SIM_ERR;
    }
    *status = st;
    if (!next_field(&p, raw, sizeof raw) || raw[0] == '\0') {
        return SIM_OK;
    }
    if (strlen(raw) >= number_n) {
        return SIM_ERR;
    }
    sim_copy(number, number_n, raw);
    return SIM_OK;
}

sim_status clck_line(const char *line, int *status) {
    const char *p;
    char a[16];
    int st = 0;
    if (line == NULL || status == NULL || !sim_has(line, "+CLCK:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, a, sizeof a) || !field_int(a, &st)) {
        return SIM_ERR;
    }
    *status = st;
    return SIM_OK;
}

sim_status clir_line(const char *line, int *nval) {
    const char *p;
    char a[16];
    char b[16];
    int n_out = 0;
    int m = 0;
    if (line == NULL || nval == NULL || !sim_has(line, "+CLIR:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, a, sizeof a) || !next_field(&p, b, sizeof b)) {
        return SIM_ERR;
    }
    if (!field_int(a, &n_out) || !field_int(b, &m)) {
        return SIM_ERR;
    }
    *nval = n_out;
    return SIM_OK;
}

sim_status ccwa_status_line(const char *line, int *status, int *class_out) {
    const char *p;
    char a[16];
    char b[16];
    int st = 0;
    int cls = 0;
    if (line == NULL || status == NULL || class_out == NULL || !sim_has(line, "+CCWA:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || *p == '"') {
        return SIM_ERR;
    }
    if (!next_field(&p, a, sizeof a) || !next_field(&p, b, sizeof b)) {
        return SIM_ERR;
    }
    if (!field_int(a, &st) || !field_int(b, &cls)) {
        return SIM_ERR;
    }
    *status = st;
    *class_out = cls;
    return SIM_OK;
}

sim_status call_list_line(const char *line, int *stat, char *number, size_t n) {
    const char *p;
    char id[16];
    char dir[16];
    char state[16];
    char mode[16];
    char mpty[16];
    char raw[SIM_NUM_MAX];
    int value = 0;
    if (stat == NULL || !sim_has(line, "+CLCC:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    if (!next_field(&p, id, sizeof id) || !next_field(&p, dir, sizeof dir) || !next_field(&p, state, sizeof state) ||
        !next_field(&p, mode, sizeof mode) || !next_field(&p, mpty, sizeof mpty)) {
        return SIM_ERR;
    }
    if (!field_int(id, &value) || !field_int(dir, &value) || !field_int(state, stat) || !field_int(mode, &value) ||
        !field_int(mpty, &value)) {
        return SIM_ERR;
    }
    if (number != NULL && n > 0) {
        number[0] = '\0';
    }
    if (!next_field(&p, raw, sizeof raw)) {
        return SIM_OK;
    }
    if (number == NULL || n == 0) {
        return SIM_OK;
    }
    if (raw[0] == '\0') {
        return SIM_OK;
    }
    return number_normalize(raw, number, n);
}

sim_status call_error_line(const char *line, char *text, size_t n) {
    const char *p;
    size_t len;
    if (text == NULL || n == 0 || !sim_has(line, "+CEER:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    len = strlen(p);
    if (len >= 2 && p[0] == '"' && p[len - 1] == '"') {
        p++;
        len -= 2;
    }
    if (len >= n) {
        len = n - 1;
    }
    memcpy(text, p, len);
    text[len] = '\0';
    return SIM_OK;
}

int call_result(const char *line, char *result, size_t n) {
    const char *name = NULL;
    if (line == NULL || result == NULL) {
        return 0;
    }
    if (sim_eq(line, "BUSY")) {
        name = "busy";
    } else if (sim_eq(line, "NO ANSWER")) {
        name = "no-answer";
    } else if (sim_eq(line, "NO CARRIER")) {
        name = "ended";
    } else if (sim_eq(line, "NO DIALTONE")) {
        name = "failed";
    }
    if (name == NULL) {
        return 0;
    }
    sim_copy(result, n, name);
    return 1;
}
