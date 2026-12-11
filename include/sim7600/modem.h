#ifndef SIM7600_MODEM_H
#define SIM7600_MODEM_H

#include "sim7600/config.h"
#include "sim7600/types.h"

#define MODEM_LINKS_DEFAULT 10
#define MODEM_NAME_MODEM 14

typedef struct {
    int gps;
    int http;
    int ftp;
    int mail;
    int data;
    int socket;
    int links;
} modem_caps;

typedef struct {
    int valid;
    double lat;
    double lon;
    double alt;
    double speed;
    double course;
    int fix;
    int sats;
    char utc[40];
} gps_fix;

typedef struct {
    char arg[16][48];
    int argc;
} host_argv;

typedef struct {
    host_argv step[4];
    int n;
    int metric;
    int never_default;
} host_plan;

enum {
    FTP_LIST = 0,
    FTP_GET = 1,
    FTP_PUT = 2
};

enum {
    MAIL_OP_SEND = 0,
    MAIL_OP_LIST = 1,
    MAIL_OP_READ = 2,
    MAIL_OP_DELETE = 3
};

enum {
    SOCK_OP_OPEN = 0,
    SOCK_OP_LISTEN = 1,
    SOCK_OP_SEND = 2,
    SOCK_OP_CLOSE = 3
};

enum {
    SOCK_TCP = 0,
    SOCK_UDP = 1
};

typedef struct {
    int link;
    int udp;
    int listen;
    int tls;
    int verify;
    int transparent;
    char host[128];
    int port;
    char ca[SIM_PATH_MAX];
    char cert[SIM_PATH_MAX];
    char key[SIM_PATH_MAX];
} sock_request;

void caps_init(modem_caps *caps);
void caps_apply(modem_caps *caps, const char *command, int ok);

sim_status pin_command(const char *pin, char *out, size_t n);
sim_status puk_command(const char *puk, const char *next_pin, char *out, size_t n);
int pin_kind(const char *line);
sim_status pin_attempts(const char *line, int *pin_left, int *puk_left);

sim_status dial_command(const char *number, char *out, size_t n);
sim_status answer_command(char *out, size_t n);
sim_status hangup_command(char *out, size_t n);
sim_status dtmf_command(const char *tone, char *out, size_t n);
sim_status mute_command(int on, char *out, size_t n);
sim_status speaker_mute_command(int on, char *out, size_t n);
sim_status hold_command(int action, char *out, size_t n);
int call_is_ring(const char *line);
int call_voice(const char *line);
sim_status call_clip(const char *line, char *number, size_t n);
sim_status call_waiting_line(const char *line, char *number, size_t n);
sim_status ccfc_command(int reason, int mode, const char *number, char *out, size_t n);
sim_status ccfc_line(const char *line, int *status, char *number, size_t number_n);
sim_status clck_command(const char *facility, int mode, const char *password, char *out, size_t n);
sim_status clck_line(const char *line, int *status);
sim_status clir_command(int nval, char *out, size_t n);
sim_status clir_line(const char *line, int *nval);
sim_status ccwa_service_command(int on, char *out, size_t n);
sim_status ccwa_status_line(const char *line, int *status, int *class_out);
sim_status call_list_line(const char *line, int *stat, char *number, size_t n);
sim_status call_error_line(const char *line, char *text, size_t n);
int call_result(const char *line, char *result, size_t n);

sim_status pb_select_command(const char *memory, char *out, size_t n);
sim_status pb_read_command(char *out, size_t n);
sim_status pb_write_command(int index, const char *number, const char *name, int *truncated, char *out, size_t n);
sim_status pb_delete_command(int index, char *out, size_t n);
sim_status pb_parse(const char *line, int *index, char *number, size_t number_n, char *name, size_t name_n);

int notify_should(int related_focused);

const char *pcm_reg_command(int on);
const char *pcm_frm_command(void);
int64_t pcm_uplink_deadline(int64_t started_ms, int64_t finished_ms);
int pcm_collect(uint8_t *rest, size_t *rest_len, size_t rest_cap, const void *in, size_t in_len, size_t *used,
                uint8_t *frame, size_t frame_n);
int pcm_sample_peak(const void *data, size_t n);
int pcm_level_line(char *out, size_t n, int down_bytes, int down_peak, int up_bytes, int up_peak);

typedef struct pcm_desktop pcm_desktop;

