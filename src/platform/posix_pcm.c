#define _GNU_SOURCE

#include "posix_internal.h"

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>

/* posix_capture.c opens ALSA and Pulse without a rate argument. */
static unsigned audio_rate_hz = 8000;

void close_simple(pa_simple **stream) {
    if (stream == NULL || *stream == NULL) {
        return;
    }
    pa_simple_free(*stream);
    *stream = NULL;
}

static size_t st_frame(const posix_state *st) {
    if (st != NULL && st->pcm_frame == 640) {
        return 640;
    }
    return 320;
}

static void fill_call_attr(pa_buffer_attr *attr, unsigned rate) {
    unsigned frame = rate / 25u;
    attr->maxlength = (uint32_t)-1;
    attr->tlength = frame * 2u;
    attr->prebuf = 0;
    attr->minreq = (uint32_t)-1;
    attr->fragsize = frame;
}

static void gst_clear(posix_state *st) {
    if (st == NULL) {
        return;
    }
    if (st->gst_pipe != NULL) {
        gst_element_set_state(st->gst_pipe, GST_STATE_NULL);
        gst_element_get_state(st->gst_pipe, NULL, NULL, 2 * GST_SECOND);
    }
    if (st->gst_src != NULL) {
        gst_object_unref(st->gst_src);
        st->gst_src = NULL;
    }
    if (st->gst_sink != NULL) {
        gst_object_unref(st->gst_sink);
        st->gst_sink = NULL;
    }
    if (st->gst_pipe != NULL) {
        gst_object_unref(st->gst_pipe);
        st->gst_pipe = NULL;
    }
    st->gst_pts = 0;
    st->gst_cap_len = 0;
}

void pcm_shutdown(posix_state *st) {
    if (st == NULL) {
        return;
    }
    gst_clear(st);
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
    if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, 1, audio_rate_hz, 1, 20000) < 0) {
        snd_pcm_close(pcm);
        return -1;
    }
    *out = pcm;
    return 0;
}

int open_pa_stream(pa_simple **out, const char *device, pa_stream_direction_t dir, const char *stream,
                          const pa_buffer_attr *attr) {
    pa_sample_spec spec;
    pa_buffer_attr call_attr;
    const pa_buffer_attr *use = attr;
    spec.format = PA_SAMPLE_S16LE;
    spec.rate = audio_rate_hz;
    spec.channels = 1;
    if (use == NULL && stream != NULL && sim_eq(stream, "call")) {
        fill_call_attr(&call_attr, audio_rate_hz);
        use = &call_attr;
    }
    *out = pa_simple_new(NULL, "sim7600-messenger", dir, device, stream, &spec, NULL, use, NULL);
    return *out != NULL ? 0 : -1;
}

int open_directed(snd_pcm_t **alsa, pa_simple **pa, const char *device, int capture, const char *stream, int rate_hz) {
    const char *name = audio_device_name(device);
    audio_rate_hz = rate_hz == 16000 ? 16000u : 8000u;
    if (capture && (sim_eq(name, "default") || audio_source_is_monitor(name))) {
        return open_resolved_capture(alsa, pa, device, stream);
    }
    if (sim_eq(name, "default")) {
        return open_alsa_stream(alsa, "default", SND_PCM_STREAM_PLAYBACK, 0);
    }
    return open_pa_stream(pa, name, capture ? PA_STREAM_RECORD : PA_STREAM_PLAYBACK, stream, NULL);
}

static int quote_device(char *out, size_t n, const char *prefix, const char *id) {
    size_t i = 0;
    size_t p;
    if (out == NULL || prefix == NULL || id == NULL || id[0] == '\0') {
        return -1;
    }
    for (p = 0; prefix[p] != '\0'; p++) {
        if (i + 1 >= n) {
            return -1;
        }
        out[i++] = prefix[p];
    }
    if (i + 1 >= n) {
        return -1;
    }
    out[i++] = '"';
    for (p = 0; id[p] != '\0'; p++) {
        if (id[p] == '"' || id[p] == '\\') {
            if (i + 1 >= n) {
                return -1;
            }
            out[i++] = '\\';
        }
        if (i + 1 >= n) {
            return -1;
        }
        out[i++] = id[p];
    }
    if (i + 1 >= n) {
        return -1;
    }
    out[i++] = '"';
    out[i] = '\0';
    return 0;
}

int pcm_gst_desc(char *out, size_t n, const char *playback, const char *capture, int rate_hz) {
    const char *play = audio_device_name(playback);
    const char *cap = audio_device_name(capture);
    unsigned rate = rate_hz == 16000 ? 16000u : 8000u;
    char play_el[2048];
    char cap_el[2048];
    int wrote;
    if (out == NULL || n == 0) {
        return -1;
    }
    out[0] = '\0';
    if (sim_eq(play, "default")) {
        sim_copy(play_el, sizeof play_el, "alsasink device=default");
    } else if (quote_device(play_el, sizeof play_el, "pulsesink device=", play) != 0) {
        return -1;
    }
    if (sim_eq(cap, "default")) {
        sim_copy(cap_el, sizeof cap_el, "alsasrc device=default");
    } else if (quote_device(cap_el, sizeof cap_el, "pulsesrc device=", cap) != 0) {
        return -1;
    }
    wrote = snprintf(out, n,
                     "appsrc name=callplay is-live=true format=time "
                     "caps=audio/x-raw,format=S16LE,rate=%u,channels=1,layout=interleaved ! "
                     "audioconvert ! audioresample ! %s "
                     "%s ! audioconvert ! audioresample ! "
                     "audio/x-raw,format=S16LE,rate=%u,channels=1,layout=interleaved ! "
                     "appsink name=callcap",
                     rate, play_el, cap_el, rate);
    if (wrote < 0 || (size_t)wrote >= n) {
        out[0] = '\0';
        return -1;
    }
    return 0;
}

