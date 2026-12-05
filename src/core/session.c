#define _XOPEN_SOURCE 700

#include "sim7600/session.h"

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

#define SCRIPT_MAX 32
#define REQ_Q 8
#define EV_Q 16
#define INBOX_MAX 16
#define MAINT_MAX 16

enum {
    PH_DOWN = 0,
    PH_READY,
    PH_WAIT,
    PH_BACKOFF
};

enum {
    ACT_NONE = 0,
    ACT_INIT,
    ACT_STATUS,
    ACT_SMS_SEND,
    ACT_SMS_SYNC,
    ACT_CALL,
    ACT_PIN,
    ACT_PUK,
    ACT_PB,
    ACT_DATA,
    ACT_GPS,
    ACT_USSD,
    ACT_HTTP,
    ACT_FTP,
    ACT_MAIL,
    ACT_SOCK,
    ACT_QUIT,
    ACT_USER,
    ACT_MAINT,
    ACT_MMS
};

enum {
    TAG_NONE = 0,
    TAG_PROBE,
    TAG_CPIN,
    TAG_CNUM,
    TAG_CSQ,
    TAG_COPS,
    TAG_CEREG,
    TAG_CREG,
    TAG_CGPS,
    TAG_CUSD,
    TAG_CGPADDR,
    TAG_CMGS,
    TAG_CMGR,
    TAG_CMGL,
    TAG_CPBR,
    TAG_PROMPT,
    TAG_HTTPREAD,
    TAG_FSMEM,
    TAG_DATAQ,
    TAG_CEER,
    TAG_CFUN,
    TAG_CNMP,
    TAG_CPSI,
    TAG_CGSN,
    TAG_CICCID,
    TAG_CCLK,
    TAG_CIMI,
    TAG_CSVM
};

typedef struct {
    char cmd[SIM_CMD_LEN];
    int tag;
    int timeout_ms;
} script_step;

typedef struct {
    int64_t id;
    char refs[64];
    int live;
} report_slot;

#define MMS_Q 4
#define MMS_URL 480

typedef struct {
    int bring;
    int kind;
    int nindex;
    int indexes[SIM_PARTS_MAX];
    char peer[SIM_NUM_MAX];
    char url[MMS_URL];
} mms_job;

struct session {
    platform io;
    app_config cfg;
    store *db;
    at_engine *at;
    mm_lease lease;
    int fd;
    int gnss_fd;
    int pcm_fd;
    uint8_t pcm_mic[320];
    int pcm_mic_have;
    int pcm_on;
    int gnss_running;
    int pcm_running;
    int vm_on;
    int vm_seq;
    size_t vm_bytes;
    wav_file *vm;
    char vm_path[SIM_PATH_MAX];
    pthread_mutex_t mu;
    int phase;
    int act;
    script_step script[SCRIPT_MAX];
    script_step saved[SCRIPT_MAX];
    int script_n;
    int script_i;
    int saved_n;
    int saved_i;
    int has_saved;
    int pin_wait;
    char payload[SIM_BODY_MAX];
    int payload_len;
    int payload_sent;
    uint8_t *stage;
    size_t stage_len;
    int stage_at;
    sim_request reqs[REQ_Q];
    int req_head;
    int req_tail;
    int req_count;
    session_event evs[EV_Q];
    int ev_head;
    int ev_tail;
    int ev_count;
    int ev_dropped;
    session_info info;
    sms_assembly assembly;
    int inbox[INBOX_MAX];
    int inbox_n;
    int delq[MAINT_MAX];
    int del_n;
    report_slot reports[8];
    char at_path[SIM_PATH_MAX];
    char gnss_path[SIM_PATH_MAX];
    char pcm_path[SIM_PATH_MAX];
    char netdev[32];
    char inhibit[SIM_PATH_MAX];
    char focus_peer[SIM_NUM_MAX];
    int call_focused;
    int call_ok_active;
    int call_refresh;
    int ceer_arm;
    int clcc_saw_held;
    int clcc_saw_wait;
    char clcc_wait_num[SIM_NUM_MAX];
    char call_result_pending[16];
    int usb_arm;
    int usb_reg;
    int usb_hold;
    int pcm_reg_ok;
    int voice_reg_out;
    int voice_reg_on;
    char sms_hex[SIM_PARTS_MAX][400];
    int sms_mrs[SIM_PARTS_MAX];
    int sms_parts;
    int sms_part;
    int sms_mr_cur;
    int sms_failed;
    int64_t sms_id;
    char sms_peer[SIM_NUM_MAX];
    int modem_index;
    int expect_pdu;
    int sync_step;
    int sync_mem;
    store_contact *snap;
    int snap_n;
    int data_goal;
    int data_internal_goal;
    int netopen_probe;
    int cgact_probe;
    int internal_kind;
    int status_queued;
    int cip_links_pending;
    int call_notified;
    int xfer_mail;
    int xfer_saw_c;
    int64_t xfer_size;
    int64_t xfer_free;
    char xfer_path[SIM_PATH_MAX];
    size_t http_cap;
    int http_store_fail;
    int gps_goal;
    int want_transparent;
    int listen_note;
    char *http;
    size_t http_len;
    int http_overflow;
    char *sock_log;
    size_t sock_len;
    int64_t backoff_until;
    int backoff_step;
    int64_t next_status;
    int64_t next_gps;
    int search_on;
    char search_pat[256];
    unsigned rev;
    int mms_on;
    int mms_fetch;
    int mms_post;
    int mms_step;
    int mms_bring;
    int mms_kind;
    int mms_stored;
    int mms_seq;
    int mms_nindex;
    int mms_indexes[SIM_PARTS_MAX];
    char mms_peer[SIM_NUM_MAX];
    char mms_url[MMS_URL];
    int64_t mms_id;
    int mms_q_n;
    mms_job mms_q[MMS_Q];
    uint8_t *mms_body;
    size_t mms_body_len;
    int mms_body_at;
    int svc_note;
    int svc_kind;
    int svc_code;
    char svc_text[192];
    int radio_set;
    int radio_set_online;
    int net_set;
    int net_set_mode;
    char imsi[16];
    int saw_operator;
    int keep_apn;
    int keep_mmsc;
    int keep_proxy;
    int keep_mailbox;
};

static const int k_backoff[] = {1000, 2000, 4000, 8000, 15000};
static int silent_reset_used;

static const char *k_pause =
    "Transparent mode seizes the AT port. Send +++ to leave it. "
    "SMS, calls, data-mode changes, GNSS, USSD, HTTP, FTP, and mail stay paused until then.";

static void emit(session *s, int kind, const char *text, const char *extra, int code, int n1, int64_t id);
static void free_mms_body(session *s);
static void mms_mark_failed(session *s, const char *err);
static void stop_gnss_thread(session *s);
static void stop_pcm_thread(session *s);
static void start_pcm_thread(session *s);
static void sync_gnss_thread(session *s);
static void sync_pcm_thread(session *s);
static void go_ready(session *s);
static void drop_link(session *s, const char *msg);
static sim_status send_step(session *s);
static void begin_connect(session *s);
static void finish_sms(session *s);
static void script_finished(session *s);
static sim_status load_stage(session *s, const char *path);
static int begin_filled(session *s, int act);
static void adopt_list(session *s, const cmd_list *list, int timeout_ms);
static int start_mms_http(session *s);
static int start_mms_down(session *s);
static void mms_store_fallback(session *s, const char *err);

static void bump_rev(session *s) {
    pthread_mutex_lock(&s->mu);
    s->rev++;
    pthread_mutex_unlock(&s->mu);
}

static void emit_in(session *s, int kind, const char *text, const char *extra, int code, int n1, int64_t id) {
    session_event *ev;
    s->rev++;
    if (s->ev_count >= EV_Q) {
        s->ev_dropped++;
        return;
    }
    ev = &s->evs[s->ev_tail];
    memset(ev, 0, sizeof *ev);
    ev->kind = kind;
    if (text != NULL) {
        sim_copy(ev->text, sizeof ev->text, text);
    }
    if (extra != NULL) {
        sim_copy(ev->extra, sizeof ev->extra, extra);
    }
    ev->code = code;
    ev->n1 = n1;
    ev->id = id;
    s->ev_tail = (s->ev_tail + 1) % EV_Q;
    s->ev_count++;
}

static void emit(session *s, int kind, const char *text, const char *extra, int code, int n1, int64_t id) {
    pthread_mutex_lock(&s->mu);
    emit_in(s, kind, text, extra, code, n1, id);
    pthread_mutex_unlock(&s->mu);
}

static int pop_event(session *s, session_event *ev) {
    int ok;
    pthread_mutex_lock(&s->mu);
    if (s->ev_count <= 0) {
        pthread_mutex_unlock(&s->mu);
        return 0;
    }
    *ev = s->evs[s->ev_head];
    s->ev_head = (s->ev_head + 1) % EV_Q;
    s->ev_count--;
    ok = 1;
    pthread_mutex_unlock(&s->mu);
    return ok;
}

static void iso_now(session *s, char *buf, size_t n) {
    if (s->io.iso_utc != NULL) {
        s->io.iso_utc(s->io.ctx, buf, n);
        return;
    }
    sim_copy(buf, n, "");
}

static void log_msg(session *s, const char *msg) {
    if (s->cfg.log_path[0] == '\0' || s->io.append_file == NULL) {
        return;
    }
    log_append(&s->io, s->cfg.log_path, "info", msg);
}

static void tool_clear(session *s) {
    s->info.last_tool[0] = '\0';
}

static void tool_line(session *s, const char *text) {
    size_t used;
    size_t add;
    if (text == NULL || text[0] == '\0') {
        return;
    }
    used = strlen(s->info.last_tool);
    add = strlen(text);
    if (used + add + 2 >= sizeof s->info.last_tool) {
        return;
    }
    if (used > 0) {
        s->info.last_tool[used++] = '\n';
    }
    memcpy(s->info.last_tool + used, text, add + 1);
}

static void remember_unsupported(session *s, const char *cmd) {
    size_t used = strlen(s->info.unsupported);
    size_t add;
    if (cmd == NULL) {
        return;
    }
    add = strlen(cmd);
    if (used == 0) {
        sim_copy(s->info.unsupported, sizeof s->info.unsupported, cmd);
        return;
    }
    if (used + add + 2 >= sizeof s->info.unsupported) {
        return;
    }
    s->info.unsupported[used++] = ' ';
    memcpy(s->info.unsupported + used, cmd, add + 1);
}

static int tag_of(const char *cmd) {
    if (sim_has(cmd, "HTTPREAD")) {
        return TAG_HTTPREAD;
    }
    if (sim_has(cmd, "CGPADDR") || sim_has(cmd, "IPADDR")) {
        return TAG_CGPADDR;
    }
    if (sim_has(cmd, "CGPSINFO")) {
        return TAG_CGPS;
    }
    if (sim_has(cmd, "CUSD")) {
        return TAG_CUSD;
    }
    if (sim_has(cmd, "CPBR")) {
        return TAG_CPBR;
    }
    if (sim_has(cmd, "CMGR")) {
        return TAG_CMGR;
    }
    if (sim_has(cmd, "CMGL")) {
        return TAG_CMGL;
    }
    if (sim_has(cmd, "CMGS")) {
        return TAG_CMGS;
    }
    if (sim_has(cmd, "CPIN")) {
        return TAG_CPIN;
    }
    if (sim_has(cmd, "CNUM")) {
        return TAG_CNUM;
    }
    if (sim_has(cmd, "=?")) {
        return TAG_PROBE;
    }
    return TAG_NONE;
}

static int current_tag(const session *s) {
    if (s->script_i < 0 || s->script_i >= s->script_n) {
        return TAG_NONE;
    }
    return s->script[s->script_i].tag;
}

static void free_stage(session *s) {
    sim_free(s->stage);
    s->stage = NULL;
    s->stage_len = 0;
    s->stage_at = -1;
}

static void free_mms_body(session *s) {
    sim_free(s->mms_body);
    s->mms_body = NULL;
    s->mms_body_len = 0;
    s->mms_body_at = -1;
}

static void mms_mark_failed(session *s, const char *err) {
    if (s->db != NULL && s->mms_id > 0) {
        store_update_message(s->db, s->mms_id, "failed", "");
    }
    emit(s, EV_ERROR, err != NULL && err[0] != '\0' ? err : "Modem command failed", NULL, 0, 0, 0);
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->mms_id);
    free_mms_body(s);
    s->mms_post = 0;
}

static void free_snap(session *s) {
    sim_free(s->snap);
    s->snap = NULL;
    s->snap_n = 0;
}

static void commands_reset(session *s) {
    if (s->pin_wait && !s->has_saved && s->script_i < s->script_n) {
        memcpy(s->saved, s->script, sizeof s->saved);
        s->saved_n = s->script_n;
        s->saved_i = s->script_i;
        s->has_saved = 1;
    }
    s->script_n = 0;
    s->script_i = 0;
    s->payload_len = 0;
    s->payload_sent = 0;
    s->stage_at = -1;
}

static int script_add(session *s, const char *cmd, int tag, int timeout_ms) {
    script_step *step;
    if (cmd == NULL || cmd[0] == '\0' || s->script_n >= SCRIPT_MAX) {
        return -1;
    }
    if (strlen(cmd) >= SIM_CMD_LEN) {
        return -1;
    }
    step = &s->script[s->script_n];
    memset(step, 0, sizeof *step);
    sim_copy(step->cmd, sizeof step->cmd, cmd);
    step->tag = tag;
    step->timeout_ms = timeout_ms;
    s->script_n++;
    return 0;
}

static int script_add_auto(session *s, const char *cmd, int timeout_ms) {
    return script_add(s, cmd, tag_of(cmd), timeout_ms);
}

static void go_ready(session *s) {
    s->phase = PH_READY;
    s->act = ACT_NONE;
    s->script_n = 0;
    s->script_i = 0;
    s->payload_len = 0;
    s->payload_sent = 0;
    s->call_ok_active = 0;
    s->call_refresh = 0;
    s->voice_reg_out = 0;
    s->svc_note = 0;
    s->svc_kind = 0;
    s->svc_code = 0;
    s->svc_text[0] = '\0';
    {
        int i;
        for (i = 0; i < SCRIPT_MAX; i++) {
            if (sim_has(s->script[i].cmd, "CLCK")) {
                memset(s->script[i].cmd, 0, sizeof s->script[i].cmd);
            }
        }
    }
}

static void close_quiet(session *s) {
    stop_gnss_thread(s);
    stop_pcm_thread(s);
    if (s->fd >= 0 && s->io.serial_close != NULL) {
        s->io.serial_close(s->io.ctx, s->fd);
    }
    s->fd = -1;
    if (s->gnss_fd >= 0 && s->io.serial_close != NULL) {
        s->io.serial_close(s->io.ctx, s->gnss_fd);
    }
    s->gnss_fd = -1;
    if (s->pcm_fd >= 0 && s->io.serial_close != NULL) {
        s->io.serial_close(s->io.ctx, s->pcm_fd);
    }
    s->pcm_fd = -1;
    if (s->pcm_on && s->io.pcm_close != NULL) {
        s->io.pcm_close(s->io.ctx);
    }
    s->pcm_on = 0;
    if (s->at != NULL) {
        at_set_transparent(s->at, 0);
        at_bind(s->at, -1);
    }
    mm_release(&s->io, &s->lease);
    s->info.paused = 0;
    s->want_transparent = 0;
    s->usb_arm = 0;
    s->usb_reg = 0;
    s->usb_hold = 0;
    s->pcm_reg_ok = 0;
    s->voice_reg_out = 0;
    s->voice_reg_on = 0;
}

