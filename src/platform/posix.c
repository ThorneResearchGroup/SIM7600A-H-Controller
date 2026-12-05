#define _GNU_SOURCE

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
    pcm_desktop *desk;
    pthread_t desk_cap;
    pthread_t desk_play;
    int desk_on;
    atomic_int desk_stop;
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

static int64_t posix_mono(void *ctx) {
    struct timespec ts;
    (void)ctx;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000 + (int64_t)ts.tv_nsec / 1000000;
}

static void posix_iso(void *ctx, char *buf, size_t n) {
    time_t now;
    struct tm gm;
    (void)ctx;
    if (buf == NULL || n == 0) {
        return;
    }
    now = time(NULL);
    if (gmtime_r(&now, &gm) == NULL) {
        buf[0] = '\0';
        return;
    }
    if (strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &gm) == 0) {
        buf[0] = '\0';
    }
}

static speed_t baud_speed(int baud) {
    switch (baud) {
    case 9600:
        return B9600;
    case 19200:
        return B19200;
    case 38400:
        return B38400;
    case 57600:
        return B57600;
    case 115200:
        return B115200;
    case 230400:
        return B230400;
    case 460800:
        return B460800;
    case 921600:
        return B921600;
    default:
        return 0;
    }
}

static int posix_serial_open(void *ctx, const char *path, int baud, int *fd_out) {
    speed_t speed;
    int fd;
    struct termios tio;
    (void)ctx;
    if (path == NULL || path[0] == '\0' || fd_out == NULL) {
        return -1;
    }
    speed = baud_speed(baud);
    if (speed == 0) {
        return -1;
    }
    fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    if (tcgetattr(fd, &tio) != 0) {
        close(fd);
        return -1;
    }
    cfmakeraw(&tio);
    cfsetispeed(&tio, speed);
    cfsetospeed(&tio, speed);
    tio.c_cflag |= (tcflag_t)(CLOCAL | CREAD);
    if (tcsetattr(fd, TCSANOW, &tio) != 0) {
        close(fd);
        return -1;
    }
    *fd_out = fd;
    return 0;
}

static void posix_serial_close(void *ctx, int fd) {
    struct serial_struct ser;
    (void)ctx;
    if (fd < 0) {
        return;
    }
    if (ioctl(fd, TIOCGSERIAL, &ser) == 0) {
        ser.closing_wait = ASYNC_CLOSING_WAIT_NONE;
        (void)ioctl(fd, TIOCSSERIAL, &ser);
    }
    close(fd);
}

static int posix_serial_write(void *ctx, int fd, const void *data, size_t n) {
    ssize_t wrote;
    (void)ctx;
    if (fd < 0 || (data == NULL && n > 0)) {
        return -1;
    }
    if (n == 0) {
        return 0;
    }
    wrote = write(fd, data, n);
    if (wrote < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        return -1;
    }
    return (int)wrote;
}

static int posix_serial_read(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    struct pollfd pfd;
    int pr;
    ssize_t got;
    (void)ctx;
    if (fd < 0 || data == NULL || n == 0) {
        return -1;
    }
    pfd.fd = fd;
    pfd.events = POLLIN;
    pr = poll(&pfd, 1, timeout_ms);
    if (pr == 0) {
        return 0;
    }
    if (pr < 0) {
        if (errno == EINTR) {
            return 0;
        }
        return -1;
    }
    got = read(fd, data, n);
    if (got < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        return -1;
    }
    return (int)got;
}

static int posix_read_file(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    int fd;
    struct stat st;
    ssize_t got;
    char extra;
    (void)ctx;
    if (path == NULL || buf == NULL || out == NULL || n < 2) {
        return -1;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return errno == ENOENT ? 1 : -1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return -1;
    }
    got = read(fd, buf, n - 1);
    if (got < 0) {
        close(fd);
        return -1;
    }
    /* Sysfs reports st_size as a page even when the attribute text is short. */
    if ((size_t)got == n - 1) {
        ssize_t more = read(fd, &extra, 1);
        if (more != 0) {
            close(fd);
            return -1;
        }
    }
    close(fd);
    buf[got] = '\0';
    *out = (size_t)got;
    return 0;
}

static int write_all_fd(int fd, const void *data, size_t n) {
    const char *bytes = data;
    size_t off = 0;
    while (off < n) {
        ssize_t wrote = write(fd, bytes + off, n - off);
        if (wrote < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (wrote == 0) {
            return -1;
        }
        off += (size_t)wrote;
    }
    return 0;
}

static int posix_write_file(void *ctx, const char *path, const void *data, size_t n, int mode) {
    int fd;
    (void)ctx;
    if (path == NULL || (data == NULL && n > 0)) {
        return -1;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -1;
    }
    if (fchmod(fd, (mode_t)mode) != 0 || write_all_fd(fd, data, n) != 0) {
        close(fd);
        return -1;
    }
    if (close(fd) != 0) {
        return -1;
    }
    return 0;
}

static int posix_append_file(void *ctx, const char *path, const void *data, size_t n, int mode) {
    int fd;
    (void)ctx;
    if (path == NULL || (data == NULL && n > 0)) {
        return -1;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -1;
    }
    if (fchmod(fd, (mode_t)mode) != 0 || write_all_fd(fd, data, n) != 0) {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

static int ensure_dir(const char *path, int mode) {
    struct stat st;
    if (mkdir(path, (mode_t)mode) == 0) {
        return 0;
    }
    if (errno != EEXIST) {
        return -1;
    }
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
        return -1;
    }
    return 0;
}

static int posix_mkdirs(void *ctx, const char *path, int mode) {
    char tmp[SIM_PATH_MAX];
    size_t i;
    size_t len;
    (void)ctx;
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    len = strlen(path);
    if (len >= sizeof tmp) {
        return -1;
    }
    memcpy(tmp, path, len + 1);
    for (i = 1; tmp[i] != '\0'; i++) {
        if (tmp[i] != '/') {
            continue;
        }
        tmp[i] = '\0';
        if (tmp[0] != '\0' && ensure_dir(tmp, mode) != 0) {
            return -1;
        }
        tmp[i] = '/';
    }
    return ensure_dir(tmp, mode);
}

static int posix_rename(void *ctx, const char *from, const char *to) {
    (void)ctx;
    if (from == NULL || to == NULL) {
        return -1;
    }
    return rename(from, to) == 0 ? 0 : -1;
}

static int posix_file_size(void *ctx, const char *path, int64_t *out) {
    struct stat st;
    (void)ctx;
    if (path == NULL || out == NULL) {
        return -1;
    }
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    *out = (int64_t)st.st_size;
    return 0;
}

static int posix_list_dir(void *ctx, const char *path, char names[][64], int max, int *count) {
    DIR *dir;
    struct dirent *ent;
    (void)ctx;
    if (path == NULL || names == NULL || count == NULL || max <= 0) {
        return -1;
    }
    *count = 0;
    dir = opendir(path);
    if (dir == NULL) {
        return -1;
    }
    while ((ent = readdir(dir)) != NULL) {
        size_t n;
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        n = strlen(ent->d_name);
        if (n == 0 || n >= 64) {
            continue;
        }
        if (*count >= max) {
            break;
        }
        memcpy(names[*count], ent->d_name, n + 1);
        (*count)++;
    }
    closedir(dir);
    return 0;
}

static int executable(const char *path) {
    return path != NULL && path[0] != '\0' && access(path, X_OK) == 0;
}

static int find_exec(const char *name, char *out, size_t n) {
    const char *path;
    if (name == NULL || name[0] == '\0' || out == NULL) {
        return -1;
    }
    if (strchr(name, '/') != NULL) {
        if (!executable(name)) {
            return -1;
        }
        sim_copy(out, n, name);
        return out[0] != '\0' ? 0 : -1;
    }
    path = getenv("PATH");
    if (path == NULL || path[0] == '\0') {
        path = "/usr/bin:/bin";
    }
    while (*path != '\0') {
        const char *colon = strchr(path, ':');
        size_t len = colon != NULL ? (size_t)(colon - path) : strlen(path);
        const char *dir = path;
        size_t dir_len = len;
        if (len == 0) {
            dir = ".";
            dir_len = 1;
        }
        if (dir_len + 1 + strlen(name) + 1 < n) {
            memcpy(out, dir, dir_len);
            out[dir_len] = '/';
            memcpy(out + dir_len + 1, name, strlen(name) + 1);
            if (executable(out)) {
                return 0;
            }
        }
        if (colon == NULL) {
            break;
        }
        path = colon + 1;
    }
    return -1;
}

static int posix_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    char full[SIM_PATH_MAX];
    int pipes[2];
    pid_t child;
    (void)ctx;
    if (argv == NULL || argv[0] == NULL || pid == NULL || out_fd == NULL) {
        return -1;
    }
    if (find_exec(argv[0], full, sizeof full) != 0) {
        return -1;
    }
    if (pipe2(pipes, O_CLOEXEC) != 0) {
        return -1;
    }
    child = fork();
    if (child < 0) {
        close(pipes[0]);
        close(pipes[1]);
        return -1;
    }
    if (child == 0) {
        int devnull;
        dup2(pipes[1], STDOUT_FILENO);
        close(pipes[0]);
        close(pipes[1]);
        devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            if (devnull != STDERR_FILENO) {
                close(devnull);
            }
        }
        execv(full, argv);
        _exit(127);
    }
    close(pipes[1]);
    *pid = (int)child;
    *out_fd = pipes[0];
    return 0;
}

