#define _GNU_SOURCE

#include <alsa/asoundlib.h>
#include <cmocka.h>
#include <gst/gst.h>
#include <pulse/pulseaudio.h>
#include <pulse/simple.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include "sim7600/platform.h"
#include "sim7600/str.h"
#include "posix_internal.h"
#include "../src/core/session_internal.h"

int audio_helper_main(int argc, char **argv);
int alert_write_default(const void *samples, size_t bytes);
int audio_helper_fail_state;

static int run_helper(int argc, char **argv, const char *stdin_bytes) {
    int fds[2];
    int saved;
    int rc;
    size_t len = stdin_bytes != NULL ? strlen(stdin_bytes) : 0;
    assert_int_equal(pipe(fds), 0);
    if (len > 0) {
        assert_int_equal(write(fds[1], stdin_bytes, len), (int)len);
    }
    assert_int_equal(close(fds[1]), 0);
    saved = dup(STDIN_FILENO);
    assert_true(saved >= 0);
    assert_int_equal(dup2(fds[0], STDIN_FILENO), STDIN_FILENO);
    assert_int_equal(close(fds[0]), 0);
    rc = audio_helper_main(argc, argv);
    assert_int_equal(dup2(saved, STDIN_FILENO), STDIN_FILENO);
    assert_int_equal(close(saved), 0);
    return rc;
}

static atomic_int pcm_write_n;
static atomic_uint pcm_write_sz[4];
static atomic_int pcm_short_arm;
static atomic_int pcm_write_fail;
static atomic_int pcm_read_n;
static atomic_int pcm_recover_n;
static atomic_int pcm_epipe_arm;
static atomic_int pcm_open_fail;
static atomic_int pcm_fail_once;
static int headset_fake;
static char hs_active[64];
static char hs_sets[4][64];
static int hs_set_n;
static pa_context_notify_cb_t hs_state_cb;
static void *hs_state_ud;
static pa_context *hs_ctx;
static int hs_state_sent;
static pa_card_info_cb_t hs_info_cb;
static void *hs_info_ud;
static int hs_info_pending;
static pa_context_success_cb_t hs_success_cb;
static void *hs_success_ud;
static int hs_success_pending;
static char hs_fake_op;

GstStateChangeReturn __real_gst_element_set_state(GstElement *element, GstState state);

/* BlueZ profile checks must not open a sound daemon. A failed open is the wrapped state change. */
GstStateChangeReturn __wrap_gst_element_set_state(GstElement *element, GstState state) {
    if (atomic_load(&pcm_open_fail) != 0 || atomic_exchange(&pcm_fail_once, 0) != 0) {
        (void)element;
        (void)state;
        return GST_STATE_CHANGE_FAILURE;
    }
    if (headset_fake) {
        (void)element;
        (void)state;
        return GST_STATE_CHANGE_SUCCESS;
    }
    return __real_gst_element_set_state(element, state);
}

static void headset_reset(const char *active) {
    headset_fake = 1;
    hs_set_n = 0;
    hs_state_cb = NULL;
    hs_state_ud = NULL;
    hs_ctx = NULL;
    hs_state_sent = 0;
    hs_info_cb = NULL;
    hs_info_ud = NULL;
    hs_info_pending = 0;
    hs_success_cb = NULL;
    hs_success_ud = NULL;
    hs_success_pending = 0;
    memset(hs_active, 0, sizeof hs_active);
    memset(hs_sets, 0, sizeof hs_sets);
    if (active != NULL) {
        strncpy(hs_active, active, sizeof hs_active - 1);
    }
}

int __wrap_snd_pcm_open(snd_pcm_t **pcmp, const char *name, snd_pcm_stream_t stream, int mode) {
    (void)name;
    (void)stream;
    (void)mode;
    if (atomic_load(&pcm_open_fail) != 0) {
        return -1;
    }
    *pcmp = (snd_pcm_t *)(intptr_t)1;
    return 0;
}

int __wrap_snd_pcm_set_params(snd_pcm_t *pcm, snd_pcm_format_t format, snd_pcm_access_t access, unsigned int channels,
                              unsigned int rate, int soft_resample, unsigned int latency) {
    (void)pcm;
    (void)format;
    (void)access;
    (void)channels;
    (void)rate;
    (void)soft_resample;
    (void)latency;
    return 0;
}

int snd_pcm_drain(snd_pcm_t *pcm) {
    (void)pcm;
    return 0;
}

snd_pcm_sframes_t __wrap_snd_pcm_writei(snd_pcm_t *pcm, const void *buffer, snd_pcm_uframes_t size) {
    int n;
    (void)pcm;
    (void)buffer;
    if (atomic_exchange(&pcm_write_fail, 0) != 0) {
        return -EIO;
    }
    n = atomic_fetch_add(&pcm_write_n, 1);
    if (n >= 0 && n < 4) {
        atomic_store(&pcm_write_sz[n], (unsigned int)size);
    }
    if (atomic_load(&pcm_short_arm) != 0 && size == 160) {
        atomic_store(&pcm_short_arm, 0);
        return 10;
    }
    return (snd_pcm_sframes_t)size;
}