static void arm_backoff(session *s) {
    int step = s->backoff_step;
    int64_t now = 0;
    if (step > 4) {
        step = 4;
    }
    if (step < 0) {
        step = 0;
    }
    if (s->io.mono_ms != NULL) {
        now = s->io.mono_ms(s->io.ctx);
    }
    s->backoff_until = now + k_backoff[step];
    if (s->backoff_step < 4) {
        s->backoff_step++;
    }
    s->phase = PH_BACKOFF;
    s->act = ACT_NONE;
    s->script_n = 0;
    s->script_i = 0;
}

static void drop_link(session *s, const char *msg) {
    const char *text = (msg != NULL && msg[0] != '\0') ? msg : "Modem disconnected";
    close_quiet(s);
    s->info.connected = 0;
    s->info.data_up = 0;
    s->info.data_internal = 0;
    s->info.gps_on = 0;
    s->pin_wait = 0;
    s->has_saved = 0;
    s->sync_step = 0;
    s->expect_pdu = 0;
    s->inbox_n = 0;
    s->del_n = 0;
    if (s->mms_post && s->db != NULL && s->mms_id > 0) {
        store_update_message(s->db, s->mms_id, "failed", "");
    }
    s->mms_on = 0;
    s->mms_fetch = 0;
    s->mms_post = 0;
    s->mms_q_n = 0;
    s->mms_stored = 0;
    sms_assembly_clear(&s->assembly);
    free_stage(s);
    free_mms_body(s);
    free_snap(s);
    sim_copy(s->info.error, sizeof s->info.error, text);
    arm_backoff(s);
    emit(s, EV_DISCONNECTED, text, NULL, 0, 0, 0);
}

static void fail_action(session *s, const char *msg) {
    int init = s->act == ACT_INIT || !s->info.connected;
    free_stage(s);
    free_snap(s);
    s->sync_step = 0;
    if (s->act == ACT_SMS_SEND) {
        s->sms_failed = 1;
        finish_sms(s);
        return;
    }
    if (s->act == ACT_MMS) {
        if (s->mms_post) {
            mms_mark_failed(s, msg != NULL ? msg : "Modem command failed");
        } else if (!s->mms_stored) {
            mms_store_fallback(s, msg != NULL ? msg : "Modem command failed");
        }
        s->mms_on = 0;
        s->mms_fetch = 0;
        s->mms_post = 0;
        go_ready(s);
        return;
    }
    if (init && s->act == ACT_INIT) {
        drop_link(s, msg);
        return;
    }
    if (!s->info.connected && s->phase != PH_READY) {
        drop_link(s, msg);
        return;
    }
    emit(s, EV_ERROR, msg != NULL ? msg : "Modem command failed", NULL, 0, 0, 0);
    go_ready(s);
}

static sim_status write_raw(session *s, const void *data, size_t n) {
    const char *bytes = data;
    size_t off = 0;
    if (s->io.serial_write == NULL || s->fd < 0) {
        return SIM_ERR;
    }
    while (off < n) {
        int wrote = s->io.serial_write(s->io.ctx, s->fd, bytes + off, n - off);
        if (wrote < 0 || (size_t)wrote > n - off || wrote == 0) {
            return SIM_ERR;
        }
        off += (size_t)wrote;
    }
    return SIM_OK;
}

static sim_status send_step(session *s) {
    script_step *step;
    sim_status st;
    if (s->script_i >= s->script_n) {
        script_finished(s);
        return SIM_OK;
    }
    step = &s->script[s->script_i];
    s->phase = PH_WAIT;
    s->payload_sent = 0;
    st = at_command(s->at, step->cmd, step->timeout_ms);
    if (st != SIM_OK) {
        fail_action(s, "AT command was rejected");
        return st;
    }
    return SIM_OK;
}

static void advance(session *s) {
    s->script_i++;
    send_step(s);
}

static void restore_saved(session *s) {
    if (!s->has_saved) {
        return;
    }
    memcpy(s->script, s->saved, sizeof s->script);
    s->script_n = s->saved_n;
    s->script_i = s->saved_i;
    s->has_saved = 0;
}

static int queue_push(int *q, int *n, int max, int value) {
    if (value < 0 || *n >= max) {
        return -1;
    }
    q[*n] = value;
    (*n)++;
    return 0;
}

static int queue_pop(int *q, int *n) {
    int value;
    int i;
    if (*n <= 0) {
        return -1;
    }
    value = q[0];
    for (i = 1; i < *n; i++) {
        q[i - 1] = q[i];
    }
    (*n)--;
    return value;
}

static int refs_have(const char *refs, int mr) {
    const char *p = refs;
    if (refs == NULL) {
        return 0;
    }
    while (*p != '\0') {
        char *end = NULL;
        long value = strtol(p, &end, 10);
        if (end == p) {
            return 0;
        }
        if (value == mr) {
            return 1;
        }
        if (*end == ',') {
            p = end + 1;
            continue;
        }
        return 0;
    }
    return 0;
}