static int ensure_gst(void) {
    GError *err = NULL;
    if (!gst_init_check(NULL, NULL, &err)) {
        if (err != NULL) {
            g_error_free(err);
        }
        return -1;
    }
    return 0;
}

static int gst_bus_failed(GstElement *pipe) {
    GstBus *bus;
    GstMessage *msg;
    if (pipe == NULL) {
        return 1;
    }
    bus = gst_element_get_bus(pipe);
    if (bus == NULL) {
        return 1;
    }
    msg = gst_bus_pop_filtered(bus, GST_MESSAGE_ERROR);
    gst_object_unref(bus);
    if (msg == NULL) {
        return 0;
    }
    gst_message_unref(msg);
    return 1;
}

static int push_frame(posix_state *st, const void *data, size_t n) {
    GstBuffer *buf;
    GstFlowReturn flow;
    if (st == NULL || data == NULL || st->gst_src == NULL || n != st->pcm_frame) {
        return -1;
    }
    buf = gst_buffer_new_allocate(NULL, n, NULL);
    if (buf == NULL) {
        return -1;
    }
    gst_buffer_fill(buf, 0, data, n);
    GST_BUFFER_PTS(buf) = st->gst_pts;
    GST_BUFFER_DTS(buf) = GST_CLOCK_TIME_NONE;
    GST_BUFFER_DURATION(buf) = 20 * GST_MSECOND;
    flow = gst_app_src_push_buffer(GST_APP_SRC(st->gst_src), buf);
    if (flow != GST_FLOW_OK) {
        return -1;
    }
    st->gst_pts += 20 * GST_MSECOND;
    return (int)n;
}

/* A live appsrc stays PAUSED until the first buffer, so one silent frame finishes PLAYING. */
static int gst_to_playing(posix_state *st) {
    GstElement *pipe;
    GstStateChangeReturn change;
    GstState cur = GST_STATE_NULL;
    uint8_t silence[640];
    if (st == NULL || st->gst_pipe == NULL) {
        return -1;
    }
    pipe = st->gst_pipe;
    change = gst_element_set_state(pipe, GST_STATE_PLAYING);
    if (change == GST_STATE_CHANGE_FAILURE || gst_bus_failed(pipe)) {
        return -1;
    }
    if (change == GST_STATE_CHANGE_SUCCESS || change == GST_STATE_CHANGE_NO_PREROLL) {
        return 0;
    }
    memset(silence, 0, st_frame(st));
    (void)push_frame(st, silence, st_frame(st));
    change = gst_element_get_state(pipe, &cur, NULL, 2 * GST_SECOND);
    if (change == GST_STATE_CHANGE_FAILURE || gst_bus_failed(pipe) || cur != GST_STATE_PLAYING) {
        return -1;
    }
    return 0;
}

static int pcm_fail(posix_state *st) {
    restore_then_shutdown(st);
    return -1;
}

static int bluez_source(const char *name) {
    return strncmp(name, "bluez_input.", 12) == 0;
}

static int resolve_capture(posix_state *st, const char *capture, char *id, size_t id_n, char *route, size_t route_n) {
    const char *name = audio_device_name(capture);
    int headset = 0;
    if (capture_is_direct(capture)) {
        if (strlen(name) + 1 > id_n) {
            return -1;
        }
        sim_copy(id, id_n, name);
        if (bluez_source(id)) {
            headset = prepare_headset(st, id, route, route_n);
        }
    } else {
        int probed = probe_capture_name(capture, id, id_n);
        if (probed == 0) {
            if (bluez_source(id)) {
                headset = prepare_headset(st, id, route, route_n);
            }
        } else if (probed == -2) {
            sim_copy(id, id_n, "default");
            headset = 0;
        } else {
            return -1;
        }
    }
    if (headset < 0) {
        return -1;
    }
    if (headset > 0) {
        if (route[0] == '\0' || strlen(route) + 1 > route_n) {
            return -1;
        }
        return 1;
    }
    return 0;
}

static int names_are_builtin(const char *playback, const char *capture) {
    return sim_eq(audio_device_name(playback), "default") && sim_eq(audio_device_name(capture), "default");
}

