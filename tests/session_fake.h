#ifndef SESSION_FAKE_H
#define SESSION_FAKE_H

#include <stddef.h>
#include <stdint.h>

#include "sim7600/session.h"

typedef struct {
    int64_t now;
    char rx[16384];
    size_t rx_len;
    char acc[512];
    size_t acc_len;
    int reads;
    char saved_port[64];
    char sent[32768];
    size_t sent_len;
    char inject[800];
    char pdu[400];
    char unread[400];
    int bin_left;
    int plan;
    int cip_mode;
    int net_mode;
    int stat_mode;
    int fsmem_mode;
    int http_mode;
    int http_fail;
    int gen_body;
    int gen_ok;
    int cpms_sm;
    int cipmux_range;
    int fd_next;
    int gnss_fd;
    int gnss_fd_set;
    int pcm_fd;
    int pcm_fd_set;
    int pcm_closes;
    int pcm_close_at;
    int read_gnss;
    int read_pcm;
    int gnss_starts;
    int gnss_stops;
    int pcm_starts;
    int pcm_stops;
    int pcm_to_dev;
    int pcm_to_modem;
    int pcm_from_dev;
    int pcm_reg_error;
    int pcm_frm_error;
    int pcm_query_error;
    int pcm_bw_error;
    int pcm_frm_query;
    int pcm_rate;
    int next_error;
    int withhold_ok;
    int cnmi_fail;
    int next_no_carrier;
    int pcm_short;
    int pcm_zero_left;
    uint8_t pcm_acc[640];
    int pcm_acc_n;
    int ccfc_error;
    int radio_error;
    int pcm_last_n;
    int pcm_write_max;
    uint8_t pcm_last[640];
    int pcm_mic_set;
    int pcm_mic_sample;
    uint8_t pcm_played[640];
    int pcm_played_n;
    char clcc[180];
    char scan_usb[64];
    int canon_fail;
    int seq;
    int spawn_n;
    int spawn_seq;
    int open_ok;
    int open_seq;
    int open_fail;
    char spawn_arg[4][SIM_PATH_MAX];
    char cimi[24];
    char cops_line[80];
    char csvm_line[80];
    int at_wrote;
    int at_answer_n;
    int at_silent;
    int reset_n;
    int opens;
    int opens_at_ok;
    char first_ok[16];
    char spawn_line[6][SIM_PATH_MAX];
    int spawn_lines;
} fake_io;

/* Complete type so plan_reply can sizeof the array defined in test_session_mms.c. */
extern const uint8_t mms_retrieve_body[71];

int64_t fake_now(void *ctx);
void fake_iso(void *ctx, char *buf, size_t n);
void queue_text(fake_io *fake, const char *text);
void queue_bytes(fake_io *fake, const void *data, size_t n);
int plan_reply(fake_io *fake, const char *cmd);
int prompt_command(fake_io *fake, const char *cmd);
void reply_for(fake_io *fake, const char *cmd);
int fake_open(void *ctx, const char *path, int baud, int *fd);
void fake_close(void *ctx, int fd);
int fake_write(void *ctx, int fd, const void *data, size_t n);
int fake_read(void *ctx, int fd, void *data, size_t n, int timeout_ms);
int fake_spawn(void *ctx, char *const argv[], int *pid, int *out_fd);
int fake_read_fd(void *ctx, int fd, char *buf, size_t n);
int fake_signal(void *ctx, int pid, int sig);
int fake_wait(void *ctx, int pid, int timeout_ms, int *status);
void test_session_sms(void **state);
void test_offline_sms(void **state);
int fake_file_size(void *ctx, const char *path, int64_t *out);
int fake_read_file(void *ctx, const char *path, char *buf, size_t n, size_t *out);
void arm_platform(platform *io, fake_io *fake);
int list_has(const cmd_list *list, const char *text);
void clear_sent(fake_io *fake);
int pump_some(session *modem, int spins, session_event *hit, int kind, const char *text);
void expect_now(session *modem, const sim_request *req, const char *text);
int fake_start_gnss(void *ctx, session *sess, int fd);
void fake_stop_gnss(void *ctx);
int fake_start_pcm(void *ctx, session *sess, int fd);
void fake_stop_pcm(void *ctx);
int fake_pcm_open(void *ctx, const char *playback, const char *capture, int rate_hz);
void fill_le_frame(uint8_t *data, size_t n, int sample);
int le_sample_at(const uint8_t *data);
int fake_pcm_write(void *ctx, const void *data, size_t n);
int fake_pcm_read_dev(void *ctx, void *data, size_t n);
void fake_pcm_close(void *ctx);
session *boot_modem(fake_io *fake, platform *io, app_config *cfg, store *db, int *saw_data);
void session_plan_gaps(void **state);
void session_nmea_ingest(void **state);
void test_session_inhibit_canonical(void **state);
void test_session_at_reset(void **state);
int fake_mkdirs(void *ctx, const char *path, int mode);
void test_session_mms(void **state);
void test_session_mms_send(void **state);
void session_forward_setup(void **state);
void session_radio(void **state);
void session_call_control(void **state);
void test_session_picture_chat(void **state);
void test_session_fizz(void **state);

#endif
