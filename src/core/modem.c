#include "sim7600/modem.h"

#include "sim7600/str.h"
#include "sim7600/text.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static const char *after_colon(const char *line) {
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

static int next_field(const char **cursor, char *out, size_t n) {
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

static int quoted_copy(const char *in, char *out, size_t n) {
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

void caps_init(modem_caps *caps) {
    if (caps == NULL) {
        return;
    }
    memset(caps, 0, sizeof *caps);
    caps->links = MODEM_LINKS_DEFAULT;
}

void caps_apply(modem_caps *caps, const char *command, int ok) {
    if (caps == NULL || command == NULL || !ok) {
        return;
    }
    if (sim_has(command, "CGPS")) {
        caps->gps = 1;
    }
    if (sim_has(command, "HTTP")) {
        caps->http = 1;
    }
    if (sim_has(command, "CFTP") || sim_has(command, "FTP")) {
        caps->ftp = 1;
    }
    if (sim_has(command, "SMTP") || sim_has(command, "POP3")) {
        caps->mail = 1;
    }
    if (sim_has(command, "QCRMCALL")) {
        caps->data = 1;
    }
    if (sim_has(command, "CIP")) {
        caps->socket = 1;
    }
}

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

static int copy_cmd(const char *cmd, char *out, size_t n) {
    if (cmd == NULL || out == NULL || n == 0 || strlen(cmd) >= n) {
        return 0;
    }
    sim_copy(out, n, cmd);
    return 1;
}

static int facility_ok(const char *facility) {
    return sim_eq(facility, "AO") || sim_eq(facility, "AI") || sim_eq(facility, "OI");
}

static int digits_span(const char *text, size_t min_n, size_t max_n) {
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

static int field_int(const char *text, int *out) {
    char *end = NULL;
    long value;
    if (text == NULL || text[0] == '\0' || out == NULL) {
        return 0;
    }
    value = strtol(text, &end, 10);
    if (end == text || *end != '\0') {
        return 0;
    }
    *out = (int)value;
    return 1;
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

sim_status pb_select_command(const char *memory, char *out, size_t n) {
    if (!sim_eq(memory, "SM") && !sim_eq(memory, "ME")) {
        return SIM_DENIED;
    }
    sim_fmt(out, n, "AT+CPBS=\"%s\"", memory);
    return SIM_OK;
}

sim_status pb_read_command(char *out, size_t n) {
    if (out == NULL || n < 14) {
        return SIM_ERR;
    }
    sim_copy(out, n, "AT+CPBR=1,250");
    return SIM_OK;
}

sim_status pb_write_command(int index, const char *number, const char *name, int *truncated, char *out, size_t n) {
    char norm[SIM_NUM_MAX];
    char shown[MODEM_NAME_MODEM + 1];
    char qn[SIM_NAME_MAX * 2];
    int type;
    if (truncated != NULL) {
        *truncated = 0;
    }
    if (at_number(number, norm, sizeof norm) != SIM_OK || name == NULL || out == NULL) {
        return SIM_DENIED;
    }
    sim_copy(shown, sizeof shown, name);
    if (strlen(name) > MODEM_NAME_MODEM) {
        shown[MODEM_NAME_MODEM] = '\0';
        if (truncated != NULL) {
            *truncated = 1;
        }
    }
    if (quoted_copy(shown, qn, sizeof qn) != 0) {
        return SIM_DENIED;
    }
    type = norm[0] == '+' ? 145 : 129;
    if (index > 0) {
        sim_fmt(out, n, "AT+CPBW=%d,\"%s\",%d,%s", index, norm, type, qn);
    } else {
        sim_fmt(out, n, "AT+CPBW=,\"%s\",%d,%s", norm, type, qn);
    }
    return SIM_OK;
}

sim_status pb_delete_command(int index, char *out, size_t n) {
    if (index <= 0 || out == NULL) {
        return SIM_ERR;
    }
    sim_fmt(out, n, "AT+CPBW=%d", index);
    return SIM_OK;
}

sim_status pb_parse(const char *line, int *index, char *number, size_t number_n, char *name, size_t name_n) {
    const char *p;
    char idx[16];
    char raw[SIM_NUM_MAX];
    char type[8];
    char who[SIM_NAME_MAX];
    char *end = NULL;
    long value;
    if (!sim_has(line, "+CPBR:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    if (!next_field(&p, idx, sizeof idx) || !next_field(&p, raw, sizeof raw) || !next_field(&p, type, sizeof type) ||
        !next_field(&p, who, sizeof who)) {
        return SIM_ERR;
    }
    value = strtol(idx, &end, 10);
    if (end == idx || *end != '\0' || value <= 0 || value > 500) {
        return SIM_ERR;
    }
    if (number_normalize(raw, number, number_n) != SIM_OK) {
        return SIM_ERR;
    }
    sim_copy(name, name_n, who);
    *index = (int)value;
    (void)type;
    return SIM_OK;
}

int notify_should(int related_focused) {
    if (related_focused) {
        return 0;
    }
    return 1;
}

const char *pcm_reg_command(int on) {
    if (on) {
        return "AT+CPCMREG=1";
    }
    return "AT+CPCMREG=0";
}

const char *pcm_frm_command(void) {
    return "AT+CPCMFRM=0";
}

int64_t pcm_uplink_deadline(int64_t started_ms, int64_t finished_ms) {
    if (finished_ms >= started_ms + 15) {
        return finished_ms;
    }
    return started_ms + 20;
}

void pcm_mix_sidetone(const void *down, const void *mic, void *out) {
    const unsigned char *d = down;
    const unsigned char *m = mic;
    unsigned char *o = out;
    int i;
    if (d == NULL || m == NULL || o == NULL) {
        return;
    }
    for (i = 0; i < 160; i++) {
        int ds = (int)d[i * 2] | ((int)d[i * 2 + 1] << 8);
        int ms = (int)m[i * 2] | ((int)m[i * 2 + 1] << 8);
        int sum;
        uint16_t bits;
        if (ds & 0x8000) {
            ds -= 65536;
        }
        if (ms & 0x8000) {
            ms -= 65536;
        }
        sum = ds + ms / 4;
        if (sum > 32767) {
            sum = 32767;
        }
        if (sum < -32768) {
            sum = -32768;
        }
        bits = (uint16_t)sum;
        o[i * 2] = (unsigned char)(bits & 0xffu);
        o[i * 2 + 1] = (unsigned char)(bits >> 8);
    }
}

int pcm_sample_peak(const void *data, size_t n) {
    const unsigned char *b = data;
    size_t i;
    int peak = 0;
    if (b == NULL || n < 2) {
        return 0;
    }
    for (i = 0; i + 1 < n; i += 2) {
        int sample = (int)b[i] | ((int)b[i + 1] << 8);
        if (sample & 0x8000) {
            sample -= 65536;
        }
        if (sample < 0) {
            sample = -sample;
        }
        if (sample > peak) {
            peak = sample;
        }
    }
    return peak;
}

int pcm_collect(uint8_t *rest, size_t *rest_len, size_t rest_cap, const void *in, size_t in_len, size_t *used,
                uint8_t *frame) {
    const uint8_t *bytes = in;
    size_t take;
    if (used != NULL) {
        *used = 0;
    }
    if (rest == NULL || rest_len == NULL || frame == NULL || rest_cap < 320 || *rest_len > rest_cap) {
        return -1;
    }
    if (in_len > 0 && bytes == NULL) {
        return -1;
    }
    if (in_len == 0) {
        if (*rest_len < 320) {
            return 0;
        }
    } else {
        take = rest_cap - *rest_len;
        if (take > in_len) {
            take = in_len;
        }
        if (take == 0) {
            if (*rest_len < 320) {
                return -1;
            }
        } else {
            memcpy(rest + *rest_len, bytes, take);
            *rest_len += take;
            if (used != NULL) {
                *used = take;
            }
            if (*rest_len < 320) {
                return 0;
            }
        }
    }
    memcpy(frame, rest, 320);
    *rest_len -= 320;
    if (*rest_len > 0) {
        memmove(rest, rest + 320, *rest_len);
    }
    return 1;
}

int pcm_level_line(char *out, size_t n, int down_bytes, int down_peak, int up_bytes, int up_peak) {
    if (out == NULL || n == 0) {
        return -1;
    }
    sim_fmt(out, n, "pcm down=%d peak=%d up=%d peak=%d", down_bytes, down_peak, up_bytes, up_peak);
    return out[0] == '\0' ? -1 : 0;
}

enum { PCM_FRAME_BYTES = 320, PCM_DESK_RING = 2560, PCM_DESK_FRAMES = 8 };

struct pcm_desktop {
    pthread_mutex_t mu;
    uint8_t cap[PCM_DESK_RING];
    size_t cap_len;
    uint8_t play[PCM_DESK_FRAMES][PCM_FRAME_BYTES];
    int play_head;
    int play_n;
};

pcm_desktop *pcm_desktop_open(void) {
    pcm_desktop *desk = calloc(1, sizeof(*desk));
    if (desk == NULL) {
        return NULL;
    }
    if (pthread_mutex_init(&desk->mu, NULL) != 0) {
        free(desk);
        return NULL;
    }
    return desk;
}

void pcm_desktop_close(pcm_desktop *desk) {
    if (desk == NULL) {
        return;
    }
    pthread_mutex_destroy(&desk->mu);
    free(desk);
}

int pcm_desktop_capture(pcm_desktop *desk, const void *data, size_t n) {
    const uint8_t *bytes = data;
    if (desk == NULL || (n > 0 && bytes == NULL)) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (n >= PCM_DESK_RING) {
        memcpy(desk->cap, bytes + (n - PCM_DESK_RING), PCM_DESK_RING);
        desk->cap_len = PCM_DESK_RING;
    } else if (n > 0) {
        if (desk->cap_len + n > PCM_DESK_RING) {
            size_t drop = desk->cap_len + n - PCM_DESK_RING;
            memmove(desk->cap, desk->cap + drop, desk->cap_len - drop);
            desk->cap_len -= drop;
        }
        memcpy(desk->cap + desk->cap_len, bytes, n);
        desk->cap_len += n;
    }
    pthread_mutex_unlock(&desk->mu);
    return 0;
}

int pcm_desktop_uplink(pcm_desktop *desk, void *out, size_t n) {
    uint8_t *dst = out;
    if (desk == NULL || dst == NULL || n < PCM_FRAME_BYTES) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (desk->cap_len < PCM_FRAME_BYTES) {
        pthread_mutex_unlock(&desk->mu);
        return 0;
    }
    memcpy(dst, desk->cap, PCM_FRAME_BYTES);
    desk->cap_len -= PCM_FRAME_BYTES;
    if (desk->cap_len > 0) {
        memmove(desk->cap, desk->cap + PCM_FRAME_BYTES, desk->cap_len);
    }
    pthread_mutex_unlock(&desk->mu);
    return PCM_FRAME_BYTES;
}

int pcm_desktop_play(pcm_desktop *desk, const void *frame, size_t n) {
    const uint8_t *src = frame;
    int slot;
    if (desk == NULL || src == NULL || n != PCM_FRAME_BYTES) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (desk->play_n == PCM_DESK_FRAMES) {
        desk->play_head = (desk->play_head + 1) % PCM_DESK_FRAMES;
        desk->play_n--;
    }
    slot = (desk->play_head + desk->play_n) % PCM_DESK_FRAMES;
    memcpy(desk->play[slot], src, PCM_FRAME_BYTES);
    desk->play_n++;
    pthread_mutex_unlock(&desk->mu);
    return PCM_FRAME_BYTES;
}

int pcm_desktop_speaker(pcm_desktop *desk, void *out, size_t n) {
    uint8_t *dst = out;
    if (desk == NULL || dst == NULL || n < PCM_FRAME_BYTES) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (desk->play_n == 0) {
        pthread_mutex_unlock(&desk->mu);
        return 0;
    }
    memcpy(dst, desk->play[desk->play_head], PCM_FRAME_BYTES);
    desk->play_head = (desk->play_head + 1) % PCM_DESK_FRAMES;
    desk->play_n--;
    pthread_mutex_unlock(&desk->mu);
    return PCM_FRAME_BYTES;
}

sim_status audio_plan(int use_pi, int have_pcm, int volume, cmd_list *out, char *note, size_t note_n) {
    char level[32];
    if (out == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (note != NULL && note_n > 0) {
        note[0] = '\0';
    }
    if (volume < 0 || volume > 5) {
        return SIM_DENIED;
    }
    if (use_pi && !have_pcm) {
        if (note != NULL) {
            sim_copy(note, note_n, "PCM node is missing; leaving the headset jack");
        }
        use_pi = 0;
    }
    if (!use_pi && cmd_add(out, "AT+CSDVC=1") != SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(level, sizeof level, "AT+CLVL=%d", volume);
    return cmd_add(out, level);
}

sim_status data_up_plan(const app_config *cfg, int internal, cmd_list *out) {
    char qapn[160];
    char quser[160];
    char qpass[160];
    char line[SIM_CMD_LEN];
    if (cfg == NULL || out == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (quoted_copy(cfg->apn, qapn, sizeof qapn) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(line, sizeof line, "AT+CGDCONT=1,\"IPV4V6\",%s", qapn);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    if (cfg->apn_auth != 0) {
        if (quoted_copy(cfg->apn_user, quser, sizeof quser) != 0 || quoted_copy(cfg->apn_password, qpass, sizeof qpass) != 0) {
            return SIM_DENIED;
        }
        sim_fmt(line, sizeof line, "AT+CGAUTH=1,%d,%s,%s", cfg->apn_auth, quser, qpass);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    if (internal == 2) {
        if (cmd_add(out, "AT+CGACT=1,1") != SIM_OK) {
            return SIM_ERR;
        }
        return cmd_add(out, "AT+CGPADDR=1");
    }
    if (internal) {
        if (cmd_add(out, "AT+NETOPEN") != SIM_OK) {
            return SIM_ERR;
        }
        return cmd_add(out, "AT+CGPADDR=1");
    }
    return cmd_add(out, "AT$QCRMCALL=1,1");
}

sim_status data_down_plan(int internal, cmd_list *out) {
    if (out == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (internal == 2) {
        return cmd_add(out, "AT+CGACT=0,1");
    }
    if (internal) {
        return cmd_add(out, "AT+NETCLOSE");
    }
    return cmd_add(out, "AT$QCRMCALL=0,1");
}

static int push_arg(host_argv *argv, const char *text) {
    if (argv->argc >= 16 || text == NULL) {
        return -1;
    }
    sim_copy(argv->arg[argv->argc], sizeof argv->arg[argv->argc], text);
    argv->argc++;
    return 0;
}

sim_status data_host_plan(const char *iface, int route, host_plan *out) {
    char metric[16];
    if (iface == NULL || iface[0] == '\0' || out == NULL) {
        return SIM_ERR;
    }
    if (route < 0 || route > 2) {
        return SIM_DENIED;
    }
    memset(out, 0, sizeof *out);
    out->metric = route == 1 ? 50 : 700;
    out->never_default = route == 2;
    if (push_arg(&out->step[0], "nmcli") || push_arg(&out->step[0], "connection") || push_arg(&out->step[0], "delete") ||
        push_arg(&out->step[0], "sim7600-lte")) {
        return SIM_ERR;
    }
    if (push_arg(&out->step[1], "nmcli") || push_arg(&out->step[1], "connection") || push_arg(&out->step[1], "add") ||
        push_arg(&out->step[1], "type") || push_arg(&out->step[1], "ethernet") || push_arg(&out->step[1], "ifname") ||
        push_arg(&out->step[1], iface) || push_arg(&out->step[1], "con-name") || push_arg(&out->step[1], "sim7600-lte") ||
        push_arg(&out->step[1], "ipv4.method") || push_arg(&out->step[1], "auto") || push_arg(&out->step[1], "ipv6.method") ||
        push_arg(&out->step[1], "auto")) {
        return SIM_ERR;
    }
    sim_fmt(metric, sizeof metric, "%d", out->metric);
    if (out->never_default) {
        if (push_arg(&out->step[2], "nmcli") || push_arg(&out->step[2], "connection") || push_arg(&out->step[2], "modify") ||
            push_arg(&out->step[2], "sim7600-lte") || push_arg(&out->step[2], "ipv4.never-default") ||
            push_arg(&out->step[2], "yes") || push_arg(&out->step[2], "ipv6.never-default") || push_arg(&out->step[2], "yes")) {
            return SIM_ERR;
        }
    } else if (push_arg(&out->step[2], "nmcli") || push_arg(&out->step[2], "connection") || push_arg(&out->step[2], "modify") ||
               push_arg(&out->step[2], "sim7600-lte") || push_arg(&out->step[2], "ipv4.route-metric") ||
               push_arg(&out->step[2], metric) || push_arg(&out->step[2], "ipv6.route-metric") ||
               push_arg(&out->step[2], metric)) {
        return SIM_ERR;
    }
    if (push_arg(&out->step[3], "nmcli") || push_arg(&out->step[3], "connection") || push_arg(&out->step[3], "up") ||
        push_arg(&out->step[3], "sim7600-lte")) {
        return SIM_ERR;
    }
    out->n = 4;
    return SIM_OK;
}

sim_status data_dhcp_plan(const char *iface, int which, host_argv *out) {
    if (iface == NULL || iface[0] == '\0' || out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    if (which == 0) {
        if (push_arg(out, "dhcpcd") || push_arg(out, iface)) {
            return SIM_ERR;
        }
        return SIM_OK;
    }
    if (which == 1) {
        if (push_arg(out, "udhcpc") || push_arg(out, "-i") || push_arg(out, iface) || push_arg(out, "-q")) {
            return SIM_ERR;
        }
        return SIM_OK;
    }
    return SIM_DENIED;
}

int data_registered(int stat) {
    if (stat == 1 || stat == 5) {
        return 1;
    }
    return 0;
}

const char *data_ipv6_note(void) {
    return "IPv6 was not configured";
}

sim_status gps_power_command(int on, char *out, size_t n) {
    if (out == NULL) {
        return SIM_ERR;
    }
    if (on) {
        sim_copy(out, n, "AT+CGPS=1");
        return SIM_OK;
    }
    sim_copy(out, n, "AT+CGPS=0");
    return SIM_OK;
}

sim_status gps_query_command(char *out, size_t n) {
    if (out == NULL) {
        return SIM_ERR;
    }
    sim_copy(out, n, "AT+CGPSINFO");
    return SIM_OK;
}

static double nmea_degrees(const char *field, int deg_digits) {
    double value;
    double deg;
    double minutes;
    if (field == NULL || field[0] == '\0' || deg_digits < 2) {
        return 0;
    }
    value = strtod(field, NULL);
    deg = (double)((int)(value / 100.0));
    minutes = value - deg * 100.0;
    (void)deg_digits;
    return deg + minutes / 60.0;
}

static void apply_hemi(double *value, const char *hemi, char neg) {
    if (value == NULL || hemi == NULL) {
        return;
    }
    if (hemi[0] == neg) {
        *value = -*value;
    }
}

sim_status gps_parse_info(const char *line, gps_fix *out) {
    const char *p;
    char lat[32];
    char ns[8];
    char lon[32];
    char ew[8];
    char date[16];
    char tim[24];
    char alt[24];
    char speed[24];
    char course[24];
    if (out == NULL || !sim_has(line, "+CGPSINFO:")) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    next_field(&p, lat, sizeof lat);
    next_field(&p, ns, sizeof ns);
    next_field(&p, lon, sizeof lon);
    next_field(&p, ew, sizeof ew);
    next_field(&p, date, sizeof date);
    next_field(&p, tim, sizeof tim);
    next_field(&p, alt, sizeof alt);
    next_field(&p, speed, sizeof speed);
    next_field(&p, course, sizeof course);
    if (lat[0] == '\0' || lon[0] == '\0') {
        return SIM_OK;
    }
    out->valid = 1;
    out->fix = 1;
    out->lat = nmea_degrees(lat, 2);
    out->lon = nmea_degrees(lon, 3);
    apply_hemi(&out->lat, ns, 'S');
    apply_hemi(&out->lon, ew, 'W');
    out->alt = strtod(alt, NULL);
    out->speed = strtod(speed, NULL);
    out->course = strtod(course, NULL);
    sim_fmt(out->utc, sizeof out->utc, "%s %s", date, tim);
    return SIM_OK;
}

static int nmea_checksum(const char *sentence) {
    const char *star;
    const char *p;
    unsigned got = 0;
    unsigned calc = 0;
    char *end = NULL;
    if (sentence == NULL || sentence[0] != '$') {
        return 0;
    }
    star = strchr(sentence, '*');
    if (star == NULL || star[1] == '\0') {
        return 0;
    }
    for (p = sentence + 1; p < star; p++) {
        calc ^= (unsigned char)*p;
    }
    got = (unsigned)strtoul(star + 1, &end, 16);
    if (end == star + 1) {
        return 0;
    }
    return calc == got;
}

sim_status nmea_parse(const char *sentence, gps_fix *out) {
    char body[128];
    char lat[32];
    char ns[8];
    char lon[32];
    char ew[8];
    char fix[8];
    char sats[8];
    char alt[24];
    char speed[24];
    char course[24];
    char tim[24];
    char date[16];
    const char *p;
    int gga;
    if (out == NULL || sentence == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    if (!nmea_checksum(sentence)) {
        return SIM_ERR;
    }
    gga = sim_has(sentence, "GGA,");
    if (!gga && !sim_has(sentence, "RMC,")) {
        return SIM_UNSUPPORTED;
    }
    sim_copy(body, sizeof body, sentence + 1);
    p = strchr(body, '*');
    if (p != NULL) {
        body[p - body] = '\0';
    }
    p = body;
    next_field(&p, tim, sizeof tim);
    if (gga) {
        next_field(&p, tim, sizeof tim);
        next_field(&p, lat, sizeof lat);
        next_field(&p, ns, sizeof ns);
        next_field(&p, lon, sizeof lon);
        next_field(&p, ew, sizeof ew);
        next_field(&p, fix, sizeof fix);
        next_field(&p, sats, sizeof sats);
        next_field(&p, alt, sizeof alt);
        next_field(&p, alt, sizeof alt);
        out->fix = (int)strtol(fix, NULL, 10);
        out->sats = (int)strtol(sats, NULL, 10);
        out->alt = strtod(alt, NULL);
        out->valid = out->fix > 0;
    } else {
        char status[8];
        next_field(&p, tim, sizeof tim);
        next_field(&p, status, sizeof status);
        next_field(&p, lat, sizeof lat);
        next_field(&p, ns, sizeof ns);
        next_field(&p, lon, sizeof lon);
        next_field(&p, ew, sizeof ew);
        next_field(&p, speed, sizeof speed);
        next_field(&p, course, sizeof course);
        next_field(&p, date, sizeof date);
        out->valid = status[0] == 'A';
        out->fix = out->valid;
        out->speed = strtod(speed, NULL);
        out->course = strtod(course, NULL);
        sim_fmt(out->utc, sizeof out->utc, "%s %s", date, tim);
    }
    if (lat[0] == '\0') {
        out->valid = 0;
        return SIM_OK;
    }
    out->lat = nmea_degrees(lat, 2);
    out->lon = nmea_degrees(lon, 3);
    apply_hemi(&out->lat, ns, 'S');
    apply_hemi(&out->lon, ew, 'W');
    if (gga) {
        sim_copy(out->utc, sizeof out->utc, tim);
    }
    return SIM_OK;
}

sim_status ussd_command(const char *text, char *out, size_t n) {
    char cleaned[64];
    char q[96];
    if (ussd_text(text, cleaned, sizeof cleaned) != SIM_OK) {
        return SIM_DENIED;
    }
    if (quoted_copy(cleaned, q, sizeof q) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(out, n, "AT+CUSD=1,%s,15", q);
    return SIM_OK;
}

sim_status ussd_cancel_command(char *out, size_t n) {
    if (out == NULL) {
        return SIM_ERR;
    }
    sim_copy(out, n, "AT+CUSD=2");
    return SIM_OK;
}

sim_status ussd_parse(const char *line, char *text, size_t n, int *status) {
    const char *p;
    char st[8];
    char payload[512];
    char dcs[8];
    char *end = NULL;
    long code;
    long alphabet;
    if (text == NULL || n == 0 || !sim_has(line, "+CUSD:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, st, sizeof st)) {
        return SIM_ERR;
    }
    code = strtol(st, &end, 10);
    if (end == st || *end != '\0') {
        return SIM_ERR;
    }
    if (status != NULL) {
        *status = (int)code;
    }
    if (!next_field(&p, payload, sizeof payload)) {
        text[0] = '\0';
        return SIM_OK;
    }
    alphabet = 15;
    if (next_field(&p, dcs, sizeof dcs)) {
        alphabet = strtol(dcs, NULL, 10);
    }
    if (alphabet == 72 || alphabet == 8) {
        uint8_t raw[256];
        size_t got = 0;
        if (hex_decode(payload, raw, sizeof raw, &got) != SIM_OK) {
            return SIM_DENIED;
        }
        return utf8_from_utf16be(raw, got, text, n);
    }
    sim_copy(text, n, payload);
    return SIM_OK;
}

static const char *http_verbs[] = {
    "HTTPINIT", "HTTPPARA", "HTTPDATA", "HTTPACTION", "HTTPREAD", "HTTPHEAD", "HTTPTERM", "CSSLCFG", "SHSSL", NULL
};

int http_allowed(const char *command) {
    char verb[32];
    size_t i;
    size_t o = 0;
    const char *p;
    if (command == NULL) {
        return 0;
    }
    if (strchr(command, '\r') != NULL || strchr(command, '\n') != NULL) {
        return 0;
    }
    p = command;
    if (sim_has(p, "AT+")) {
        p += 3;
    } else if (p[0] == '+') {
        p++;
    }
    while (p[o] != '\0' && p[o] != '=' && p[o] != '?' && o + 1 < sizeof verb) {
        if (p[o] < 'A' || p[o] > 'Z') {
            return 0;
        }
        verb[o] = p[o];
        o++;
    }
    verb[o] = '\0';
    if (o == 0) {
        return 0;
    }
    for (i = 0; http_verbs[i] != NULL; i++) {
        if (sim_eq(verb, http_verbs[i])) {
            return 1;
        }
    }
    return 0;
}

sim_status http_form(const char *method, const char *url, const char *headers, const char *body, cmd_list *out) {
    char q[SIM_CMD_LEN];
    char line[SIM_CMD_LEN];
    int action = 0;
    if (out == NULL || url == NULL || url[0] == '\0') {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (sim_eq(method, "GET")) {
        action = 0;
    } else if (sim_eq(method, "POST")) {
        action = 1;
    } else if (sim_eq(method, "HEAD")) {
        action = 2;
    } else {
        return SIM_DENIED;
    }
    if (cmd_add(out, "AT+HTTPINIT") != SIM_OK) {
        return SIM_ERR;
    }
    if (quoted_copy(url, q, sizeof q) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(line, sizeof line, "AT+HTTPPARA=\"URL\",%s", q);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    if (headers != NULL && headers[0] != '\0') {
        if (quoted_copy(headers, q, sizeof q) != 0) {
            return SIM_DENIED;
        }
        sim_fmt(line, sizeof line, "AT+HTTPPARA=\"USERDATA\",%s", q);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    if (action == 1) {
        size_t len = body == NULL ? 0 : strlen(body);
        if (len >= sizeof out->payload) {
            return SIM_TRUNCATED;
        }
        if (cmd_add(out, "AT+HTTPPARA=\"CONTENT\",\"text/plain\"") != SIM_OK) {
            return SIM_ERR;
        }
        sim_fmt(line, sizeof line, "AT+HTTPDATA=%d,10000", (int)len);
        out->prompt = out->n;
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
        if (body != NULL) {
            memcpy(out->payload, body, len);
        }
        out->payload_len = (int)len;
    }
    sim_fmt(line, sizeof line, "AT+HTTPACTION=%d", action);
    if (cmd_add(out, line) != SIM_OK || cmd_add(out, "AT+HTTPREAD") != SIM_OK || cmd_add(out, "AT+HTTPTERM") != SIM_OK) {
        return SIM_ERR;
    }
    return SIM_OK;
}

static int split_proxy(const char *proxy, char *host, size_t host_n, char *port, size_t port_n) {
    const char *colon;
    const char *p;
    size_t hlen;
    unsigned value = 0;
    if (proxy == NULL || proxy[0] == '\0') {
        return 0;
    }
    colon = strchr(proxy, ':');
    if (colon == NULL || colon == proxy || colon[1] == '\0' || strchr(colon + 1, ':') != NULL) {
        return -1;
    }
    hlen = (size_t)(colon - proxy);
    if (hlen >= host_n) {
        return -1;
    }
    memcpy(host, proxy, hlen);
    host[hlen] = '\0';
    for (p = host; *p != '\0'; p++) {
        if ((unsigned char)*p <= ' ' || *p == '"' || *p == '\\' || *p == ',') {
            return -1;
        }
    }
    p = colon + 1;
    if (strlen(p) >= port_n) {
        return -1;
    }
    while (*p != '\0') {
        if (*p < '0' || *p > '9') {
            return -1;
        }
        value = value * 10u + (unsigned)(*p - '0');
        if (value > 65535u) {
            return -1;
        }
        p++;
    }
    if (value < 1u) {
        return -1;
    }
    memcpy(port, colon + 1, strlen(colon + 1) + 1);
    return 1;
}

sim_status http_form_body(const char *method, const char *url, const char *content_type, const void *body, int body_len,
                          const char *proxy, cmd_list *out) {
    char q[SIM_CMD_LEN];
    char line[SIM_CMD_LEN];
    char host[128];
    char port[16];
    int action = 0;
    int prox;
    if (out == NULL || url == NULL || url[0] == '\0' || body == NULL || body_len < 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (sim_eq(method, "GET")) {
        action = 0;
    } else if (sim_eq(method, "POST")) {
        action = 1;
    } else if (sim_eq(method, "HEAD")) {
        action = 2;
    } else {
        return SIM_DENIED;
    }
    if (cmd_add(out, "AT+HTTPINIT") != SIM_OK) {
        return SIM_ERR;
    }
    if (quoted_copy(url, q, sizeof q) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(line, sizeof line, "AT+HTTPPARA=\"URL\",%s", q);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    prox = split_proxy(proxy, host, sizeof host, port, sizeof port);
    if (prox < 0) {
        return SIM_DENIED;
    }
    if (action == 1) {
        if (content_type == NULL || content_type[0] == '\0') {
            return SIM_ERR;
        }
        if (quoted_copy(content_type, q, sizeof q) != 0) {
            return SIM_DENIED;
        }
        sim_fmt(line, sizeof line, "AT+HTTPPARA=\"CONTENT\",%s", q);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
        if (prox == 1) {
            if (quoted_copy(host, q, sizeof q) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+HTTPPARA=\"PROIP\",%s", q);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
            if (quoted_copy(port, q, sizeof q) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+HTTPPARA=\"PROPORT\",%s", q);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
        }
        sim_fmt(line, sizeof line, "AT+HTTPDATA=%d,10000", body_len);
        out->prompt = out->n;
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    sim_fmt(line, sizeof line, "AT+HTTPACTION=%d", action);
    if (cmd_add(out, line) != SIM_OK || cmd_add(out, "AT+HTTPREAD") != SIM_OK || cmd_add(out, "AT+HTTPTERM") != SIM_OK) {
        return SIM_ERR;
    }
    return SIM_OK;
}

int cmgs_tpdu_len(const char *hex) {
    size_t n;
    if (hex == NULL) {
        return -1;
    }
    n = strlen(hex);
    if (n < 4 || (n % 2) != 0) {
        return -1;
    }
    return (int)(n / 2) - 1;
}

const char *ftp_active_note(void) {
    return "Active mode asks the server to connect back to the modem. Carrier NAT often blocks that.";
}

sim_status ftp_plan(const app_config *cfg, int action, int active, int resume, const char *remote, cmd_list *out) {
    char host[160];
    char user[160];
    char pass[160];
    char path[SIM_CMD_LEN];
    char line[SIM_CMD_LEN];
    if (cfg == NULL || out == NULL || cfg->ftp_host[0] == '\0') {
        return SIM_ERR;
    }
    if (action < FTP_LIST || action > FTP_PUT) {
        return SIM_DENIED;
    }
    cmd_list_init(out);
    if (quoted_copy(cfg->ftp_host, host, sizeof host) != 0 || quoted_copy(cfg->ftp_user, user, sizeof user) != 0 ||
        quoted_copy(cfg->ftp_password, pass, sizeof pass) != 0) {
        return SIM_DENIED;
    }
    if (cmd_add(out, "AT+CFTPSSTART") != SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(line, sizeof line, "AT+CFTPSLOGIN=%s,%d,%s,%s,%d", host, cfg->ftp_port, user, pass, active ? 1 : 0);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    if (action == FTP_LIST) {
        if (cmd_add(out, "AT+CFTPSLIST") != SIM_OK) {
            return SIM_ERR;
        }
    } else {
        if (remote == NULL || remote[0] == '\0' || quoted_copy(remote, path, sizeof path) != 0) {
            return SIM_DENIED;
        }
        if (action == FTP_GET) {
            sim_fmt(line, sizeof line, "AT+CFTPSGETFILE=%s,%d", path, resume ? 1 : 0);
        } else {
            sim_fmt(line, sizeof line, "AT+CFTPSPUTFILE=%s,%d", path, resume ? 1 : 0);
        }
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    if (cmd_add(out, "AT+CFTPSLOGOUT") != SIM_OK || cmd_add(out, "AT+CFTPSSTOP") != SIM_OK) {
        return SIM_ERR;
    }
    return SIM_OK;
}

static sim_status mail_login(const app_config *cfg, cmd_list *out) {
    char host[160];
    char user[160];
    char pass[160];
    char from[160];
    char line[SIM_CMD_LEN];
    if (cfg->mail_smtp[0] == '\0') {
        return SIM_ERR;
    }
    if (quoted_copy(cfg->mail_smtp, host, sizeof host) != 0 || quoted_copy(cfg->mail_user, user, sizeof user) != 0 ||
        quoted_copy(cfg->mail_password, pass, sizeof pass) != 0 || quoted_copy(cfg->mail_from, from, sizeof from) != 0) {
        return SIM_DENIED;
    }
    if (cmd_add(out, cfg->mail_ssl == 0 ? "AT+EMAILSSL=0" : (cfg->mail_ssl == 2 ? "AT+EMAILSSL=2" : "AT+EMAILSSL=1")) !=
        SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(line, sizeof line, "AT+SMTPSRV=%s,%d", host, cfg->mail_smtp_port);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(line, sizeof line, "AT+SMTPAUTH=1,%s,%s", user, pass);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(line, sizeof line, "AT+SMTPFROM=%s,%s", from, from);
    return cmd_add(out, line);
}

sim_status mail_send_plan(const app_config *cfg, const char *to, const char *subject, const char *body,
                          const char *attach, cmd_list *out) {
    char qto[160];
    char qsub[160];
    char line[SIM_CMD_LEN];
    size_t len;
    sim_status st;
    if (cfg == NULL || out == NULL || to == NULL || to[0] == '\0' || body == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    st = mail_login(cfg, out);
    if (st != SIM_OK) {
        return st;
    }
    if (quoted_copy(to, qto, sizeof qto) != 0 || quoted_copy(subject == NULL ? "" : subject, qsub, sizeof qsub) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(line, sizeof line, "AT+SMTPRCPT=0,0,%s,%s", qto, qto);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(line, sizeof line, "AT+SMTPSUB=%s", qsub);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    len = strlen(body);
    if (len >= sizeof out->payload) {
        return SIM_TRUNCATED;
    }
    sim_fmt(line, sizeof line, "AT+SMTPBODY=%d", (int)len);
    out->prompt = out->n;
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    memcpy(out->payload, body, len);
    out->payload_len = (int)len;
    if (attach != NULL && attach[0] != '\0') {
        char qf[160];
        if (quoted_copy(attach, qf, sizeof qf) != 0) {
            return SIM_DENIED;
        }
        sim_fmt(line, sizeof line, "AT+SMTPFILE=1,%s,1", qf);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    return cmd_add(out, "AT+SMTPSEND");
}

static sim_status pop_login(const app_config *cfg, cmd_list *out) {
    char host[160];
    char user[160];
    char pass[160];
    char line[SIM_CMD_LEN];
    if (cfg == NULL || cfg->mail_pop[0] == '\0') {
        return SIM_ERR;
    }
    if (quoted_copy(cfg->mail_pop, host, sizeof host) != 0 || quoted_copy(cfg->mail_user, user, sizeof user) != 0 ||
        quoted_copy(cfg->mail_password, pass, sizeof pass) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(line, sizeof line, "AT+POP3SRV=%s,%s,%s,%d", host, user, pass, cfg->mail_pop_port);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    return cmd_add(out, "AT+POP3IN");
}

sim_status mail_list_plan(const app_config *cfg, cmd_list *out) {
    sim_status st;
    if (out == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    st = pop_login(cfg, out);
    if (st != SIM_OK) {
        return st;
    }
    if (cmd_add(out, "AT+POP3LIST") != SIM_OK) {
        return SIM_ERR;
    }
    return cmd_add(out, "AT+POP3OUT");
}

sim_status mail_read_plan(const app_config *cfg, int index, cmd_list *out) {
    char line[SIM_CMD_LEN];
    sim_status st;
    if (out == NULL || index <= 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    st = pop_login(cfg, out);
    if (st != SIM_OK) {
        return st;
    }
    sim_fmt(line, sizeof line, "AT+POP3CMD=4,%d", index);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    return cmd_add(out, "AT+POP3OUT");
}

sim_status mail_delete_plan(const app_config *cfg, int index, cmd_list *out) {
    char line[SIM_CMD_LEN];
    sim_status st;
    if (out == NULL || index <= 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    st = pop_login(cfg, out);
    if (st != SIM_OK) {
        return st;
    }
    sim_fmt(line, sizeof line, "AT+POP3DEL=%d", index);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    return cmd_add(out, "AT+POP3OUT");
}

const char *sock_cgnat_note(void) {
    return "This listens on the modem address. Carrier NAT often blocks inbound connections.";
}

sim_status sock_open_plan(const sock_request *req, cmd_list *out) {
    char host[160];
    char line[SIM_CMD_LEN];
    const char *proto;
    if (req == NULL || out == NULL) {
        return SIM_ERR;
    }
    if (req->link < 0 || req->link >= MODEM_LINKS_DEFAULT) {
        return SIM_DENIED;
    }
    cmd_list_init(out);
    if (req->tls) {
        sim_fmt(line, sizeof line, "AT+CSSLCFG=\"authmode\",%d,%d", req->link, req->verify ? 2 : 0);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
        if (req->ca[0] != '\0') {
            if (quoted_copy(req->ca, host, sizeof host) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+CSSLCFG=\"cacert\",%d,%s", req->link, host);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
        }
        if (req->cert[0] != '\0') {
            if (quoted_copy(req->cert, host, sizeof host) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+CSSLCFG=\"clientcert\",%d,%s", req->link, host);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
        }
    }
    if (req->transparent) {
        if (cmd_add(out, "AT+CIPMODE=1") != SIM_OK) {
            return SIM_ERR;
        }
    } else if (cmd_add(out, "AT+CIPMODE=0") != SIM_OK) {
        return SIM_ERR;
    }
    if (req->listen) {
        sim_fmt(line, sizeof line, "AT+CIPSERVER=1,%d", req->port);
        return cmd_add(out, line);
    }
    if (req->host[0] == '\0' || req->port <= 0 || req->port > 65535) {
        return SIM_DENIED;
    }
    if (quoted_copy(req->host, host, sizeof host) != 0) {
        return SIM_DENIED;
    }
    proto = req->udp ? "UDP" : "TCP";
    if (req->tls) {
        sim_fmt(line, sizeof line, "AT+CCHOPEN=%d,%s,%d,2", req->link, host, req->port);
    } else {
        sim_fmt(line, sizeof line, "AT+CIPOPEN=%d,\"%s\",%s,%d", req->link, proto, host, req->port);
    }
    return cmd_add(out, line);
}

sim_status sock_send_plan(int link, int nbytes, cmd_list *out) {
    char line[SIM_CMD_LEN];
    if (out == NULL || link < 0 || nbytes <= 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    sim_fmt(line, sizeof line, "AT+CIPSEND=%d,%d", link, nbytes);
    out->prompt = 0;
    return cmd_add(out, line);
}

sim_status sock_close_plan(int link, cmd_list *out) {
    char line[SIM_CMD_LEN];
    if (out == NULL || link < 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    sim_fmt(line, sizeof line, "AT+CIPCLOSE=%d", link);
    return cmd_add(out, line);
}

sim_status parse_csq(const char *line, int *rssi) {
    const char *p;
    char field[16];
    char *end = NULL;
    long value;
    if (!sim_has(line, "+CSQ:") || rssi == NULL) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, field, sizeof field)) {
        return SIM_ERR;
    }
    value = strtol(field, &end, 10);
    if (end == field || *end != '\0' || value < 0 || value > 99) {
        return SIM_ERR;
    }
    *rssi = (int)value;
    return SIM_OK;
}

sim_status parse_cops(const char *line, char *name, size_t n) {
    const char *p;
    char mode[8];
    char format[8];
    char op[64];
    if (!sim_has(line, "+COPS:") || name == NULL) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    next_field(&p, mode, sizeof mode);
    next_field(&p, format, sizeof format);
    if (!next_field(&p, op, sizeof op)) {
        name[0] = '\0';
        return SIM_OK;
    }
    sim_copy(name, n, op);
    return SIM_OK;
}

sim_status parse_reg(const char *line, int *stat) {
    const char *p;
    char fields[4][16];
    int nfields = 0;
    char *end = NULL;
    long value;
    int i;
    if (stat == NULL || line == NULL) {
        return SIM_ERR;
    }
    if (!sim_has(line, "+CEREG:") && !sim_has(line, "+CREG:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    while (nfields < 4 && next_field(&p, fields[nfields], sizeof fields[nfields])) {
        if (fields[nfields][0] != '\0') {
            nfields++;
        }
    }
    if (nfields == 0) {
        return SIM_ERR;
    }
    i = nfields == 1 ? 0 : 1;
    value = strtol(fields[i], &end, 10);
    if (end == fields[i] || *end != '\0' || value < 0 || value > 11) {
        return SIM_ERR;
    }
    *stat = (int)value;
    return SIM_OK;
}

sim_status parse_cnum(const char *line, char *number, size_t n) {
    const char *p;
    char alpha[32];
    char raw[SIM_NUM_MAX];
    if (!sim_has(line, "+CNUM:") || number == NULL) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, alpha, sizeof alpha) || !next_field(&p, raw, sizeof raw)) {
        return SIM_ERR;
    }
    if (raw[0] == '\0') {
        number[0] = '\0';
        return SIM_OK;
    }
    return number_normalize(raw, number, n);
}

sim_status parse_cgpaddr(const char *line, char *ip, size_t n) {
    const char *p;
    char cid[8];
    char addr[64];
    if (!sim_has(line, "+CGPADDR:") && !sim_has(line, "+IPADDR:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || ip == NULL) {
        return SIM_ERR;
    }
    if (sim_has(line, "+CGPADDR:")) {
        if (!next_field(&p, cid, sizeof cid)) {
            return SIM_ERR;
        }
    }
    if (!next_field(&p, addr, sizeof addr)) {
        ip[0] = '\0';
        return SIM_OK;
    }
    sim_copy(ip, n, addr);
    return SIM_OK;
}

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

static int name_is(const char *name, const char *lower) {
    char buf[64];
    if (name == NULL || name[0] == '\0' || lower == NULL) {
        return 0;
    }
    sim_copy(buf, sizeof buf, name);
    sim_lower(buf);
    return sim_eq(buf, lower);
}

static int imsi_has(const char *imsi, const char *prefix) {
    size_t i;
    if (imsi == NULL || prefix == NULL) {
        return 0;
    }
    for (i = 0; prefix[i] != '\0'; i++) {
        if (imsi[i] != prefix[i]) {
            return 0;
        }
    }
    return 1;
}

sim_status carrier_lookup(const char *name, const char *imsi, char *apn, size_t apn_n, char *mmsc, size_t mmsc_n,
                          char *proxy, size_t proxy_n) {
    const char *use_apn = "";
    const char *use_mmsc = "";
    const char *use_proxy = "";
    if (apn == NULL || mmsc == NULL || proxy == NULL || apn_n == 0 || mmsc_n == 0 || proxy_n == 0) {
        return SIM_ERR;
    }
    if (name_is(name, "fizz")) {
        use_apn = "mobile.bm";
        use_mmsc = "http://mms.mobile.bm";
        use_proxy = "mmsproxy.mobile.bm:80";
    } else if (name_is(name, "videotron") || imsi_has(imsi, "302500") || imsi_has(imsi, "302510") ||
               imsi_has(imsi, "302520")) {
        use_apn = "media.ng";
        use_mmsc = "http://media.videotron.com";
    } else if (name_is(name, "freedom") || imsi_has(imsi, "302490")) {
        use_apn = "internet.freedommobile.ca";
        use_mmsc = "http://mms.freedommobile.ca";
        use_proxy = "74.115.197.70:8080";
    } else if (name_is(name, "rogers") || imsi_has(imsi, "302720")) {
        use_apn = "ltemobile.apn";
        use_mmsc = "http://mms.gprs.rogers.com";
        use_proxy = "mmsproxy.rogers.com:80";
    } else if (name_is(name, "fido") || imsi_has(imsi, "302370")) {
        use_apn = "LTEMOBILE.APN";
        use_mmsc = "http://mms.gprs.rogers.com";
        use_proxy = "mmsproxy.rogers.com:80";
    } else if (name_is(name, "telus") || imsi_has(imsi, "302220")) {
        use_apn = "sp.telus.com";
        use_mmsc = "http://aliasredirect.net/proxy/mmsc";
        use_proxy = "mmscproxy.mobility.ca:8799";
    } else if (name_is(name, "koodo")) {
        use_apn = "sp.koodo.com";
        use_mmsc = "http://aliasredirect.net/proxy/koodo/mmsc";
        use_proxy = "mmscproxy.mobility.ca:8799";
    } else if (name_is(name, "bell") || name_is(name, "bell mobility") || imsi_has(imsi, "302610") ||
               imsi_has(imsi, "302630") || imsi_has(imsi, "302640")) {
        use_apn = "pda.bell.ca";
        use_mmsc = "http://mms.bell.ca/mms/wapenc";
        use_proxy = "web.wireless.bell.ca:80";
    }
    sim_copy(apn, apn_n, use_apn);
    sim_copy(mmsc, mmsc_n, use_mmsc);
    sim_copy(proxy, proxy_n, use_proxy);
    return SIM_OK;
}