static int open_named_pcm(void *ctx, const char *playback, const char *capture, int rate_hz) {
    posix_state *st = ctx;
    char desc[8192];
    char cap_id[CAP_NAME_MAX];
    char route[1024];
    char play_id[1024];
    const char *play_name;
    GstElement *pipe;
    GstElement *src;
    GstElement *sink;
    GError *err = NULL;
    int routed;
    if (st == NULL) {
        return -1;
    }
    st->pcm_rate = rate_hz == 16000 ? 16000 : 8000;
    st->pcm_frame = st->pcm_rate == 16000 ? 640u : 320u;
    restore_then_shutdown(st);
    play_name = audio_device_name(playback);
    if (strlen(play_name) + 1 > sizeof play_id) {
        return pcm_fail(st);
    }
    sim_copy(play_id, sizeof play_id, play_name);
    cap_id[0] = '\0';
    route[0] = '\0';
    routed = resolve_capture(st, capture, cap_id, sizeof cap_id, route, sizeof route);
    if (routed < 0) {
        return pcm_fail(st);
    }
    if (routed > 0) {
        sim_copy(play_id, sizeof play_id, route);
    }
    if (pcm_gst_desc(desc, sizeof desc, play_id, cap_id, st->pcm_rate) != 0 || ensure_gst() != 0) {
        return pcm_fail(st);
    }
    pipe = gst_parse_launch(desc, &err);
    if (err != NULL) {
        g_error_free(err);
        err = NULL;
        if (pipe != NULL) {
            gst_object_unref(pipe);
        }
        return pcm_fail(st);
    }
    if (pipe == NULL) {
        return pcm_fail(st);
    }
    src = gst_bin_get_by_name(GST_BIN(pipe), "callplay");
    sink = gst_bin_get_by_name(GST_BIN(pipe), "callcap");
    if (src == NULL || sink == NULL) {
        if (src != NULL) {
            gst_object_unref(src);
        }
        if (sink != NULL) {
            gst_object_unref(sink);
        }
        gst_object_unref(pipe);
        return pcm_fail(st);
    }
    g_object_set(src, "is-live", TRUE, "format", GST_FORMAT_TIME, "block", FALSE, "stream-type",
                 GST_APP_STREAM_TYPE_STREAM, "leaky-type", GST_APP_LEAKY_TYPE_DOWNSTREAM, "max-bytes",
                 (guint64)st->pcm_frame * 8u, NULL);
    g_object_set(sink, "sync", FALSE, "drop", TRUE, "max-buffers", 8, "emit-signals", FALSE, NULL);
    st->gst_pipe = pipe;
    st->gst_src = src;
    st->gst_sink = sink;
    st->gst_pts = 0;
    st->gst_cap_len = 0;
    if (gst_to_playing(st) != 0) {
        return pcm_fail(st);
    }
    return 0;
}

int posix_pcm_open(void *ctx, const char *playback, const char *capture, int rate_hz) {
    if (open_named_pcm(ctx, playback, capture, rate_hz) == 0) {
        return 0;
    }
    /* A missing session device must not drop the call. Use the built-in output. */
    if (names_are_builtin(playback, capture)) {
        return -1;
    }
    return open_named_pcm(ctx, "default", "default", rate_hz);
}

int posix_pcm_write(void *ctx, const void *data, size_t n) {
    posix_state *st = ctx;
    if (st == NULL || data == NULL || st->gst_src == NULL) {
        return -1;
    }
    return push_frame(st, data, n);
}

static void cap_append(posix_state *st, const uint8_t *bytes, size_t n) {
    size_t cap = sizeof st->gst_cap;
    size_t drop;
    if (n >= cap) {
        memcpy(st->gst_cap, bytes + (n - cap), cap);
        st->gst_cap_len = cap;
        return;
    }
    if (st->gst_cap_len + n > cap) {
        drop = st->gst_cap_len + n - cap;
        memmove(st->gst_cap, st->gst_cap + drop, st->gst_cap_len - drop);
        st->gst_cap_len -= drop;
    }
    memcpy(st->gst_cap + st->gst_cap_len, bytes, n);
    st->gst_cap_len += n;
}

int posix_pcm_read(void *ctx, void *data, size_t n) {
    posix_state *st = ctx;
    size_t frame;
    if (st == NULL || data == NULL || st->gst_sink == NULL) {
        return -1;
    }
    frame = st_frame(st);
    if (n < frame) {
        return -1;
    }
    while (st->gst_cap_len < frame) {
        GstSample *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(st->gst_sink), 0);
        GstBuffer *buf;
        GstMapInfo map;
        if (sample == NULL) {
            break;
        }
        buf = gst_sample_get_buffer(sample);
        if (buf != NULL && gst_buffer_map(buf, &map, GST_MAP_READ)) {
            cap_append(st, map.data, map.size);
            gst_buffer_unmap(buf, &map);
        }
        gst_sample_unref(sample);
    }
    if (st->gst_cap_len < frame) {
        return 0;
    }
    memcpy(data, st->gst_cap, frame);
    st->gst_cap_len -= frame;
    if (st->gst_cap_len > 0) {
        memmove(st->gst_cap, st->gst_cap + frame, st->gst_cap_len);
    }
    return (int)frame;
}

void posix_pcm_close(void *ctx) {
    restore_then_shutdown(ctx);
}
