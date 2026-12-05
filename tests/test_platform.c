#define _XOPEN_SOURCE 700

#include <alsa/asoundlib.h>
#include <cmocka.h>
#include <pulse/pulseaudio.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/platform.h"
#include "sim7600/str.h"

int __wrap_snd_pcm_open(snd_pcm_t **pcmp, const char *name, snd_pcm_stream_t stream, int mode) {
    (void)name;
    (void)stream;
    (void)mode;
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

snd_pcm_sframes_t __wrap_snd_pcm_writei(snd_pcm_t *pcm, const void *buffer, snd_pcm_uframes_t size) {
    (void)pcm;
    (void)buffer;
    return (snd_pcm_sframes_t)size;
}

snd_pcm_sframes_t __wrap_snd_pcm_readi(snd_pcm_t *pcm, void *buffer, snd_pcm_uframes_t size) {
    (void)pcm;
    memset(buffer, 0, size * 2);
    return (snd_pcm_sframes_t)size;
}

int __wrap_snd_pcm_close(snd_pcm_t *pcm) {
    (void)pcm;
    return 0;
}

int __wrap_pa_context_connect(pa_context *c, const char *server, pa_context_flags_t flags, const pa_spawn_api *api) {
    (void)c;
    (void)server;
    (void)flags;
    (void)api;
    return -1;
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
    uint8_t frame[320];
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

    assert_int_equal(io.pcm_open(io.ctx, "default", "default"), 0);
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
    memset(frame, 1, sizeof frame);
    assert_int_equal(io.pcm_write(io.ctx, frame, sizeof frame), 320);
    assert_int_equal(io.pcm_read(io.ctx, frame, sizeof frame), 320);
    io.pcm_close(io.ctx);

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

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_files_and_process),
        cmocka_unit_test(test_platform_sysfs_attr),
        cmocka_unit_test(test_platform_spawn_stderr),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
