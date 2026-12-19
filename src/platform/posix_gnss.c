#define _GNU_SOURCE

#include "posix_internal.h"

#include "../core/session_internal.h"

#include <gps.h>

static struct gps_data_t gnss_gps;
static int gnss_gps_open;

static void gnss_fail(posix_state *st) {
    session *sess = st->gnss_session;
    atomic_store(&st->gnss_stop, 1);
    st->gnss_on = 0;
    st->gnss_session = NULL;
    st->gnss_fd = -1;
    if (sess != NULL) {
        pthread_mutex_lock(&sess->mu);
        sess->info.gps_on = 0;
        sess->gnss_running = 0;
        pthread_mutex_unlock(&sess->mu);
        emit(sess, EV_ERROR, "gpsd is not available", NULL, 0, 0, 0);
    }
    pthread_detach(pthread_self());
}

static void *gnss_loop(void *arg) {
    posix_state *st = arg;
    char acc[256];
    size_t len = 0;
    int saw_fix = 0;
    if (gps_open("localhost", "2947", &gnss_gps) != 0) {
        gnss_fail(st);
        return NULL;
    }
    gnss_gps_open = 1;
    gps_stream(&gnss_gps, WATCH_ENABLE | WATCH_JSON, NULL);
    while (atomic_load(&st->gnss_stop) == 0) {
        char msg[4096];
        gps_fix fix;
        int n;
        if (!gps_waiting(&gnss_gps, saw_fix ? 200000 : 50000)) {
            if (errno != 0 && errno != EINTR) {
                break;
            }
        } else {
            n = gps_read(&gnss_gps, msg, (int)sizeof msg);
            if (n < 0) {
                break;
            }
            if (n > 0 && gps_fix_from_tpv(msg, &fix) == SIM_OK) {
                session_on_fix(st->gnss_session, &fix);
                saw_fix = 1;
            }
        }
        if (saw_fix || atomic_load(&st->gnss_stop) != 0) {
            continue;
        }
        {
            char buf[128];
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
    }
    return NULL;
}

void posix_stop_gnss(void *ctx) {
    posix_state *st = ctx;
    if (st == NULL || !st->gnss_on) {
        return;
    }
    atomic_store(&st->gnss_stop, 1);
    pthread_join(st->gnss_thread, NULL);
    if (gnss_gps_open) {
        gps_close(&gnss_gps);
        gnss_gps_open = 0;
    }
    st->gnss_on = 0;
    st->gnss_session = NULL;
    st->gnss_fd = -1;
}

int posix_start_gnss(void *ctx, session *sess, int fd) {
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
    st->gnss_on = 1;
    if (pthread_create(&st->gnss_thread, NULL, gnss_loop, st) != 0) {
        st->gnss_on = 0;
        st->gnss_session = NULL;
        st->gnss_fd = -1;
        return -1;
    }
    return 0;
}

static void pcm_note_down(int *down_bytes, int *down_peak, const uint8_t *frame, int played, int frame_n) {
    int peak;
    if (played <= 0 || frame == NULL) {
        return;
    }
    if (frame_n > 0 && played > frame_n) {
        played = frame_n;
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
    size_t frame_n = st->pcm_frame == 640 ? 640u : 320u;
    int64_t next_up;
    int64_t next_log;
    int down_bytes = 0;
    int down_peak = 0;
    int up_bytes = 0;
    int up_peak = 0;
    char note[64];
    sim_fmt(note, sizeof note, "pcm clock %d frame %u", frame_n == 640u ? 16000 : 8000, (unsigned)frame_n);
    log_debug(note);
    next_up = posix_mono(NULL);
    if (next_up < 0) {
        next_up = 0;
    }
    next_log = next_up + 1000;
    while (atomic_load(&st->pcm_stop) == 0) {
        uint8_t buf[512];
        uint8_t frame[640];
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
            int rc = pcm_collect(hold, &held, sizeof hold, in, left, &used, frame, frame_n);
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
                played = session_on_pcm(st->pcm_session, frame, frame_n);
                pcm_note_down(&down_bytes, &down_peak, frame, played, (int)frame_n);
            }
            if (left == 0 && held < frame_n) {
                break;
            }
        }
    }
    return NULL;
}

void posix_stop_pcm(void *ctx) {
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

int posix_start_pcm(void *ctx, session *sess, int fd) {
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
