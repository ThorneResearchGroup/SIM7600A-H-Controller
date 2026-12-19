#define _XOPEN_SOURCE 700

#include "session_internal.h"

#include "sim7600/alloc.h"
#include "sim7600/at.h"
#include "sim7600/log.h"
#include "sim7600/mm.h"
#include "sim7600/mms.h"
#include "sim7600/pdu.h"
#include "sim7600/ports.h"
#include "sim7600/sms.h"
#include "sim7600/str.h"
#include "sim7600/text.h"
#include "sim7600/wav.h"

#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void data_note_addr(const char *ip);

static session *hold_session;
static const char *k_pause =
    "Transparent mode seizes the AT port. Send +++ to leave it. "
    "SMS, calls, data-mode changes, GNSS, USSD, HTTP, FTP, and mail stay paused until then.";

static void remember_session(session *s) {
    hold_session = s;
}

int session_at_hold(const at_engine *at) {
    session *s = hold_session;
    const session_event *last;
    if (s == NULL || at == NULL || s->at != at || !s->want_transparent) {
        return 0;
    }
    /* The refused-open error stays in the slot after pop_event. That is not a live hold. */
    last = &s->evs[(s->ev_tail + EV_Q - 1) % EV_Q];
    if (last->kind == EV_ERROR && sim_eq(last->text, "Transparent mode is not available on this computer")) {
        s->want_transparent = 0;
        return 0;
    }
    if (!at_paused(at)) {
        at_set_transparent(s->at, 1);
    }
    if (!s->info.paused) {
        s->info.paused = 1;
        emit(s, EV_PAUSED, k_pause, NULL, 0, 0, 0);
    }
    return 1;
}

void session_at_clear(const at_engine *at) {
    if (hold_session != NULL && hold_session->at == at) {
        hold_session = NULL;
    }
}

void contact_label(session *s, const char *number, char *out, size_t n) {
    store_contact *rows;
    int count;
    int i;
    sim_copy(out, n, number != NULL ? number : "");
    if (s->db == NULL || number == NULL) {
        return;
    }
    rows = sim_alloc(sizeof(store_contact) * 64);
    if (rows == NULL) {
        return;
    }
    count = store_contacts(s->db, rows, 64);
    for (i = 0; i < count; i++) {
        if (numbers_same(rows[i].number, number) && rows[i].name[0] != '\0') {
            sim_copy(out, n, rows[i].name);
            break;
        }
    }
    sim_free(rows);
}

static void keep_name(session *s, const char *number, const char *modem_name, char *out, size_t n) {
    int i;
    sim_copy(out, n, modem_name != NULL ? modem_name : "");
    if (s->snap == NULL || number == NULL) {
        return;
    }
    for (i = 0; i < s->snap_n; i++) {
        if (numbers_same(s->snap[i].number, number) && s->snap[i].name[0] != '\0') {
            sim_copy(out, n, s->snap[i].name);
            return;
        }
    }
}

static int ints_after(const char *line, const char *mark, int *a, int *b) {
    const char *p;
    char *end = NULL;
    long value;
    if (line == NULL || mark == NULL) {
        return 0;
    }
    p = strstr(line, mark);
    if (p == NULL) {
        return 0;
    }
    p += strlen(mark);
    while (*p == ' ') {
        p++;
    }
    if (*p == '(') {
        return 0;
    }
    value = strtol(p, &end, 10);
    if (end == p) {
        return 0;
    }
    *a = (int)value;
    p = end;
    while (*p == ' ') {
        p++;
    }
    if (*p != ',') {
        return 1;
    }
    p++;
    while (*p == ' ') {
        p++;
    }
    value = strtol(p, &end, 10);
    if (end == p) {
        return 1;
    }
    *b = (int)value;
    return 2;
}

static void note_data_line(session *s, const char *line) {
    int a = 0;
    int b = 0;
    int n;
    n = ints_after(line, "$QCRMCALL:", &a, &b);
    if (n >= 1 && a == 1) {
        s->info.data_up = 1;
        s->info.data_internal = 0;
        emit(s, EV_DATA, "Pi internet is up", NULL, 0, 0, 0);
        return;
    }
    n = ints_after(line, "+CGACT:", &a, &b);
    if (n >= 2 && a == 1 && b == 1) {
        s->info.data_up = 1;
        s->info.data_internal = 1;
        emit(s, EV_DATA, s->info.data_ip, NULL, 0, 1, 0);
    }
}

static void note_cip_range(session *s, const char *line) {
    const char *p = line;
    if (line == NULL) {
        return;
    }
    while ((p = strstr(p, "(0-")) != NULL) {
        char *end = NULL;
        long n;
        p += 3;
        n = strtol(p, &end, 10);
        if (end != p && *end == ')' && n >= 0 && n < 100000) {
            s->cip_links_pending = (int)n + 1;
            return;
        }
    }
}

static int parse_fsmem_c(const char *line, int64_t *free_out) {
    const char *p;
    char *end = NULL;
    long long total;
    long long used;
    if (line == NULL) {
        return 0;
    }
    p = strstr(line, "C:(");
    if (p == NULL) {
        return 0;
    }
    p += 3;
    total = strtoll(p, &end, 10);
    if (end == p || *end != ',') {
        return 0;
    }
    p = end + 1;
    while (*p == ' ') {
        p++;
    }
    used = strtoll(p, &end, 10);
    if (end == p || *end != ')' || total < 0 || used < 0) {
        return 0;
    }
    if (used > total) {
        *free_out = 0;
    } else {
        *free_out = (int64_t)(total - used);
    }
    return 1;
}

static void svc_add(session *s, const char *piece) {
    size_t used;
    size_t add;
    if (piece == NULL || piece[0] == '\0') {
        return;
    }
    used = strlen(s->svc_text);
    add = strlen(piece);
    if (used == 0) {
        sim_copy(s->svc_text, sizeof s->svc_text, piece);
        return;
    }
    if (used + 1 + add + 1 > sizeof s->svc_text) {
        return;
    }
    s->svc_text[used++] = '\n';
    memcpy(s->svc_text + used, piece, add + 1);
}

