#ifndef FOUNDATION_FAKE_H
#define FOUNDATION_FAKE_H

#include <stddef.h>
#include <stdint.h>

#include "sim7600/platform.h"

typedef struct {
    int read_rc;
    char file[8192];
    size_t file_len;
    int write_mode;
    int mkdir_mode;
    int write_fail;
    int mkdir_fail;
    int rename_fail;
    int64_t size;
    int size_rc;
    int appends;
    char appended[2048];
    size_t force_got;
} fake_io;

int64_t fake_mono(void *ctx);
void fake_iso(void *ctx, char *buf, size_t n);
int fake_read(void *ctx, const char *path, char *buf, size_t n, size_t *out);
int fake_write(void *ctx, const char *path, const void *data, size_t n, int mode);
int fake_append(void *ctx, const char *path, const void *data, size_t n, int mode);
int fake_mkdir(void *ctx, const char *path, int mode);
int fake_rename(void *ctx, const char *from, const char *to);
int fake_size(void *ctx, const char *path, int64_t *out);
int unused_serial(void *ctx, const char *path, int baud, int *fd);
void unused_close(void *ctx, int fd);
int unused_sw(void *ctx, int fd, const void *data, size_t n);
int unused_sr(void *ctx, int fd, void *data, size_t n, int timeout_ms);
int unused_list(void *ctx, const char *path, char names[][64], int max, int *count);
int unused_spawn(void *ctx, char *const argv[], int *pid, int *out_fd);
int unused_readfd(void *ctx, int fd, char *buf, size_t n);
int unused_sig(void *ctx, int pid, int sig);
int unused_wait(void *ctx, int pid, int timeout_ms, int *status);
int unused_pcm(void *ctx, const char *playback, const char *capture, int rate_hz);
int unused_pcm_io(void *ctx, const void *data, size_t n);
int unused_pcm_in(void *ctx, void *data, size_t n);
void unused_pcm_close(void *ctx);
platform make_platform(fake_io *io);
void fill_n(char *dst, size_t n, char c);
int exec_sql(const char *path, const char *sql);
int pragma_user_version(const char *path);
int contains_bytes(const uint8_t *hay, size_t n, const void *needle, size_t m);

void test_strings(void **state);
void test_text(void **state);
void test_config_and_log(void **state);
void test_pdu_and_sms(void **state);
void test_store(void **state);
void foundation_plan_gaps(void **state);
void foundation_branch_cover(void **state);
void foundation_store_edges(void **state);
void test_same_number(void **state);
void test_voicemail_wav(void **state);
void test_chime_and_audio_default(void **state);
void test_mms_picture(void **state);
void test_mms_send(void **state);

#endif