snd_pcm_sframes_t __wrap_snd_pcm_readi(snd_pcm_t *pcm, void *buffer, snd_pcm_uframes_t size) {
    (void)pcm;
    atomic_fetch_add(&pcm_read_n, 1);
    if (atomic_exchange(&pcm_epipe_arm, 0) != 0) {
        return -EPIPE;
    }
    memset(buffer, 0, size * 2);
    return (snd_pcm_sframes_t)size;
}

int snd_pcm_recover(snd_pcm_t *pcm, int err, int silent) {
    (void)pcm;
    (void)silent;
    atomic_fetch_add(&pcm_recover_n, 1);
    if (err == -EPIPE) {
        return 0;
    }
    return err < 0 ? err : -err;
}

int __wrap_snd_pcm_close(snd_pcm_t *pcm) {
    (void)pcm;
    return 0;
}

int __wrap_pa_context_connect(pa_context *c, const char *server, pa_context_flags_t flags, const pa_spawn_api *api) {
    (void)server;
    (void)flags;
    (void)api;
    if (!headset_fake) {
        return -1;
    }
    hs_ctx = c;
    hs_state_sent = 0;
    hs_info_pending = 0;
    hs_success_pending = 0;
    return 0;
}

static void load_fn(void *dst, const char *name) {
    void *sym = dlsym(RTLD_NEXT, name);
    memcpy(dst, &sym, sizeof sym);
}

pa_context_state_t pa_context_get_state(const pa_context *c) {
    pa_context_state_t (*real)(const pa_context *);
    if (headset_fake) {
        (void)c;
        return PA_CONTEXT_READY;
    }
    load_fn(&real, "pa_context_get_state");
    return real(c);
}

void pa_context_set_state_callback(pa_context *c, pa_context_notify_cb_t cb, void *userdata) {
    void (*real)(pa_context *, pa_context_notify_cb_t, void *);
    if (headset_fake) {
        hs_state_cb = cb;
        hs_state_ud = userdata;
        hs_state_sent = 0;
    }
    load_fn(&real, "pa_context_set_state_callback");
    real(c, cb, userdata);
}

int pa_mainloop_prepare(pa_mainloop *m, int timeout) {
    int (*real)(pa_mainloop *, int);
    if (headset_fake) {
        (void)m;
        (void)timeout;
        return 0;
    }
    load_fn(&real, "pa_mainloop_prepare");
    return real(m, timeout);
}

int pa_mainloop_poll(pa_mainloop *m) {
    int (*real)(pa_mainloop *);
    if (headset_fake) {
        (void)m;
        return 0;
    }
    load_fn(&real, "pa_mainloop_poll");
    return real(m);
}

static void hs_emit_card(void) {
    pa_card_profile_info2 a2dp;
    pa_card_profile_info2 hfp;
    pa_card_profile_info2 *list[3];
    pa_card_info info;
    pa_card_info_cb_t cb;
    void *ud;
    if (!hs_info_pending || hs_info_cb == NULL) {
        return;
    }
    cb = hs_info_cb;
    ud = hs_info_ud;
    hs_info_pending = 0;
    memset(&a2dp, 0, sizeof a2dp);
    memset(&hfp, 0, sizeof hfp);
    memset(&info, 0, sizeof info);
    a2dp.name = "a2dp-sink";
    hfp.name = "headset-head-unit";
    list[0] = &a2dp;
    list[1] = &hfp;
    list[2] = NULL;
    info.profiles2 = list;
    info.n_profiles = 2;
    info.active_profile2 = strcmp(hs_active, "headset-head-unit") == 0 ? &hfp : &a2dp;
    cb(hs_ctx, &info, 0, ud);
    cb(hs_ctx, NULL, 1, ud);
}

int pa_mainloop_dispatch(pa_mainloop *m) {
    int (*real)(pa_mainloop *);
    if (!headset_fake) {
        load_fn(&real, "pa_mainloop_dispatch");
        return real(m);
    }
    (void)m;
    if (hs_state_cb != NULL && !hs_state_sent) {
        pa_context_notify_cb_t cb = hs_state_cb;
        void *ud = hs_state_ud;
        hs_state_sent = 1;
        cb(hs_ctx, ud);
    }
    hs_emit_card();
    if (hs_success_pending && hs_success_cb != NULL) {
        pa_context_success_cb_t cb = hs_success_cb;
        void *ud = hs_success_ud;
        hs_success_pending = 0;
        cb(hs_ctx, 1, ud);
    }
    return 0;
}