static int posix_read_fd(void *ctx, int fd, char *buf, size_t n) {
    struct pollfd pfd;
    int pr;
    ssize_t got;
    (void)ctx;
    if (fd < 0 || buf == NULL || n == 0) {
        return -1;
    }
    pfd.fd = fd;
    pfd.events = POLLIN;
    pr = poll(&pfd, 1, 4000);
    if (pr <= 0) {
        return 0;
    }
    got = read(fd, buf, n);
    if (got < 0) {
        if (errno == EINTR || errno == EAGAIN) {
            return 0;
        }
        return -1;
    }
    return (int)got;
}

static int posix_signal(void *ctx, int pid, int sig) {
    (void)ctx;
    if (pid <= 0) {
        return -1;
    }
    return kill(pid, sig) == 0 ? 0 : -1;
}

static int posix_wait(void *ctx, int pid, int timeout_ms, int *status) {
    int64_t start;
    int local = 0;
    (void)ctx;
    if (pid <= 0) {
        return -1;
    }
    if (status == NULL) {
        status = &local;
    }
    start = posix_mono(NULL);
    for (;;) {
        int rc = waitpid(pid, status, WNOHANG);
        if (rc == pid) {
            if (WIFEXITED(*status)) {
                *status = WEXITSTATUS(*status);
            } else {
                *status = 1;
            }
            return 0;
        }
        if (rc < 0 && errno != EINTR) {
            return -1;
        }
        if (posix_mono(NULL) - start >= timeout_ms) {
            return -1;
        }
        usleep(10000);
    }
}

static void posix_close_fd(void *ctx, int fd) {
    (void)ctx;
    if (fd >= 0) {
        close(fd);
    }
}

static void close_simple(pa_simple **stream) {
    if (stream == NULL || *stream == NULL) {
        return;
    }
    pa_simple_free(*stream);
    *stream = NULL;
}

static int desktop_read_chunk(posix_state *st, uint8_t *buf) {
    snd_pcm_sframes_t frames;
    if (st->pa_cap != NULL) {
        if (pa_simple_read(st->pa_cap, buf, 320, NULL) < 0) {
            return -1;
        }
        return 320;
    }
    if (st->cap == NULL) {
        return 0;
    }
    frames = snd_pcm_readi(st->cap, buf, 160);
    if (frames < 0) {
        return -1;
    }
    return (int)(frames * 2);
}

static int desktop_write_frame(posix_state *st, const uint8_t *frame) {
    snd_pcm_sframes_t frames;
    if (st->pa_play != NULL) {
        if (pa_simple_write(st->pa_play, frame, 320, NULL) < 0) {
            return -1;
        }
        return 320;
    }
    if (st->play == NULL) {
        return 0;
    }
    frames = snd_pcm_writei(st->play, frame, 160);
    if (frames < 0) {
        if (snd_pcm_recover(st->play, (int)frames, 1) < 0) {
            return -1;
        }
        frames = snd_pcm_writei(st->play, frame, 160);
        if (frames < 0) {
            return -1;
        }
    }
    return (int)(frames * 2);
}

static void *desktop_capture_loop(void *arg) {
    posix_state *st = arg;
    while (atomic_load(&st->desk_stop) == 0) {
        uint8_t buf[320];
        int n = desktop_read_chunk(st, buf);
        if (n > 0 && st->desk != NULL) {
            pcm_desktop_capture(st->desk, buf, (size_t)n);
            continue;
        }
        usleep(5000);
    }
    return NULL;
}

static void *desktop_play_loop(void *arg) {
    posix_state *st = arg;
    while (atomic_load(&st->desk_stop) == 0) {
        uint8_t frame[320];
        int got;
        if (st->desk == NULL) {
            break;
        }
        got = pcm_desktop_speaker(st->desk, frame, sizeof frame);
        if (got != 320) {
            usleep(5000);
            continue;
        }
        if (desktop_write_frame(st, frame) < 0) {
            usleep(5000);
        }
    }
    return NULL;
}

static void desktop_threads_stop(posix_state *st) {
    if (st == NULL) {
        return;
    }
    if (st->desk_on) {
        atomic_store(&st->desk_stop, 1);
        pthread_join(st->desk_cap, NULL);
        pthread_join(st->desk_play, NULL);
        st->desk_on = 0;
    }
    if (st->desk != NULL) {
        pcm_desktop_close(st->desk);
        st->desk = NULL;
    }
}