static void contact_label(session *s, const char *number, char *out, size_t n) {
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

static void http_reset(session *s) {
    s->http_len = 0;
    s->http_overflow = 0;
    s->http_store_fail = 0;
    if (s->http != NULL) {
        s->http[0] = '\0';
    }
}

static void http_fail_store(session *s) {
    if (s->http_store_fail) {
        return;
    }
    s->http_store_fail = 1;
    emit(s, EV_ERROR, "HTTP response could not be stored", NULL, 0, 0, 0);
}

static void http_append_bytes(session *s, const void *data, size_t n) {
    size_t need;
    if (data == NULL || n == 0 || s->http_store_fail) {
        return;
    }
    need = s->http_len + n + 1;
    if (s->http_cap < need) {
        size_t cap = s->http_cap == 0 ? 4096 : s->http_cap;
        char *next;
        while (cap < need) {
            if (cap > ((size_t)-1) / 2) {
                http_fail_store(s);
                return;
            }
            cap *= 2;
        }
        next = sim_alloc(cap);
        if (next == NULL) {
            http_fail_store(s);
            return;
        }
        if (s->http != NULL && s->http_len > 0) {
            memcpy(next, s->http, s->http_len);
        }
        sim_free(s->http);
        s->http = next;
        s->http_cap = cap;
    }
    memcpy(s->http + s->http_len, data, n);
    s->http_len += n;
    s->http[s->http_len] = '\0';
    if (s->http_len > (size_t)SIM_HTTP_SHOW) {
        s->http_overflow = 1;
    }
}

static void http_append(session *s, const char *text) {
    if (text == NULL || sim_has(text, "+HTTPREAD:")) {
        return;
    }
    http_append_bytes(s, text, strlen(text));
}

static void transcript_add(session *s, const char *text, size_t n) {
    size_t keep;
    if (text == NULL || n == 0) {
        return;
    }
    if (s->sock_log == NULL) {
        s->sock_log = sim_alloc(65536);
        if (s->sock_log == NULL) {
            return;
        }
        s->sock_len = 0;
    }
    if (n >= 65535) {
        text += n - 65535;
        n = 65535;
        s->sock_len = 0;
    }
    if (s->sock_len + n >= 65535) {
        keep = 65535 - n - 1;
        memmove(s->sock_log, s->sock_log + (s->sock_len - keep), keep);
        s->sock_len = keep;
    }
    memcpy(s->sock_log + s->sock_len, text, n);
    s->sock_len += n;
    s->sock_log[s->sock_len] = '\0';
}

#define VM_MAX_BYTES 960000u

static void commit_voicemail(session *s) {
    wav_file *file;
    size_t bytes;
    char path[SIM_PATH_MAX];
    char when[40];
    const char *peer;
    int on;
    file = s->vm;
    bytes = s->vm_bytes;
    on = s->vm_on;
    sim_copy(path, sizeof path, s->vm_path);
    s->vm = NULL;
    s->vm_bytes = 0;
    s->vm_on = 0;
    s->vm_path[0] = '\0';
    if (!on && file == NULL) {
        return;
    }
    if (file != NULL) {
        (void)wav_finish(file);
    }
    if (bytes == 0) {
        if (path[0] != '\0') {
            (void)remove(path);
        }
        emit(s, EV_ERROR, "Voicemail was empty", NULL, 0, 0, 0);
        return;
    }
    peer = s->info.call_peer[0] != '\0' ? s->info.call_peer : "unknown";
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    if (s->db == NULL || store_add_voicemail(s->db, peer, path, when, NULL) != SIM_OK) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
}

static void arm_voicemail(session *s) {
    char dir[SIM_PATH_MAX];
    char path[SIM_PATH_MAX];
    int64_t stamp = 0;
    int n;
    if (s->vm != NULL) {
        (void)wav_finish(s->vm);
        s->vm = NULL;
    }
    s->vm_bytes = 0;
    s->vm_on = 0;
    s->vm_path[0] = '\0';
    if (s->cfg.data_dir[0] == '\0') {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    n = snprintf(dir, sizeof dir, "%s/voicemail", s->cfg.data_dir);
    if (n < 0 || (size_t)n >= sizeof dir) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    if (s->io.mkdirs != NULL && s->io.mkdirs(s->io.ctx, dir, 0700) != 0) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    if (s->io.mono_ms != NULL) {
        stamp = s->io.mono_ms(s->io.ctx);
    }
    s->vm_seq++;
    n = snprintf(path, sizeof path, "%s/%lld-%d.wav", dir, (long long)stamp, s->vm_seq);
    if (n < 0 || (size_t)n >= sizeof path) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    s->vm = wav_create(path);
    if (s->vm == NULL) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    sim_copy(s->vm_path, sizeof s->vm_path, path);
    s->vm_on = 1;
}

static void close_pcm_port(session *s) {
    stop_pcm_thread(s);
    if (s->pcm_fd >= 0 && s->io.serial_close != NULL) {
        s->io.serial_close(s->io.ctx, s->pcm_fd);
    }
    s->pcm_fd = -1;
    if (s->pcm_on && s->io.pcm_close != NULL) {
        s->io.pcm_close(s->io.ctx);
    }
    s->pcm_on = 0;
    s->pcm_mic_have = 0;
}

static void finish_call(session *s, const char *result) {
    char when[40];
    char why[16];
    sim_copy(why, sizeof why, result != NULL && result[0] != '\0' ? result : "ended");
    if (s->info.call_id <= 0 && s->db != NULL) {
        int64_t id = 0;
        iso_now(s, when, sizeof when);
        if (store_add_call(s->db, s->info.call_peer, s->info.call_state == 3 ? "out" : "in", "ringing", when, &id) ==
            SIM_OK) {
            s->info.call_id = id;
        }
    }
    iso_now(s, when, sizeof when);
    if (s->db != NULL && s->info.call_id > 0) {
        store_finish_call(s->db, s->info.call_id, why, when);
    }
    close_pcm_port(s);
    commit_voicemail(s);
    s->pcm_reg_ok = 0;
    s->usb_arm = 0;
    s->usb_hold = 1;
    s->info.call_state = 0;
    s->info.call_answered = 0;
    s->info.call_id = 0;
    s->info.call_muted = 0;
    s->info.call_speaker_muted = 0;
    s->info.call_held = 0;
    s->info.call_waiting[0] = '\0';
    s->call_notified = 0;
    s->ceer_arm = 0;
    s->call_refresh = 0;
    s->clcc_saw_held = 0;
    s->clcc_saw_wait = 0;
    s->clcc_wait_num[0] = '\0';
    s->call_result_pending[0] = '\0';
    emit(s, EV_CALL, s->info.call_peer, why, 0, 0, 0);
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
}

static void open_pcm(session *s) {
    int fd = -1;
    if (!s->cfg.audio_pi || s->pcm_path[0] == '\0' || s->pcm_fd >= 0) {
        return;
    }
    if (s->io.serial_open == NULL || s->io.serial_open(s->io.ctx, s->pcm_path, s->cfg.baud, &fd) != 0 || fd < 0) {
        emit(s, EV_ERROR, "PCM node is missing; leaving the headset jack", NULL, 0, 0, 0);
        return;
    }
    s->pcm_fd = fd;
    if (s->io.pcm_open != NULL &&
        s->io.pcm_open(s->io.ctx, audio_device_name(s->cfg.playback), audio_device_name(s->cfg.capture)) == 0) {
        s->pcm_on = 1;
    }
}

static void start_call_pcm(session *s) {
    if (!s->pcm_reg_ok || s->usb_hold || s->info.call_state != 2) {
        return;
    }
    open_pcm(s);
    start_pcm_thread(s);
}

static void call_active(session *s) {
    s->info.call_state = 2;
    s->info.call_answered = 1;
    start_call_pcm(s);
    emit(s, EV_CALL, s->info.call_peer, NULL, 0, 2, s->info.call_id);
}

static void on_status_report(session *s, const pdu_message *msg) {
    int i;
    for (i = 0; i < 8; i++) {
        char status[16];
        if (!s->reports[i].live || !refs_have(s->reports[i].refs, msg->mr)) {
            continue;
        }
        if (sms_refs_apply(s->reports[i].refs, sizeof s->reports[i].refs, msg->mr, msg->status_ok, status,
                           sizeof status) != SIM_OK) {
            continue;
        }
        if (s->db != NULL) {
            store_update_message(s->db, s->reports[i].id, status, s->reports[i].refs);
        }
        if (sim_eq(status, "delivered") || sim_eq(status, "failed")) {
            s->reports[i].live = 0;
        }
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->reports[i].id);
        return;
    }
}

static void mms_queue_delete(session *s) {
    int i;
    if (s->sync_mem == 2) {
        s->mms_nindex = 0;
        return;
    }
    for (i = 0; i < s->mms_nindex; i++) {
        queue_push(s->delq, &s->del_n, MAINT_MAX, s->mms_indexes[i]);
    }
    s->mms_nindex = 0;
}

static void mms_note(session *s, const char *body) {
    char who[SIM_NAME_MAX];
    char line[128];
    int focused = numbers_same(s->focus_peer, s->mms_peer);
    if (s->db != NULL) {
        store_set_unread(s->db, s->mms_peer, focused ? 0 : 1);
    }
    log_sms_line(s->mms_peer, body != NULL ? strlen(body) : 0, line, sizeof line);
    log_msg(s, line);
    if (notify_should(focused)) {
        contact_label(s, s->mms_peer, who, sizeof who);
        emit(s, EV_NOTIFY, who, s->mms_peer, 0, 0, s->mms_id);
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
}

static void mms_store_fallback(session *s, const char *err) {
    char when[40];
    const char *why = err != NULL && err[0] != '\0' ? err : "Picture message";
    if (s->mms_stored) {
        return;
    }
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    if (s->db == NULL || s->mms_peer[0] == '\0' ||
        store_add_message(s->db, s->mms_peer, "in", "Picture message", when, "received", 1, "", &s->mms_id) != SIM_OK) {
        emit(s, EV_ERROR, why, NULL, 0, 0, 0);
        return;
    }
    s->mms_stored = 1;
    mms_queue_delete(s);
    emit(s, EV_ERROR, why, NULL, 0, 0, 0);
    mms_note(s, "Picture message");
}

static void mms_store_picture(session *s, const char *body, const char *image, const char *err) {
    char when[40];
    const char *use_image = image != NULL ? image : "";
    if (s->mms_stored) {
        return;
    }
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    if (s->db == NULL || s->mms_peer[0] == '\0' || body == NULL || body[0] == '\0' ||
        store_add_mms(s->db, s->mms_peer, body, use_image, when, &s->mms_id) != SIM_OK) {
        mms_store_fallback(s, err != NULL && err[0] != '\0' ? err : "Could not save the picture");
        return;
    }
    s->mms_stored = 1;
    mms_queue_delete(s);
    if (err != NULL && err[0] != '\0') {
        emit(s, EV_ERROR, err, NULL, 0, 0, 0);
    }
    mms_note(s, body);
}

static int save_picture(session *s, const uint8_t *img, size_t n, int kind, char *path, size_t path_n) {
    char dir[SIM_PATH_MAX];
    const char *ext = "gif";
    int64_t stamp = 0;
    int wrote;
    FILE *fp;
    if (kind == MMS_IMG_JPEG) {
        ext = "jpg";
    } else if (kind == MMS_IMG_PNG) {
        ext = "png";
    }
    if (s->cfg.data_dir[0] == '\0' || img == NULL || n == 0 || path == NULL || path_n == 0) {
        return -1;
    }
    wrote = snprintf(dir, sizeof dir, "%s/pictures", s->cfg.data_dir);
    if (wrote < 0 || (size_t)wrote >= sizeof dir) {
        return -1;
    }
    if (s->io.mkdirs != NULL && s->io.mkdirs(s->io.ctx, dir, 0700) != 0) {
        return -1;
    }
    if (s->io.mono_ms != NULL) {
        stamp = s->io.mono_ms(s->io.ctx);
    }
    s->mms_seq++;
    wrote = snprintf(path, path_n, "%s/%lld-%d.%s", dir, (long long)stamp, s->mms_seq, ext);
    if (wrote < 0 || (size_t)wrote >= path_n) {
        return -1;
    }
    if (s->io.write_file != NULL) {
        return s->io.write_file(s->io.ctx, path, img, n, 0600) == 0 ? 0 : -1;
    }
    fp = fopen(path, "wb");
    if (fp == NULL) {
        return -1;
    }
    if (fwrite(img, 1, n, fp) != n) {
        fclose(fp);
        remove(path);
        return -1;
    }
    if (fclose(fp) != 0) {
        remove(path);
        return -1;
    }
    chmod(path, 0600);
    return 0;
}

static void mms_finish_http(session *s) {
    mms_picture pic;
    char path[SIM_PATH_MAX];
    path[0] = '\0';
    if (s->mms_stored) {
        return;
    }
    if (s->http == NULL || s->http_len == 0 || mms_retrieve((const uint8_t *)s->http, s->http_len, &pic) != SIM_OK) {
        mms_store_fallback(s, "Could not read the picture message");
        return;
    }
    if (pic.image != NULL && pic.image_len > 0 &&
        save_picture(s, pic.image, pic.image_len, pic.image_kind, path, sizeof path) != 0) {
        mms_store_picture(s, pic.text, "", "Could not save the picture");
        return;
    }
    mms_store_picture(s, pic.text, path, NULL);
}

static void mms_take_indexes(session *s, const int *indexes, int nindex) {
    int i;
    s->mms_nindex = 0;
    if (indexes == NULL || nindex <= 0) {
        return;
    }
    if (nindex > SIM_PARTS_MAX) {
        nindex = SIM_PARTS_MAX;
    }
    for (i = 0; i < nindex; i++) {
        s->mms_indexes[i] = indexes[i];
    }
    s->mms_nindex = nindex;
}

static void mms_enqueue(session *s, int bring, int kind, const char *url) {
    mms_job *job;
    if (s->mms_q_n >= MMS_Q) {
        mms_store_fallback(s, "Picture message");
        return;
    }
    job = &s->mms_q[s->mms_q_n];
    memset(job, 0, sizeof(*job));
    job->bring = bring;
    job->kind = kind;
    job->nindex = s->mms_nindex;
    if (s->mms_nindex > 0) {
        memcpy(job->indexes, s->mms_indexes, (size_t)s->mms_nindex * sizeof job->indexes[0]);
    }
    sim_copy(job->peer, sizeof job->peer, s->mms_peer);
    sim_copy(job->url, sizeof job->url, url);
    s->mms_q_n++;
    s->mms_nindex = 0;
}

static int start_mms_http(session *s) {
    cmd_list list;
    sim_status st;
    commands_reset(s);
    http_reset(s);
    s->mms_fetch = 1;
    s->mms_step = 2;
    st = http_form("GET", s->mms_url, NULL, NULL, &list);
    if (st != SIM_OK) {
        s->mms_fetch = 0;
        mms_store_fallback(s, st == SIM_TRUNCATED ? "HTTP body is too long" : "HTTP request was rejected");
        return -1;
    }
    adopt_list(s, &list, 60000);
    return begin_filled(s, ACT_MMS) == 0 ? 0 : -1;
}

static int start_mms_down(session *s) {
    cmd_list list;
    commands_reset(s);
    s->mms_fetch = 0;
    s->mms_step = 3;
    if (data_down_plan(s->mms_kind, &list) != SIM_OK) {
        return -1;
    }
    adopt_list(s, &list, 30000);
    return begin_filled(s, ACT_MMS) == 0 ? 0 : -1;
}

static int mms_finish_send(session *s) {
    int ok = 0;
    if (s->http != NULL && s->http_len > 0 && mms_send_status((const uint8_t *)s->http, s->http_len) == SIM_OK) {
        ok = 1;
    }
    if (s->db != NULL && s->mms_id > 0) {
        store_update_message(s->db, s->mms_id, ok ? "sent" : "failed", "");
    }
    if (!ok) {
        emit(s, EV_ERROR, "Picture was rejected", NULL, 0, 0, 0);
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->mms_id);
    free_mms_body(s);
    s->mms_post = 0;
    return ok;
}

static int start_mms_post(session *s) {
    cmd_list list;
    sim_status st;
    const char *why;
    int rc;
    if (s->mms_body == NULL || s->mms_body_len == 0 || s->mms_body_len > 300u * 1024u) {
        mms_mark_failed(s, "The picture is too large");
        return -1;
    }
    commands_reset(s);
    http_reset(s);
    s->mms_post = 1;
    s->mms_fetch = 0;
    s->mms_step = 2;
    st = http_form_body("POST", s->cfg.mmsc, "application/vnd.wap.mms-message", s->mms_body, (int)s->mms_body_len,
                        s->cfg.mms_proxy, &list);
    if (st != SIM_OK) {
        why = (s->cfg.mms_proxy[0] != '\0') ? "MMS proxy is not valid" : "HTTP request was rejected";
        mms_mark_failed(s, why);
        return -1;
    }
    adopt_list(s, &list, 60000);
    s->mms_body_at = list.prompt;
    log_msg(s, s->cfg.mmsc);
    rc = begin_filled(s, ACT_MMS);
    if (rc != 0 && s->mms_post) {
        mms_mark_failed(s, "Could not build the picture");
    }
    return rc == 0 ? 0 : -1;
}

static void mms_begin_job(session *s, const mms_job *job) {
    cmd_list list;
    s->mms_on = 1;
    s->mms_stored = 0;
    s->mms_fetch = 0;
    s->mms_bring = job->bring;
    s->mms_kind = job->kind;
    s->mms_id = 0;
    sim_copy(s->mms_peer, sizeof s->mms_peer, job->peer);
    sim_copy(s->mms_url, sizeof s->mms_url, job->url);
    mms_take_indexes(s, job->indexes, job->nindex);
    if (job->bring) {
        if (data_up_plan(&s->cfg, job->kind, &list) != SIM_OK) {
            mms_store_fallback(s, "Could not build the data commands");
            s->mms_on = 0;
            return;
        }
        commands_reset(s);
        http_reset(s);
        s->mms_step = 1;
        adopt_list(s, &list, 60000);
        if (begin_filled(s, ACT_MMS) != 0 && !s->mms_stored) {
            mms_store_fallback(s, "AT command was rejected");
            s->mms_on = 0;
        }
        return;
    }
    if (start_mms_http(s) != 0) {
        s->mms_on = 0;
    }
}

static void try_mms(session *s) {
    mms_job job;
    if (s->mms_on || s->mms_q_n <= 0) {
        return;
    }
    if (s->phase != PH_READY || !s->info.connected || s->pin_wait || s->info.paused) {
        return;
    }
    if (s->req_count > 0 || (s->at != NULL && at_busy(s->at))) {
        return;
    }
    job = s->mms_q[0];
    if (s->mms_q_n > 1) {
        memmove(&s->mms_q[0], &s->mms_q[1], (size_t)(s->mms_q_n - 1) * sizeof s->mms_q[0]);
    }
    s->mms_q_n--;
    mms_begin_job(s, &job);
}

static void begin_picture(session *s, const pdu_message *msg, const int *indexes, int nindex) {
    char url[MMS_URL];
    char from[64];
    char norm[SIM_NUM_MAX];
    int bring;
    mms_take_indexes(s, indexes, nindex);
    s->mms_stored = 0;
    s->mms_id = 0;
    url[0] = '\0';
    from[0] = '\0';
    if (mms_notification(msg->ud_raw, (size_t)msg->ud_raw_len, url, sizeof url, from, sizeof from) != SIM_OK ||
        url[0] == '\0') {
        sim_copy(s->mms_peer, sizeof s->mms_peer, msg->number);
        mms_store_fallback(s, "Could not read the picture message");
        return;
    }
    if (number_normalize(from, norm, sizeof norm) == SIM_OK) {
        sim_copy(s->mms_peer, sizeof s->mms_peer, norm);
    } else {
        sim_copy(s->mms_peer, sizeof s->mms_peer, msg->number);
    }
    if (s->mms_peer[0] == '\0') {
        return;
    }
    if (s->info.data_up && !s->info.data_internal) {
        mms_store_fallback(s, "Start the modem data stack first");
        return;
    }
    if (!s->info.data_internal && s->internal_kind != 1 && s->internal_kind != 2) {
        mms_store_fallback(s, "This modem does not support that tool");
        return;
    }
    bring = s->info.data_internal ? 0 : 1;
    mms_enqueue(s, bring, s->internal_kind, url);
}

static void on_deliver(session *s, const pdu_message *msg) {
    char text[SIM_BODY_MAX];
    int indexes[SIM_PARTS_MAX];
    int nindex = 0;
    int assembled;
    int i;
    assembled = sms_assemble(&s->assembly, msg, s->modem_index, text, sizeof text, indexes, &nindex);
    s->modem_index = -1;
    if (assembled == SMS_NEED) {
        return;
    }
    if (assembled != SMS_DONE) {
        emit(s, EV_ERROR, "A multipart SMS was dropped", NULL, 0, 0, 0);
        return;
    }
    if (!msg->has_concat && mms_is_notification(msg->ud_raw, (size_t)msg->ud_raw_len, msg->dest_port)) {
        begin_picture(s, msg, indexes, nindex);
        return;
    }
    if (s->db != NULL && msg->number[0] != '\0') {
        char when[40];
        char who[SIM_NAME_MAX];
        char line[128];
        int64_t id = 0;
        int focused = numbers_same(s->focus_peer, msg->number);
        iso_now(s, when, sizeof when);
        if (store_add_message(s->db, msg->number, "in", text, when, "received", 1, "", &id) == SIM_OK) {
            store_set_unread(s->db, msg->number, focused ? 0 : 1);
            log_sms_line(msg->number, strlen(text), line, sizeof line);
            log_msg(s, line);
            if (notify_should(focused)) {
                contact_label(s, msg->number, who, sizeof who);
                emit(s, EV_NOTIFY, who, msg->number, 0, 0, id);
            }
        }
    }
    if (s->sync_mem != 2) {
        for (i = 0; i < nindex; i++) {
            queue_push(s->delq, &s->del_n, MAINT_MAX, indexes[i]);
        }
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
}

static void on_pdu(session *s, const char *hex) {
    pdu_message msg;
    if (pdu_decode(hex, &msg) != SIM_OK) {
        return;
    }
    if (msg.kind == 1) {
        on_status_report(s, &msg);
        return;
    }
    on_deliver(s, &msg);
}

static void on_ring(session *s) {
    if (s->info.call_state != 0) {
        return;
    }
    s->info.call_state = 1;
    s->info.call_answered = 0;
    s->info.call_id = 0;
    s->info.call_peer[0] = '\0';
    s->call_notified = 0;
    emit(s, EV_CALL, "", NULL, 0, 1, 0);
}

static void on_clip(session *s, const char *line) {
    char number[SIM_NUM_MAX];
    char who[SIM_NAME_MAX];
    if (call_clip(line, number, sizeof number) != SIM_OK) {
        return;
    }
    sim_copy(s->info.call_peer, sizeof s->info.call_peer, number);
    if (s->info.call_id == 0 && s->db != NULL && s->info.call_state != 0) {
        char when[40];
        int64_t id = 0;
        const char *dir = s->info.call_state == 3 ? "out" : "in";
        iso_now(s, when, sizeof when);
        if (store_add_call(s->db, number, dir, "ringing", when, &id) == SIM_OK) {
            s->info.call_id = id;
        }
    }
    emit(s, EV_CALL, number, NULL, 0, s->info.call_state, s->info.call_id);
    if (!s->call_notified && notify_should(s->call_focused)) {
        contact_label(s, number, who, sizeof who);
        emit(s, EV_NOTIFY, who, number, 0, 0, 0);
        s->call_notified = 1;
    }
}

static void begin_ceer(session *s, const char *stored) {
    const char *why = stored != NULL && stored[0] != '\0' ? stored : "ended";
    sim_copy(s->call_result_pending, sizeof s->call_result_pending, why);
    s->call_ok_active = 0;
    if (s->ceer_arm || !s->info.connected || s->fd < 0) {
        finish_call(s, why);
        if (s->phase == PH_WAIT) {
            go_ready(s);
        }
        return;
    }
    commands_reset(s);
    if (script_add(s, "AT+CEER", TAG_CEER, 5000) != 0) {
        finish_call(s, why);
        go_ready(s);
        return;
    }
    s->ceer_arm = 1;
    s->act = ACT_CALL;
    s->script_i = 0;
    if (send_step(s) != SIM_OK && s->info.call_state != 0) {
        finish_call(s, why);
        if (s->phase == PH_WAIT) {
            go_ready(s);
        }
    }
}

static void apply_unsolicited_call(session *s, const char *result) {
    const char *stored = result;
    if (sim_eq(result, "ended") && (s->info.call_answered || s->info.call_state == 2)) {
        stored = "answered";
    } else if (sim_eq(result, "ended") && s->info.call_state == 1 && !s->info.call_answered) {
        stored = "missed";
    }
    begin_ceer(s, stored);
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
    n = ints_after(line, "+NETOPEN:", &a, &b);
    if (n >= 1 && a == 1) {
        s->info.data_up = 1;
        s->info.data_internal = 1;
        emit(s, EV_DATA, s->info.data_ip, NULL, 0, 1, 0);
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

static int script_has_pcm(const session *s, int on) {
    int i;
    const char *cmd = pcm_reg_command(on);
    for (i = s->script_i; i < s->script_n; i++) {
        if (i < 0) {
            continue;
        }
        if (sim_eq(s->script[i].cmd, cmd)) {
            return 1;
        }
    }
    return 0;
}

static void on_voice_line(session *s, int kind) {
    if (kind == 1) {
        if (!s->cfg.audio_pi) {
            return;
        }
        if (s->pcm_path[0] == '\0' && s->cfg.pcm_port[0] == '\0') {
            return;
        }
        s->usb_arm = 1;
        s->usb_hold = 0;
        if (s->pcm_reg_ok || s->pcm_running || s->pcm_fd >= 0) {
            return;
        }
        if (s->voice_reg_out && s->voice_reg_on) {
            return;
        }
        if (s->usb_reg == 1) {
            return;
        }
        s->usb_reg = 1;
        return;
    }
    close_pcm_port(s);
    s->usb_hold = 1;
    s->pcm_reg_ok = 0;
    if (s->usb_arm || s->voice_reg_out || s->usb_reg == 1) {
        if (!script_has_pcm(s, 0)) {
            s->usb_reg = 2;
        }
    }
    s->usb_arm = 0;
}

static int take_voice(session *s, const char *line) {
    int kind = call_voice(line);
    if (kind == 0) {
        return 0;
    }
    on_voice_line(s, kind);
    return 1;
}

static void on_ccwa(session *s, const char *line) {
    char number[SIM_NUM_MAX];
    char who[SIM_NAME_MAX];
    if (s->info.call_state != 2) {
        return;
    }
    if (call_waiting_line(line, number, sizeof number) != SIM_OK) {
        return;
    }
    sim_copy(s->info.call_waiting, sizeof s->info.call_waiting, number);
    emit(s, EV_CALL, s->info.call_peer, NULL, 0, 2, s->info.call_id);
    contact_label(s, number, who, sizeof who);
    emit(s, EV_NOTIFY, who, number, 0, 0, 0);
}

static void on_clcc(session *s, const char *line) {
    int stat = -1;
    char number[SIM_NUM_MAX];
    number[0] = '\0';
    if (call_list_line(line, &stat, number, sizeof number) != SIM_OK) {
        return;
    }
    if (stat == 0) {
        if (number[0] != '\0') {
            sim_copy(s->info.call_peer, sizeof s->info.call_peer, number);
        }
        return;
    }
    if (stat == 1) {
        s->clcc_saw_held = 1;
        s->info.call_held = 1;
        return;
    }
    if (stat == 5) {
        s->clcc_saw_wait = 1;
        if (number[0] != '\0') {
            sim_copy(s->clcc_wait_num, sizeof s->clcc_wait_num, number);
            sim_copy(s->info.call_waiting, sizeof s->info.call_waiting, number);
        }
    }
}

static void on_ceer_line(session *s, const char *line) {
    char text[160];
    if (call_error_line(line, text, sizeof text) != SIM_OK || text[0] == '\0') {
        return;
    }
    emit(s, EV_ERROR, text, NULL, 0, 0, 0);
}

static int take_call_line(session *s, const char *line) {
    if (sim_has(line, "+CCWA:")) {
        char number[SIM_NUM_MAX];
        if (call_waiting_line(line, number, sizeof number) != SIM_OK) {
            return 0;
        }
        on_ccwa(s, line);
        return 1;
    }
    if (sim_has(line, "+CLCC:")) {
        on_clcc(s, line);
        return 1;
    }
    if (sim_has(line, "+CEER:")) {
        on_ceer_line(s, line);
        return 1;
    }
    return 0;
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

static void mirror_service(session *s) {
    sim_copy(s->info.apn, sizeof s->info.apn, s->cfg.apn);
    sim_copy(s->info.mmsc, sizeof s->info.mmsc, s->cfg.mmsc);
    sim_copy(s->info.mms_proxy, sizeof s->info.mms_proxy, s->cfg.mms_proxy);
    sim_copy(s->info.mailbox, sizeof s->info.mailbox, s->cfg.mailbox);
    s->info.learned_apn = s->keep_apn;
    s->info.learned_mmsc = s->keep_mmsc;
    s->info.learned_proxy = s->keep_proxy;
    s->info.learned_mailbox = s->keep_mailbox;
}

static void keep_learned(char *dst, size_t n, const char *current, int keep) {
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

static void on_line(session *s, const char *line) {
    int tag;
    if (take_voice(s, line)) {
        return;
    }
    if (take_call_line(s, line)) {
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
            s->info.registered = data_registered(stat);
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
    if (tag == TAG_CGPADDR) {
        parse_cgpaddr(line, s->info.data_ip, sizeof s->info.data_ip);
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
    char result[16];
    if (take_voice(s, line)) {
        return;
    }
    if (take_call_line(s, line)) {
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
    if (call_result(line, result, sizeof result)) {
        apply_unsolicited_call(s, result);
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

static void finish_sms(session *s) {
    char refs[64];
    const char *status = "sent";
    int count = s->sms_part;
    refs[0] = '\0';
    if (s->sms_failed) {
        status = "failed";
    }
    if (count > 0) {
        sms_refs_set(refs, sizeof refs, s->sms_mrs, count);
    }
    if (!s->sms_failed && count > 0) {
        int i;
        for (i = 0; i < 8; i++) {
            if (s->reports[i].live) {
                continue;
            }
            s->reports[i].live = 1;
            s->reports[i].id = s->sms_id;
            sim_copy(s->reports[i].refs, sizeof s->reports[i].refs, refs);
            break;
        }
    }
    if (s->db != NULL && s->sms_id > 0) {
        store_update_message(s->db, s->sms_id, status, refs);
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->sms_id);
    go_ready(s);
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

static void note_pcm_reg_ok(session *s) {
    const char *cmd;
    if (s->script_i < 0 || s->script_i >= s->script_n) {
        return;
    }
    cmd = s->script[s->script_i].cmd;
    if (sim_eq(cmd, pcm_reg_command(0))) {
        s->voice_reg_out = 0;
        s->pcm_reg_ok = 0;
        return;
    }
    if (!sim_eq(cmd, pcm_reg_command(1))) {
        return;
    }
    s->voice_reg_out = 0;
    if (s->usb_hold) {
        s->pcm_reg_ok = 0;
        return;
    }
    s->pcm_reg_ok = 1;
    start_call_pcm(s);
}

static void note_call_ok(session *s) {
    const char *cmd;
    if (s->script_i < 0 || s->script_i >= s->script_n) {
        return;
    }
    cmd = s->script[s->script_i].cmd;
    if (strncmp(cmd, "AT+CMUT=", 8) == 0 && (cmd[8] == '0' || cmd[8] == '1') && cmd[9] == '\0') {
        s->info.call_muted = cmd[8] == '1';
        s->call_refresh = 1;
        return;
    }
    if (strncmp(cmd, "AT+VMUTE=", 9) == 0 && (cmd[9] == '0' || cmd[9] == '1') && cmd[10] == '\0') {
        s->info.call_speaker_muted = cmd[9] == '1';
        s->call_refresh = 1;
        return;
    }
    if (sim_eq(cmd, "AT+CLCC")) {
        s->info.call_held = s->clcc_saw_held ? 1 : 0;
        if (!s->clcc_saw_wait) {
            s->info.call_waiting[0] = '\0';
        } else if (s->clcc_wait_num[0] != '\0') {
            sim_copy(s->info.call_waiting, sizeof s->info.call_waiting, s->clcc_wait_num);
        }
        s->call_refresh = 1;
    }
}

static void on_ok(session *s) {
    int tag = current_tag(s);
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
        if (script_add(s, "AT+CMGL=4", TAG_CMGL, 30000) != 0) {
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
    note_pcm_reg_ok(s);
    note_call_ok(s);
    advance(s);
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

static void on_error(session *s, const at_event *ev) {
    int tag = current_tag(s);
    char result[16];
    const char *text = ev->text[0] != '\0' ? ev->text : "Modem command failed";
    if (sim_has(ev->text, "CONNECT")) {
        on_ok(s);
        return;
    }
    if (s->act == ACT_CALL && s->script_i >= 0 && s->script_i < s->script_n &&
        sim_eq(s->script[s->script_i].cmd, pcm_frm_command())) {
        advance(s);
        return;
    }
    s->radio_set = 0;
    s->net_set = 0;
    if (call_result(ev->text, result, sizeof result)) {
        apply_unsolicited_call(s, result);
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
        remember_unsupported(s, s->script[s->script_i].cmd);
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
    if (soft_tag(tag)) {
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
        }
        s->mms_on = 0;
        free_stage(s);
        go_ready(s);
        return;
    }
    if (s->act == ACT_INIT) {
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
    }
    emit(s, EV_ERROR, text, NULL, ev->code, 0, 0);
    free_stage(s);
    free_snap(s);
    s->sync_step = 0;
    go_ready(s);
}

static void handle_at(session *s, const at_event *ev) {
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
        if (s->act == ACT_INIT || !s->info.connected) {
            drop_link(s, "Modem timed out");
            return;
        }
        on_error(s, ev);
        return;
    }
    if (ev->kind == AT_IO) {
        drop_link(s, "Modem link failed");
        return;
    }
    if (ev->kind == AT_ERROR) {
        on_error(s, ev);
        return;
    }
}

static void open_gnss(session *s) {
    int fd = -1;
    if (s->gnss_fd >= 0 || s->gnss_path[0] == '\0' || s->io.serial_open == NULL) {
        return;
    }
    if (s->io.serial_open(s->io.ctx, s->gnss_path, s->cfg.baud, &fd) != 0 || fd < 0) {
        return;
    }
    s->gnss_fd = fd;
}

static void script_finished(session *s) {
    int act = s->act;
    int64_t now = 0;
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
            emit(s, EV_DATA, "Data link is down", NULL, 0, 0, 0);
        } else if (s->data_internal_goal) {
            s->info.data_up = 1;
            s->info.data_internal = 1;
            emit(s, EV_DATA, s->info.data_ip, NULL, 0, 1, 0);
        } else {
            s->act = ACT_NONE;
            s->phase = PH_READY;
            {
                host_plan plan;
                int brought = -2;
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
                        emit(s, EV_DATA, data_ipv6_note(), NULL, 0, 0, 0);
                    } else if (brought == -1) {
                        emit(s, EV_ERROR, "NetworkManager is unavailable", NULL, 0, 0, 0);
                    }
                }
                s->info.data_up = 1;
                s->info.data_internal = 0;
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
        emit(s, EV_GPS, NULL, NULL, 0, s->info.gps.valid, 0);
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
        if (s->want_transparent) {
            at_set_transparent(s->at, 1);
            s->info.paused = 1;
            emit(s, EV_PAUSED, k_pause, NULL, 0, 0, 0);
        }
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

static sim_status load_stage(session *s, const char *path) {
    int64_t sz = 0;
    size_t got = 0;
    int at = s->stage_at;
    free_stage(s);
    s->stage_at = at;
    if (path == NULL || path[0] == '\0') {
        return SIM_OK;
    }
    if (s->io.file_size == NULL || s->io.read_file == NULL) {
        return SIM_ERR;
    }
    if (s->io.file_size(s->io.ctx, path, &sz) != 0) {
        return SIM_ERR;
    }
    if (sz < 0 || sz > SIM_STAGE_MAX) {
        return SIM_TRUNCATED;
    }
    s->stage = sim_alloc((size_t)sz + 1);
    if (s->stage == NULL) {
        return SIM_ERR;
    }
    if (s->io.read_file(s->io.ctx, path, (char *)s->stage, (size_t)sz + 1, &got) != 0) {
        free_stage(s);
        return SIM_ERR;
    }
    s->stage_len = got;
    return SIM_OK;
}

static int begin_filled(session *s, int act) {
    s->act = act;
    s->script_i = 0;
    if (s->script_n <= 0) {
        emit(s, EV_ERROR, "Nothing to send", NULL, 0, 0, 0);
        go_ready(s);
        return -1;
    }
    return send_step(s) == SIM_OK ? 0 : -1;
}

static void adopt_list(session *s, const cmd_list *list, int timeout_ms) {
    int i;
    for (i = 0; i < list->n; i++) {
        int tag = tag_of(list->cmd[i]);
        if (list->prompt == i) {
            tag = TAG_PROMPT;
        }
        if (script_add(s, list->cmd[i], tag, timeout_ms) != 0) {
            break;
        }
    }
    if (list->payload_len > 0 && list->payload_len <= (int)sizeof s->payload) {
        memcpy(s->payload, list->payload, (size_t)list->payload_len);
        s->payload_len = list->payload_len;
    }
}

static int need_link(session *s) {
    if (s->info.connected && !s->pin_wait) {
        return 1;
    }
    emit(s, EV_ERROR, s->pin_wait ? "SIM PIN required" : "Modem is not connected", NULL, 0, 0, 0);
    return 0;
}

static int need_internal_data(session *s) {
    if (s->info.data_internal) {
        return 1;
    }
    emit(s, EV_ERROR, "Start the modem data stack first", NULL, 0, 0, 0);
    return 0;
}

static int cap_on(session *s, int on, const char *command) {
    if (on) {
        return 1;
    }
    emit(s, EV_ERROR, "This modem does not support that tool", command, 0, 0, 0);
    return 0;
}

static void scan_bus(session *s, port_scan *scan) {
    memset(scan, 0, sizeof *scan);
    if (s->io.list_dir == NULL) {
        return;
    }
    if (ports_scan(&s->io, "/sys/bus/usb/devices", scan) != SIM_OK) {
        memset(scan, 0, sizeof *scan);
    }
}

static int probe_opens;
static int (*probe_open_fn)(void *ctx, const char *path, int baud, int *fd);

static int probe_count_open(void *ctx, const char *path, int baud, int *fd) {
    int rc;
    if (probe_open_fn == NULL) {
        return -1;
    }
    rc = probe_open_fn(ctx, path, baud, fd);
    if (rc == 0 && fd != NULL && *fd >= 0) {
        probe_opens++;
    }
    return rc;
}

static sim_status classify_count(session *s, const port_scan *scan, port_choice *choice, int *opened) {
    int (*saved)(void *, const char *, int, int *);
    sim_status st;
    saved = s->io.serial_open;
    probe_open_fn = saved;
    probe_opens = 0;
    if (saved != NULL) {
        s->io.serial_open = probe_count_open;
    }
    st = ports_classify(&s->io, scan->nodes, scan->n, s->cfg.baud, choice);
    s->io.serial_open = saved;
    if (opened != NULL) {
        *opened = probe_opens;
    }
    return st;
}

static void wait_for_modem(session *s, port_scan *scan) {
    int64_t start = 0;
    if (s->io.mono_ms != NULL) {
        start = s->io.mono_ms(s->io.ctx);
    }
    for (;;) {
        int64_t now;
        scan_bus(s, scan);
        if (scan->usb[0] != '\0') {
            return;
        }
        if (s->io.mono_ms == NULL) {
            return;
        }
        now = s->io.mono_ms(s->io.ctx);
        if (now < start || now - start >= 20000) {
            return;
        }
    }
}

static int apply_choice(session *s, const port_scan *scan, int *silent, int *probed) {
    port_choice choice;
    int opened = 0;
    memset(&choice, 0, sizeof choice);
    if (silent != NULL) {
        *silent = 0;
    }
    if (probed != NULL) {
        *probed = 0;
    }
    if (s->cfg.port[0] == '\0') {
        sim_status st;
        if (scan->n <= 0) {
            return -1;
        }
        st = classify_count(s, scan, &choice, &opened);
        if (st == SIM_DENIED) {
            (void)ports_grant(&s->io, scan->nodes, scan->n);
            st = classify_count(s, scan, &choice, &opened);
        }
        if (st != SIM_OK || choice.at[0] == '\0') {
            if (silent != NULL && st == SIM_OK && choice.at[0] == '\0' && opened > 0) {
                *silent = 1;
            }
            return -1;
        }
        if (probed != NULL) {
            *probed = 1;
        }
        sim_copy(choice.netdev, sizeof choice.netdev, scan->netdev);
        if (choice.usb[0] == '\0') {
            sim_copy(choice.usb, sizeof choice.usb, scan->usb);
        }
    } else {
        sim_copy(choice.at, sizeof choice.at, s->cfg.port);
        sim_copy(choice.usb, sizeof choice.usb, scan->usb);
        sim_copy(choice.netdev, sizeof choice.netdev, scan->netdev);
    }
    if (s->cfg.gnss_port[0] != '\0') {
        sim_copy(choice.gnss, sizeof choice.gnss, s->cfg.gnss_port);
    }
    if (s->cfg.pcm_port[0] != '\0') {
        sim_copy(choice.pcm, sizeof choice.pcm, s->cfg.pcm_port);
    }
    if (choice.at[0] == '\0') {
        return -1;
    }
    sim_copy(s->at_path, sizeof s->at_path, choice.at);
    sim_copy(s->gnss_path, sizeof s->gnss_path, choice.gnss);
    sim_copy(s->pcm_path, sizeof s->pcm_path, choice.pcm);
    sim_copy(s->netdev, sizeof s->netdev, choice.netdev);
    return 0;
}

static void inhibit_from_usb(session *s, const char *usb) {
    char bus[SIM_PATH_MAX];
    char canon[SIM_PATH_MAX];
    char resolved[PATH_MAX];
    size_t len;
    sim_fmt(bus, sizeof bus, "/sys/bus/usb/devices/%s", usb);
    if (s->io.canon_path != NULL) {
        memset(canon, 0, sizeof canon);
        if (s->io.canon_path(s->io.ctx, bus, canon, sizeof canon) == 0 && canon[0] != '\0') {
            sim_copy(s->inhibit, sizeof s->inhibit, canon);
            return;
        }
        sim_copy(s->inhibit, sizeof s->inhibit, bus);
        return;
    }
    resolved[0] = '\0';
    if (realpath(bus, resolved) != NULL) {
        len = strlen(resolved);
        if (len > 0 && len < sizeof s->inhibit) {
            sim_copy(s->inhibit, sizeof s->inhibit, resolved);
            return;
        }
    }
    sim_copy(s->inhibit, sizeof s->inhibit, bus);
}

static void build_init(session *s) {
    cmd_list audio;
    char note[160];
    char level_cmd[32];
    commands_reset(s);
    s->info.unsupported[0] = '\0';
    caps_init(&s->info.caps);
    script_add(s, "AT", TAG_NONE, 5000);
    script_add(s, "ATE0", TAG_NONE, 5000);
    script_add(s, "AT+CMEE=2", TAG_NONE, 5000);
    script_add(s, "AT+CTZU=1", TAG_NONE, 5000);
    script_add(s, "AT+CMGF=0", TAG_NONE, 5000);
    script_add(s, session_sms_cnmi(), TAG_NONE, 5000);
    script_add(s, "AT+CLIP=1", TAG_NONE, 5000);
    script_add(s, "AT+CCWA=1", TAG_NONE, 5000);
    script_add(s, "AT+CRC=1", TAG_NONE, 5000);
    script_add(s, "AT+CPIN?", TAG_CPIN, 5000);
    script_add(s, "AT+CIMI", TAG_CIMI, 5000);
    script_add(s, "AT+CSVM?", TAG_CSVM, 5000);
    note[0] = '\0';
    if (audio_plan(s->cfg.audio_pi, s->cfg.pcm_port[0] != '\0' || s->pcm_path[0] != '\0', s->cfg.volume, &audio, note,
                   sizeof note) == SIM_OK) {
        int i;
        for (i = 0; i < audio.n; i++) {
            script_add(s, audio.cmd[i], TAG_NONE, 5000);
        }
        if (note[0] != '\0') {
            emit(s, EV_ERROR, note, NULL, 0, 0, 0);
        }
    } else {
        sim_fmt(level_cmd, sizeof level_cmd, "AT+CLVL=%d", s->cfg.volume);
        script_add(s, "AT+CSDVC=1", TAG_NONE, 5000);
        script_add(s, level_cmd, TAG_NONE, 5000);
    }
    script_add(s, "AT+CGPS=?", TAG_PROBE, 5000);
    script_add(s, "AT+HTTPINIT=?", TAG_PROBE, 5000);
    script_add(s, "AT$QCRMCALL=?", TAG_PROBE, 5000);
    script_add(s, "AT+CFTPSSTART=?", TAG_PROBE, 5000);
    script_add(s, "AT+SMTPSRV=?", TAG_PROBE, 5000);
    script_add(s, "AT+CIPMUX?", TAG_PROBE, 5000);
    script_add(s, "AT+NETOPEN=?", TAG_PROBE, 5000);
    script_add(s, "AT+CGACT=?", TAG_PROBE, 5000);
    script_add(s, "AT+CIPOPEN=?", TAG_PROBE, 5000);
    script_add(s, "AT+CNUM", TAG_CNUM, 5000);
}

static void begin_connect(session *s) {
    int fd = -1;
    int silent = 0;
    int probed = 0;
    int recovered = 0;
    port_scan scan;
    close_quiet(s);
    s->info.connected = 0;
    s->info.data_up = 0;
    s->info.data_internal = 0;
    s->pin_wait = 0;
    s->has_saved = 0;
    s->imsi[0] = '\0';
    s->saw_operator = 0;
    s->netopen_probe = 0;
    s->cgact_probe = 0;
    s->internal_kind = 0;
    s->status_queued = 0;
    s->cip_links_pending = 0;
    sms_assembly_clear(&s->assembly);
    if (s->cfg.baud <= 0) {
        s->cfg.baud = 115200;
    }
    scan_bus(s, &scan);
    if (scan.usb[0] != '\0') {
        inhibit_from_usb(s, scan.usb);
        if (mm_claim(&s->io, s->inhibit, &s->lease) != SIM_OK) {
            drop_link(s, "ModemManager still owns the modem");
            return;
        }
    }
    if (apply_choice(s, &scan, &silent, &probed) != 0) {
        if (silent && s->lease.held && !silent_reset_used) {
            silent_reset_used = 1;
            recovered = 1;
            mm_release(&s->io, &s->lease);
            (void)mm_reset(&s->io);
            wait_for_modem(s, &scan);
            if (scan.usb[0] == '\0') {
                drop_link(s, "No AT port found");
                return;
            }
            inhibit_from_usb(s, scan.usb);
            if (mm_claim(&s->io, s->inhibit, &s->lease) != SIM_OK) {
                drop_link(s, "ModemManager still owns the modem");
                return;
            }
            silent = 0;
            probed = 0;
            if (apply_choice(s, &scan, &silent, &probed) != 0) {
                drop_link(s, "No AT port found");
                return;
            }
        } else {
            drop_link(s, "No AT port found");
            return;
        }
    }
    if (probed && !recovered) {
        silent_reset_used = 0;
    }
    if (scan.usb[0] == '\0') {
        sim_copy(s->inhibit, sizeof s->inhibit, s->at_path);
        if (mm_claim(&s->io, s->inhibit, &s->lease) != SIM_OK) {
            drop_link(s, "ModemManager still owns the modem");
            return;
        }
    }
    if (s->io.serial_open == NULL || s->io.serial_open(s->io.ctx, s->at_path, s->cfg.baud, &fd) != 0 || fd < 0) {
        drop_link(s, "Could not open the AT port");
        return;
    }
    s->fd = fd;
    at_reset(s->at);
    at_bind(s->at, fd);
    build_init(s);
    s->act = ACT_INIT;
    s->script_i = 0;
    send_step(s);
}

static void send_first_cmgs(session *s) {
    char cmd[64];
    int len;
    size_t hexlen;
    s->sms_part = 0;
    s->sms_failed = 0;
    s->sms_mr_cur = -1;
    len = cmgs_tpdu_len(s->sms_hex[0]);
    if (len < 0) {
        s->sms_failed = 1;
        finish_sms(s);
        return;
    }
    sim_fmt(cmd, sizeof cmd, "AT+CMGS=%d", len);
    hexlen = strlen(s->sms_hex[0]);
    commands_reset(s);
    memcpy(s->payload, s->sms_hex[0], hexlen);
    s->payload[hexlen] = 0x1a;
    s->payload_len = (int)hexlen + 1;
    if (script_add(s, cmd, TAG_CMGS, 60000) != 0) {
        s->sms_failed = 1;
        finish_sms(s);
        return;
    }
    s->act = ACT_SMS_SEND;
    send_step(s);
}

static int norm_or_error(session *s, const char *in, char *out, size_t n) {
    if (number_normalize(in, out, n) != SIM_OK) {
        emit(s, EV_ERROR, "That number is not valid", NULL, 0, 0, 0);
        return -1;
    }
    return 0;
}

static void script_pcm_reg(session *s, int on, int timeout_ms) {
    if (!s->cfg.audio_pi) {
        return;
    }
    if (s->pcm_path[0] == '\0' && s->cfg.pcm_port[0] == '\0') {
        return;
    }
    if (on) {
        script_add(s, pcm_frm_command(), TAG_NONE, timeout_ms);
    }
    script_add(s, pcm_reg_command(on), TAG_NONE, timeout_ms);
}

#define MMS_POST_MAX (300u * 1024u)

static int load_picture_file(session *s, const char *path, uint8_t **out, size_t *out_n) {
    int64_t sz = 0;
    size_t got = 0;
    uint8_t *buf;
    if (path == NULL || path[0] == '\0' || s->io.file_size == NULL || s->io.read_file == NULL) {
        return -1;
    }
    if (s->io.file_size(s->io.ctx, path, &sz) != 0 || sz <= 0) {
        return -1;
    }
    if ((uint64_t)sz > MMS_POST_MAX) {
        return -2;
    }
    buf = sim_alloc((size_t)sz + 1);
    if (buf == NULL) {
        return -1;
    }
    if (s->io.read_file(s->io.ctx, path, (char *)buf, (size_t)sz + 1, &got) != 0 || got == 0 || got > MMS_POST_MAX) {
        sim_free(buf);
        return got > MMS_POST_MAX ? -2 : -1;
    }
    *out = buf;
    *out_n = got;
    return 0;
}

static int image_kind_file(const uint8_t *b, size_t n, const char *path) {
    const char *dot = NULL;
    const char *name = path;
    if (b != NULL && n >= 6 && (memcmp(b, "GIF89a", 6) == 0 || memcmp(b, "GIF87a", 6) == 0)) {
        return MMS_IMG_GIF;
    }
    if (b != NULL && n >= 3 && b[0] == 0xff && b[1] == 0xd8 && b[2] == 0xff) {
        return MMS_IMG_JPEG;
    }
    if (b != NULL && n >= 8 && b[0] == 0x89 && memcmp(b + 1, "PNG\r\n\x1a\n", 7) == 0) {
        return MMS_IMG_PNG;
    }
    if (name != NULL) {
        dot = strrchr(name, '.');
    }
    if (dot == NULL) {
        return MMS_IMG_NONE;
    }
    if (sim_eq(dot, ".gif") || sim_eq(dot, ".GIF")) {
        return MMS_IMG_GIF;
    }
    if (sim_eq(dot, ".jpg") || sim_eq(dot, ".jpeg") || sim_eq(dot, ".JPG") || sim_eq(dot, ".JPEG")) {
        return MMS_IMG_JPEG;
    }
    if (sim_eq(dot, ".png") || sim_eq(dot, ".PNG")) {
        return MMS_IMG_PNG;
    }
    return MMS_IMG_NONE;
}

static int begin_mms_up(session *s) {
    cmd_list list;
    int rc;
    if (data_up_plan(&s->cfg, s->mms_kind, &list) != SIM_OK) {
        mms_mark_failed(s, "Could not build the data commands");
        return -1;
    }
    commands_reset(s);
    s->mms_body_at = -1;
    s->mms_step = 1;
    s->mms_fetch = 0;
    adopt_list(s, &list, 60000);
    rc = begin_filled(s, ACT_MMS);
    if (rc != 0 && s->mms_post) {
        mms_mark_failed(s, "Could not build the data commands");
    }
    return rc == 0 ? 0 : -1;
}

static void send_outgoing_mms(session *s, const sim_request *req) {
    char number[SIM_NUM_MAX];
    char when[40];
    char path[SIM_PATH_MAX];
    uint8_t *img = NULL;
    size_t img_n = 0;
    uint8_t *pdu = NULL;
    size_t pdu_n = 0;
    int kind;
    int loaded;
    sim_status built;
    if (norm_or_error(s, req->extra, number, sizeof number) != 0) {
        return;
    }
    loaded = load_picture_file(s, req->path, &img, &img_n);
    if (loaded == -2) {
        emit(s, EV_ERROR, "The picture is too large", NULL, 0, 0, 0);
        return;
    }
    if (loaded != 0) {
        emit(s, EV_ERROR, "Could not read the picture", NULL, 0, 0, 0);
        return;
    }
    kind = image_kind_file(img, img_n, req->path);
    if (kind == MMS_IMG_NONE) {
        sim_free(img);
        emit(s, EV_ERROR, "The picture is not a png, jpeg, or gif", NULL, 0, 0, 0);
        return;
    }
    path[0] = '\0';
    if (save_picture(s, img, img_n, kind, path, sizeof path) != 0) {
        sim_free(img);
        emit(s, EV_ERROR, "Could not save the picture", NULL, 0, 0, 0);
        return;
    }
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    s->mms_id = 0;
    if (s->db == NULL || store_add_outgoing_mms(s->db, number, req->text, path, when, &s->mms_id) != SIM_OK) {
        sim_free(img);
        emit(s, EV_ERROR, "Could not store the outgoing picture", NULL, 0, 0, 0);
        return;
    }
    sim_copy(s->mms_peer, sizeof s->mms_peer, number);
    s->mms_stored = 1;
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->mms_id);
    if (s->cfg.mmsc[0] == '\0') {
        sim_free(img);
        mms_mark_failed(s, "Set the MMSC address in Settings");
        return;
    }
    pdu = sim_alloc(MMS_POST_MAX);
    built = pdu == NULL ? SIM_ERR : mms_build_send(number, req->text, img, img_n, kind, pdu, MMS_POST_MAX, &pdu_n);
    sim_free(img);
    if (built != SIM_OK || pdu_n == 0 || pdu_n > MMS_POST_MAX) {
        sim_free(pdu);
        mms_mark_failed(s, "The picture is too large");
        return;
    }
    free_mms_body(s);
    s->mms_body = pdu;
    s->mms_body_len = pdu_n;
    s->mms_body_at = -1;
    if (s->info.data_up && !s->info.data_internal) {
        mms_mark_failed(s, "Start the modem data stack first");
        return;
    }
    if (!s->info.data_internal && s->internal_kind != 1 && s->internal_kind != 2) {
        mms_mark_failed(s, "This modem does not support that tool");
        return;
    }
    s->mms_on = 1;
    s->mms_post = 1;
    s->mms_fetch = 0;
    s->mms_bring = s->info.data_internal ? 0 : 1;
    s->mms_kind = s->internal_kind;
    if (s->mms_bring) {
        if (begin_mms_up(s) != 0) {
            s->mms_on = 0;
        }
        return;
    }
    if (start_mms_post(s) != 0) {
        s->mms_on = 0;
    }
}

static int idle_at(session *s) {
    if (s->phase != PH_READY || (s->at != NULL && at_busy(s->at))) {
        emit(s, EV_ERROR, "Modem is busy", NULL, 0, 0, 0);
        return 0;
    }
    return 1;
}

static void radio_fail(session *s) {
    s->radio_set = 0;
    s->net_set = 0;
    emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
}

static void start_handset(session *s, const sim_request *req) {
    char cmd[SIM_CMD_LEN];
    if (!idle_at(s)) {
        return;
    }
    s->radio_set = 0;
    s->net_set = 0;
    cmd[0] = '\0';
    if (req->kind == REQ_AIRPLANE) {
        int online = req->n1 ? 0 : 1;
        if (cfun_command(online, cmd, sizeof cmd) != SIM_OK) {
            radio_fail(s);
            return;
        }
        s->radio_set = 1;
        s->radio_set_online = online;
        commands_reset(s);
        if (script_add(s, cmd, TAG_CFUN, 15000) != 0) {
            radio_fail(s);
            return;
        }
        memset(cmd, 0, sizeof cmd);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_NETWORK) {
        if (cnmp_command(req->n1, cmd, sizeof cmd) != SIM_OK) {
            radio_fail(s);
            return;
        }
        s->net_set = 1;
        s->net_set_mode = req->n1;
        commands_reset(s);
        if (script_add(s, cmd, TAG_CNMP, 15000) != 0) {
            radio_fail(s);
            return;
        }
        memset(cmd, 0, sizeof cmd);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_OPERATOR) {
        if (cops_command(req->text[0] == '\0' ? NULL : req->text, cmd, sizeof cmd) != SIM_OK) {
            radio_fail(s);
            return;
        }
        commands_reset(s);
        if (script_add(s, cmd, TAG_NONE, 15000) != 0) {
            radio_fail(s);
            return;
        }
        memset(cmd, 0, sizeof cmd);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_HANDSET) {
        commands_reset(s);
        if (script_add(s, "AT+CFUN?", TAG_CFUN, 15000) != 0 || script_add(s, "AT+CNMP?", TAG_CNMP, 15000) != 0 ||
            script_add(s, "AT+CPSI?", TAG_CPSI, 15000) != 0) {
            radio_fail(s);
            return;
        }
        begin_filled(s, ACT_USER);
        return;
    }
    commands_reset(s);
    if (script_add(s, "AT+CGSN", TAG_CGSN, 5000) != 0 || script_add(s, "AT+CICCID", TAG_CICCID, 5000) != 0 ||
        script_add(s, "AT+CCLK?", TAG_CCLK, 5000) != 0) {
        radio_fail(s);
        return;
    }
    begin_filled(s, ACT_USER);
}

static void start_one(session *s, const sim_request *req) {
    char cmd[SIM_CMD_LEN];
    char number[SIM_NUM_MAX];
    cmd_list list;
    if (req->kind == REQ_START) {
        if (!s->info.connected) {
            begin_connect(s);
        }
        return;
    }
    if (req->kind == REQ_RETRY) {
        s->backoff_step = 0;
        s->backoff_until = 0;
        begin_connect(s);
        return;
    }
    if (req->kind == REQ_TICK) {
        return;
    }
    if (req->kind == REQ_QUIT) {
        if (s->info.paused && s->at != NULL) {
            at_set_transparent(s->at, 0);
            s->info.paused = 0;
        }
        if (!s->info.connected) {
            s->phase = PH_DOWN;
            emit(s, EV_QUIT, NULL, NULL, 0, 0, 0);
            return;
        }
        commands_reset(s);
        if (s->info.gps_on) {
            script_add(s, "AT+CGPS=0", TAG_NONE, 5000);
        }
        if (s->cfg.quit_hangup && s->info.data_up) {
            cmd_list down;
            int kind = 0;
            if (s->info.data_internal) {
                kind = s->internal_kind == 2 ? 2 : 1;
            }
            if (data_down_plan(kind, &down) == SIM_OK && down.n > 0) {
                script_add(s, down.cmd[0], TAG_NONE, 15000);
            }
        }
        if (s->script_n == 0) {
            close_quiet(s);
            s->info.connected = 0;
            s->phase = PH_DOWN;
            emit(s, EV_QUIT, NULL, NULL, 0, 0, 0);
            return;
        }
        begin_filled(s, ACT_QUIT);
        return;
    }
    if (req->kind == REQ_SEARCH) {
        if (req->text[0] == '\0') {
            s->search_on = 0;
            s->search_pat[0] = '\0';
        } else {
            search_like(req->text, s->search_pat, sizeof s->search_pat);
            s->search_on = 1;
        }
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
        return;
    }
    if (req->kind == REQ_DELETE_MESSAGES) {
        if (s->db != NULL && norm_or_error(s, req->text, number, sizeof number) == 0) {
            store_delete_messages(s->db, number);
            emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
        }
        return;
    }
    if (req->kind == REQ_SAVE_CONTACT) {
        char when[40];
        if (s->db == NULL || norm_or_error(s, req->text, number, sizeof number) != 0) {
            return;
        }
        iso_now(s, when, sizeof when);
        store_save_contact(s->db, number, req->name, when);
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
        return;
    }
    if (req->kind == REQ_SEEN) {
        if (req->text[0] == '\0') {
            s->focus_peer[0] = '\0';
        } else if (norm_or_error(s, req->text, number, sizeof number) == 0) {
            sim_copy(s->focus_peer, sizeof s->focus_peer, number);
            if (s->db != NULL) {
                store_set_unread(s->db, number, 0);
            }
        }
        s->call_focused = req->n1 ? 1 : 0;
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
        return;
    }
    if (s->pin_wait && req->kind != REQ_PIN && req->kind != REQ_PUK) {
        emit(s, s->info.puk_left >= 0 ? EV_PUK : EV_PIN, "SIM PIN required", NULL, 0, s->info.pin_left, 0);
        return;
    }
    if (!s->info.connected && req->kind != REQ_PIN && req->kind != REQ_PUK) {
        emit(s, EV_ERROR, "Modem is not connected", NULL, 0, 0, 0);
        return;
    }
    if (req->kind == REQ_PIN || req->kind == REQ_PUK) {
        sim_status st;
        if (req->kind == REQ_PIN) {
            st = pin_command(req->text, cmd, sizeof cmd);
        } else {
            st = puk_command(req->text, req->extra, cmd, sizeof cmd);
        }
        if (st != SIM_OK) {
            emit(s, EV_ERROR, "PIN or PUK was rejected", NULL, 0, 0, 0);
            return;
        }
        commands_reset(s);
        script_add(s, cmd, TAG_CPIN, 15000);
        begin_filled(s, req->kind == REQ_PIN ? ACT_PIN : ACT_PUK);
        return;
    }
    if (!need_link(s)) {
        return;
    }
    if (req->kind == REQ_SEND_SMS) {
        char when[40];
        char line[128];
        int count = 0;
        if (norm_or_error(s, req->extra, number, sizeof number) != 0) {
            return;
        }
        if (pdu_build_submits(number, req->text, 1, s->sms_hex, &count) != SIM_OK || count <= 0) {
            emit(s, EV_ERROR, "That message cannot be sent", NULL, 0, 0, 0);
            return;
        }
        iso_now(s, when, sizeof when);
        s->sms_id = 0;
        s->sms_parts = count;
        sim_copy(s->sms_peer, sizeof s->sms_peer, number);
        if (s->db == NULL ||
            store_add_message(s->db, number, "out", req->text, when, "sending", count, "", &s->sms_id) != SIM_OK) {
            emit(s, EV_ERROR, "Could not store the outgoing SMS", NULL, 0, 0, 0);
            return;
        }
        log_sms_line(number, strlen(req->text), line, sizeof line);
        log_msg(s, line);
        send_first_cmgs(s);
        return;
    }
    if (req->kind == REQ_SEND_MMS) {
        send_outgoing_mms(s, req);
        return;
    }
    if (req->kind == REQ_SYNC_SMS) {
        s->sync_mem = 1;
        s->sync_step = 1;
        s->inbox_n = 0;
        commands_reset(s);
        script_add(s, "AT+CPMS=\"ME\",\"ME\",\"ME\"", TAG_NONE, 10000);
        begin_filled(s, ACT_SMS_SYNC);
        return;
    }
    if (req->kind == REQ_DIAL) {
        char when[40];
        int64_t id = 0;
        if (norm_or_error(s, req->text, number, sizeof number) != 0) {
            return;
        }
        if (dial_command(number, cmd, sizeof cmd) != SIM_OK) {
            emit(s, EV_ERROR, "That number is not valid", NULL, 0, 0, 0);
            return;
        }
        sim_copy(s->info.call_peer, sizeof s->info.call_peer, number);
        s->info.call_state = 3;
        s->info.call_answered = 0;
        iso_now(s, when, sizeof when);
        if (s->db != NULL && store_add_call(s->db, number, "out", "dialing", when, &id) == SIM_OK) {
            s->info.call_id = id;
        }
        s->call_ok_active = 1;
        s->call_result_pending[0] = '\0';
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 120000);
        emit(s, EV_CALL, number, NULL, 0, 3, s->info.call_id);
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_ANSWER || req->kind == REQ_VOICEMAIL) {
        if (req->kind == REQ_VOICEMAIL) {
            if (s->info.call_state != 1) {
                emit(s, EV_ERROR, "There is no ringing call", NULL, 0, 0, 0);
                return;
            }
            if (!s->cfg.audio_pi || s->pcm_path[0] == '\0') {
                emit(s, EV_ERROR, "Voicemail needs the PCM port", NULL, 0, 0, 0);
                return;
            }
            arm_voicemail(s);
        }
        answer_command(cmd, sizeof cmd);
        s->call_ok_active = 1;
        s->call_result_pending[0] = '\0';
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 30000);
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_HANGUP || req->kind == REQ_DECLINE) {
        const char *result = "ended";
        hangup_command(cmd, sizeof cmd);
        if (req->kind == REQ_DECLINE || (s->info.call_state == 1 && !s->info.call_answered)) {
            result = "declined";
        } else if (s->info.call_answered || s->info.call_state == 2) {
            result = "answered";
        }
        sim_copy(s->call_result_pending, sizeof s->call_result_pending, result);
        s->call_ok_active = 0;
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 15000);
        script_pcm_reg(s, 0, 15000);
        s->usb_reg = 0;
        s->voice_reg_on = 0;
        s->voice_reg_out = script_has_pcm(s, 0);
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_DTMF) {
        if (s->info.call_state != 2) {
            emit(s, EV_ERROR, "The call is not up yet", NULL, 0, 0, 0);
            return;
        }
        if (s->info.call_held) {
            emit(s, EV_ERROR, "The call is on hold", NULL, 0, 0, 0);
            return;
        }
        if (dtmf_command(req->text, cmd, sizeof cmd) != SIM_OK) {
            emit(s, EV_ERROR, "That key is not a tone", NULL, 0, 0, 0);
            return;
        }
        s->call_ok_active = 0;
        s->call_result_pending[0] = '\0';
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 15000);
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_MUTE || req->kind == REQ_SPEAKER_MUTE || req->kind == REQ_HOLD) {
        sim_status built;
        if (s->info.call_state != 2) {
            emit(s, EV_ERROR, "The call is not up yet", NULL, 0, 0, 0);
            return;
        }
        if (req->kind == REQ_MUTE) {
            built = mute_command(req->n1, cmd, sizeof cmd);
        } else if (req->kind == REQ_SPEAKER_MUTE) {
            built = speaker_mute_command(req->n1, cmd, sizeof cmd);
        } else {
            built = hold_command(req->n1, cmd, sizeof cmd);
        }
        if (built != SIM_OK) {
            emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
            return;
        }
        s->call_ok_active = 0;
        s->call_result_pending[0] = '\0';
        s->call_refresh = 0;
        s->clcc_saw_held = 0;
        s->clcc_saw_wait = 0;
        s->clcc_wait_num[0] = '\0';
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 15000);
        if (req->kind == REQ_HOLD) {
            script_add(s, "AT+CLCC", TAG_NONE, 15000);
        }
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_IMPORT_PB) {
        s->snap = sim_alloc(sizeof(store_contact) * 256);
        s->snap_n = 0;
        if (s->snap != NULL && s->db != NULL) {
            int n = store_contacts(s->db, s->snap, 256);
            s->snap_n = n > 0 ? n : 0;
        }
        commands_reset(s);
        script_add(s, "AT+CPBS=\"SM\"", TAG_NONE, 5000);
        script_add(s, "AT+CPBR=1,250", TAG_CPBR, 30000);
        script_add(s, "AT+CPBS=\"ME\"", TAG_NONE, 5000);
        script_add(s, "AT+CPBR=1,250", TAG_CPBR, 30000);
        begin_filled(s, ACT_PB);
        return;
    }
    if (req->kind == REQ_WRITE_PB || req->kind == REQ_DELETE_PB) {
        const char *memory = req->n2 == 1 ? "ME" : "SM";
        int truncated = 0;
        if (pb_select_command(memory, cmd, sizeof cmd) != SIM_OK) {
            emit(s, EV_ERROR, "Choose SIM or ME memory", NULL, 0, 0, 0);
            return;
        }
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 5000);
        if (req->kind == REQ_DELETE_PB) {
            if (pb_delete_command(req->n1, cmd, sizeof cmd) != SIM_OK) {
                emit(s, EV_ERROR, "Phonebook index is missing", NULL, 0, 0, 0);
                return;
            }
        } else {
            if (norm_or_error(s, req->text, number, sizeof number) != 0) {
                return;
            }
            if (pb_write_command(req->n1, number, req->name, &truncated, cmd, sizeof cmd) != SIM_OK) {
                emit(s, EV_ERROR, "Could not write that contact", NULL, 0, 0, 0);
                return;
            }
            if (truncated) {
                emit(s, EV_ERROR, "Name was truncated to 14 characters", NULL, 0, 0, 0);
            }
        }
        script_add_auto(s, cmd, 10000);
        begin_filled(s, ACT_PB);
        return;
    }
    if (req->kind == REQ_DATA_UP) {
        int want_internal = req->n1 ? 1 : 0;
        int stack = 0;
        cmd_list down;
        if (want_internal) {
            if (s->internal_kind != 1 && s->internal_kind != 2) {
                emit(s, EV_ERROR, "This modem does not support that tool", NULL, 0, 0, 0);
                return;
            }
            stack = s->internal_kind;
        } else if (!cap_on(s, s->info.caps.data, "AT$QCRMCALL=?")) {
            return;
        }
        if (data_up_plan(&s->cfg, want_internal ? stack : 0, &list) != SIM_OK) {
            emit(s, EV_ERROR, "Could not build the data commands", NULL, 0, 0, 0);
            return;
        }
        s->data_goal = 1;
        s->data_internal_goal = want_internal;
        commands_reset(s);
        if (s->info.data_up && ((want_internal && !s->info.data_internal) || (!want_internal && s->info.data_internal))) {
            int down_kind = s->info.data_internal ? (s->internal_kind == 2 ? 2 : 1) : 0;
            if (data_down_plan(down_kind, &down) == SIM_OK) {
                adopt_list(s, &down, 30000);
            }
        }
        adopt_list(s, &list, 60000);
        begin_filled(s, ACT_DATA);
        return;
    }
    if (req->kind == REQ_DATA_DOWN) {
        int kind = 0;
        if (s->info.data_internal) {
            kind = s->internal_kind == 2 ? 2 : 1;
        }
        if (data_down_plan(kind, &list) != SIM_OK) {
            emit(s, EV_ERROR, "Could not build the data commands", NULL, 0, 0, 0);
            return;
        }
        s->data_goal = 0;
        commands_reset(s);
        adopt_list(s, &list, 30000);
        begin_filled(s, ACT_DATA);
        return;
    }
    if (req->kind == REQ_GPS_START || req->kind == REQ_GPS_STOP) {
        if (!cap_on(s, s->info.caps.gps, "AT+CGPS=?")) {
            return;
        }
        gps_power_command(req->kind == REQ_GPS_START, cmd, sizeof cmd);
        s->gps_goal = req->kind == REQ_GPS_START;
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 10000);
        begin_filled(s, ACT_GPS);
        return;
    }
    if (req->kind == REQ_USSD || req->kind == REQ_USSD_CANCEL) {
        sim_status st;
        if (req->kind == REQ_USSD) {
            st = ussd_command(req->text, cmd, sizeof cmd);
        } else {
            st = ussd_cancel_command(cmd, sizeof cmd);
        }
        if (st != SIM_OK) {
            emit(s, EV_ERROR, "USSD text was rejected", NULL, 0, 0, 0);
            return;
        }
        tool_clear(s);
        commands_reset(s);
        script_add(s, cmd, TAG_CUSD, 30000);
        begin_filled(s, ACT_USSD);
        return;
    }
    if (req->kind == REQ_HTTP) {
        sim_status st;
        if (!need_internal_data(s)) {
            return;
        }
        if (!cap_on(s, s->info.caps.http, "AT+HTTPINIT=?")) {
            return;
        }
        st = http_form(req->name, req->extra, req->path, req->text, &list);
        if (st == SIM_TRUNCATED) {
            emit(s, EV_ERROR, "HTTP body is too long", NULL, 0, 0, 0);
            return;
        }
        if (st != SIM_OK) {
            emit(s, EV_ERROR, "HTTP request was rejected", NULL, 0, 0, 0);
            return;
        }
        http_reset(s);
        tool_clear(s);
        commands_reset(s);
        adopt_list(s, &list, 60000);
        begin_filled(s, ACT_HTTP);
        return;
    }
    if (req->kind == REQ_HTTP_CONSOLE) {
        if (!need_internal_data(s)) {
            return;
        }
        if (!http_allowed(req->text)) {
            emit(s, EV_ERROR, "That AT command is not in the HTTP allowlist", NULL, 0, 0, 0);
            return;
        }
        commands_reset(s);
        script_add_auto(s, req->text[0] == 'A' ? req->text : req->text, 30000);
        if (req->text[0] != 'A') {
            s->script_n = 0;
            sim_fmt(cmd, sizeof cmd, "AT+%s", req->text[0] == '+' ? req->text + 1 : req->text);
            script_add_auto(s, cmd, 30000);
        }
        begin_filled(s, ACT_HTTP);
        return;
    }
    if (req->kind == REQ_FTP) {
        sim_status st;
        int have_file = 0;
        if (!need_internal_data(s)) {
            return;
        }
        if (!cap_on(s, s->info.caps.ftp, "AT+CFTPSSTART=?")) {
            return;
        }
        if (req->n2) {
            tool_line(s, ftp_active_note());
            s->listen_note = 1;
        }
        if (req->n1 == FTP_PUT && req->path[0] != '\0') {
            int64_t sz = 0;
            if (s->io.file_size == NULL || s->io.file_size(s->io.ctx, req->path, &sz) != 0 || sz < 0) {
                emit(s, EV_ERROR, "Could not read the local file", NULL, 0, 0, 0);
                return;
            }
            s->xfer_size = sz;
            s->xfer_free = 0;
            s->xfer_saw_c = 0;
            s->xfer_mail = 0;
            sim_copy(s->xfer_path, sizeof s->xfer_path, req->path);
            have_file = 1;
        }
        st = ftp_plan(&s->cfg, req->n1, req->n2, req->n3, req->extra, &list);
        if (st != SIM_OK) {
            emit(s, EV_ERROR, "FTP settings are incomplete", NULL, 0, 0, 0);
            free_stage(s);
            return;
        }
        commands_reset(s);
        if (have_file) {
            script_add(s, "AT+FSMEM", TAG_FSMEM, 10000);
            sim_fmt(cmd, sizeof cmd, "AT+CFTRANRX=\"C:/sim7600-stage.bin\",%d", (int)s->xfer_size);
            s->stage_at = s->script_n;
            script_add(s, cmd, TAG_PROMPT, 60000);
        }
        adopt_list(s, &list, 60000);
        if (have_file) {
            script_add(s, "AT+FSDEL=\"C:/sim7600-stage.bin\"", TAG_NONE, 10000);
        }
        begin_filled(s, ACT_FTP);
        return;
    }
    if (req->kind == REQ_MAIL_SEND || req->kind == REQ_MAIL_LIST || req->kind == REQ_MAIL_READ ||
        req->kind == REQ_MAIL_DELETE) {
        sim_status st = SIM_ERR;
        int have_file = 0;
        if (!need_internal_data(s)) {
            return;
        }
        if (!cap_on(s, s->info.caps.mail, "AT+SMTPSRV=?")) {
            return;
        }
        if (req->kind == REQ_MAIL_SEND && req->path[0] != '\0') {
            int64_t sz = 0;
            if (s->io.file_size == NULL || s->io.file_size(s->io.ctx, req->path, &sz) != 0 || sz < 0) {
                emit(s, EV_ERROR, "Could not read the attachment", NULL, 0, 0, 0);
                return;
            }
            s->xfer_size = sz;
            s->xfer_free = 0;
            s->xfer_saw_c = 0;
            s->xfer_mail = 1;
            sim_copy(s->xfer_path, sizeof s->xfer_path, req->path);
            have_file = 1;
        }
        if (req->kind == REQ_MAIL_SEND) {
            st = mail_send_plan(&s->cfg, req->extra, req->name, req->text, have_file ? "sim7600-stage.bin" : NULL, &list);
        } else if (req->kind == REQ_MAIL_LIST) {
            st = mail_list_plan(&s->cfg, &list);
        } else if (req->kind == REQ_MAIL_READ) {
            st = mail_read_plan(&s->cfg, req->n1, &list);
        } else {
            st = mail_delete_plan(&s->cfg, req->n1, &list);
        }
        if (st == SIM_TRUNCATED) {
            emit(s, EV_ERROR, "Message body is too long", NULL, 0, 0, 0);
            free_stage(s);
            return;
        }
        if (st != SIM_OK) {
            emit(s, EV_ERROR, "Mail settings are incomplete", NULL, 0, 0, 0);
            free_stage(s);
            return;
        }
        tool_clear(s);
        commands_reset(s);
        if (have_file) {
            script_add(s, "AT+FSMEM", TAG_FSMEM, 10000);
            sim_fmt(cmd, sizeof cmd, "AT+CFTRANRX=\"C:/sim7600-stage.bin\",%d", (int)s->xfer_size);
            s->stage_at = s->script_n;
            script_add(s, cmd, TAG_PROMPT, 60000);
        }
        adopt_list(s, &list, 60000);
        if (have_file) {
            script_add(s, "AT+FSDEL=\"C:/sim7600-stage.bin\"", TAG_NONE, 10000);
        }
        begin_filled(s, ACT_MAIL);
        return;
    }
    if (req->kind == REQ_SOCKET_ESCAPE) {
        if (s->at != NULL) {
            at_write(s->at, "+++", 3);
            at_set_transparent(s->at, 0);
        }
        s->info.paused = 0;
        s->want_transparent = 0;
        emit(s, EV_PAUSED, "AT port resumed", NULL, 0, 0, 0);
        go_ready(s);
        return;
    }
    if (req->kind == REQ_SOCKET_OPEN || req->kind == REQ_SOCKET_LISTEN || req->kind == REQ_SOCKET_SEND ||
        req->kind == REQ_SOCKET_CLOSE) {
        sock_request sk;
        sim_status st;
        if (!need_internal_data(s)) {
            return;
        }
        memset(&sk, 0, sizeof sk);
        if (req->kind == REQ_SOCKET_SEND) {
            uint8_t raw[SIM_BODY_MAX];
            size_t got = 0;
            if (req->n2) {
                if (hex_decode(req->text, raw, sizeof raw, &got) != SIM_OK) {
                    emit(s, EV_ERROR, "Hex payload must be even and hexadecimal", NULL, 0, 0, 0);
                    return;
                }
            } else {
                got = strlen(req->text);
                if (got == 0 || got > sizeof raw) {
                    emit(s, EV_ERROR, "Socket payload was rejected", NULL, 0, 0, 0);
                    return;
                }
                memcpy(raw, req->text, got);
            }
            st = sock_send_plan(req->n1, (int)got, &list);
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "Socket send was rejected", NULL, 0, 0, 0);
                return;
            }
            commands_reset(s);
            memcpy(s->payload, raw, got);
            s->payload_len = (int)got;
            adopt_list(s, &list, 30000);
            begin_filled(s, ACT_SOCK);
            return;
        }
        if (req->kind == REQ_SOCKET_CLOSE) {
            st = sock_close_plan(req->n1, &list);
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "Socket close was rejected", NULL, 0, 0, 0);
                return;
            }
            commands_reset(s);
            adopt_list(s, &list, 15000);
            begin_filled(s, ACT_SOCK);
            return;
        }
        sk.link = req->n1;
        sk.port = req->n2;
        sk.udp = (req->n3 & SOCKF_UDP) ? 1 : 0;
        sk.listen = (req->kind == REQ_SOCKET_LISTEN || (req->n3 & SOCKF_LISTEN)) ? 1 : 0;
        sk.tls = (req->n3 & SOCKF_TLS) ? 1 : 0;
        sk.verify = (req->n3 & SOCKF_VERIFY_OFF) ? 0 : 1;
        sk.transparent = (req->n3 & SOCKF_TRANSPARENT) ? 1 : 0;
        sim_copy(sk.host, sizeof sk.host, req->extra);
        if (req->path[0] != '\0') {
            sim_copy(sk.ca, sizeof sk.ca, req->path);
        } else {
            sim_copy(sk.ca, sizeof sk.ca, s->cfg.tls_ca);
        }
        sim_copy(sk.cert, sizeof sk.cert, s->cfg.tls_cert);
        sim_copy(sk.key, sizeof sk.key, s->cfg.tls_key);
        st = sock_open_plan(&sk, &list);
        if (st != SIM_OK) {
            emit(s, EV_ERROR, "Socket settings were rejected", NULL, 0, 0, 0);
            return;
        }
        s->want_transparent = sk.transparent;
        s->listen_note = sk.listen;
        tool_clear(s);
        if (sk.listen) {
            tool_line(s, sock_cgnat_note());
        }
        if (sk.tls && !sk.verify) {
            tool_line(s, "TLS certificate checks are off for this connection");
        }
        commands_reset(s);
        adopt_list(s, &list, 60000);
        begin_filled(s, ACT_SOCK);
        return;
    }
    if (req->kind == REQ_AUDIO) {
        char note[160];
        s->cfg.audio_pi = req->n1 ? 1 : 0;
        if (req->text[0] != '\0') {
            if (sim_eq(req->text, "-")) {
                s->cfg.playback[0] = '\0';
            } else {
                sim_copy(s->cfg.playback, sizeof s->cfg.playback, req->text);
            }
        }
        if (req->extra[0] != '\0') {
            if (sim_eq(req->extra, "-")) {
                s->cfg.capture[0] = '\0';
            } else {
                sim_copy(s->cfg.capture, sizeof s->cfg.capture, req->extra);
            }
        }
        sync_pcm_thread(s);
        note[0] = '\0';
        if (audio_plan(s->cfg.audio_pi, s->pcm_path[0] != '\0', s->cfg.volume, &list, note, sizeof note) != SIM_OK) {
            emit(s, EV_ERROR, "Volume must be from 0 to 5", NULL, 0, 0, 0);
            return;
        }
        if (note[0] != '\0') {
            emit(s, EV_ERROR, note, NULL, 0, 0, 0);
        }
        commands_reset(s);
        adopt_list(s, &list, 5000);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_VOLUME) {
        if (req->n1 < 0 || req->n1 > 5) {
            emit(s, EV_ERROR, "Volume must be from 0 to 5", NULL, 0, 0, 0);
            return;
        }
        s->cfg.volume = req->n1;
        sim_fmt(cmd, sizeof cmd, "AT+CLVL=%d", req->n1);
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 5000);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_AIRPLANE || req->kind == REQ_NETWORK || req->kind == REQ_OPERATOR ||
        req->kind == REQ_HANDSET || req->kind == REQ_IDENTITY) {
        start_handset(s, req);
        return;
    }
    if (req->kind == REQ_FORWARD || req->kind == REQ_BARRING || req->kind == REQ_CALLER_ID ||
        req->kind == REQ_CALL_WAITING) {
        sim_status st = SIM_DENIED;
        if (s->phase != PH_READY || (s->at != NULL && at_busy(s->at))) {
            emit(s, EV_ERROR, "Modem is busy", NULL, 0, 0, 0);
            return;
        }
        s->svc_note = 0;
        s->svc_kind = 0;
        s->svc_code = 0;
        s->svc_text[0] = '\0';
        if (req->kind == REQ_FORWARD) {
            if (req->n2 == 3) {
                if (norm_or_error(s, req->text, number, sizeof number) != 0) {
                    return;
                }
                st = ccfc_command(req->n1, 3, number, cmd, sizeof cmd);
            } else {
                st = ccfc_command(req->n1, req->n2, NULL, cmd, sizeof cmd);
            }
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "That number is not valid", NULL, 0, 0, 0);
                return;
            }
            if (req->n2 == 2) {
                s->svc_note = 1;
                s->svc_kind = 1;
                s->svc_code = req->n1;
            }
        } else if (req->kind == REQ_BARRING) {
            const char *fac = NULL;
            if (req->n1 == 0) {
                fac = "AO";
            } else if (req->n1 == 1) {
                fac = "AI";
            } else if (req->n1 == 2) {
                fac = "OI";
            }
            st = fac == NULL ? SIM_DENIED : clck_command(fac, req->n2, req->text, cmd, sizeof cmd);
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "That password is not valid", NULL, 0, 0, 0);
                return;
            }
        } else if (req->kind == REQ_CALLER_ID) {
            st = clir_command(req->n1, cmd, sizeof cmd);
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
                return;
            }
        } else {
            st = ccwa_service_command(req->n1, cmd, sizeof cmd);
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
                return;
            }
        }
        commands_reset(s);
        if (script_add(s, cmd, TAG_NONE, 15000) != 0) {
            s->svc_note = 0;
            emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
            return;
        }
        memset(cmd, 0, sizeof cmd);
        begin_filled(s, ACT_USER);
        return;
    }
    emit(s, EV_ERROR, "Unsupported request", NULL, 0, 0, 0);
}