pa_operation *pa_context_get_server_info(pa_context *c, pa_server_info_cb_t cb, void *userdata) {
    pa_operation *(*real)(pa_context *, pa_server_info_cb_t, void *);
    if (headset_fake) {
        (void)c;
        (void)cb;
        (void)userdata;
        return NULL;
    }
    load_fn(&real, "pa_context_get_server_info");
    return real(c, cb, userdata);
}

pa_operation *pa_context_get_source_info_list(pa_context *c, pa_source_info_cb_t cb, void *userdata) {
    pa_operation *(*real)(pa_context *, pa_source_info_cb_t, void *);
    if (headset_fake) {
        (void)c;
        (void)cb;
        (void)userdata;
        return NULL;
    }
    load_fn(&real, "pa_context_get_source_info_list");
    return real(c, cb, userdata);
}

pa_operation *pa_context_get_card_info_by_name(pa_context *c, const char *name, pa_card_info_cb_t cb, void *userdata) {
    pa_operation *(*real)(pa_context *, const char *, pa_card_info_cb_t, void *);
    if (!headset_fake) {
        load_fn(&real, "pa_context_get_card_info_by_name");
        return real(c, name, cb, userdata);
    }
    (void)c;
    (void)name;
    hs_info_cb = cb;
    hs_info_ud = userdata;
    hs_info_pending = 1;
    return (pa_operation *)&hs_fake_op;
}

pa_operation *pa_context_set_card_profile_by_name(pa_context *c, const char *name, const char *profile,
                                                 pa_context_success_cb_t cb, void *userdata) {
    pa_operation *(*real)(pa_context *, const char *, const char *, pa_context_success_cb_t, void *);
    if (!headset_fake) {
        load_fn(&real, "pa_context_set_card_profile_by_name");
        return real(c, name, profile, cb, userdata);
    }
    (void)c;
    (void)name;
    if (profile != NULL) {
        strncpy(hs_active, profile, sizeof hs_active - 1);
        hs_active[sizeof hs_active - 1] = '\0';
        if (hs_set_n < 4) {
            strncpy(hs_sets[hs_set_n], profile, sizeof hs_sets[0] - 1);
            hs_sets[hs_set_n][sizeof hs_sets[0] - 1] = '\0';
            hs_set_n++;
        }
    }
    hs_success_cb = cb;
    hs_success_ud = userdata;
    hs_success_pending = 1;
    return (pa_operation *)&hs_fake_op;
}

void pa_operation_unref(pa_operation *o) {
    void (*real)(pa_operation *);
    if (headset_fake) {
        (void)o;
        return;
    }
    load_fn(&real, "pa_operation_unref");
    real(o);
}

void pa_operation_cancel(pa_operation *o) {
    void (*real)(pa_operation *);
    if (headset_fake) {
        (void)o;
        return;
    }
    load_fn(&real, "pa_operation_cancel");
    real(o);
}

pa_simple *pa_simple_new(const char *server, const char *name, pa_stream_direction_t dir, const char *dev,
                         const char *stream_name, const pa_sample_spec *ss, const pa_channel_map *map,
                         const pa_buffer_attr *attr, int *error) {
    pa_simple *(*real)(const char *, const char *, pa_stream_direction_t, const char *, const char *,
                       const pa_sample_spec *, const pa_channel_map *, const pa_buffer_attr *, int *);
    if (headset_fake) {
        if (error != NULL) {
            *error = PA_ERR_CONNECTIONREFUSED;
        }
        return NULL;
    }
    load_fn(&real, "pa_simple_new");
    return real(server, name, dir, dev, stream_name, ss, map, attr, error);
}