static void note_ccfc(session *s, int status, const char *number) {
    char piece[96];
    const char *word = status == 0 ? "off" : "on";
    if (!s->svc_note || s->svc_kind != 1) {
        return;
    }
    if (number != NULL && number[0] != '\0') {
        sim_fmt(piece, sizeof piece, "%s %s", word, number);
    } else {
        sim_copy(piece, sizeof piece, word);
    }
    svc_add(s, piece);
}

static int note_service_line(session *s, const char *line) {
    int status = 0;
    int cls = 0;
    char number[SIM_NUM_MAX];
    if (sim_has(line, "+CCFC:")) {
        number[0] = '\0';
        if (ccfc_line(line, &status, number, sizeof number) == SIM_OK) {
            note_ccfc(s, status, number);
        }
        return 1;
    }
    if (sim_has(line, "+CLCK:")) {
        (void)clck_line(line, &status);
        return 1;
    }
    if (sim_has(line, "+CLIR:")) {
        (void)clir_line(line, &status);
        return 1;
    }
    if (sim_has(line, "+CCWA:")) {
        if (ccwa_status_line(line, &status, &cls) != SIM_OK) {
            return 0;
        }
        return 1;
    }
    return 0;
}

void mirror_service(session *s) {
    sim_copy(s->info.apn, sizeof s->info.apn, s->cfg.apn);
    sim_copy(s->info.mmsc, sizeof s->info.mmsc, s->cfg.mmsc);
    sim_copy(s->info.mms_proxy, sizeof s->info.mms_proxy, s->cfg.mms_proxy);
    sim_copy(s->info.mailbox, sizeof s->info.mailbox, s->cfg.mailbox);
    s->info.learned_apn = s->keep_apn;
    s->info.learned_mmsc = s->keep_mmsc;
    s->info.learned_proxy = s->keep_proxy;
    s->info.learned_mailbox = s->keep_mailbox;
}

void keep_learned(char *dst, size_t n, const char *current, int keep) {
    if (dst[0] == '\0' && keep && current != NULL && current[0] != '\0') {
        sim_copy(dst, n, current);
    }
}