static int pump_maint(session *s) {
    char cmd[64];
    int idx;
    if (s->phase != PH_READY || !s->info.connected || s->pin_wait || s->info.paused) {
        return 0;
    }
    if (s->req_count > 0) {
        return 0;
    }
    idx = queue_pop(s->delq, &s->del_n);
    if (idx >= 0) {
        sim_fmt(cmd, sizeof cmd, "AT+CMGD=%d", idx);
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 10000);
        begin_filled(s, ACT_MAINT);
        return 1;
    }
    idx = queue_pop(s->inbox, &s->inbox_n);
    if (idx >= 0) {
        s->modem_index = idx;
        sim_fmt(cmd, sizeof cmd, "AT+CMGR=%d", idx);
        commands_reset(s);
        script_add(s, cmd, TAG_CMGR, 15000);
        begin_filled(s, ACT_MAINT);
        return 1;
    }
    if (s->sync_step == 3) {
        if (s->sync_mem == 1) {
            s->sync_mem = 2;
            s->sync_step = 1;
            commands_reset(s);
            script_add(s, "AT+CPMS=\"SM\",\"SM\",\"SM\"", TAG_NONE, 10000);
            begin_filled(s, ACT_SMS_SYNC);
            return 1;
        }
        s->sync_step = 0;
        s->sync_mem = 0;
        emit(s, EV_REFRESH, "SMS sync finished", NULL, 0, 0, 0);
    }
    return 0;
}

