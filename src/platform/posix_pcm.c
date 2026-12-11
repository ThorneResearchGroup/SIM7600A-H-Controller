#define _GNU_SOURCE

#include "posix_internal.h"

void close_simple(pa_simple **stream) {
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
    if (frames == -EPIPE) {
        if (snd_pcm_recover(st->cap, (int)frames, 1) < 0) {
            return -1;
        }
        frames = snd_pcm_readi(st->cap, buf, 160);
    }
    if (frames < 0) {
        return -1;
    }
    return (int)(frames * 2);
}

static int desktop_write_frame(posix_state *st, const uint8_t *frame) {
    const uint8_t *at = frame;
    snd_pcm_uframes_t left = 160;
    if (st->pa_play != NULL) {
        if (pa_simple_write(st->pa_play, frame, 320, NULL) < 0) {
            return -1;
        }
        return 320;
    }
    if (st->play == NULL) {
        return 0;
    }
    while (left > 0) {
        snd_pcm_sframes_t frames = snd_pcm_writei(st->play, at, left);
        if (frames < 0) {
            if (snd_pcm_recover(st->play, (int)frames, 1) < 0) {
                return -1;
            }
            frames = snd_pcm_writei(st->play, at, left);
            if (frames < 0) {
                return -1;
            }
        }
        if (frames == 0 || (snd_pcm_uframes_t)frames > left) {
            return -1;
        }
        at += (size_t)frames * 2U;
        left -= (snd_pcm_uframes_t)frames;
    }
    return 320;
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
    atomic_store(&st->desk_stop, 1);
    close_simple(&st->pa_play);
    close_simple(&st->pa_cap);
    if (st->desk_on) {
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
    uint8_t buf[320];
    int n;
    if (st->desk != NULL || st->desk_on) {
        return -1;
    }
    st->desk = pcm_desktop_open();
    if (st->desk == NULL) {
        return -1;
    }
    atomic_store(&st->desk_stop, 0);
    n = desktop_read_chunk(st, buf);
    if (n > 0) {
        pcm_desktop_capture(st->desk, buf, (size_t)n);
    }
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

void pcm_shutdown(posix_state *st) {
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

int open_alsa_stream(snd_pcm_t **out, const char *name, snd_pcm_stream_t stream, int nonblock) {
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

int open_pa_stream(pa_simple **out, const char *device, pa_stream_direction_t dir, const char *stream,
                          const pa_buffer_attr *attr) {
    pa_sample_spec spec;
    spec.format = PA_SAMPLE_S16LE;
    spec.rate = 8000;
    spec.channels = 1;
    *out = pa_simple_new(NULL, "sim7600-messenger", dir, device, stream, &spec, NULL, attr, NULL);
    return *out != NULL ? 0 : -1;
}

int open_directed(snd_pcm_t **alsa, pa_simple **pa, const char *device, int capture, const char *stream) {
    const char *name = audio_device_name(device);
    if (capture && (sim_eq(name, "default") || audio_source_is_monitor(name))) {
        return open_resolved_capture(alsa, pa, device, stream);
    }
    if (sim_eq(name, "default")) {
        return open_alsa_stream(alsa, "default", SND_PCM_STREAM_PLAYBACK, 0);
    }
    return open_pa_stream(pa, name, capture ? PA_STREAM_RECORD : PA_STREAM_PLAYBACK, stream, NULL);
}

static int pcm_fail(posix_state *st) {
    restore_then_shutdown(st);
    return -1;
}

int posix_pcm_open(void *ctx, const char *playback, const char *capture) {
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
            return pcm_fail(st);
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
                    return pcm_fail(st);
                }
                return 0;
            } else {
                if (desktop_threads_start(st) != 0) {
                    return pcm_fail(st);
                }
                return 0;
            }
        }
    }
    if (open_directed(&st->play, &st->pa_play, playback, 0, "call") != 0) {
        return pcm_fail(st);
    }
    cap_dev = have_name ? resolved : capture;
    if (open_directed(&st->cap, &st->pa_cap, cap_dev, 1, "call") != 0) {
        if (st->cap != NULL) {
            snd_pcm_close(st->cap);
            st->cap = NULL;
        }
        close_simple(&st->pa_cap);
        if (desktop_threads_start(st) != 0) {
            return pcm_fail(st);
        }
        return 0;
    }
    if (desktop_threads_start(st) != 0) {
        return pcm_fail(st);
    }
    return 0;
}

int posix_pcm_write(void *ctx, const void *data, size_t n) {
    posix_state *st = ctx;
    if (st == NULL || data == NULL || st->desk == NULL) {
        return -1;
    }
    return pcm_desktop_play(st->desk, data, n);
}

int posix_pcm_read(void *ctx, void *data, size_t n) {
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

void posix_pcm_close(void *ctx) {
    restore_then_shutdown(ctx);
}