pcm_desktop *pcm_desktop_open(size_t frame_n);
void pcm_desktop_close(pcm_desktop *desk);
int pcm_desktop_capture(pcm_desktop *desk, const void *data, size_t n);
int pcm_desktop_uplink(pcm_desktop *desk, void *out, size_t n);
int pcm_desktop_play(pcm_desktop *desk, const void *frame, size_t n);
int pcm_desktop_speaker(pcm_desktop *desk, void *out, size_t n);
sim_status audio_plan(int use_pi, int have_pcm, int volume, cmd_list *out, char *note, size_t note_n);
sim_status data_up_plan(const app_config *cfg, int internal, cmd_list *out);
sim_status data_down_plan(int internal, cmd_list *out);
sim_status data_host_plan(const char *iface, int route, host_plan *out);
sim_status data_dhcp_plan(const char *iface, int which, host_argv *out);
int data_registered(int stat);
const char *data_ipv6_note(void);

sim_status gps_power_command(int on, char *out, size_t n);
sim_status gps_query_command(char *out, size_t n);
sim_status gps_parse_info(const char *line, gps_fix *out);
sim_status nmea_parse(const char *sentence, gps_fix *out);
sim_status gps_fix_from_tpv(const char *json, gps_fix *out);

sim_status ussd_command(const char *text, char *out, size_t n);
sim_status ussd_cancel_command(char *out, size_t n);
sim_status ussd_parse(const char *line, char *text, size_t n, int *status);

int http_allowed(const char *command);
sim_status http_form(const char *method, const char *url, const char *headers, const char *body, cmd_list *out);
sim_status http_form_body(const char *method, const char *url, const char *content_type, const void *body, int body_len,
                          const char *proxy, cmd_list *out);
sim_status http_fetch(const char *method, const char *url, const char *body, uint8_t *out, size_t cap, size_t *out_len);
int cmgs_tpdu_len(const char *hex);

sim_status ftp_plan(const app_config *cfg, int action, int active, int resume, const char *remote, cmd_list *out);
sim_status ftp_fetch(const app_config *cfg, int action, int active, const char *remote, const char *local, uint8_t *out,
                     size_t cap, size_t *out_len);
const char *ftp_active_note(void);

sim_status mail_send_plan(const app_config *cfg, const char *to, const char *subject, const char *body,
                          const char *attach, cmd_list *out);
sim_status mail_list_plan(const app_config *cfg, cmd_list *out);
sim_status mail_read_plan(const app_config *cfg, int index, cmd_list *out);
sim_status mail_delete_plan(const app_config *cfg, int index, cmd_list *out);
sim_status mail_deliver(const app_config *cfg, int op, const char *to, const char *subject, const char *body,
                        const char *attach, int index, uint8_t *out, size_t cap, size_t *out_len);

sim_status sock_open_plan(const sock_request *req, cmd_list *out);
sim_status tcp_exchange(int op, const sock_request *req, const void *data, size_t data_len, uint8_t *out, size_t cap,
                        size_t *out_len);
sim_status sock_send_plan(int link, int nbytes, cmd_list *out);
sim_status sock_close_plan(int link, cmd_list *out);
const char *sock_cgnat_note(void);

sim_status parse_csq(const char *line, int *rssi);
sim_status parse_cops(const char *line, char *name, size_t n);
sim_status parse_reg(const char *line, int *stat);
sim_status parse_cnum(const char *line, char *number, size_t n);
sim_status parse_cgpaddr(const char *line, char *ip, size_t n);

sim_status cfun_command(int online, char *out, size_t n);
sim_status cfun_line(const char *line, int *value);
sim_status cnmp_command(int mode, char *out, size_t n);
sim_status cnmp_line(const char *line, int *mode);
sim_status cops_command(const char *digits, char *out, size_t n);
sim_status cpsi_line(const char *line, char *text, size_t n);
sim_status ciccid_line(const char *line, char *digits, size_t n);
sim_status cgsn_line(const char *line, char *imei, size_t n);
sim_status cclk_line(const char *line, char *clock, size_t n);
sim_status cimi_line(const char *line, char *imsi, size_t n);
sim_status csvm_line(const char *line, char *number, size_t n);
sim_status carrier_lookup(const char *name, const char *imsi, char *apn, size_t apn_n, char *mmsc, size_t mmsc_n,
                          char *proxy, size_t proxy_n);

#endif