static int desktop_threads_start(posix_state *st) {
    if (st->desk != NULL || st->desk_on) {
        return -1;
    }
    st->desk = pcm_desktop_open();
    if (st->desk == NULL) {
        return -1;
    }
    atomic_store(&st->desk_stop, 0);
    if (pthread_create(&st->desk_cap, NULL, desktop_capture_loop, st) != 0) {
        pcm_desktop_close(st->desk);
        st->desk = NULL;
        return -1;
    }
    if (pthread_create(&st->desk_play, NULL, desktop_play_loop, st) != 0) {
        atomic_store(&st->desk_stop, 1);
        pthread_join(st->desk_cap, NULL);
        pcm_desktop_close(st->desk);
        st->desk = NULL;
        return -1;
    }
    st->desk_on = 1;
    return 0;
}

static void pcm_shutdown(posix_state *st) {
    if (st == NULL) {
        return;
    }
    desktop_threads_stop(st);
    if (st->play != NULL) {
        snd_pcm_close(st->play);
        st->play = NULL;
    }
    if (st->cap != NULL) {
        snd_pcm_close(st->cap);
        st->cap = NULL;
    }
    close_simple(&st->pa_play);
    close_simple(&st->pa_cap);
}

static int open_alsa_stream(snd_pcm_t **out, const char *name, snd_pcm_stream_t stream, int nonblock) {
    snd_pcm_t *pcm = NULL;
    if (snd_pcm_open(&pcm, name, stream, nonblock ? SND_PCM_NONBLOCK : 0) < 0) {
        return -1;
    }
    if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, 1, 8000, 1, 20000) < 0) {
        snd_pcm_close(pcm);
        return -1;
    }
    *out = pcm;
    return 0;
}

static int open_pa_stream(pa_simple **out, const char *device, pa_stream_direction_t dir, const char *stream,
                          const pa_buffer_attr *attr) {
    pa_sample_spec spec;
    spec.format = PA_SAMPLE_S16LE;
    spec.rate = 8000;
    spec.channels = 1;
    *out = pa_simple_new(NULL, "sim7600-messenger", dir, device, stream, &spec, NULL, attr, NULL);
    return *out != NULL ? 0 : -1;
}

static int open_resolved_capture(snd_pcm_t **alsa, pa_simple **pa, const char *configured, const char *stream);

static int open_directed(snd_pcm_t **alsa, pa_simple **pa, const char *device, int capture, const char *stream) {
    const char *name = audio_device_name(device);
    if (capture && (sim_eq(name, "default") || audio_source_is_monitor(name))) {
        return open_resolved_capture(alsa, pa, device, stream);
    }
    if (sim_eq(name, "default")) {
        return open_alsa_stream(alsa, "default", SND_PCM_STREAM_PLAYBACK, 0);
    }
    return open_pa_stream(pa, name, capture ? PA_STREAM_RECORD : PA_STREAM_PLAYBACK, stream, NULL);
}

enum { AUDIO_ENUM_MS = 2000 };

typedef struct {
    int dead;
    int ready;
    int done;
    char (*ids)[128];
    char (*labels)[128];
    int max;
    int count;
} audio_enum;

static void audio_enum_add(audio_enum *list, const char *name, const char *description) {
    if (list->count >= list->max || name == NULL || description == NULL) {
        return;
    }
    if (strlen(name) >= 128 || strlen(description) >= 128) {
        return;
    }
    sim_copy(list->ids[list->count], 128, name);
    sim_copy(list->labels[list->count], 128, description);
    list->count++;
}

static void sink_info_cb(pa_context *context, const pa_sink_info *info, int eol, void *userdata) {
    audio_enum *list = userdata;
    (void)context;
    if (list == NULL || list->dead) {
        return;
    }
    if (eol || info == NULL) {
        list->done = 1;
        return;
    }
    audio_enum_add(list, info->name, info->description);
}

static void source_info_cb(pa_context *context, const pa_source_info *info, int eol, void *userdata) {
    audio_enum *list = userdata;
    (void)context;
    if (list == NULL || list->dead) {
        return;
    }
    if (eol || info == NULL) {
        list->done = 1;
        return;
    }
    if (audio_source_is_monitor(info->name)) {
        return;
    }
    audio_enum_add(list, info->name, info->description);
}

static void context_state_cb(pa_context *context, void *userdata) {
    audio_enum *list = userdata;
    pa_context_state_t state;
    if (list == NULL || list->dead || context == NULL) {
        return;
    }
    state = pa_context_get_state(context);
    if (state == PA_CONTEXT_READY) {
        list->ready = 1;
    } else if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED) {
        list->ready = -1;
    }
}

static int pulse_wait(pa_mainloop *ml, int64_t deadline, const int *flag) {
    while (*flag == 0) {
        int64_t now = posix_mono(NULL);
        int remain_ms;
        if (now <= 0 || now >= deadline) {
            return -1;
        }
        remain_ms = (int)(deadline - now);
        if (remain_ms > AUDIO_ENUM_MS) {
            remain_ms = AUDIO_ENUM_MS;
        }
        if (pa_mainloop_prepare(ml, remain_ms * 1000) < 0) {
            return -1;
        }
        if (pa_mainloop_poll(ml) < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (pa_mainloop_dispatch(ml) < 0) {
            return -1;
        }
    }
    return 0;
}

static void pulse_drop(pa_mainloop *ml, pa_context *context, pa_operation *op, int *dead) {
    if (dead != NULL) {
        *dead = 1;
    }
    if (op != NULL) {
        pa_operation_cancel(op);
        pa_operation_unref(op);
    }
    if (context != NULL) {
        pa_context_set_state_callback(context, NULL, NULL);
        pa_context_disconnect(context);
        pa_context_unref(context);
    }
    if (ml != NULL) {
        pa_mainloop_free(ml);
    }
}

static void pulse_enum_close(pa_mainloop *ml, pa_context *context, pa_operation *op, audio_enum *list) {
    pulse_drop(ml, context, op, list != NULL ? &list->dead : NULL);
}

enum { CAP_NAME_MAX = 512 };

typedef struct {
    int dead;
    int ready;
    int server_done;
    int sources_done;
    int failed;
    char default_source[CAP_NAME_MAX];
    char **names;
    int count;
    int cap;
} cap_probe;

static void cap_probe_free(cap_probe *q) {
    int i;
    if (q == NULL) {
        return;
    }
    for (i = 0; i < q->count; i++) {
        free(q->names[i]);
    }
    free(q->names);
    q->names = NULL;
    q->count = 0;
    q->cap = 0;
}

static int cap_probe_add(cap_probe *q, const char *name) {
    char *copy;
    char **grown;
    size_t n;
    int ncap;
    if (q == NULL || name == NULL) {
        return 0;
    }
    n = strlen(name);
    if (q->count == q->cap) {
        ncap = q->cap == 0 ? 8 : q->cap * 2;
        if (ncap < q->cap) {
            return -1;
        }
        grown = realloc(q->names, (size_t)ncap * sizeof *grown);
        if (grown == NULL) {
            return -1;
        }
        q->names = grown;
        q->cap = ncap;
    }
    copy = malloc(n + 1);
    if (copy == NULL) {
        return -1;
    }
    sim_copy(copy, n + 1, name);
    q->names[q->count] = copy;
    q->count++;
    return 0;
}

static void cap_state_cb(pa_context *context, void *userdata) {
    cap_probe *q = userdata;
    pa_context_state_t state;
    if (q == NULL || q->dead || context == NULL) {
        return;
    }
    state = pa_context_get_state(context);
    if (state == PA_CONTEXT_READY) {
        q->ready = 1;
    } else if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED) {
        q->ready = -1;
    }
}

