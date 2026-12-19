#ifndef SIM7600_CONFIG_H
#define SIM7600_CONFIG_H

#include "sim7600/platform.h"
#include "sim7600/types.h"

typedef struct {
    int baud;
    char port[64];
    char gnss_port[64];
    char pcm_port[64];
    int pcm_ready;
    int audio_pi;
    int audio_chosen;
    char playback[128];
    char capture[128];
    int volume;
    char apn[64];
    char apn_user[64];
    char apn_password[64];
    int apn_auth;
    int route;
    int quit_hangup;
    int have_window;
    int window_x, window_y, window_w, window_h;
    int chat_w, chat_h;
    char ftp_host[128];
    char ftp_user[64];
    char ftp_password[64];
    int ftp_port;
    char mail_smtp[128];
    int mail_smtp_port;
    char mail_user[64];
    char mail_password[64];
    char mail_from[128];
    char mail_pop[128];
    int mail_pop_port;
    int mail_ssl;
    char tls_ca[SIM_PATH_MAX];
    char tls_cert[SIM_PATH_MAX];
    char tls_key[SIM_PATH_MAX];
    char mailbox[SIM_NUM_MAX];
    int voicemail_local;
    int ring_seconds;
    char mmsc[256];
    char mms_proxy[128];
    char data_dir[SIM_PATH_MAX];
    char config_dir[SIM_PATH_MAX];
    char db_path[SIM_PATH_MAX];
    char log_path[SIM_PATH_MAX];
    char config_path[SIM_PATH_MAX];
} app_config;

void config_init(app_config *cfg);
sim_status config_set_paths(app_config *cfg, const char *home, const char *xdg_config, const char *xdg_data);
sim_status config_parse(app_config *cfg, const char *text);
sim_status config_format(const app_config *cfg, char *out, size_t out_n);
sim_status config_load(app_config *cfg, const platform *io, const char *path);
sim_status config_save(const app_config *cfg, const platform *io);
int voicemail_ring_seconds(const app_config *cfg);
int voicemail_local_on(const app_config *cfg);
const char *audio_device_name(const char *configured);
int audio_source_is_monitor(const char *name);
int audio_capture_source(const char *configured, const char *default_source, const char *const *sources, int count,
                         char *out, size_t out_n);
int audio_headset_route(const char *capture, const char *const *profiles, int count, char *card, size_t card_n,
                        char *profile, size_t profile_n, char *playback, size_t playback_n);
int audio_handsfree_ready(const char *profile, int rate, int channels);

#endif