static void test_files_and_process(void **state) {
    posix_state *ps;
    platform io;
    char dir[] = "/tmp/sim7600-posix-XXXXXX";
    char path[512];
    char nested[512];
    char buf[64];
    size_t got = 0;
    int64_t sz = 0;
    char names[8][64];
    int count = 0;
    int pid = -1;
    int fd = -1;
    int status = 1;
    char *argv[] = {"/bin/echo", "hello-sim", NULL};
    char utc[40];
    int master;
    int serial = -1;
    char *slave;
    (void)state;

    assert_non_null(mkdtemp(dir));
    ps = posix_state_new();
    assert_non_null(ps);
    platform_posix_init(&io, ps);
    assert_non_null(io.start_gnss);
    assert_non_null(io.stop_gnss);
    assert_non_null(io.start_pcm);
    assert_non_null(io.stop_pcm);
    assert_true(io.mono_ms(io.ctx) > 0);
    io.iso_utc(io.ctx, utc, sizeof utc);
    assert_non_null(strchr(utc, 'T'));
    assert_int_equal(utc[strlen(utc) - 1], 'Z');

    snprintf(path, sizeof path, "%s/note.txt", dir);
    assert_int_equal(io.write_file(io.ctx, path, "abc", 3, 0600), 0);
    assert_int_equal(io.read_file(io.ctx, path, buf, sizeof buf, &got), 0);
    assert_int_equal(got, 3);
    assert_string_equal(buf, "abc");
    assert_int_equal(io.file_size(io.ctx, path, &sz), 0);
    assert_int_equal(sz, 3);
    assert_int_equal(io.append_file(io.ctx, path, "de", 2, 0600), 0);
    assert_int_equal(io.read_file(io.ctx, "/no/such/sim7600-file", buf, sizeof buf, &got), 1);
    snprintf(nested, sizeof nested, "%s/sub/inner", dir);
    assert_int_equal(io.mkdirs(io.ctx, nested, 0700), 0);
    snprintf(nested, sizeof nested, "%s/sub/renamed.txt", dir);
    assert_int_equal(io.rename_path(io.ctx, path, nested), 0);
    assert_int_equal(io.list_dir(io.ctx, dir, names, 8, &count), 0);
    assert_true(count >= 1);

    assert_int_equal(io.spawn(io.ctx, argv, &pid, &fd), 0);
    assert_true(pid > 0);
    got = 0;
    buf[0] = '\0';
    while (got + 1 < sizeof buf) {
        int n = io.read_fd(io.ctx, fd, buf + got, sizeof buf - 1 - got);
        if (n <= 0) {
            break;
        }
        got += (size_t)n;
        buf[got] = '\0';
        if (strchr(buf, '\n') != NULL) {
            break;
        }
    }
    assert_non_null(strstr(buf, "hello-sim"));
    assert_int_equal(io.wait_pid(io.ctx, pid, 2000, &status), 0);
    assert_int_equal(status, 0);
    io.close_fd(io.ctx, fd);

    {
        char ids[4][128];
        char labels[4][128];
        int listed = -1;
        assert_int_equal(io.audio_devices(io.ctx, 0, ids, labels, 4, &listed), 0);
        assert_true(listed >= 1);
        assert_int_equal(ids[0][0], '\0');
        assert_string_equal(labels[0], "System default");
        assert_int_equal(io.audio_devices(io.ctx, 1, ids, labels, 4, &listed), 0);
        assert_true(listed >= 1);
        assert_string_equal(labels[0], "System default");
    }

    master = posix_openpt(O_RDWR | O_NOCTTY);
    assert_true(master >= 0);
    assert_int_equal(grantpt(master), 0);
    assert_int_equal(unlockpt(master), 0);
    slave = ptsname(master);
    assert_non_null(slave);
    assert_int_equal(io.serial_open(io.ctx, slave, 115200, &serial), 0);
    assert_int_equal(write(master, "ping", 4), 4);
    got = 0;
    buf[0] = '\0';
    {
        int n = io.serial_read(io.ctx, serial, buf, sizeof buf, 500);
        assert_true(n >= 4);
        buf[n] = '\0';
        assert_non_null(strstr(buf, "ping"));
    }
    assert_int_equal(io.serial_write(io.ctx, serial, "pong", 4), 4);
    io.serial_close(io.ctx, serial);
    close(master);
    posix_state_free(ps);
}

static void test_canon_path(void **state) {
    posix_state *ps;
    platform io;
    char dir[] = "/tmp/sim7600-canon-XXXXXX";
    char got[SIM_PATH_MAX];
    char tiny[4];
    char *expect;
    (void)state;

    ps = posix_state_new();
    assert_non_null(ps);
    platform_posix_init(&io, ps);
    assert_non_null(io.canon_path);
    assert_int_equal(io.canon_path(io.ctx, NULL, got, sizeof got), -1);
    assert_int_equal(io.canon_path(io.ctx, "/tmp", NULL, sizeof got), -1);
    assert_int_equal(io.canon_path(io.ctx, "/tmp", got, 0), -1);
    assert_int_equal(io.canon_path(io.ctx, "/no/such/sim7600-canon-missing", got, sizeof got), -1);
    assert_non_null(mkdtemp(dir));
    expect = realpath(dir, NULL);
    assert_non_null(expect);
    assert_int_equal(io.canon_path(io.ctx, dir, tiny, sizeof tiny), -1);
    assert_int_equal(io.canon_path(io.ctx, dir, got, sizeof got), 0);
    assert_string_equal(got, expect);
    free(expect);
    assert_int_equal(rmdir(dir), 0);
    posix_state_free(ps);
    printf("canon path\n");
}

