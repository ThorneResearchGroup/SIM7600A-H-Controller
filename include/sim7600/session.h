#ifndef SIM7600_SESSION_H
#define SIM7600_SESSION_H

#include "sim7600/modem.h"
#include "sim7600/pdu.h"
#include "sim7600/store.h"

#define MESSENGER_BUS_NAME "org.thorne.sim7600.Messenger"
#define MESSENGER_BUS_PATH "/org/thorne/sim7600/Messenger"
#define MESSENGER_BUS_IFACE "org.thorne.sim7600.Messenger"
#define MESSENGER_DOWN "Service is not running"
#define MESSENGER_SEAT_DENY "Not available on this login"
#define MESSENGER_STATE_DIR "/var/lib/sim7600-messenger"
#define MESSENGER_CONFIG_DIR "/etc/sim7600-messenger"
#define MESSENGER_LOCK_PATH "/run/sim7600-messenger.lock"
#define MESSENGER_REMOTE_PORT 53760

#define SOCKF_UDP 1
#define SOCKF_LISTEN 2
#define SOCKF_TLS 4
#define SOCKF_VERIFY_OFF 8
#define SOCKF_TRANSPARENT 16

enum {
    EV_REFRESH = 1,
    EV_PIN,
    EV_PUK,
    EV_CALL,
    EV_NOTIFY,
    EV_ERROR,
    EV_DISCONNECTED,
    EV_READY,
    EV_GPS,
    EV_USSD,
    EV_DATA,
    EV_HTTP,
    EV_FTP,
    EV_MAIL,
    EV_SOCKET,
    EV_PAUSED,
    EV_QUIT
};

enum {
    REQ_START = 1,
    REQ_RETRY,
    REQ_TICK,
    REQ_PIN,
    REQ_PUK,
    REQ_SEND_SMS,
    REQ_SEND_MMS,
    REQ_SYNC_SMS,
    REQ_DELETE_MESSAGES,
    REQ_SAVE_CONTACT,
    REQ_SEEN,
    REQ_DIAL,
    REQ_ANSWER,
    REQ_VOICEMAIL,
    REQ_HANGUP,
    REQ_DTMF,
    REQ_MUTE,
    REQ_SPEAKER_MUTE,
    REQ_HOLD,
    REQ_DECLINE,
    REQ_IMPORT_PB,
    REQ_WRITE_PB,
    REQ_DELETE_PB,
    REQ_DATA_UP,
    REQ_DATA_DOWN,
    REQ_GPS_START,
    REQ_GPS_STOP,
    REQ_USSD,
    REQ_USSD_CANCEL,
    REQ_SOCKET_OPEN,
    REQ_SOCKET_SEND,
    REQ_SOCKET_CLOSE,
    REQ_SOCKET_LISTEN,
    REQ_SOCKET_ESCAPE,
    REQ_HTTP,
    REQ_HTTP_CONSOLE,
    REQ_FTP,
    REQ_MAIL_SEND,
    REQ_MAIL_LIST,
    REQ_MAIL_READ,
    REQ_MAIL_DELETE,
    REQ_AUDIO,
    REQ_VOLUME,
    REQ_SEARCH,
    REQ_FORWARD,
    REQ_BARRING,
    REQ_CALLER_ID,
    REQ_CALL_WAITING,
    REQ_QUIT,
    REQ_AIRPLANE,
    REQ_NETWORK,
    REQ_OPERATOR,
    REQ_HANDSET,
    REQ_IDENTITY,
    REQ_MANUAL = 55
};

typedef struct {
    int kind;
    char text[512];
    char extra[256];
    int code;
    int n1;
    int64_t id;
} session_event;

typedef struct {
    int kind;
    char text[SIM_BODY_MAX];
    char extra[256];
    char name[128];
    char path[SIM_PATH_MAX];
    int n1;
    int n2;
    int n3;
} sim_request;

typedef struct {
    int connected;
    int paused;
    int gps_on;
    int data_up;
    int data_internal;
    char own_number[SIM_NUM_MAX];
    char operator_name[64];
    int rssi;
    int registered;
    char error[160];
    modem_caps caps;
    gps_fix gps;
    char ussd[512];
    char last_tool[1024];
    int pin_left;
    int puk_left;
    char call_peer[SIM_NUM_MAX];
    int call_state;
    int64_t call_id;
    int call_answered;
    int call_muted;
    int call_speaker_muted;
    int call_held;
    char call_waiting[SIM_NUM_MAX];
    char data_ip[64];
    char unsupported[256];
    int radio_online;
    int network_mode;
    char imei[24];
    char iccid[32];
    char cell[160];
    char clock[32];
    char apn[64];
    char mmsc[256];
    char mms_proxy[128];
    char mailbox[SIM_NUM_MAX];
    int learned_apn;
    int learned_mmsc;
    int learned_proxy;
    int learned_mailbox;
    unsigned carrier_gen;
    int remote_windows;
} session_info;

typedef struct session session;