static void maybe_status(session *s) {
    int64_t now;
    if (s->phase != PH_READY || !s->info.connected || s->pin_wait || s->info.paused || s->req_count > 0) {
        return;
    }
    if (s->io.mono_ms == NULL) {
        return;
    }
    now = s->io.mono_ms(s->io.ctx);
    if (now <= 0) {
        return;
    }
    if (s->info.gps_on && now >= s->next_gps) {
        s->next_gps = now + 2000;
        commands_reset(s);
        script_add(s, "AT+CGPSINFO", TAG_CGPS, 5000);
        begin_filled(s, ACT_STATUS);
        return;
    }
    if (now >= s->next_status) {
        s->next_status = now + 15000;
        commands_reset(s);
        script_add(s, "AT+CSQ", TAG_CSQ, 5000);
        script_add(s, "AT+COPS?", TAG_COPS, 5000);
        script_add(s, "AT+CEREG?", TAG_CEREG, 5000);
        script_add(s, "AT+CREG?", TAG_CREG, 5000);
        begin_filled(s, ACT_STATUS);
    }
}

static void start_gnss_thread(session *s) {
    if (s->gnss_running || s->io.start_gnss == NULL || s->gnss_fd < 0) {
        return;
    }
    if (s->io.start_gnss(s->io.ctx, s, s->gnss_fd) == 0) {
        s->gnss_running = 1;
    }
}