static void cap_server_cb(pa_context *context, const pa_server_info *info, void *userdata) {
    cap_probe *q = userdata;
    (void)context;
    if (q == NULL || q->dead) {
        return;
    }
    if (info != NULL && info->default_source_name != NULL &&
        strlen(info->default_source_name) + 1 <= sizeof q->default_source) {
        sim_copy(q->default_source, sizeof q->default_source, info->default_source_name);
    }
    q->server_done = 1;
}

static void cap_source_cb(pa_context *context, const pa_source_info *info, int eol, void *userdata) {
    cap_probe *q = userdata;
    (void)context;
    if (q == NULL || q->dead) {
        return;
    }
    if (eol || info == NULL) {
        q->sources_done = 1;
        return;
    }
    if (cap_probe_add(q, info->name) != 0) {
        q->failed = 1;
    }
}

static int probe_capture_name(const char *configured, char *chosen, size_t chosen_n) {
    cap_probe q;
    pa_mainloop *ml = NULL;
    pa_context *context = NULL;
    pa_operation *op = NULL;
    int64_t deadline;
    int list_ok = 0;
    int picked;

    memset(&q, 0, sizeof q);
    ml = pa_mainloop_new();
    if (ml == NULL) {
        return -2;
    }
    context = pa_context_new(pa_mainloop_get_api(ml), "sim7600-messenger");
    if (context == NULL) {
        pa_mainloop_free(ml);
        return -2;
    }
    pa_context_set_state_callback(context, cap_state_cb, &q);
    if (pa_context_connect(context, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        pulse_drop(ml, context, NULL, &q.dead);
        return -2;
    }
    deadline = posix_mono(NULL);
    if (deadline > 0) {
        deadline += AUDIO_ENUM_MS;
        if (pulse_wait(ml, deadline, &q.ready) == 0 && q.ready == 1) {
            op = pa_context_get_server_info(context, cap_server_cb, &q);
            if (op != NULL) {
                if (pulse_wait(ml, deadline, &q.server_done) != 0) {
                    pa_operation_cancel(op);
                }
                pa_operation_unref(op);
                op = NULL;
            }
            op = pa_context_get_source_info_list(context, cap_source_cb, &q);
            if (op != NULL && pulse_wait(ml, deadline, &q.sources_done) == 0 && q.sources_done && !q.failed) {
                list_ok = 1;
            }
        }
    }
    pulse_drop(ml, context, op, &q.dead);
    if (!list_ok) {
        cap_probe_free(&q);
        return -2;
    }
    picked = audio_capture_source(configured, q.default_source, (const char *const *)q.names, q.count, chosen, chosen_n);
    cap_probe_free(&q);
    if (picked != 0 || chosen[0] == '\0') {
        return -1;
    }
    return 0;
}

static int open_resolved_capture(snd_pcm_t **alsa, pa_simple **pa, const char *configured, const char *stream) {
    char chosen[CAP_NAME_MAX];
    int probed = probe_capture_name(configured, chosen, sizeof chosen);
    if (probed == -2) {
        return open_alsa_stream(alsa, "default", SND_PCM_STREAM_CAPTURE, 1);
    }
    if (probed != 0) {
        return -1;
    }
    return open_pa_stream(pa, chosen, PA_STREAM_RECORD, stream, NULL);
}

enum { HEADSET_WAIT_MS = 3000 };

typedef struct {
    int dead;
    int ready;
    int info_done;
    int set_done;
    int failed;
    int success;
    char *active;
    char **names;
    int count;
    int cap;
} card_probe;

static void card_probe_clear(card_probe *q) {
    int i;
    if (q == NULL) {
        return;
    }
    for (i = 0; i < q->count; i++) {
        free(q->names[i]);
    }
    free(q->names);
    q->names = NULL;
    q->count = 0;
    q->cap = 0;
    free(q->active);
    q->active = NULL;
    q->failed = 0;
}

static int card_probe_add(card_probe *q, const char *name) {
    char *copy;
    char **grown;
    size_t n;
    int ncap;
    if (q == NULL || name == NULL) {
        return 0;
    }
    n = strlen(name);
    if (q->count == q->cap) {
        ncap = q->cap == 0 ? 8 : q->cap * 2;
        if (ncap < q->cap) {
            return -1;
        }
        grown = realloc(q->names, (size_t)ncap * sizeof *grown);
        if (grown == NULL) {
            return -1;
        }
        q->names = grown;
        q->cap = ncap;
    }
    copy = malloc(n + 1);
    if (copy == NULL) {
        return -1;
    }
    sim_copy(copy, n + 1, name);
    q->names[q->count] = copy;
    q->count++;
    return 0;
}

static void card_state_cb(pa_context *context, void *userdata) {
    card_probe *q = userdata;
    pa_context_state_t state;
    if (q == NULL || q->dead || context == NULL) {
        return;
    }
    state = pa_context_get_state(context);
    if (state == PA_CONTEXT_READY) {
        q->ready = 1;
    } else if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED) {
        q->ready = -1;
    }
}

static void card_info_cb(pa_context *context, const pa_card_info *info, int eol, void *userdata) {
    card_probe *q = userdata;
    const char *active = NULL;
    uint32_t i;
    (void)context;
    if (q == NULL || q->dead) {
        return;
    }
    if (info != NULL) {
        if (info->active_profile2 != NULL) {
            active = info->active_profile2->name;
        } else if (info->active_profile != NULL) {
            active = info->active_profile->name;
        }
        if (active != NULL) {
            size_t n = strlen(active);
            char *copy = malloc(n + 1);
            free(q->active);
            q->active = NULL;
            if (copy == NULL) {
                q->failed = 1;
            } else {
                sim_copy(copy, n + 1, active);
                q->active = copy;
            }
        }
        if (info->profiles2 != NULL) {
            for (i = 0; info->profiles2[i] != NULL; i++) {
                if (info->profiles2[i]->name != NULL && card_probe_add(q, info->profiles2[i]->name) != 0) {
                    q->failed = 1;
                }
            }
        } else if (info->profiles != NULL) {
            for (i = 0; i < info->n_profiles; i++) {
                if (info->profiles[i].name != NULL && card_probe_add(q, info->profiles[i].name) != 0) {
                    q->failed = 1;
                }
            }
        }
    }
    if (eol || info == NULL) {
        q->info_done = 1;
    }
}

static void card_success_cb(pa_context *context, int success, void *userdata) {
    card_probe *q = userdata;
    (void)context;
    if (q == NULL || q->dead) {
        return;
    }
    q->success = success ? 1 : -1;
    q->set_done = 1;
}