session *session_new(const platform *io, const app_config *cfg, store *db);
void session_free(session *s);
void session_set_config(session *s, const app_config *cfg);
sim_status session_request(session *s, const sim_request *req);
int session_poll(session *s, session_event *ev);
int session_wait(session *s, int timeout_ms);
unsigned session_rev(const session *s);
const char *session_sms_cnmi(void);
void session_on_nmea(session *s, const char *sentence);
void session_on_fix(session *s, const gps_fix *fix);
int session_on_pcm(session *s, const void *frame, size_t n);
int session_pcm_uplink(session *s, int *peak);
const char *session_payload(const session *s, size_t *len);
const char *session_socket_log(const session *s, size_t *len);
int session_contacts(session *s, store_contact *out, int max);
int session_messages(session *s, const char *peer, store_message *out, int max);
int session_calls(session *s, store_call *out, int max);
int session_search_results(session *s, store_message *out, int max);
void session_info_copy(const session *s, session_info *out);
store *session_db(session *s);
void session_load_sms_parts(session *s);
void session_ingest_deliver(session *s, const pdu_message *msg);

int messenger_lock(const char *path);
void messenger_system_paths(app_config *cfg);
int messenger_prepare_dirs(const app_config *cfg);
int messenger_uid_allowed(unsigned uid);
int messenger_needs_seat(int kind);
int messenger_seat_ok(int active, const char *type, const char *seat);
unsigned messenger_unix_uid(void *bus, const char *sender);
int messenger_logind_graphical(void *bus, unsigned uid);

typedef struct messenger_service messenger_service;
typedef struct messenger_client messenger_client;

messenger_service *messenger_service_new(session *sess);
void messenger_service_free(messenger_service *svc);
int messenger_service_bind(messenger_service *svc, void *bus);
int messenger_introspect_ok(const char *xml);
void messenger_service_pump(messenger_service *svc);
void messenger_service_set_config(messenger_service *svc, const char *dir);
int messenger_service_add_remote(messenger_service *svc, void *bus);
void *messenger_service_remote_bus(messenger_service *svc, int index);
int messenger_service_remote_windows(messenger_service *svc);

void remote_listen_install(void (*boot)(messenger_service *svc, const char *dir), void (*shutdown_fn)(void));
void remote_listen_boot(messenger_service *svc, const char *dir);
void remote_listen_close(void);
int remote_gate_has(const char *dir);
int remote_gate_save(const char *dir, const char *password);
int remote_gate_check(const char *dir, const char *password);
int remote_gate_pin_load(const char *dir, const char *ip, char *pem, size_t n);
int remote_gate_pin_save(const char *dir, const char *ip, const char *pem);
void call_owner_claim(session *s, void *conn, int remote);
void call_owner_clear(session *s);
int call_owner_is_remote(const session *s);
void *call_owner_conn(const session *s);
int call_owner_allows(const session *s, void *conn, int from_remote, int any_remote, int kind, int call_state,
                      int answered);
int call_owner_begin_vmute(session *s);
int call_owner_end_vmute(session *s);
void call_owner_set_down(void (*fn)(session *sess, const void *bytes, size_t len));
void call_owner_down(session *s, const void *frame, size_t n);
int call_owner_push_up(session *s, const void *frame, size_t n);
int call_owner_take_up(session *s, void *dst, size_t n);

void *messenger_bus_open(void);
int messengerd_main(int argc, char **argv);
int messengerd_main_io(int argc, char **argv, const platform *injected);
void messengerd_request_stop(void);
int messengerd_running(void);
void messengerd_on_signal(int sig);

void alerts_play(int kind);
sim_status manual_family(const char *family, const char *text, int confirmed, char *out, size_t n);
int notify_action_request(const char *action, int is_call, int call_alive, sim_request *out);

messenger_client *messenger_client_new(void);
void messenger_client_free(messenger_client *c);
int messenger_client_up(messenger_client *c);
sim_status messenger_request(messenger_client *c, const sim_request *req, char *err, size_t err_n);
int messenger_poll(messenger_client *c, session_event *ev);
void messenger_snapshot(messenger_client *c, session_info *info, unsigned *rev);
int messenger_contacts(messenger_client *c, store_contact *out, int max);
int messenger_calls(messenger_client *c, store_call *out, int max);
int messenger_search(messenger_client *c, store_message *out, int max);
int messenger_messages(messenger_client *c, const char *peer, store_message *out, int max);
int messenger_messages_tail(messenger_client *c, const char *peer, store_message *out, int max);
sim_status messenger_payload(messenger_client *c, char **data, size_t *len);
sim_status messenger_socket_log(messenger_client *c, char **data, size_t *len);
sim_status messenger_read_blob(messenger_client *c, int64_t id, unsigned char **data, size_t *len, char *err,
                               size_t err_n);
messenger_client *messenger_client_remote(const char *ip, const char *password, const char *config_dir);
int messenger_password_save(messenger_client *c, const char *password);
int messenger_client_is_remote(const messenger_client *c);
int messenger_client_owns_call(const messenger_client *c);
void messenger_client_note_request(messenger_client *c, int kind, int status);
void messenger_client_note_event(messenger_client *c, const session_event *ev);
int messenger_pcm_send(messenger_client *c, const void *frame, size_t n);
int messenger_pcm_take(messenger_client *c, void *dst, size_t n);
void messenger_client_pcm_push(messenger_client *c, const void *frame, size_t n);

#endif
