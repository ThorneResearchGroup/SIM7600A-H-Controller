#ifndef SIM7600_POSIX_INTERNAL_H
#define SIM7600_POSIX_INTERNAL_H

#include "sim7600/platform.h"

#include "sim7600/chime.h"
#include "sim7600/config.h"
#include "sim7600/log.h"
#include "sim7600/session.h"
#include "sim7600/str.h"
#include "sim7600/types.h"

#include <alsa/asoundlib.h>
#include <pulse/pulseaudio.h>
#include <pulse/simple.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/serial.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

struct posix_state {
    snd_pcm_t *play;
    snd_pcm_t *cap;
    pa_simple *pa_play;
    pa_simple *pa_cap;
    pthread_t gnss_thread;
    pthread_t pcm_thread;
    session *gnss_session;
    session *pcm_session;
    int gnss_fd;
    int pcm_fd;
    int gnss_on;
    int pcm_on;
    atomic_int gnss_stop;
    atomic_int pcm_stop;
    int pcm_rate;
    size_t pcm_frame;
    void *gst_pipe;
    void *gst_src;
    void *gst_sink;
    uint64_t gst_pts;
    uint8_t gst_cap[5120];
    size_t gst_cap_len;
    snd_pcm_t *wav_play;
    pa_simple *wav_pa;
    pthread_t wav_thread;
    int wav_on;
    atomic_int wav_stop;
    uint8_t *wav_pcm;
    size_t wav_len;
    char hs_card[1024];
    char hs_prev[1024];
    int hs_restore;
};

enum { AUDIO_ENUM_MS = 2000 };

enum { CAP_NAME_MAX = 512 };

int64_t posix_mono(void *ctx);
void posix_iso(void *ctx, char *buf, size_t n);
int posix_serial_open(void *ctx, const char *path, int baud, int *fd_out);
void posix_serial_close(void *ctx, int fd);
int posix_serial_write(void *ctx, int fd, const void *data, size_t n);
int posix_serial_read(void *ctx, int fd, void *data, size_t n, int timeout_ms);
int posix_read_file(void *ctx, const char *path, char *buf, size_t n, size_t *out);
int posix_write_file(void *ctx, const char *path, const void *data, size_t n, int mode);
int posix_append_file(void *ctx, const char *path, const void *data, size_t n, int mode);
int posix_mkdirs(void *ctx, const char *path, int mode);
int posix_rename(void *ctx, const char *from, const char *to);
int posix_file_size(void *ctx, const char *path, int64_t *out);
int posix_list_dir(void *ctx, const char *path, char names[][64], int max, int *count);
int posix_canon_path(void *ctx, const char *path, char *out, size_t n);
int posix_spawn(void *ctx, char *const argv[], int *pid, int *out_fd);
int posix_read_fd(void *ctx, int fd, char *buf, size_t n);
int posix_signal(void *ctx, int pid, int sig);
int posix_wait(void *ctx, int pid, int timeout_ms, int *status);
void posix_close_fd(void *ctx, int fd);
void close_simple(pa_simple **stream);
void pcm_shutdown(posix_state *st);
int open_alsa_stream(snd_pcm_t **out, const char *name, snd_pcm_stream_t stream, int nonblock);
int open_pa_stream(pa_simple **out, const char *device, pa_stream_direction_t dir, const char *stream,
                          const pa_buffer_attr *attr);
int open_resolved_capture(snd_pcm_t **alsa, pa_simple **pa, const char *configured, const char *stream);
int open_directed(snd_pcm_t **alsa, pa_simple **pa, const char *device, int capture, const char *stream, int rate_hz);
int pulse_wait(pa_mainloop *ml, int64_t deadline, const int *flag);
void pulse_drop(pa_mainloop *ml, pa_context *context, pa_operation *op, int *dead);
int probe_capture_name(const char *configured, char *chosen, size_t chosen_n);
int prepare_headset(posix_state *st, const char *capture, char *playback, size_t playback_n);
void restore_then_shutdown(posix_state *st);
int capture_is_direct(const char *device);
int posix_audio_devices(void *ctx, int capture, char ids[][128], char labels[][128], int max, int *count);
int pcm_gst_desc(char *out, size_t n, const char *playback, const char *capture, int rate_hz);
int posix_pcm_open(void *ctx, const char *playback, const char *capture, int rate_hz);
int posix_pcm_write(void *ctx, const void *data, size_t n);
int posix_pcm_read(void *ctx, void *data, size_t n);
void posix_pcm_close(void *ctx);
void stop_wav_play(posix_state *st);
int posix_play_wav(void *ctx, const char *path, const char *device);
int posix_wait_fd(void *ctx, int fd, int timeout_ms);
int posix_chime(void *ctx, const char *device);
void posix_stop_gnss(void *ctx);
int posix_start_gnss(void *ctx, session *sess, int fd);
void posix_stop_pcm(void *ctx);
int posix_start_pcm(void *ctx, session *sess, int fd);

#endif