static int card_connect(pa_mainloop **ml_out, pa_context **ctx_out, card_probe *q, int64_t deadline) {
    pa_mainloop *ml;
    pa_context *context;
    ml = pa_mainloop_new();
    if (ml == NULL) {
        return -1;
    }
    context = pa_context_new(pa_mainloop_get_api(ml), "sim7600-messenger");
    if (context == NULL) {
        pa_mainloop_free(ml);
        return -1;
    }
    pa_context_set_state_callback(context, card_state_cb, q);
    if (pa_context_connect(context, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        pulse_drop(ml, context, NULL, &q->dead);
        return -1;
    }
    if (pulse_wait(ml, deadline, &q->ready) != 0 || q->ready != 1) {
        pulse_drop(ml, context, NULL, &q->dead);
        return -1;
    }
    *ml_out = ml;
    *ctx_out = context;
    return 0;
}

static int card_read(pa_mainloop *ml, pa_context *context, card_probe *q, const char *card, int64_t deadline) {
    pa_operation *op;
    int wait_rc;
    card_probe_clear(q);
    q->info_done = 0;
    op = pa_context_get_card_info_by_name(context, card, card_info_cb, q);
    if (op == NULL) {
        return -1;
    }
    wait_rc = pulse_wait(ml, deadline, &q->info_done);
    if (wait_rc != 0) {
        pa_operation_cancel(op);
    }
    pa_operation_unref(op);
    if (wait_rc != 0 || q->failed || !q->info_done) {
        return -1;
    }
    return 0;
}

static void release_op(pa_operation *op, int done) {
    if (op == NULL) {
        return;
    }
    if (!done) {
        pa_operation_cancel(op);
    }
    pa_operation_unref(op);
}

static void clear_headset_restore(posix_state *st) {
    st->hs_restore = 0;
    st->hs_card[0] = '\0';
    st->hs_prev[0] = '\0';
}

static int card_set_profile(pa_mainloop *ml, pa_context *context, card_probe *q, const char *card, const char *profile,
                            int64_t deadline) {
    pa_operation *op;
    int wait_rc;
    q->set_done = 0;
    q->success = 0;
    op = pa_context_set_card_profile_by_name(context, card, profile, card_success_cb, q);
    if (op == NULL) {
        return -1;
    }
    wait_rc = pulse_wait(ml, deadline, &q->set_done);
    release_op(op, wait_rc == 0 && q->set_done);
    if (wait_rc != 0 || q->success != 1) {
        return -1;
    }
    return 0;
}

static void restore_headset_profile(posix_state *st) {
    card_probe q;
    pa_mainloop *ml = NULL;
    pa_context *context = NULL;
    int64_t now;
    if (st == NULL || !st->hs_restore) {
        return;
    }
    if (st->hs_card[0] == '\0' || st->hs_prev[0] == '\0') {
        clear_headset_restore(st);
        return;
    }
    memset(&q, 0, sizeof q);
    now = posix_mono(NULL);
    if (now <= 0 || card_connect(&ml, &context, &q, now + HEADSET_WAIT_MS) != 0) {
        return;
    }
    if (card_set_profile(ml, context, &q, st->hs_card, st->hs_prev, now + HEADSET_WAIT_MS) == 0) {
        clear_headset_restore(st);
    }
    pulse_drop(ml, context, NULL, &q.dead);
    card_probe_clear(&q);
}

static void mark_headset_restore(posix_state *st, const char *card, const char *prev) {
    sim_copy(st->hs_card, sizeof st->hs_card, card);
    sim_copy(st->hs_prev, sizeof st->hs_prev, prev);
    st->hs_restore = 1;
}

static int headset_finish(pa_mainloop *ml, pa_context *context, card_probe *q, posix_state *st, int rc) {
    pulse_drop(ml, context, NULL, q != NULL ? &q->dead : NULL);
    card_probe_clear(q);
    if (rc < 0 && st != NULL && st->hs_restore) {
        restore_headset_profile(st);
    }
    return rc;
}

static int profile_is_active(const card_probe *q, const char *profile) {
    return q->active != NULL && sim_eq(q->active, profile);
}

/* BlueZ changes the card profile before the sink and source leave the music clock. */
static int finish_handsfree(pa_mainloop *ml, pa_context *context, card_probe *q, posix_state *st) {
    return headset_finish(ml, context, q, st, 1);
}

/* Card name follows audio_headset_route; the guess list is replaced by the card's profiles. */
static int prepare_headset(posix_state *st, const char *capture, char *playback, size_t playback_n) {
    const char *guess_profiles[] = {"headset-head-unit"};
    char card[1024];
    char chosen[128];
    char guess_profile[128];
    char guess_play[1024];
    char prev_buf[1024];
    card_probe q;
    pa_mainloop *ml = NULL;
    pa_context *context = NULL;
    pa_operation *set_op = NULL;
    int64_t now;
    int64_t deadline;
    int have_prev = 0;
    int route;

    if (audio_headset_route(capture, guess_profiles, 1, card, sizeof card, guess_profile, sizeof guess_profile,
                            guess_play, sizeof guess_play) != 0) {
        return 0;
    }
    memset(&q, 0, sizeof q);
    now = posix_mono(NULL);
    if (now <= 0 || card_connect(&ml, &context, &q, now + AUDIO_ENUM_MS) != 0) {
        return 0;
    }
    now = posix_mono(NULL);
    if (now <= 0 || card_read(ml, context, &q, card, now + AUDIO_ENUM_MS) != 0) {
        return headset_finish(ml, context, &q, st, 0);
    }
    route = audio_headset_route(capture, (const char *const *)q.names, q.count, card, sizeof card, chosen,
                                sizeof chosen, playback, playback_n);
    if (route != 0) {
        return headset_finish(ml, context, &q, st, 0);
    }
    if (profile_is_active(&q, chosen)) {
        return finish_handsfree(ml, context, &q, st);
    }
    if (q.active != NULL && q.active[0] != '\0' && strlen(q.active) + 1 <= sizeof prev_buf &&
        strlen(card) + 1 <= sizeof st->hs_card) {
        sim_copy(prev_buf, sizeof prev_buf, q.active);
        have_prev = 1;
    }
    if (!have_prev) {
        return headset_finish(ml, context, &q, st, 0);
    }
    q.set_done = 0;
    q.success = 0;
    set_op = pa_context_set_card_profile_by_name(context, card, chosen, card_success_cb, &q);
    if (set_op == NULL) {
        return headset_finish(ml, context, &q, st, 0);
    }
    now = posix_mono(NULL);
    if (now <= 0) {
        release_op(set_op, 0);
        return headset_finish(ml, context, &q, st, 0);
    }
    deadline = now + HEADSET_WAIT_MS;
    while (posix_mono(NULL) < deadline) {
        int64_t slice = posix_mono(NULL);
        if (slice <= 0 || slice >= deadline) {
            break;
        }
        if (card_read(ml, context, &q, card, deadline) == 0 && profile_is_active(&q, chosen)) {
            mark_headset_restore(st, card, prev_buf);
            release_op(set_op, 1);
            return finish_handsfree(ml, context, &q, st);
        }
        if (q.success == 1 && !st->hs_restore) {
            mark_headset_restore(st, card, prev_buf);
        }
        if (q.set_done && q.success != 1) {
            release_op(set_op, 1);
            return headset_finish(ml, context, &q, st, 0);
        }
        usleep(20000);
    }
    if (q.success == 1 && !st->hs_restore) {
        mark_headset_restore(st, card, prev_buf);
    }
    release_op(set_op, q.set_done);
    return headset_finish(ml, context, &q, st, 0);
}

static void restore_then_shutdown(posix_state *st) {
    restore_headset_profile(st);
    pcm_shutdown(st);
    if (st != NULL && st->hs_restore) {
        restore_headset_profile(st);
    }
}

static int capture_is_direct(const char *device) {
    const char *name = audio_device_name(device);
    if (sim_eq(name, "default") || audio_source_is_monitor(name)) {
        return 0;
    }
    return 1;
}

static int posix_audio_devices(void *ctx, int capture, char ids[][128], char labels[][128], int max, int *count) {
    pa_mainloop *ml;
    pa_context *context;
    pa_operation *op = NULL;
    audio_enum list;
    int64_t deadline;
    (void)ctx;
    if (count == NULL) {
        return -1;
    }
    *count = 0;
    if (ids == NULL || labels == NULL || max < 1) {
        return 0;
    }
    ids[0][0] = '\0';
    sim_copy(labels[0], 128, "System default");
    *count = 1;
    if (max == 1) {
        return 0;
    }
    memset(&list, 0, sizeof list);
    list.ids = ids;
    list.labels = labels;
    list.max = max;
    list.count = 1;
    ml = pa_mainloop_new();
    if (ml == NULL) {
        return 0;
    }
    context = pa_context_new(pa_mainloop_get_api(ml), "sim7600-messenger");
    if (context == NULL) {
        pa_mainloop_free(ml);
        return 0;
    }
    pa_context_set_state_callback(context, context_state_cb, &list);
    if (pa_context_connect(context, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        pulse_enum_close(ml, context, NULL, &list);
        return 0;
    }
    deadline = posix_mono(NULL);
    if (deadline <= 0) {
        pulse_enum_close(ml, context, NULL, &list);
        return 0;
    }
    deadline += AUDIO_ENUM_MS;
    if (pulse_wait(ml, deadline, &list.ready) != 0 || list.ready != 1) {
        pulse_enum_close(ml, context, NULL, &list);
        return 0;
    }
    list.done = 0;
    if (capture) {
        op = pa_context_get_source_info_list(context, source_info_cb, &list);
    } else {
        op = pa_context_get_sink_info_list(context, sink_info_cb, &list);
    }
    if (op != NULL && pulse_wait(ml, deadline, &list.done) != 0) {
        list.done = 1;
    }
    *count = list.count;
    pulse_enum_close(ml, context, op, &list);
    return 0;
}

static int posix_pcm_open(void *ctx, const char *playback, const char *capture) {
    posix_state *st = ctx;
    char resolved[CAP_NAME_MAX];
    char route_play[1024];
    int have_name = 0;
    const char *cap_dev;
    if (st == NULL) {
        return -1;
    }
    restore_then_shutdown(st);
    resolved[0] = '\0';
    if (capture_is_direct(capture)) {
        const char *name = audio_device_name(capture);
        if (strlen(name) + 1 <= sizeof resolved) {
            sim_copy(resolved, sizeof resolved, name);
            have_name = 1;
        }
    } else if (probe_capture_name(capture, resolved, sizeof resolved) == 0) {
        have_name = 1;
    }
    if (have_name) {
        int headset = prepare_headset(st, resolved, route_play, sizeof route_play);
        if (headset < 0) {
            return -1;
        }
        if (headset > 0) {
            pa_buffer_attr call_attr;
            call_attr.maxlength = (uint32_t)-1;
            call_attr.tlength = 640;
            call_attr.prebuf = 0;
            call_attr.minreq = (uint32_t)-1;
            call_attr.fragsize = 320;
            if (open_pa_stream(&st->pa_play, route_play, PA_STREAM_PLAYBACK, "call", &call_attr) != 0) {
                close_simple(&st->pa_play);
            } else if (open_pa_stream(&st->pa_cap, resolved, PA_STREAM_RECORD, "call", &call_attr) != 0) {
                close_simple(&st->pa_cap);
                if (st->cap != NULL) {
                    snd_pcm_close(st->cap);
                    st->cap = NULL;
                }
                if (desktop_threads_start(st) != 0) {
                    pcm_shutdown(st);
                    return -1;
                }
                return 0;
            } else {
                if (desktop_threads_start(st) != 0) {
                    pcm_shutdown(st);
                    return -1;
                }
                return 0;
            }
        }
    }
    if (open_directed(&st->play, &st->pa_play, playback, 0, "call") != 0) {
        pcm_shutdown(st);
        return -1;
    }
    cap_dev = have_name ? resolved : capture;
    if (open_directed(&st->cap, &st->pa_cap, cap_dev, 1, "call") != 0) {
        if (st->cap != NULL) {
            snd_pcm_close(st->cap);
            st->cap = NULL;
        }
        close_simple(&st->pa_cap);
        if (desktop_threads_start(st) != 0) {
            pcm_shutdown(st);
            return -1;
        }
        return 0;
    }
    if (desktop_threads_start(st) != 0) {
        pcm_shutdown(st);
        return -1;
    }
    return 0;
}

static int posix_pcm_write(void *ctx, const void *data, size_t n) {
    posix_state *st = ctx;
    if (st == NULL || data == NULL || st->desk == NULL) {
        return -1;
    }
    return pcm_desktop_play(st->desk, data, n);
}

static int posix_pcm_read(void *ctx, void *data, size_t n) {
    posix_state *st = ctx;
    int got;
    if (st == NULL || data == NULL || n < 320 || st->desk == NULL) {
        return -1;
    }
    got = pcm_desktop_uplink(st->desk, data, n);
    if (got == 320) {
        return 320;
    }
    return 0;
}

static void posix_pcm_close(void *ctx) {
    restore_then_shutdown(ctx);
}

static unsigned le_u32(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static unsigned le_u16(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static int load_wav_pcm(const char *path, uint8_t **out, size_t *out_n) {
    FILE *fp;
    unsigned char lead[12];
    int fmt_ok = 0;
    uint8_t *data = NULL;
    if (path == NULL || path[0] == '\0' || out == NULL || out_n == NULL) {
        return -1;
    }
    fp = fopen(path, "rb");
    if (fp == NULL) {
        return -1;
    }
    if (fread(lead, 1, sizeof lead, fp) != sizeof lead || memcmp(lead, "RIFF", 4) != 0 ||
        memcmp(lead + 8, "WAVE", 4) != 0) {
        fclose(fp);
        return -1;
    }
    for (;;) {
        unsigned char chunk[8];
        unsigned size;
        size_t nread = fread(chunk, 1, sizeof chunk, fp);
        if (nread == 0) {
            break;
        }
        if (nread != sizeof chunk) {
            free(data);
            fclose(fp);
            return -1;
        }
        size = le_u32(chunk + 4);
        if (memcmp(chunk, "fmt ", 4) == 0) {
            unsigned char fmt[16];
            if (size < 16 || fread(fmt, 1, sizeof fmt, fp) != sizeof fmt) {
                free(data);
                fclose(fp);
                return -1;
            }
            fmt_ok = le_u16(fmt) == 1 && le_u16(fmt + 2) == 1 && le_u32(fmt + 4) == 8000 && le_u16(fmt + 14) == 16;
            if (size > 16 && fseek(fp, (long)(size - 16), SEEK_CUR) != 0) {
                free(data);
                fclose(fp);
                return -1;
            }
        } else if (memcmp(chunk, "data", 4) == 0) {
            if (size == 0 || size > 2u * 1024u * 1024u || (size % 2u) != 0) {
                free(data);
                fclose(fp);
                return -1;
            }
            data = malloc(size);
            if (data == NULL || fread(data, 1, size, fp) != size) {
                free(data);
                fclose(fp);
                return -1;
            }
            *out = data;
            *out_n = size;
            data = NULL;
            break;
        } else if (fseek(fp, (long)size, SEEK_CUR) != 0) {
            free(data);
            fclose(fp);
            return -1;
        }
        if ((size % 2u) != 0 && fseek(fp, 1, SEEK_CUR) != 0) {
            free(data);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    free(data);
    if (!fmt_ok || *out == NULL) {
        free(*out);
        *out = NULL;
        return -1;
    }
    return 0;
}

static void stop_wav_play(posix_state *st) {
    if (st == NULL || !st->wav_on) {
        return;
    }
    atomic_store(&st->wav_stop, 1);
    if (st->wav_play != NULL) {
        snd_pcm_drop(st->wav_play);
    }
    pthread_join(st->wav_thread, NULL);
    if (st->wav_play != NULL) {
        snd_pcm_close(st->wav_play);
        st->wav_play = NULL;
    }
    close_simple(&st->wav_pa);
    free(st->wav_pcm);
    st->wav_pcm = NULL;
    st->wav_len = 0;
    st->wav_on = 0;
}

static void *wav_play_loop(void *arg) {
    posix_state *st = arg;
    size_t off = 0;
    while (st->wav_pcm != NULL && off + 1 < st->wav_len && atomic_load(&st->wav_stop) == 0) {
        size_t bytes = st->wav_len - off;
        snd_pcm_sframes_t frames;
        if (bytes > 640) {
            bytes = 640;
        }
        bytes &= ~(size_t)1;
        if (bytes < 2 || (st->wav_play == NULL && st->wav_pa == NULL)) {
            break;
        }
        if (st->wav_pa != NULL) {
            if (pa_simple_write(st->wav_pa, st->wav_pcm + off, bytes, NULL) < 0) {
                break;
            }
            off += bytes;
            continue;
        }
        frames = snd_pcm_writei(st->wav_play, st->wav_pcm + off, bytes / 2);
        if (frames < 0) {
            if (snd_pcm_recover(st->wav_play, (int)frames, 1) < 0) {
                break;
            }
            continue;
        }
        if (frames == 0) {
            break;
        }
        off += (size_t)frames * 2;
    }
    return NULL;
}

static int posix_play_wav(void *ctx, const char *path, const char *device) {
    posix_state *st = ctx;
    uint8_t *pcm = NULL;
    size_t n = 0;
    if (st == NULL || load_wav_pcm(path, &pcm, &n) != 0) {
        return -1;
    }
    stop_wav_play(st);
    if (open_directed(&st->wav_play, &st->wav_pa, device, 0, "voicemail") != 0) {
        st->wav_play = NULL;
        close_simple(&st->wav_pa);
        free(pcm);
        return -1;
    }
    st->wav_pcm = pcm;
    st->wav_len = n;
    atomic_store(&st->wav_stop, 0);
    if (pthread_create(&st->wav_thread, NULL, wav_play_loop, st) != 0) {
        if (st->wav_play != NULL) {
            snd_pcm_close(st->wav_play);
            st->wav_play = NULL;
        }
        close_simple(&st->wav_pa);
        free(st->wav_pcm);
        st->wav_pcm = NULL;
        st->wav_len = 0;
        return -1;
    }
    st->wav_on = 1;
    return 0;
}

static int posix_wait_fd(void *ctx, int fd, int timeout_ms) {
    struct pollfd pfd;
    int rc;
    (void)ctx;
    if (fd < 0 || timeout_ms <= 0) {
        return 0;
    }
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    do {
        rc = poll(&pfd, 1, timeout_ms);
    } while (rc < 0 && errno == EINTR);
    return rc < 0 ? -1 : rc;
}

static int posix_chime(void *ctx, const char *device) {
    snd_pcm_t *alsa = NULL;
    pa_simple *pa = NULL;
    int16_t pcm[1280];
    size_t n;
    size_t off = 0;
    int err = 0;
    (void)ctx;
    n = chime_pcm(pcm, 1280);
    if (n == 0) {
        return -1;
    }
    if (open_directed(&alsa, &pa, device, 0, "chime") != 0) {
        return -1;
    }
    if (pa != NULL) {
        if (pa_simple_write(pa, pcm, n * sizeof pcm[0], &err) < 0 || pa_simple_drain(pa, &err) < 0) {
            pa_simple_free(pa);
            return -1;
        }
        pa_simple_free(pa);
        return 0;
    }
    if (alsa == NULL) {
        return -1;
    }
    while (off < n) {
        snd_pcm_sframes_t frames = snd_pcm_writei(alsa, pcm + off, n - off);
        if (frames <= 0) {
            snd_pcm_close(alsa);
            return -1;
        }
        off += (size_t)frames;
    }
    snd_pcm_drain(alsa);
    snd_pcm_close(alsa);
    return 0;
}

static void *gnss_loop(void *arg) {
    posix_state *st = arg;
    char acc[256];
    size_t len = 0;
    while (atomic_load(&st->gnss_stop) == 0) {
        char buf[128];
        int n;
        int i;
        n = posix_serial_read(NULL, st->gnss_fd, buf, sizeof buf, 50);
        if (n < 0) {
            break;
        }
        for (i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\n' || c == '\r') {
                if (len > 0) {
                    acc[len] = '\0';
                    session_on_nmea(st->gnss_session, acc);
                }
                len = 0;
                continue;
            }
            if (len + 1 < sizeof acc) {
                acc[len++] = c;
            } else {
                len = 0;
            }
        }
    }
    return NULL;
}

static void pcm_note_down(int *down_bytes, int *down_peak, const uint8_t *frame, int played) {
    int peak;
    if (played <= 0 || frame == NULL) {
        return;
    }
    if (played > 320) {
        played = 320;
    }
    *down_bytes += played;
    peak = pcm_sample_peak(frame, (size_t)played);
    if (peak > *down_peak) {
        *down_peak = peak;
    }
}

static void pcm_log_levels(int *down_bytes, int *down_peak, int *up_bytes, int *up_peak) {
    char line[96];
    if (pcm_level_line(line, sizeof line, *down_bytes, *down_peak, *up_bytes, *up_peak) == 0) {
        log_debug(line);
    }
    *down_bytes = 0;
    *down_peak = 0;
    *up_bytes = 0;
    *up_peak = 0;
}

static void *pcm_loop(void *arg) {
    posix_state *st = arg;
    uint8_t hold[2048];
    size_t held = 0;
    int64_t next_up;
    int64_t next_log;
    int down_bytes = 0;
    int down_peak = 0;
    int up_bytes = 0;
    int up_peak = 0;
    log_debug("pcm clock 8000 frame 320");
    next_up = posix_mono(NULL);
    if (next_up < 0) {
        next_up = 0;
    }
    next_log = next_up + 1000;
    while (atomic_load(&st->pcm_stop) == 0) {
        uint8_t buf[512];
        uint8_t frame[320];
        const uint8_t *in;
        size_t left;
        int64_t now;
        int wait_ms;
        int n;
        now = posix_mono(NULL);
        if (now < 0) {
            now = 0;
        }
        if (st->pcm_session != NULL && now >= next_up) {
            int peak = 0;
            int64_t started = now;
            int64_t finished;
            int wrote = session_pcm_uplink(st->pcm_session, &peak);
            if (wrote > 0) {
                up_bytes += wrote;
                if (peak > up_peak) {
                    up_peak = peak;
                }
            }
            finished = posix_mono(NULL);
            if (finished < 0) {
                finished = started;
            }
            next_up = pcm_uplink_deadline(started, finished);
        }
        now = posix_mono(NULL);
        if (now < 0) {
            now = 0;
        }
        if (now >= next_log) {
            pcm_log_levels(&down_bytes, &down_peak, &up_bytes, &up_peak);
            next_log += 1000;
            if (next_log <= now) {
                next_log = now + 1000;
            }
        }
        wait_ms = 20;
        if (next_up <= now) {
            wait_ms = 0;
        } else {
            int64_t delta = next_up - now;
            if (delta < wait_ms) {
                wait_ms = (int)delta;
            }
        }
        n = posix_serial_read(NULL, st->pcm_fd, buf, sizeof buf, wait_ms);
        if (n < 0) {
            atomic_store(&st->pcm_stop, 1);
            break;
        }
        if (n == 0) {
            continue;
        }
        in = buf;
        left = (size_t)n;
        while (atomic_load(&st->pcm_stop) == 0) {
            size_t used = 0;
            int rc = pcm_collect(hold, &held, sizeof hold, in, left, &used, frame);
            int played;
            if (rc < 0) {
                break;
            }
            if (used > left) {
                used = left;
            }
            in += used;
            left -= used;
            if (rc != 1) {
                break;
            }
            if (st->pcm_session != NULL) {
                played = session_on_pcm(st->pcm_session, frame, sizeof frame);
                pcm_note_down(&down_bytes, &down_peak, frame, played);
            }
            if (left == 0 && held < 320) {
                break;
            }
        }
    }
    return NULL;
}

static void posix_stop_gnss(void *ctx) {
    posix_state *st = ctx;
    if (st == NULL || !st->gnss_on) {
        return;
    }
    atomic_store(&st->gnss_stop, 1);
    pthread_join(st->gnss_thread, NULL);
    st->gnss_on = 0;
    st->gnss_session = NULL;
    st->gnss_fd = -1;
}

static void posix_stop_pcm(void *ctx) {
    posix_state *st = ctx;
    if (st == NULL || !st->pcm_on) {
        return;
    }
    atomic_store(&st->pcm_stop, 1);
    pthread_join(st->pcm_thread, NULL);
    st->pcm_on = 0;
    st->pcm_session = NULL;
    st->pcm_fd = -1;
}

static int posix_start_gnss(void *ctx, session *sess, int fd) {
    posix_state *st = ctx;
    if (st == NULL || sess == NULL || fd < 0) {
        return -1;
    }
    if (st->gnss_on) {
        posix_stop_gnss(st);
    }
    st->gnss_session = sess;
    st->gnss_fd = fd;
    atomic_store(&st->gnss_stop, 0);
    if (pthread_create(&st->gnss_thread, NULL, gnss_loop, st) != 0) {
        st->gnss_session = NULL;
        st->gnss_fd = -1;
        return -1;
    }
    st->gnss_on = 1;
    return 0;
}

static int posix_start_pcm(void *ctx, session *sess, int fd) {
    posix_state *st = ctx;
    if (st == NULL || sess == NULL || fd < 0) {
        return -1;
    }
    if (st->pcm_on) {
        posix_stop_pcm(st);
    }
    st->pcm_session = sess;
    st->pcm_fd = fd;
    atomic_store(&st->pcm_stop, 0);
    if (pthread_create(&st->pcm_thread, NULL, pcm_loop, st) != 0) {
        st->pcm_session = NULL;
        st->pcm_fd = -1;
        return -1;
    }
    st->pcm_on = 1;
    return 0;
}

void platform_posix_init(platform *out, posix_state *state) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->ctx = state;
    out->mono_ms = posix_mono;
    out->iso_utc = posix_iso;
    out->serial_open = posix_serial_open;
    out->serial_close = posix_serial_close;
    out->serial_write = posix_serial_write;
    out->serial_read = posix_serial_read;
    out->read_file = posix_read_file;
    out->write_file = posix_write_file;
    out->append_file = posix_append_file;
    out->mkdirs = posix_mkdirs;
    out->rename_path = posix_rename;
    out->file_size = posix_file_size;
    out->list_dir = posix_list_dir;
    out->spawn = posix_spawn;
    out->read_fd = posix_read_fd;
    out->signal_pid = posix_signal;
    out->wait_pid = posix_wait;
    out->close_fd = posix_close_fd;
    out->pcm_open = posix_pcm_open;
    out->pcm_write = posix_pcm_write;
    out->pcm_read = posix_pcm_read;
    out->pcm_close = posix_pcm_close;
    out->audio_devices = posix_audio_devices;
    out->start_gnss = posix_start_gnss;
    out->stop_gnss = posix_stop_gnss;
    out->start_pcm = posix_start_pcm;
    out->stop_pcm = posix_stop_pcm;
    out->play_wav = posix_play_wav;
    out->wait_fd = posix_wait_fd;
    out->chime = posix_chime;
}

posix_state *posix_state_new(void) {
    return calloc(1, sizeof(posix_state));
}

void posix_state_free(posix_state *state) {
    if (state == NULL) {
        return;
    }
    stop_wav_play(state);
    posix_stop_gnss(state);
    posix_stop_pcm(state);
    posix_pcm_close(state);
    free(state);
}