static void note_filled(session *s) {
    pthread_mutex_lock(&s->mu);
    mirror_service(s);
    s->info.carrier_gen++;
    emit_in(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
    pthread_mutex_unlock(&s->mu);
}

static void fill_if_empty(char *dst, size_t n, const char *src, int *keep, int *filled) {
    if (dst == NULL || dst[0] != '\0' || src == NULL || src[0] == '\0') {
        return;
    }
    if (strlen(src) >= n) {
        return;
    }
    sim_copy(dst, n, src);
    if (keep != NULL) {
        *keep = 1;
    }
    if (filled != NULL) {
        *filled = 1;
    }
}

static void learn_service(session *s) {
    char apn[64];
    char mmsc[256];
    char proxy[128];
    int filled = 0;
    if (!s->saw_operator || s->imsi[0] == '\0' || s->info.operator_name[0] == '\0') {
        return;
    }
    if (carrier_lookup(s->info.operator_name, s->imsi, apn, sizeof apn, mmsc, sizeof mmsc, proxy, sizeof proxy) != SIM_OK) {
        return;
    }
    fill_if_empty(s->cfg.apn, sizeof s->cfg.apn, apn, &s->keep_apn, &filled);
    fill_if_empty(s->cfg.mmsc, sizeof s->cfg.mmsc, mmsc, &s->keep_mmsc, &filled);
    fill_if_empty(s->cfg.mms_proxy, sizeof s->cfg.mms_proxy, proxy, &s->keep_proxy, &filled);
    if (filled) {
        note_filled(s);
    }
}

static const char *current_cmd(const session *s) {
    if (s->script_i < 0 || s->script_i >= s->script_n) {
        return NULL;
    }
    return s->script[s->script_i].cmd;
}

static int netopen_is_open(const char *cmd) {
    if (cmd == NULL || !sim_has(cmd, "NETOPEN")) {
        return 0;
    }
    return strchr(cmd, '?') == NULL;
}

static int call_final_applies(const session *s) {
    const char *cmd = current_cmd(s);
    if (cmd != NULL && (sim_has(cmd, "CMGS") || sim_has(cmd, "CPCM"))) {
        return 0;
    }
    if (s->info.call_state != 0) {
        return 1;
    }
    if (cmd != NULL && (strncmp(cmd, "ATD", 3) == 0 || strncmp(cmd, "ATH", 3) == 0)) {
        return 1;
    }
    return 0;
}

static int take_call_final(session *s, const char *line) {
    char result[16];
    if (!call_result(line, result, sizeof result)) {
        return 0;
    }
    /* No call yet: ignore the line. A final result still ends the command in on_error. */
    if (s->info.call_state == 0 && s->info.call_id == 0) {
        return 0;
    }
    if (!call_final_applies(s)) {
        return 0;
    }
    apply_unsolicited_call(s, result);
    return 1;
}

static int http_action_code(const char *line, int *status) {
    const char *p;
    char *end = NULL;
    long code;
    if (line == NULL || status == NULL || !sim_has(line, "+HTTPACTION:")) {
        return 0;
    }
    p = strchr(line, ':');
    if (p == NULL) {
        return 0;
    }
    p++;
    while (*p == ' ') {
        p++;
    }
    (void)strtol(p, &end, 10);
    if (end == p || *end != ',') {
        return 0;
    }
    p = end + 1;
    while (*p == ' ') {
        p++;
    }
    code = strtol(p, &end, 10);
    if (end == p || code < 0 || code > 9999) {
        return 0;
    }
    *status = (int)code;
    return 1;
}

static int handle_http_action(session *s, const char *line) {
    int status = 0;
    const char *cmd;
    char msg[64];
    if (!sim_has(line, "+HTTPACTION:")) {
        return 0;
    }
    cmd = current_cmd(s);
    if (cmd == NULL || !sim_has(cmd, "HTTPACTION")) {
        return 1;
    }
    if (!http_action_code(line, &status) || status != 200) {
        sim_fmt(msg, sizeof msg, "HTTP status %d", status);
        fail_action(s, msg);
        return 1;
    }
    s->payload_sent = 2;
    if (s->at != NULL && !at_busy(s->at)) {
        advance(s);
    }
    return 1;
}

static int handle_netopen_line(session *s, const char *line) {
    int a = 0;
    int b = 0;
    int n;
    const char *cmd;
    if (!sim_has(line, "+NETOPEN:")) {
        return 0;
    }
    n = ints_after(line, "+NETOPEN:", &a, &b);
    if (n < 1) {
        return 1;
    }
    cmd = current_cmd(s);
    if (netopen_is_open(cmd)) {
        if (a == 0) {
            s->info.data_up = 1;
            s->payload_sent = 2;
            if (s->at != NULL && !at_busy(s->at)) {
                advance(s);
            }
        } else {
            s->payload_sent = 3;
            if (s->at != NULL && !at_busy(s->at)) {
                advance(s);
            }
        }
        return 1;
    }
    if (a == 1) {
        s->info.data_up = 1;
        s->info.data_internal = 1;
        emit(s, EV_DATA, s->info.data_ip, NULL, 0, 1, 0);
    }
    return 1;
}

static void on_line(session *s, const char *line) {
    int tag;
    if (take_voice(s, line)) {
        return;
    }
    if (take_call_line(s, line)) {
        return;
    }
    if (handle_netopen_line(s, line)) {
        return;
    }
    if (note_service_line(s, line)) {
        return;
    }
    if (s->expect_pdu) {
        on_pdu(s, line);
        s->expect_pdu = 0;
        return;
    }
    tag = current_tag(s);
    if (tag == TAG_CPIN) {
        int kind = pin_kind(line);
        int left = -1;
        int puk = -1;
        if (pin_attempts(line, &left, &puk) == SIM_OK) {
            s->info.pin_left = left;
            s->info.puk_left = puk;
        }
        if (kind == SIM_PIN || kind == SIM_PUK) {
            s->pin_wait = 1;
            s->info.pin_left = s->info.pin_left < 0 ? -1 : s->info.pin_left;
            emit(s, kind == SIM_PUK ? EV_PUK : EV_PIN, kind == SIM_PUK ? "SIM PUK required" : "SIM PIN required", NULL, 0,
                 s->info.pin_left, 0);
        }
        return;
    }
    if (tag == TAG_CNUM) {
        parse_cnum(line, s->info.own_number, sizeof s->info.own_number);
        return;
    }
    if (tag == TAG_CSQ) {
        int rssi = -1;
        if (parse_csq(line, &rssi) == SIM_OK) {
            s->info.rssi = rssi;
            bump_rev(s);
        }
        return;
    }
    if (tag == TAG_COPS) {
        if (parse_cops(line, s->info.operator_name, sizeof s->info.operator_name) == SIM_OK &&
            s->info.operator_name[0] != '\0') {
            s->saw_operator = 1;
        }
        bump_rev(s);
        learn_service(s);
        return;
    }
    if (tag == TAG_CIMI) {
        char imsi[16];
        if (cimi_line(line, imsi, sizeof imsi) == SIM_OK) {
            sim_copy(s->imsi, sizeof s->imsi, imsi);
            learn_service(s);
        }
        return;
    }
    if (tag == TAG_CSVM) {
        char box[SIM_NUM_MAX];
        int filled = 0;
        if (csvm_line(line, box, sizeof box) == SIM_OK) {
            fill_if_empty(s->cfg.mailbox, sizeof s->cfg.mailbox, box, &s->keep_mailbox, &filled);
            if (filled) {
                note_filled(s);
            }
        }
        return;
    }
    if (tag == TAG_CFUN) {
        int value = 0;
        if (cfun_line(line, &value) == SIM_OK) {
            s->info.radio_online = value == 1 ? 1 : 0;
            bump_rev(s);
        }
        return;
    }
    if (tag == TAG_CNMP) {
        int mode = 0;
        if (cnmp_line(line, &mode) == SIM_OK) {
            s->info.network_mode = mode;
            bump_rev(s);
        }
        return;
    }
    if (tag == TAG_CPSI) {
        if (cpsi_line(line, s->info.cell, sizeof s->info.cell) == SIM_OK) {
            bump_rev(s);
        }
        return;
    }
    if (tag == TAG_CGSN) {
        if (cgsn_line(line, s->info.imei, sizeof s->info.imei) == SIM_OK) {
            bump_rev(s);
        }
        return;
    }
    if (tag == TAG_CICCID) {
        if (ciccid_line(line, s->info.iccid, sizeof s->info.iccid) == SIM_OK) {
            bump_rev(s);
        }
        return;
    }
    if (tag == TAG_CCLK) {
        if (cclk_line(line, s->info.clock, sizeof s->info.clock) == SIM_OK) {
            bump_rev(s);
        }
        return;
    }
    if (tag == TAG_CEREG || tag == TAG_CREG) {
        int stat = 0;
        if (parse_reg(line, &stat) == SIM_OK) {
            if (stat == 1 || stat == 5) {
                s->info.registered = stat;
            } else {
                s->info.registered = 0;
            }
            bump_rev(s);
        }
        return;
    }
    if (tag == TAG_CGPS) {
        if (gps_parse_info(line, &s->info.gps) == SIM_OK) {
            emit(s, EV_GPS, NULL, NULL, 0, s->info.gps.valid, 0);
        }
        return;
    }
    if (tag == TAG_CUSD || sim_has(line, "+CUSD:")) {
        int status = 0;
        if (ussd_parse(line, s->info.ussd, sizeof s->info.ussd, &status) == SIM_OK) {
            emit(s, EV_USSD, s->info.ussd, NULL, status, 0, 0);
        }
        return;
    }
    if (tag == TAG_CGPADDR || sim_has(line, "+CGPADDR:") || sim_has(line, "+IPADDR:")) {
        if (parse_cgpaddr(line, s->info.data_ip, sizeof s->info.data_ip) == SIM_OK) {
            data_note_addr(s->info.data_ip);
        }
        return;
    }
    if (tag == TAG_CMGS) {
        int mr = sms_parse_mr(line);
        if (mr >= 0) {
            s->sms_mr_cur = mr;
        }
        return;
    }
    if (tag == TAG_CMGR) {
        if (sim_has(line, "+CMGR:")) {
            s->expect_pdu = 1;
        }
        return;
    }
    if (tag == TAG_CMGL) {
        int idx = sms_parse_cmgl_index(line);
        queue_push(s->inbox, &s->inbox_n, INBOX_MAX, idx);
        return;
    }
    if (tag == TAG_CPBR) {
        int idx = 0;
        char number[SIM_NUM_MAX];
        char name[SIM_NAME_MAX];
        char kept[SIM_NAME_MAX];
        char when[40];
        if (pb_parse(line, &idx, number, sizeof number, name, sizeof name) != SIM_OK) {
            return;
        }
        keep_name(s, number, name, kept, sizeof kept);
        iso_now(s, when, sizeof when);
        if (s->db != NULL) {
            store_save_contact(s->db, number, kept, when);
        }
        return;
    }
    if (tag == TAG_FSMEM) {
        int64_t free_b = 0;
        if (parse_fsmem_c(line, &free_b)) {
            s->xfer_saw_c = 1;
            s->xfer_free = free_b;
        }
        return;
    }
    if (tag == TAG_DATAQ) {
        note_data_line(s, line);
        return;
    }
    if (tag == TAG_PROBE && s->script_i >= 0 && s->script_i < s->script_n && sim_has(s->script[s->script_i].cmd, "CIPOPEN")) {
        note_cip_range(s, line);
        return;
    }
    if ((s->mms_fetch || s->mms_post) && sim_has(line, "+HTTPREAD:")) {
        const char *mark = strchr(line, ':');
        int nbytes = mark != NULL ? atoi(mark + 1) : 0;
        http_reset(s);
        if (nbytes > 0) {
            (void)at_want_payload(s->at, (size_t)nbytes);
        }
        return;
    }
    if (tag == TAG_HTTPREAD || s->act == ACT_HTTP) {
        http_append(s, line);
        return;
    }
    if (s->act == ACT_FTP || s->act == ACT_MAIL || s->act == ACT_SOCK || s->act == ACT_USSD) {
        tool_line(s, line);
    }
}

static void on_urc(session *s, const char *line) {
    if (take_voice(s, line)) {
        return;
    }
    if (take_call_line(s, line)) {
        return;
    }
    if (handle_netopen_line(s, line)) {
        return;
    }
    if (handle_http_action(s, line)) {
        return;
    }
    if (s->expect_pdu) {
        on_pdu(s, line);
        s->expect_pdu = 0;
        return;
    }
    if (call_is_ring(line)) {
        on_ring(s);
        return;
    }
    if (sim_has(line, "+CLIP:")) {
        on_clip(s, line);
        return;
    }
    if (sim_has(line, "+CMTI:")) {
        queue_push(s->inbox, &s->inbox_n, INBOX_MAX, sms_parse_cmti(line));
        return;
    }
    if (sim_has(line, "+CMT:") || sim_has(line, "+CDS:")) {
        s->expect_pdu = 1;
        s->modem_index = -1;
        return;
    }
    if (sim_has(line, "+CUSD:")) {
        int status = 0;
        if (ussd_parse(line, s->info.ussd, sizeof s->info.ussd, &status) == SIM_OK) {
            emit(s, EV_USSD, s->info.ussd, NULL, status, 0, 0);
        }
        return;
    }
    if (take_call_final(s, line)) {
        return;
    }
    if (s->info.paused) {
        transcript_add(s, line, strlen(line));
        transcript_add(s, "\n", 1);
        emit(s, EV_SOCKET, line, NULL, 0, 0, 0);
    }
}

static void on_prompt(session *s) {
    const void *data;
    size_t n;
    if (s->payload_sent) {
        fail_action(s, "Unexpected modem prompt");
        return;
    }
    if (s->mms_body != NULL && s->script_i == s->mms_body_at) {
        data = s->mms_body;
        n = s->mms_body_len;
    } else if (s->stage != NULL && s->script_i == s->stage_at) {
        data = s->stage;
        n = s->stage_len;
    } else {
        data = s->payload;
        n = (size_t)s->payload_len;
    }
    if (n == 0 || write_raw(s, data, n) != SIM_OK) {
        fail_action(s, "Failed to write the modem payload");
        return;
    }
    s->payload_sent = 1;
    if (s->script_i == s->stage_at) {
        sim_free(s->stage);
        s->stage = NULL;
        s->stage_len = 0;
        s->stage_at = -1;
    }
}

static int script_insert_next(session *s, const char *cmd, int tag, int timeout_ms) {
    int at;
    int i;
    script_step step;
    if (cmd == NULL || s->script_n >= SCRIPT_MAX || strlen(cmd) >= SIM_CMD_LEN) {
        return -1;
    }
    at = s->script_i + 1;
    if (at < 0) {
        at = 0;
    }
    if (at > s->script_n) {
        at = s->script_n;
    }
    memset(&step, 0, sizeof step);
    sim_copy(step.cmd, sizeof step.cmd, cmd);
    step.tag = tag;
    step.timeout_ms = timeout_ms;
    for (i = s->script_n; i > at; i--) {
        s->script[i] = s->script[i - 1];
    }
    s->script[at] = step;
    s->script_n++;
    return 0;
}

static void maybe_queue_status(session *s) {
    const char *cmd;
    if (s->status_queued || s->script_i < 0 || s->script_i >= s->script_n) {
        return;
    }
    cmd = s->script[s->script_i].cmd;
    if (!sim_has(cmd, "CIPOPEN")) {
        return;
    }
    s->status_queued = 1;
    if (s->netopen_probe) {
        s->internal_kind = 1;
    } else if (s->cgact_probe) {
        s->internal_kind = 2;
    } else {
        s->internal_kind = 0;
    }
    if (s->internal_kind == 1) {
        script_insert_next(s, "AT+NETOPEN?", TAG_DATAQ, 5000);
    } else if (s->internal_kind == 2) {
        script_insert_next(s, "AT+CGACT?", TAG_DATAQ, 5000);
    }
    script_insert_next(s, "AT$QCRMCALL?", TAG_DATAQ, 5000);
}

static void note_probe_ok(session *s) {
    const char *cmd;
    if (s->script_i < 0 || s->script_i >= s->script_n) {
        return;
    }
    cmd = s->script[s->script_i].cmd;
    caps_apply(&s->info.caps, cmd, 1);
    if (sim_has(cmd, "NETOPEN")) {
        s->netopen_probe = 1;
    }
    if (sim_has(cmd, "CGACT")) {
        s->cgact_probe = 1;
    }
    if (sim_has(cmd, "CIPOPEN") && s->cip_links_pending > 0) {
        s->info.caps.links = s->cip_links_pending;
    }
    maybe_queue_status(s);
}

static int fsmem_accept(session *s) {
    int64_t cap = SIM_STAGE_MAX;
    sim_status st;
    if (s->xfer_saw_c) {
        cap = s->xfer_free < (int64_t)SIM_STAGE_MAX ? s->xfer_free : (int64_t)SIM_STAGE_MAX;
    }
    if (s->xfer_size > cap) {
        const char *msg = "File is larger than the 5 MiB staging cap";
        if (s->xfer_saw_c) {
            msg = "File is larger than the modem free space";
        } else if (s->xfer_mail) {
            msg = "Attachment is larger than the 5 MiB staging cap";
        }
        free_stage(s);
        emit(s, EV_ERROR, msg, NULL, 0, 0, 0);
        go_ready(s);
        return 0;
    }
    if (s->stage == NULL) {
        st = load_stage(s, s->xfer_path);
        if (st != SIM_OK) {
            emit(s, EV_ERROR, s->xfer_mail ? "Could not read the attachment" : "Could not read the local file", NULL, 0, 0, 0);
            go_ready(s);
            return 0;
        }
    }
    return 1;
}

static int soft_tag(int tag) {
    if (tag == TAG_PROBE || tag == TAG_DATAQ || tag == TAG_CNUM || tag == TAG_CSQ || tag == TAG_COPS) {
        return 1;
    }
    if (tag == TAG_CEREG || tag == TAG_CREG || tag == TAG_CGPS || tag == TAG_HTTPREAD) {
        return 1;
    }
    if (tag == TAG_CIMI || tag == TAG_CSVM) {
        return 1;
    }
    return 0;
}

static int creset_step(const session *s) {
    if (s->act != ACT_INIT || s->script_i < 0 || s->script_i >= s->script_n) {
        return 0;
    }
    return sim_eq(s->script[s->script_i].cmd, "AT+CRESET");
}

static void on_ok(session *s) {
    int tag = current_tag(s);
    if (creset_step(s)) {
        finish_creset(s);
        return;
    }
    if (tag == TAG_PROBE) {
        note_probe_ok(s);
    }
    if (tag == TAG_FSMEM) {
        if (!fsmem_accept(s)) {
            return;
        }
        advance(s);
        return;
    }
    if (s->act == ACT_PIN || s->act == ACT_PUK) {
        s->pin_wait = 0;
        if (s->has_saved) {
            memcpy(s->script, s->saved, sizeof s->script);
            s->script_n = s->saved_n;
            s->script_i = s->saved_i;
            s->has_saved = 0;
            s->act = ACT_INIT;
            send_step(s);
            return;
        }
        go_ready(s);
        return;
    }
    if (s->act == ACT_SMS_SEND && tag == TAG_CMGS) {
        if (s->sms_mr_cur >= 0 && s->sms_part < SIM_PARTS_MAX) {
            s->sms_mrs[s->sms_part] = s->sms_mr_cur;
        } else {
            s->sms_failed = 1;
        }
        s->sms_part++;
        if (s->sms_failed || s->sms_part >= s->sms_parts) {
            finish_sms(s);
            return;
        }
        {
            char cmd[64];
            int len = cmgs_tpdu_len(s->sms_hex[s->sms_part]);
            size_t hexlen;
            if (len < 0) {
                s->sms_failed = 1;
                finish_sms(s);
                return;
            }
            sim_fmt(cmd, sizeof cmd, "AT+CMGS=%d", len);
            hexlen = strlen(s->sms_hex[s->sms_part]);
            memcpy(s->payload, s->sms_hex[s->sms_part], hexlen);
            s->payload[hexlen] = 0x1a;
            s->payload_len = (int)hexlen + 1;
            s->script_n = 0;
            s->script_i = 0;
            s->sms_mr_cur = -1;
            if (script_add(s, cmd, TAG_CMGS, 60000) != 0) {
                s->sms_failed = 1;
                finish_sms(s);
                return;
            }
            s->act = ACT_SMS_SEND;
            send_step(s);
        }
        return;
    }
    if (s->act == ACT_SMS_SYNC && s->sync_step == 1) {
        s->sync_step = 2;
        s->script_n = 0;
        s->script_i = 0;
        /* Manual sync lists every message. The connect catch-up lists unread only. */
        if (script_add(s, s->sync_unread ? "AT+CMGL=0" : "AT+CMGL=4", TAG_CMGL, 30000) != 0) {
            fail_action(s, "SMS sync failed");
            return;
        }
        s->act = ACT_SMS_SYNC;
        send_step(s);
        return;
    }
    if (s->act == ACT_SMS_SYNC && s->sync_step == 2) {
        s->sync_step = 3;
        s->script_n = 0;
        s->script_i = 0;
        s->phase = PH_READY;
        s->act = ACT_NONE;
        return;
    }
    if (s->pin_wait && s->act == ACT_INIT) {
        s->script_i++;
        s->phase = PH_READY;
        s->act = ACT_INIT;
        return;
    }
    if (netopen_is_open(current_cmd(s)) || (current_cmd(s) != NULL && sim_has(current_cmd(s), "HTTPACTION"))) {
        if (s->payload_sent != 2 && s->payload_sent != 3) {
            return;
        }
    }
    note_pcm_reg_ok(s);
    note_call_ok(s);
    advance(s);
}

static void on_error(session *s, const at_event *ev) {
    int tag = current_tag(s);
    const char *text = ev->text[0] != '\0' ? ev->text : "Modem command failed";
    if (creset_step(s)) {
        finish_creset(s);
        return;
    }
    if (sim_has(ev->text, "CONNECT")) {
        on_ok(s);
        return;
    }
    if (pcm_setup_error_advances(s)) {
        advance(s);
        return;
    }
    s->radio_set = 0;
    s->net_set = 0;
    if (take_call_final(s, ev->text)) {
        return;
    }
    if (tag == TAG_CEER) {
        finish_call(s, s->call_result_pending[0] != '\0' ? s->call_result_pending : "ended");
        go_ready(s);
        return;
    }
    if (tag == TAG_PROBE) {
        if (s->script_i >= 0 && s->script_i < s->script_n && sim_has(s->script[s->script_i].cmd, "CIPOPEN")) {
            s->cip_links_pending = 0;
            s->info.caps.links = MODEM_LINKS_DEFAULT;
        }
        maybe_queue_status(s);
        if (s->script_i >= 0 && s->script_i < s->script_n) {
            remember_unsupported(s, s->script[s->script_i].cmd);
        }
        advance(s);
        return;
    }
    if (tag == TAG_FSMEM) {
        s->xfer_saw_c = 0;
        if (!fsmem_accept(s)) {
            return;
        }
        advance(s);
        return;
    }
    if (soft_tag(tag) && !(tag == TAG_HTTPREAD && s->act == ACT_HTTP)) {
        advance(s);
        return;
    }
    if (s->act == ACT_PIN || s->act == ACT_PUK) {
        int kind = s->act == ACT_PUK ? EV_PUK : EV_PIN;
        if (s->has_saved) {
            restore_saved(s);
        } else {
            s->script_n = 0;
            s->script_i = 0;
        }
        s->pin_wait = 1;
        s->phase = PH_READY;
        s->act = ACT_INIT;
        emit(s, kind, text, NULL, 0, s->info.pin_left, 0);
        return;
    }
    if (s->act == ACT_SMS_SEND) {
        s->sms_failed = 1;
        if (s->sms_part < SIM_PARTS_MAX && s->sms_mr_cur >= 0) {
            s->sms_mrs[s->sms_part] = s->sms_mr_cur;
            s->sms_part++;
        }
        finish_sms(s);
        return;
    }
    if (s->act == ACT_MMS) {
        if (s->mms_post) {
            mms_mark_failed(s, text);
            s->mms_fetch = 0;
            s->mms_on = 0;
            go_ready(s);
            return;
        }
        if (!s->mms_stored) {
            mms_store_fallback(s, text);
        }
        s->mms_fetch = 0;
        if (s->mms_bring && s->mms_step == 2 && start_mms_down(s) == 0) {
            return;
        }
        if (s->mms_step == 3 && s->mms_bring) {
            s->info.data_up = 0;
            s->info.data_internal = 0;
            s->info.data_ip[0] = '\0';
            data_note_addr(NULL);
        }
        s->mms_on = 0;
        free_stage(s);
        go_ready(s);
        return;
    }
    if (s->act == ACT_INIT) {
        const char *cmd = current_cmd(s);
        /* ds=1 is rejected on some SIM7600A-H units; ds=2 still runs the rest of init. */
        if (cmd != NULL && sim_eq(cmd, session_sms_cnmi())) {
            (void)script_insert_next(s, "AT+CNMI=2,1,0,2,0", TAG_NONE, 5000);
            advance(s);
            return;
        }
        if (cmd != NULL && sim_eq(cmd, "AT+CNMI=2,1,0,2,0")) {
            advance(s);
            return;
        }
        drop_link(s, text);
        return;
    }
    if (s->act == ACT_CALL) {
        char failed[SIM_CMD_LEN];
        int reg_on;
        int reg_off;
        failed[0] = '\0';
        if (s->script_i >= 0 && s->script_i < s->script_n) {
            sim_copy(failed, sizeof failed, s->script[s->script_i].cmd);
        }
        reg_on = sim_eq(failed, pcm_reg_command(1));
        reg_off = sim_eq(failed, pcm_reg_command(0));
        if (reg_on || reg_off) {
            emit(s, EV_ERROR, text, NULL, ev->code, 0, 0);
            s->voice_reg_out = 0;
            s->pcm_reg_ok = 0;
            if (reg_on) {
                if (s->usb_reg == 1) {
                    s->usb_reg = 0;
                }
            } else if (s->call_result_pending[0] != '\0') {
                finish_call(s, s->call_result_pending);
            }
            go_ready(s);
            return;
        }
        /* ERROR, CME/CMS, and timeout are not call finals. Close a pending or unanswered call. */
        if (s->call_result_pending[0] != '\0') {
            finish_call(s, s->call_result_pending);
            go_ready(s);
            return;
        }
        if (!s->info.call_answered && (s->info.call_state == 1 || s->info.call_state == 3)) {
            finish_call(s, "failed");
            go_ready(s);
            return;
        }
    }
    emit(s, EV_ERROR, text, NULL, ev->code, 0, 0);
    free_stage(s);
    free_snap(s);
    s->sync_step = 0;
    s->sync_mem = 0;
    s->sync_unread = 0;
    go_ready(s);
}

void handle_at(session *s, const at_event *ev) {
    remember_session(s);
    session_at_hold(s->at);
    if (ev->kind == AT_LINE) {
        on_line(s, ev->text);
        return;
    }
    if (ev->kind == AT_URC) {
        on_urc(s, ev->text);
        return;
    }
    if (ev->kind == AT_PROMPT) {
        on_prompt(s);
        return;
    }
    if (ev->kind == AT_OK) {
        on_ok(s);
        return;
    }
    if (ev->kind == AT_DATA || ev->kind == AT_PAYLOAD) {
        if ((s->act == ACT_HTTP || (s->act == ACT_MMS && (s->mms_fetch || s->mms_post))) && ev->raw_len > 0) {
            http_append_bytes(s, ev->raw, ev->raw_len);
        }
        if (s->info.paused && ev->raw_len > 0) {
            transcript_add(s, (const char *)ev->raw, ev->raw_len);
            emit(s, EV_SOCKET, NULL, NULL, 0, (int)ev->raw_len, 0);
        }
        return;
    }
    if (ev->kind == AT_TIMEOUT) {
        if (creset_step(s)) {
            finish_creset(s);
            return;
        }
        if (s->act == ACT_INIT || !s->info.connected) {
            drop_link(s, "Modem timed out");
            return;
        }
        on_error(s, ev);
        return;
    }
    if (ev->kind == AT_IO) {
        if (creset_step(s)) {
            finish_creset(s);
            return;
        }
        drop_link(s, "Modem link failed");
        return;
    }
    if (ev->kind == AT_ERROR) {
        on_error(s, ev);
        return;
    }
}

void script_finished(session *s) {
    int act = s->act;
    int64_t now = 0;
    remember_session(s);
    session_at_hold(s->at);
    s->script_n = 0;
    s->script_i = 0;
    s->payload_len = 0;
    if (s->io.mono_ms != NULL) {
        now = s->io.mono_ms(s->io.ctx);
    }
    if (act == ACT_INIT) {
        s->info.connected = 1;
        s->info.error[0] = '\0';
        s->info.caps.socket = 1;
        s->backoff_step = 0;
        s->next_status = now <= 0 ? 15000 : now + 15000;
        open_gnss(s);
        log_msg(s, "modem ready");
        emit(s, EV_READY, s->info.own_number, s->info.unsupported, 0, s->info.rssi, 0);
        if (!s->pin_wait) {
            s->catch_sms = 1;
        }
        go_ready(s);
        return;
    }
    if (act == ACT_QUIT) {
        close_quiet(s);
        s->info.connected = 0;
        s->info.gps_on = 0;
        s->phase = PH_DOWN;
        s->act = ACT_NONE;
        emit(s, EV_QUIT, NULL, NULL, 0, 0, 0);
        return;
    }
    if (act == ACT_DATA) {
        if (s->data_goal == 0) {
            s->info.data_up = 0;
            s->info.data_internal = 0;
            s->info.data_ip[0] = '\0';
            data_note_addr(NULL);
            emit(s, EV_DATA, "Data link is down", NULL, 0, 0, 0);
        } else if (s->data_internal_goal) {
            if (s->internal_kind == 1 && !s->info.data_up) {
                emit(s, EV_ERROR, "Data link failed", NULL, 0, 0, 0);
            } else {
                if (s->internal_kind != 1) {
                    s->info.data_up = 1;
                }
                s->info.data_internal = 1;
                emit(s, EV_DATA, s->info.data_ip, NULL, 0, 1, 0);
            }
        } else {
            s->act = ACT_NONE;
            s->phase = PH_READY;
            {
                host_plan plan;
                int brought = -2;
                int dhcp_ok = 0;
                int i;
                if (s->netdev[0] == '\0' || data_host_plan(s->netdev, s->cfg.route, &plan) != SIM_OK) {
                    emit(s, EV_ERROR, "No network interface for the modem", NULL, 0, 0, 0);
                } else {
                    brought = 0;
                    for (i = 0; i < plan.n; i++) {
                        char *argv[17];
                        int a;
                        int pid = -1;
                        int fd = -1;
                        int status = 0;
                        char dump[128];
                        int rc;
                        for (a = 0; a < plan.step[i].argc && a < 16; a++) {
                            argv[a] = plan.step[i].arg[a];
                        }
                        argv[a] = NULL;
                        if (s->io.spawn == NULL) {
                            rc = -1;
                        } else {
                            rc = s->io.spawn(s->io.ctx, argv, &pid, &fd);
                        }
                        if (rc != 0) {
                            brought = -1;
                            break;
                        }
                        if (s->io.read_fd != NULL && fd >= 0) {
                            s->io.read_fd(s->io.ctx, fd, dump, sizeof dump);
                        }
                        if (s->io.wait_pid != NULL && pid >= 0) {
                            if (s->io.wait_pid(s->io.ctx, pid, 4000, &status) != 0) {
                                status = 1;
                            }
                        }
                        if (s->io.close_fd != NULL && fd >= 0) {
                            s->io.close_fd(s->io.ctx, fd);
                        }
                        if (status != 0 && i != 0) {
                            emit(s, EV_ERROR, "NetworkManager could not start the LTE link", NULL, 0, 0, 0);
                            brought = -2;
                            break;
                        }
                        brought = 1;
                    }
                }
                if (brought == -1 && s->netdev[0] != '\0') {
                    host_argv dhcp;
                    int which;
                    int ok = 0;
                    for (which = 0; which < 2 && !ok; which++) {
                        char *argv[8];
                        int a;
                        int pid = -1;
                        int fd = -1;
                        int status = 0;
                        if (data_dhcp_plan(s->netdev, which, &dhcp) != SIM_OK || s->io.spawn == NULL) {
                            continue;
                        }
                        for (a = 0; a < dhcp.argc && a < 7; a++) {
                            argv[a] = dhcp.arg[a];
                        }
                        argv[a] = NULL;
                        if (s->io.spawn(s->io.ctx, argv, &pid, &fd) != 0) {
                            continue;
                        }
                        if (s->io.wait_pid != NULL) {
                            s->io.wait_pid(s->io.ctx, pid, 4000, &status);
                        }
                        if (s->io.close_fd != NULL && fd >= 0) {
                            s->io.close_fd(s->io.ctx, fd);
                        }
                        if (status == 0) {
                            ok = 1;
                        }
                    }
                    if (ok) {
                        dhcp_ok = 1;
                        emit(s, EV_DATA, data_ipv6_note(), NULL, 0, 0, 0);
                    } else if (brought == -1) {
                        emit(s, EV_ERROR, "NetworkManager is unavailable", NULL, 0, 0, 0);
                    }
                }
                if (brought > 0 || dhcp_ok) {
                    s->info.data_up = 1;
                    s->info.data_internal = 0;
                } else {
                    s->info.data_up = 0;
                    s->info.data_internal = 0;
                }
                if (brought > 0) {
                    emit(s, EV_DATA, "Pi internet is up", NULL, 0, 0, 0);
                }
            }
            go_ready(s);
            return;
        }
    } else if (act == ACT_GPS) {
        s->info.gps_on = s->gps_goal;
        if (s->info.gps_on) {
            s->next_gps = now <= 0 ? 2000 : now + 2000;
        }
        sync_gnss_thread(s);
        if (s->gps_goal && s->gnss_fd >= 0 && s->io.start_gnss != NULL && !s->gnss_running) {
            s->info.gps_on = 0;
            emit(s, EV_ERROR, "gpsd is not available", NULL, 0, 0, 0);
        } else {
            emit(s, EV_GPS, NULL, NULL, 0, s->info.gps.valid, 0);
        }
    } else if (act == ACT_USSD) {
        emit(s, EV_USSD, s->info.ussd, NULL, 0, 0, 0);
    } else if (act == ACT_HTTP) {
        if (s->http_overflow) {
            emit(s, EV_HTTP, "Response is larger than 1 MiB. Choose a file. It is not shown here.", NULL, 0,
                 (int)s->http_len, 0);
        } else {
            emit(s, EV_HTTP, "HTTP response", NULL, 0, (int)s->http_len, 0);
        }
    } else if (act == ACT_FTP) {
        emit(s, EV_FTP, s->info.last_tool, s->listen_note ? ftp_active_note() : NULL, 0, 0, 0);
        s->listen_note = 0;
    } else if (act == ACT_MAIL) {
        emit(s, EV_MAIL, s->info.last_tool, NULL, 0, 0, 0);
    } else if (act == ACT_SOCK) {
        emit(s, EV_SOCKET, s->listen_note ? sock_cgnat_note() : s->info.last_tool, NULL, 0, 0, 0);
        s->listen_note = 0;
    } else if (act == ACT_PB) {
        free_snap(s);
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
    } else if (act == ACT_CALL) {
        if (s->call_ok_active) {
            call_active(s);
        } else if (s->call_result_pending[0] != '\0') {
            finish_call(s, s->call_result_pending);
        } else if (s->call_refresh) {
            emit(s, EV_CALL, s->info.call_peer, NULL, 0, s->info.call_state, s->info.call_id);
        } else {
            emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
        }
    } else if (act == ACT_STATUS || act == ACT_USER) {
        if (act == ACT_USER && s->radio_set) {
            s->info.radio_online = s->radio_set_online ? 1 : 0;
            bump_rev(s);
        }
        if (act == ACT_USER && s->net_set) {
            s->info.network_mode = s->net_set_mode;
            bump_rev(s);
        }
        s->radio_set = 0;
        s->net_set = 0;
        if (act == ACT_USER && s->svc_note && s->svc_kind == 1) {
            emit(s, EV_CALL, s->svc_text[0] != '\0' ? s->svc_text : "off", NULL, s->svc_code, 8, 0);
        }
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
    } else if (act == ACT_SMS_SYNC && s->sync_step == 0) {
        emit(s, EV_REFRESH, "SMS sync finished", NULL, 0, 0, 0);
    } else if (act == ACT_MMS) {
        if (s->mms_step == 1) {
            s->info.data_up = 1;
            s->info.data_internal = 1;
            if (s->mms_post) {
                if (start_mms_post(s) != 0) {
                    if (s->mms_bring && s->mms_post == 0 && start_mms_down(s) == 0) {
                        return;
                    }
                    s->mms_on = 0;
                    s->mms_fetch = 0;
                    go_ready(s);
                }
                return;
            }
            if (start_mms_http(s) != 0) {
                if (s->mms_bring && start_mms_down(s) == 0) {
                    return;
                }
                s->mms_on = 0;
                s->mms_fetch = 0;
                go_ready(s);
            }
            return;
        }
        if (s->mms_step == 2) {
            int post = s->mms_post;
            int sent_ok = 0;
            if (post) {
                sent_ok = mms_finish_send(s);
            } else {
                s->mms_fetch = 0;
                mms_finish_http(s);
            }
            if ((!post || sent_ok) && s->mms_bring && start_mms_down(s) == 0) {
                return;
            }
            s->mms_on = 0;
            go_ready(s);
            return;
        }
        if (s->mms_step == 3) {
            if (s->mms_bring) {
                s->info.data_up = 0;
                s->info.data_internal = 0;
                s->info.data_ip[0] = '\0';
                data_note_addr(NULL);
            }
            s->mms_on = 0;
            s->mms_fetch = 0;
            go_ready(s);
            return;
        }
        s->mms_on = 0;
        go_ready(s);
        return;
    }
    go_ready(s);
}