static void stop_gnss_thread(session *s) {
    if (!s->gnss_running) {
        return;
    }
    if (s->io.stop_gnss != NULL) {
        s->io.stop_gnss(s->io.ctx);
    }
    s->gnss_running = 0;
}

static void sync_gnss_thread(session *s) {
    if (!s->info.gps_on) {
        stop_gnss_thread(s);
        return;
    }
    open_gnss(s);
    start_gnss_thread(s);
}

static void start_pcm_thread(session *s) {
    if (s->pcm_running || s->io.start_pcm == NULL || s->info.call_state != 2 || !s->cfg.audio_pi || s->pcm_fd < 0) {
        return;
    }
    if (s->io.start_pcm(s->io.ctx, s, s->pcm_fd) == 0) {
        s->pcm_running = 1;
    }
}

static void stop_pcm_thread(session *s) {
    if (!s->pcm_running) {
        return;
    }
    if (s->io.stop_pcm != NULL) {
        s->io.stop_pcm(s->io.ctx);
    }
    s->pcm_running = 0;
}

static void sync_pcm_thread(session *s) {
    if (s->info.call_state != 2 || !s->cfg.audio_pi) {
        stop_pcm_thread(s);
        return;
    }
    open_pcm(s);
    start_pcm_thread(s);
}

