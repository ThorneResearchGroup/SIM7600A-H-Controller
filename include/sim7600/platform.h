#ifndef SIM7600_PLATFORM_H
#define SIM7600_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

struct session;

typedef struct platform platform;

struct platform {
    void *ctx;
    int64_t (*mono_ms)(void *ctx);
    void (*iso_utc)(void *ctx, char *buf, size_t n);
    int (*serial_open)(void *ctx, const char *path, int baud, int *fd);
    void (*serial_close)(void *ctx, int fd);
    int (*serial_write)(void *ctx, int fd, const void *data, size_t n);
    int (*serial_read)(void *ctx, int fd, void *data, size_t n, int timeout_ms);
    int (*read_file)(void *ctx, const char *path, char *buf, size_t n, size_t *out);
    int (*write_file)(void *ctx, const char *path, const void *data, size_t n, int mode);
    int (*append_file)(void *ctx, const char *path, const void *data, size_t n, int mode);
    int (*mkdirs)(void *ctx, const char *path, int mode);
    int (*rename_path)(void *ctx, const char *from, const char *to);
    int (*file_size)(void *ctx, const char *path, int64_t *out);
    int (*list_dir)(void *ctx, const char *path, char names[][64], int max, int *count);
    int (*spawn)(void *ctx, char *const argv[], int *pid, int *out_fd);
    int (*read_fd)(void *ctx, int fd, char *buf, size_t n);
    int (*signal_pid)(void *ctx, int pid, int sig);
    int (*wait_pid)(void *ctx, int pid, int timeout_ms, int *status);
    void (*close_fd)(void *ctx, int fd);
    int (*pcm_open)(void *ctx, const char *playback, const char *capture, int rate_hz);
    int (*pcm_write)(void *ctx, const void *data, size_t n);
    int (*pcm_read)(void *ctx, void *data, size_t n);
    void (*pcm_close)(void *ctx);
    int (*audio_devices)(void *ctx, int capture, char ids[][128], char labels[][128], int max, int *count);
    int (*start_gnss)(void *ctx, struct session *sess, int fd);
    void (*stop_gnss)(void *ctx);
    int (*start_pcm)(void *ctx, struct session *sess, int fd);
    void (*stop_pcm)(void *ctx);
    int (*canon_path)(void *ctx, const char *path, char *out, size_t n);
    int (*play_wav)(void *ctx, const char *path, const char *device);
    int (*wait_fd)(void *ctx, int fd, int timeout_ms);
    int (*chime)(void *ctx, const char *device);
};

typedef struct posix_state posix_state;

void platform_posix_init(platform *out, posix_state *state);
posix_state *posix_state_new(void);
void posix_state_free(posix_state *state);

#endif