static void test_platform_sysfs_attr(void **state) {
    posix_state *ps;
    platform io;
    char buf[16];
    char expect[64];
    char dir[] = "/tmp/sim7600-posix-sysfs-XXXXXX";
    char path[256];
    char long_body[64];
    struct stat st;
    size_t got = 99;
    int fd;
    ssize_t nread;
    (void)state;

    assert_int_equal(stat("/sys/bus/usb/devices/usb1/idVendor", &st), 0);
    assert_true(st.st_size > (off_t)sizeof buf);

    fd = open("/sys/bus/usb/devices/usb1/idVendor", O_RDONLY | O_CLOEXEC);
    assert_true(fd >= 0);
    nread = read(fd, expect, sizeof expect - 1);
    assert_true(nread > 0);
    assert_true((size_t)nread < sizeof buf);
    expect[nread] = '\0';
    close(fd);

    ps = posix_state_new();
    assert_non_null(ps);
    platform_posix_init(&io, ps);
    memset(buf, 'x', sizeof buf);
    assert_int_equal(io.read_file(io.ctx, "/sys/bus/usb/devices/usb1/idVendor", buf, sizeof buf, &got), 0);
    assert_int_equal(got, (size_t)nread);
    assert_string_equal(buf, expect);

    assert_non_null(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/overlong.txt", dir);
    memset(long_body, 'A', sizeof long_body);
    assert_int_equal(io.write_file(io.ctx, path, long_body, sizeof long_body, 0600), 0);
    got = 0;
    assert_int_equal(io.read_file(io.ctx, path, buf, sizeof buf, &got), -1);

    posix_state_free(ps);
}

static void test_platform_spawn_long_path(void **state) {
    posix_state *ps;
    platform io;
    char *saved;
    char *long_path;
    const char *old;
    char *argv[] = {"true", NULL};
    int pid = 0;
    int fd = -1;
    (void)state;

    old = getenv("PATH");
    saved = old != NULL ? strdup(old) : NULL;
    long_path = malloc(514);
    assert_non_null(long_path);
    memset(long_path, 'p', 513);
    long_path[513] = '\0';
    assert_true(strlen(long_path) > 512);
    assert_int_equal(setenv("PATH", long_path, 1), 0);
    ps = posix_state_new();
    assert_non_null(ps);
    platform_posix_init(&io, ps);
    assert_int_equal(io.spawn(io.ctx, argv, &pid, &fd), -1);
    if (saved != NULL) {
        assert_int_equal(setenv("PATH", saved, 1), 0);
    } else {
        unsetenv("PATH");
    }
    free(saved);
    free(long_path);
    posix_state_free(ps);
}

static void test_platform_spawn_stderr(void **state) {
    posix_state *ps;
    platform io;
    char errpath[] = "/tmp/sim7600-spawn-err-XXXXXX";
    char buf[128];
    char errbuf[1024];
    struct stat st;
    int errfd;
    int saved;
    int redirected = 0;
    int pid = -1;
    int fd = -1;
    int status = 1;
    int rc;
    size_t got = 0;
    ssize_t nerr;
    char *argv[] = {"/bin/sh", "-c", "echo spawn-out; echo spawn-err >&2", NULL};
    (void)state;

    errfd = mkstemp(errpath);
    assert_true(errfd >= 0);
    ps = posix_state_new();
    assert_non_null(ps);
    platform_posix_init(&io, ps);

    saved = dup(STDERR_FILENO);
    assert_true(saved >= 0);
    if (dup2(errfd, STDERR_FILENO) == STDERR_FILENO) {
        redirected = 1;
    }
    rc = redirected ? io.spawn(io.ctx, argv, &pid, &fd) : -1;
    if (redirected) {
        dup2(saved, STDERR_FILENO);
    }
    close(saved);
    assert_true(redirected);
    assert_int_equal(rc, 0);
    assert_true(pid > 0);

    got = 0;
    buf[0] = '\0';
    while (got + 1 < sizeof buf) {
        int n = io.read_fd(io.ctx, fd, buf + got, sizeof buf - 1 - got);
        if (n <= 0) {
            break;
        }
        got += (size_t)n;
        buf[got] = '\0';
    }
    assert_non_null(strstr(buf, "spawn-out"));

    assert_int_equal(fstat(errfd, &st), 0);
    assert_true(st.st_size >= 0);
    assert_true(st.st_size < (off_t)sizeof errbuf);
    nerr = pread(errfd, errbuf, sizeof errbuf - 1, 0);
    assert_true(nerr >= 0);
    errbuf[nerr] = '\0';
    assert_null(strstr(errbuf, "spawn-err"));
    close(errfd);
    unlink(errpath);

    assert_int_equal(io.wait_pid(io.ctx, pid, 2000, &status), 0);
    assert_int_equal(status, 0);
    io.close_fd(io.ctx, fd);
    posix_state_free(ps);
}

static void put_le16(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
}

static void put_le32(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
    p[2] = (unsigned char)((v >> 16) & 0xffu);
    p[3] = (unsigned char)((v >> 24) & 0xffu);
}

/* Minimal valid 8 kHz 16-bit mono WAV: one silent frame. */
static void write_min_wav(const char *path) {
    unsigned char wav[46];
    FILE *fp;
    memset(wav, 0, sizeof wav);
    memcpy(wav, "RIFF", 4);
    put_le32(wav + 4, 38);
    memcpy(wav + 8, "WAVE", 4);
    memcpy(wav + 12, "fmt ", 4);
    put_le32(wav + 16, 16);
    put_le16(wav + 20, 1);
    put_le16(wav + 22, 1);
    put_le32(wav + 24, 8000);
    put_le32(wav + 28, 16000);
    put_le16(wav + 32, 2);
    put_le16(wav + 34, 16);
    memcpy(wav + 36, "data", 4);
    put_le32(wav + 40, 2);
    fp = fopen(path, "wb");
    assert_non_null(fp);
    assert_int_equal(fwrite(wav, 1, sizeof wav, fp), sizeof wav);
    assert_int_equal(fclose(fp), 0);
}

static void test_platform_faults(void **state) {
    posix_state *ps;
    platform io;
    char dir[] = "/tmp/sim7600-posix-fault-XXXXXX";
    char path[512];
    char buf[64];
    char names[8][64];
    size_t got = 0;
    int count = 0;
    int i;
    int master;
    int pre;
    int serial = -1;
    char *slave;
    struct termios tio;
    (void)state;

    assert_non_null(mkdtemp(dir));
    ps = posix_state_new();
    assert_non_null(ps);
    platform_posix_init(&io, ps);
    snprintf(path, sizeof path, "%s/note.txt", dir);
    assert_int_equal(io.write_file(io.ctx, path, "old", 3, 0600), 0);
    assert_int_equal(chmod(dir, 0555), 0);
    i = io.write_file(io.ctx, path, "new", 3, 0600);
    assert_int_equal(chmod(dir, 0700), 0);
    assert_int_equal(i, -1);
    assert_int_equal(io.read_file(io.ctx, path, buf, sizeof buf, &got), 0);
    assert_string_equal(buf, "old");
    assert_int_equal(io.write_file(io.ctx, path, "new", 3, 0600), 0);
    assert_int_equal(io.read_file(io.ctx, path, buf, sizeof buf, &got), 0);
    assert_string_equal(buf, "new");

    for (i = 0; i < 5; i++) {
        int fd;
        snprintf(path, sizeof path, "%s/n%d", dir, i);
        fd = open(path, O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
        assert_true(fd >= 0);
        close(fd);
    }
    assert_int_equal(io.list_dir(io.ctx, dir, names, 4, &count), -1);
    assert_int_equal(io.list_dir(io.ctx, dir, names, 8, &count), 0);
    assert_int_equal(count, 6);

    master = posix_openpt(O_RDWR | O_NOCTTY);
    assert_true(master >= 0);
    assert_int_equal(grantpt(master), 0);
    assert_int_equal(unlockpt(master), 0);
    slave = ptsname(master);
    assert_non_null(slave);
    pre = open(slave, O_RDWR | O_NOCTTY | O_CLOEXEC);
    assert_true(pre >= 0);
    assert_int_equal(tcgetattr(pre, &tio), 0);
    tio.c_cflag |= (tcflag_t)(CSTOPB | CRTSCTS);
    assert_int_equal(tcsetattr(pre, TCSANOW, &tio), 0);
    close(pre);
    assert_int_equal(io.serial_open(io.ctx, slave, 115200, &serial), 0);
    assert_int_equal(tcgetattr(serial, &tio), 0);
    assert_int_equal(tio.c_cflag & CSTOPB, 0);
    assert_int_equal(tio.c_cflag & CRTSCTS, 0);
    assert_int_equal(io.serial_read(io.ctx, serial, buf, sizeof buf, 30), 0);
    close(master);
    assert_int_equal(io.serial_read(io.ctx, serial, buf, sizeof buf, 200), -1);
    assert_int_equal(io.wait_fd(io.ctx, serial, 200), -1);
    io.serial_close(io.ctx, serial);

    headset_reset("a2dp-sink");
    atomic_store(&pcm_open_fail, 1);
    assert_int_equal(posix_chime(ps, "default"), -1);
    snprintf(path, sizeof path, "%s/tone.wav", dir);
    write_min_wav(path);
    assert_int_equal(posix_play_wav(ps, path, "default"), -1);
    unlink(path);
    assert_int_equal(io.pcm_open(io.ctx, "default", "bluez_input.AA:BB:CC:DD:EE:FF", 8000), -1);
    memset(buf, 0, sizeof buf);
    assert_int_equal(posix_pcm_write(ps, buf, sizeof buf), -1);
    assert_int_equal(posix_pcm_read(ps, buf, sizeof buf), -1);
    assert_int_equal(hs_set_n, 2);
    assert_string_equal(hs_sets[0], "headset-head-unit");
    assert_string_equal(hs_sets[1], "a2dp-sink");
    assert_string_equal(hs_active, "a2dp-sink");
    headset_fake = 0;

    headset_reset("a2dp-sink");
    atomic_store(&pcm_open_fail, 0);
    assert_int_equal(io.pcm_open(io.ctx, "default", "bluez_input.AA:BB:CC:DD:EE:FF", 8000), 0);
    assert_int_equal(hs_set_n, 1);
    assert_string_equal(hs_sets[0], "headset-head-unit");
    assert_string_equal(hs_active, "headset-head-unit");
    io.pcm_close(io.ctx);
    assert_int_equal(hs_set_n, 2);
    assert_string_equal(hs_sets[1], "a2dp-sink");
    assert_string_equal(hs_active, "a2dp-sink");
    headset_fake = 0;

    {
        char chosen[64];
        snd_pcm_t *alsa = NULL;
        pa_simple *pa = NULL;

        assert_int_equal(probe_capture_name("default", chosen, sizeof chosen), -2);
        atomic_store(&pcm_open_fail, 1);
        assert_int_equal(open_resolved_capture(&alsa, &pa, "default", "call"), -1);
        atomic_store(&pcm_open_fail, 0);
        assert_int_equal(open_resolved_capture(&alsa, &pa, "default", "call"), 0);
        assert_int_equal(snd_pcm_close(alsa), 0);
        atomic_store(&pcm_open_fail, 0);
    }
    {
        int marker = 0;

        assert_non_null(ps);
        assert_int_equal(posix_start_gnss(NULL, NULL, 0), -1);
        assert_int_equal(posix_start_gnss(ps, NULL, 0), -1);
        assert_int_equal(posix_start_gnss(ps, (session *)&marker, -1), -1);
        assert_int_equal(posix_start_pcm(NULL, NULL, 0), -1);
        assert_int_equal(posix_start_pcm(ps, NULL, 0), -1);
        assert_int_equal(posix_start_pcm(ps, (session *)&marker, -1), -1);
    }
    {
        uint8_t frame[320];
        int16_t tone[160];
        char *bad[] = {"helper", "--nope", NULL};
        char *missing[] = {"helper", "--playback", NULL};
        char *empty_cap[] = {"helper", "--capture", "", NULL};
        char *extra[] = {"helper", "play", "cap", "extra", NULL};
        char *null_arg[] = {"helper", NULL};
        char *only[] = {"helper", NULL};
        char *flag[] = {"helper", "--audio-helper", "--playback", "bluez_output.AA_BB", "--capture",
                        "bluez_input.AA:BB:CC:DD:EE:FF", NULL};
        char *pos[] = {"helper", "default", "default", NULL};
        memset(frame, 0, sizeof frame);
        memset(tone, 1, sizeof tone);
        atomic_store(&pcm_open_fail, 0);
        headset_reset("a2dp-sink");
        atomic_store(&pcm_fail_once, 1);
        assert_int_equal(posix_pcm_open(ps, "alsa_output.pci-analog", "alsa_input.usb-mic", 8000), 0);
        assert_int_equal(hs_set_n, 0);
        assert_int_equal(posix_pcm_write(ps, frame, sizeof frame), 320);
        posix_pcm_close(ps);
        atomic_store(&pcm_fail_once, 1);
        assert_int_equal(posix_pcm_open(ps, "default", "default", 8000), -1);
        headset_reset("a2dp-sink");
        atomic_store(&pcm_fail_once, 1);
        assert_int_equal(posix_pcm_open(ps, "default", "bluez_input.AA:BB:CC:DD:EE:FF", 8000), 0);
        assert_string_equal(hs_sets[0], "headset-head-unit");
        assert_int_equal(posix_pcm_write(ps, frame, sizeof frame), 320);
        posix_pcm_close(ps);
        audio_helper_fail_state = 1;
        assert_int_equal(audio_helper_main(1, only), 1);
        assert_int_equal(audio_helper_fail_state, 0);
        assert_int_equal(audio_helper_main(2, NULL), 2);
        assert_int_equal(audio_helper_main(2, bad), 2);
        assert_int_equal(audio_helper_main(2, missing), 2);
        {
            char *play_null[] = {"helper", "--playback", NULL};
            assert_int_equal(audio_helper_main(3, play_null), 2);
        }
        assert_int_equal(audio_helper_main(3, empty_cap), 2);
        assert_int_equal(audio_helper_main(4, extra), 2);
        assert_int_equal(audio_helper_main(2, null_arg), 2);
        headset_reset("a2dp-sink");
        assert_int_equal(run_helper(1, only, ""), 0);
        assert_int_equal(hs_set_n, 0);
        assert_int_equal(run_helper(6, flag, "x"), 0);
        assert_string_equal(hs_sets[0], "headset-head-unit");
        assert_int_equal(run_helper(3, pos, "ab"), 0);
        headset_fake = 0;
        atomic_store(&pcm_open_fail, 1);
        assert_int_equal(alert_write_default(NULL, 4), -1);
        assert_int_equal(alert_write_default(tone, 1), -1);
        assert_int_equal(alert_write_default(tone, sizeof tone), -1);
        atomic_store(&pcm_open_fail, 0);
        atomic_store(&pcm_write_fail, 1);
        assert_int_equal(alert_write_default(tone, sizeof tone), -1);
        atomic_store(&pcm_short_arm, 1);
        assert_int_equal(alert_write_default(tone, sizeof tone), 0);
        atomic_store(&pcm_open_fail, 0);
        atomic_store(&pcm_fail_once, 0);
        atomic_store(&pcm_write_fail, 0);
    }
    posix_state_free(ps);
}

static void test_refused_gps_open(void **state) {
    platform io;
    posix_state *ps;
    app_config cfg;
    session *modem;
    session_event ev;
    session_info info;
    int fds[2];
    int saw = 0;
    int64_t start;
    char byte = 0;
    int flags;
    (void)state;
    ps = posix_state_new();
    assert_non_null(ps);
    platform_posix_init(&io, ps);
    config_init(&cfg);
    modem = session_new(&io, &cfg, NULL);
    assert_non_null(modem);
    modem->info.connected = 1;
    assert_int_equal(pipe(fds), 0);
    assert_true(fds[0] >= 0);
    assert_int_equal(write(fds[1], "N", 1), 1);
    assert_int_equal(posix_start_gnss(ps, modem, fds[0]), 0);
    start = posix_mono(NULL);
    while (posix_mono(NULL) - start < 2000) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "gpsd is not available") == 0) {
            saw = 1;
            break;
        }
    }
    if (!saw) {
        if (ps->gnss_on) {
            posix_stop_gnss(ps);
        }
        close(fds[0]);
        close(fds[1]);
        session_free(modem);
        posix_state_free(ps);
        assert_int_equal(saw, 1);
    }
    /* The GNSS thread already cleared gnss_on and detached. Stopping must not join it. */
    assert_int_equal(ps->gnss_on, 0);
    posix_stop_gnss(ps);
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.gps_on, 0);
    assert_int_equal(modem->gnss_running, 0);
    flags = fcntl(fds[0], F_GETFL, 0);
    assert_true(flags >= 0);
    assert_int_equal(fcntl(fds[0], F_SETFL, flags | O_NONBLOCK), 0);
    assert_int_equal(read(fds[0], &byte, 1), 1);
    assert_int_equal(byte, 'N');
    assert_int_equal(close(fds[0]), 0);
    assert_int_equal(close(fds[1]), 0);
    session_free(modem);
    posix_state_free(ps);
}