static void maybe_backoff(session *s) {
    int64_t now;
    if (s->phase != PH_BACKOFF || s->io.mono_ms == NULL) {
        return;
    }
    now = s->io.mono_ms(s->io.ctx);
    if (now <= 0 || now < s->backoff_until) {
        return;
    }
    begin_connect(s);
}

static int pop_request(session *s, sim_request *req) {
    if (s->req_count <= 0) {
        return 0;
    }
    *req = s->reqs[s->req_head];
    memset(&s->reqs[s->req_head], 0, sizeof s->reqs[0]);
    s->req_head = (s->req_head + 1) % REQ_Q;
    s->req_count--;
    return 1;
}

static void maybe_usb_audio(session *s) {
    int turn_on;
    if (s->phase != PH_READY || !s->info.connected || s->pin_wait || s->info.paused) {
        return;
    }
    if (s->req_count > 0) {
        return;
    }
    if (s->usb_reg == 1 && (s->usb_hold || s->pcm_reg_ok || s->pcm_fd >= 0)) {
        s->usb_reg = 0;
        return;
    }
    if (s->usb_reg != 1 && s->usb_reg != 2) {
        return;
    }
    turn_on = s->usb_reg == 1;
    s->usb_reg = 0;
    commands_reset(s);
    script_pcm_reg(s, turn_on, turn_on ? 30000 : 15000);
    if (s->script_n <= 0) {
        return;
    }
    s->call_ok_active = 0;
    s->call_result_pending[0] = '\0';
    s->voice_reg_on = turn_on;
    s->voice_reg_out = 1;
    begin_filled(s, ACT_CALL);
}

