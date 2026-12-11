#ifndef SIM7600_SESSION_INTERNAL_H
#define SIM7600_SESSION_INTERNAL_H

#include "sim7600/session.h"

#include "sim7600/at.h"
#include "sim7600/mm.h"
#include "sim7600/sms.h"
#include "sim7600/wav.h"

#include <pthread.h>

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
    int pcm_hz;
    int pcm_saw_16;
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
    report_slot reports[32];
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

void bump_rev(session *s);
void emit_in(session *s, int kind, const char *text, const char *extra, int code, int n1, int64_t id);
void emit(session *s, int kind, const char *text, const char *extra, int code, int n1, int64_t id);
int pop_event(session *s, session_event *ev);
void iso_now(session *s, char *buf, size_t n);
void log_msg(session *s, const char *msg);
void tool_clear(session *s);
void tool_line(session *s, const char *text);
void remember_unsupported(session *s, const char *cmd);
int current_tag(const session *s);
void free_stage(session *s);
void free_mms_body(session *s);
void mms_mark_failed(session *s, const char *err);
void free_snap(session *s);
void commands_reset(session *s);
int script_add(session *s, const char *cmd, int tag, int timeout_ms);
int script_add_auto(session *s, const char *cmd, int timeout_ms);
void go_ready(session *s);
void close_quiet(session *s);
void drop_link(session *s, const char *msg);
void fail_action(session *s, const char *msg);
sim_status write_raw(session *s, const void *data, size_t n);
sim_status send_step(session *s);
void advance(session *s);
void restore_saved(session *s);
int queue_push(int *q, int *n, int max, int value);
int queue_pop(int *q, int *n);
int refs_have(const char *refs, int mr);
void contact_label(session *s, const char *number, char *out, size_t n);
void http_reset(session *s);
void http_append_bytes(session *s, const void *data, size_t n);
void http_append(session *s, const char *text);
void transcript_add(session *s, const char *text, size_t n);
void commit_voicemail(session *s);
void arm_voicemail(session *s);
void finish_call(session *s, const char *result);
void call_active(session *s);
void mms_store_fallback(session *s, const char *err);
void mms_finish_http(session *s);
int start_mms_http(session *s);
int start_mms_down(session *s);
int mms_finish_send(session *s);
int start_mms_post(session *s);
void try_mms(session *s);
void begin_picture(session *s, const pdu_message *msg, const int *indexes, int nindex);
void on_pdu(session *s, const char *hex);
void on_ring(session *s);
void on_clip(session *s, const char *line);
void apply_unsolicited_call(session *s, const char *result);
int script_has_pcm(const session *s, int on);
int take_voice(session *s, const char *line);
int take_call_line(session *s, const char *line);
void mirror_service(session *s);
void keep_learned(char *dst, size_t n, const char *current, int keep);
void finish_sms(session *s);
void note_pcm_reg_ok(session *s);
int note_pcm_frm_line(session *s, const char *line);
void note_pcm_query_ok(session *s);
int pcm_setup_error_advances(session *s);
void note_call_ok(session *s);
void handle_at(session *s, const at_event *ev);
void open_gnss(session *s);
void script_finished(session *s);
sim_status load_stage(session *s, const char *path);
int begin_filled(session *s, int act);
void adopt_list(session *s, const cmd_list *list, int timeout_ms);
void begin_connect(session *s);
void send_first_cmgs(session *s);
int norm_or_error(session *s, const char *in, char *out, size_t n);
void script_pcm_reg(session *s, int on, int timeout_ms);
void send_outgoing_mms(session *s, const sim_request *req);
int idle_at(session *s);
void start_one(session *s, const sim_request *req);
void stop_gnss_thread(session *s);
void sync_gnss_thread(session *s);
void stop_pcm_thread(session *s);
void sync_pcm_thread(session *s);
void maybe_usb_audio(session *s);

#endif