static void assert_desc_pieces(const char *desc, const char *rate, const char *sink) {
    assert_non_null(strstr(desc, "audioresample"));
    assert_non_null(strstr(desc, "audioconvert"));
    assert_non_null(strstr(desc, "S16LE"));
    assert_non_null(strstr(desc, rate));
    assert_non_null(strstr(desc, sink));
}

#pragma message "gst call resample"
static void test_gst_call_resample(void **state) {
    char desc[8192];
    (void)state;
    assert_int_equal(pcm_gst_desc(desc, sizeof desc, "default", "default", 8000), 0);
    assert_desc_pieces(desc, "rate=8000", "alsasink");
    assert_null(strstr(desc, "pulsesink"));
    assert_int_equal(pcm_gst_desc(desc, sizeof desc, "default", "default", 16000), 0);
    assert_desc_pieces(desc, "rate=16000", "alsasink");
    assert_null(strstr(desc, "pulsesink"));
    assert_int_equal(pcm_gst_desc(desc, sizeof desc, "bluez_output.AA:BB:CC:DD:EE:FF", "default", 8000), 0);
    assert_desc_pieces(desc, "rate=8000", "pulsesink");
    assert_null(strstr(desc, "alsasink"));
    assert_int_equal(pcm_gst_desc(desc, sizeof desc, "bluez_output.AA:BB:CC:DD:EE:FF", "default", 16000), 0);
    assert_desc_pieces(desc, "rate=16000", "pulsesink");
    assert_null(strstr(desc, "alsasink"));
    printf("gst call resample\n");
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_gst_call_resample),
        cmocka_unit_test(test_files_and_process),
        cmocka_unit_test(test_canon_path),
        cmocka_unit_test(test_platform_sysfs_attr),
        cmocka_unit_test(test_platform_spawn_long_path),
        cmocka_unit_test(test_platform_spawn_stderr),
        cmocka_unit_test(test_platform_faults),
        cmocka_unit_test(test_refused_gps_open),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