static void drive(session *s) {
    if (s->phase == PH_WAIT) {
        at_event ev;
        int rc;
        if (s->at == NULL) {
            return;
        }
        rc = at_poll(s->at, &ev);
        if (rc > 0) {
            handle_at(s, &ev);
        }
        return;
    }
    if (s->info.paused && s->phase == PH_READY && s->at != NULL) {
        at_event ev;
        if (at_poll(s->at, &ev) > 0) {
            handle_at(s, &ev);
            return;
        }
    }
    if (s->phase == PH_READY || s->phase == PH_DOWN || s->phase == PH_BACKOFF) {
        sim_request req;
        if (pop_request(s, &req)) {
            start_one(s, &req);
            memset(&req, 0, sizeof req);
            return;
        }
    }
    if (s->phase == PH_BACKOFF) {
        maybe_backoff(s);
        return;
    }
    if (s->phase == PH_READY && s->info.connected && !s->info.paused && s->at != NULL) {
        at_event ev;
        if (at_poll(s->at, &ev) > 0) {
            handle_at(s, &ev);
        }
    }
    if (s->phase == PH_READY) {
        maybe_usb_audio(s);
        if (s->phase != PH_READY) {
            return;
        }
        if (pump_maint(s)) {
            return;
        }
        if (s->phase == PH_READY) {
            try_mms(s);
        }
        if (s->phase != PH_READY) {
            return;
        }
        maybe_status(s);
    }
}

session *session_new(const platform *io, const app_config *cfg, store *db) {
    session *s;
    if (io == NULL || cfg == NULL) {
        return NULL;
    }
    s = sim_alloc(sizeof *s);
    if (s == NULL) {
        return NULL;
    }
    s->io = *io;
    s->cfg = *cfg;
    s->db = db;
    s->fd = -1;
    s->gnss_fd = -1;
    s->pcm_fd = -1;
    s->lease.pid = -1;
    s->lease.fd = -1;
    s->stage_at = -1;
    s->mms_body_at = -1;
    s->modem_index = -1;
    s->info.rssi = -1;
    s->info.radio_online = 1;
    s->info.pin_left = -1;
    s->info.puk_left = -1;
    s->next_status = 15000;
    s->next_gps = 2000;
    caps_init(&s->info.caps);
    sms_assembly_init(&s->assembly);
    s->at = at_new(&s->io);
    if (s->at == NULL) {
        sim_free(s);
        return NULL;
    }
    if (pthread_mutex_init(&s->mu, NULL) != 0) {
        at_close(s->at);
        sim_free(s);
        return NULL;
    }
    return s;
}

void session_free(session *s) {
    if (s == NULL) {
        return;
    }
    close_quiet(s);
    commit_voicemail(s);
    at_close(s->at);
    sim_free(s->http);
    sim_free(s->sock_log);
    free_stage(s);
    free_mms_body(s);
    free_snap(s);
    pthread_mutex_destroy(&s->mu);
    sim_free(s);
}

void session_set_config(session *s, const app_config *cfg) {
    app_config next;
    if (s == NULL || cfg == NULL) {
        return;
    }
    next = *cfg;
    keep_learned(next.apn, sizeof next.apn, s->cfg.apn, s->keep_apn);
    keep_learned(next.mmsc, sizeof next.mmsc, s->cfg.mmsc, s->keep_mmsc);
    keep_learned(next.mms_proxy, sizeof next.mms_proxy, s->cfg.mms_proxy, s->keep_proxy);
    keep_learned(next.mailbox, sizeof next.mailbox, s->cfg.mailbox, s->keep_mailbox);
    if (next.apn[0] != '\0' && !sim_eq(next.apn, s->cfg.apn)) {
        s->keep_apn = 0;
    }
    if (next.mmsc[0] != '\0' && !sim_eq(next.mmsc, s->cfg.mmsc)) {
        s->keep_mmsc = 0;
    }
    if (next.mms_proxy[0] != '\0' && !sim_eq(next.mms_proxy, s->cfg.mms_proxy)) {
        s->keep_proxy = 0;
    }
    if (next.mailbox[0] != '\0' && !sim_eq(next.mailbox, s->cfg.mailbox)) {
        s->keep_mailbox = 0;
    }
    s->cfg = next;
    pthread_mutex_lock(&s->mu);
    mirror_service(s);
    pthread_mutex_unlock(&s->mu);
    sync_pcm_thread(s);
}

sim_status session_request(session *s, const sim_request *req) {
    if (s == NULL || req == NULL) {
        return SIM_ERR;
    }
    if (s->info.paused && req->kind != REQ_SOCKET_ESCAPE && req->kind != REQ_TICK && req->kind != REQ_QUIT) {
        emit(s, EV_ERROR, "The AT port is paused for a transparent socket", NULL, 0, 0, 0);
        return SIM_BUSY;
    }
    if (s->req_count >= REQ_Q) {
        return SIM_BUSY;
    }
    s->reqs[s->req_tail] = *req;
    s->req_tail = (s->req_tail + 1) % REQ_Q;
    s->req_count++;
    return SIM_OK;
}

const char *session_sms_cnmi(void) {
    return "AT+CNMI=2,2,0,0,0";
}

unsigned session_rev(const session *s) {
    session *mut;
    unsigned rev;
    if (s == NULL) {
        return 0;
    }
    mut = (session *)s;
    pthread_mutex_lock(&mut->mu);
    rev = s->rev;
    pthread_mutex_unlock(&mut->mu);
    return rev;
}

int session_wait(session *s, int timeout_ms) {
    int rc;
    if (s == NULL || s->io.wait_fd == NULL || s->fd < 0 || timeout_ms <= 0) {
        return 0;
    }
    rc = s->io.wait_fd(s->io.ctx, s->fd, timeout_ms);
    if (rc == 0) {
        return 1;
    }
    return rc;
}

int session_poll(session *s, session_event *ev) {
    if (s == NULL || ev == NULL) {
        return -1;
    }
    if (pop_event(s, ev)) {
        return 1;
    }
    drive(s);
    if (pop_event(s, ev)) {
        return 1;
    }
    return 0;
}

void session_on_nmea(session *s, const char *sentence) {
    gps_fix fix;
    if (s == NULL || sentence == NULL) {
        return;
    }
    if (nmea_parse(sentence, &fix) != SIM_OK || !fix.valid) {
        return;
    }
    pthread_mutex_lock(&s->mu);
    s->info.gps = fix;
    emit_in(s, EV_GPS, NULL, NULL, 0, 1, 0);
    pthread_mutex_unlock(&s->mu);
}

int session_on_pcm(session *s, const void *frame, size_t n) {
    uint8_t mixed[320];
    const void *play = frame;
    int played = 0;
    if (s == NULL || frame == NULL || n != 320 || s->pcm_fd < 0) {
        return 0;
    }
    if (s->vm_on && s->vm != NULL && s->vm_bytes + n <= VM_MAX_BYTES) {
        if (wav_write(s->vm, frame, n) == SIM_OK) {
            s->vm_bytes += n;
        }
    }
    if (!s->info.call_speaker_muted && s->io.pcm_write != NULL) {
        if (s->pcm_mic_have) {
            pcm_mix_sidetone(frame, s->pcm_mic, mixed);
            play = mixed;
        }
        {
            int wrote = s->io.pcm_write(s->io.ctx, play, n);
            if (wrote > 0) {
                played = wrote;
            }
        }
    }
    return played;
}

int session_pcm_uplink(session *s, int *peak) {
    uint8_t cap[320];
    size_t off = 0;
    int got;
    if (peak != NULL) {
        *peak = 0;
    }
    if (s == NULL || s->pcm_fd < 0 || s->io.serial_write == NULL) {
        return 0;
    }
    memset(cap, 0, sizeof cap);
    if (!s->info.call_muted && s->io.pcm_read != NULL) {
        got = s->io.pcm_read(s->io.ctx, cap, sizeof cap);
        if (got != (int)sizeof cap) {
            memset(cap, 0, sizeof cap);
        }
    }
    memcpy(s->pcm_mic, cap, sizeof s->pcm_mic);
    s->pcm_mic_have = 1;
    /* A short or empty write is retried; a negative write stops the frame. */
    while (off < sizeof cap) {
        int wrote = s->io.serial_write(s->io.ctx, s->pcm_fd, cap + off, sizeof cap - off);
        if (wrote < 0 || (size_t)wrote > sizeof cap - off) {
            if (peak != NULL) {
                *peak = pcm_sample_peak(cap, off);
            }
            return (int)off;
        }
        if (wrote == 0) {
            continue;
        }
        off += (size_t)wrote;
    }
    if (peak != NULL) {
        *peak = pcm_sample_peak(cap, off);
    }
    return (int)off;
}

const char *session_payload(const session *s, size_t *len) {
    if (s == NULL) {
        return NULL;
    }
    if (s->http != NULL && s->http_len > 0) {
        if (len != NULL) {
            *len = s->http_len;
        }
        return s->http;
    }
    if (s->sock_log != NULL && s->sock_len > 0) {
        if (len != NULL) {
            *len = s->sock_len;
        }
        return s->sock_log;
    }
    if (len != NULL) {
        *len = strlen(s->info.last_tool);
    }
    return s->info.last_tool;
}

const char *session_socket_log(const session *s, size_t *len) {
    if (s == NULL || s->sock_log == NULL || s->sock_len == 0) {
        if (len != NULL) {
            *len = 0;
        }
        return "";
    }
    if (len != NULL) {
        *len = s->sock_len;
    }
    return s->sock_log;
}

int session_contacts(session *s, store_contact *out, int max) {
    if (s == NULL || s->db == NULL) {
        return -1;
    }
    return store_contacts(s->db, out, max);
}

int session_messages(session *s, const char *peer, store_message *out, int max) {
    if (s == NULL || s->db == NULL) {
        return -1;
    }
    return store_messages(s->db, peer, out, max);
}

int session_calls(session *s, store_call *out, int max) {
    if (s == NULL || s->db == NULL) {
        return -1;
    }
    return store_calls(s->db, out, max);
}

int session_search_results(session *s, store_message *out, int max) {
    if (s == NULL || s->db == NULL || !s->search_on) {
        return -1;
    }
    return store_search(s->db, s->search_pat, out, max);
}

void session_info_copy(const session *s, session_info *out) {
    session *mut;
    if (s == NULL || out == NULL) {
        return;
    }
    mut = (session *)s;
    pthread_mutex_lock(&mut->mu);
    *out = s->info;
    pthread_mutex_unlock(&mut->mu);
}

store *session_db(session *s) {
    if (s == NULL) {
        return NULL;
    }
    return s->db;
}
