#include "sim7600/platform.h"

#include "sim7600/chime.h"

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLIENT_RATE 8000
#define CLIENT_FRAME 320u

typedef struct {
    GstElement *pipe;
    GstElement *src;
    GstElement *sink;
    GstClockTime pts;
    unsigned char cap[4096];
    size_t cap_len;
} client_call;

typedef struct {
    client_call call;
    GThread *wav_thread;
} client_state;

static const uint8_t k_enc_n[256] = {
    0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
};
static const uint8_t k_enc_a[256] = {
    0x00, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x0a, 0x7f, 0x1b, 0x0d, 0x7f, 0x7f,
    0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f,
    0x20, 0x21, 0x22, 0x23, 0x02, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
    0x00, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
    0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x1b, 0x1b, 0x1b, 0x1b, 0x11,
    0x7f, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f,
    0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x1b, 0x1b, 0x1b, 0x1b, 0x7f,
    0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x0c, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f,
    0x7f, 0x7f, 0x7f, 0x5e, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f,
    0x7f, 0x40, 0x7f, 0x01, 0x7f, 0x03, 0x7f, 0x7b, 0x7d, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x5c, 0x7f,
    0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x5b, 0x7e, 0x5d, 0x7f, 0x7c,
    0x7f, 0x7f, 0x7f, 0x7f, 0x5b, 0x0e, 0x1c, 0x09, 0x7f, 0x1f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f,
    0x7f, 0x5d, 0x7f, 0x7f, 0x7f, 0x7f, 0x5c, 0x7f, 0x0b, 0x7f, 0x7f, 0x7f, 0x5e, 0x7f, 0x7f, 0x1e,
    0x7f, 0x7f, 0x7f, 0x7f, 0x7b, 0x0f, 0x1d, 0x7f, 0x04, 0x05, 0x7f, 0x7f, 0x07, 0x7f, 0x7f, 0x7f,
    0x7f, 0x7d, 0x08, 0x7f, 0x7f, 0x7f, 0x7c, 0x7f, 0x0c, 0x06, 0x7f, 0x7f, 0x7e, 0x7f, 0x7f, 0x00,
};
static const uint8_t k_enc_b[256] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3c, 0x2f, 0x3e, 0x14, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x28, 0x40, 0x29, 0x3d, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint8_t k_dec[128] = {
    0x40, 0xa3, 0x24, 0xa5, 0xe8, 0xe9, 0xf9, 0xec, 0xf2, 0xc7, 0x0a, 0xd8, 0x89, 0x0d, 0xc5, 0xe5,
    0xff, 0x5f, 0xff, 0xff, 0x5e, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xc6, 0xe6, 0xdf, 0xc9,
    0x20, 0x21, 0x22, 0x23, 0xff, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
    0x7c, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
    0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0xbb, 0xae, 0xbd, 0x93, 0xff,
    0xff, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f,
    0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0xa7, 0xbf, 0xa8, 0xbc, 0xe0,
};

static int ext_char(uint8_t sept) {
    switch (sept) {
    case 0x0a:
        return 0x0c;
    case 0x14:
        return 0x5e;
    case 0x28:
        return 0x7b;
    case 0x29:
        return 0x7d;
    case 0x2f:
        return 0x5c;
    case 0x3c:
        return 0x5b;
    case 0x3d:
        return 0x7e;
    case 0x3e:
        return 0x5d;
    case 0x40:
        return 0x7c;
    case 0x65:
        return 0x7b;
    default:
        return 0xff;
    }
}

static int unpack_septets(const uint8_t *packed, size_t septets, uint8_t *out) {
    size_t octets = (septets * 7u + 7u) / 8u;
    size_t produced = 0;
    size_t i = 0;
    unsigned bitbuf = 0;
    int bits = 0;
    while (produced < septets) {
        if (bits < 7) {
            if (i >= octets) {
                return -1;
            }
            bitbuf |= (unsigned)packed[i++] << bits;
            bits += 8;
        }
        out[produced++] = (uint8_t)(bitbuf & 0x7fu);
        bitbuf >>= 7;
        bits -= 7;
    }
    return 0;
}

/* Composer septet codec. The client does not link libosmogsm. */
int gsm_septet_pack(uint8_t *result, const uint8_t *rdata, size_t septet_len, uint8_t padding) {
    size_t i;
    size_t z = 0;
    unsigned acc = 0;
    int bits;
    if (result == NULL || (rdata == NULL && septet_len > 0) || padding > 6) {
        return 0;
    }
    bits = (int)padding;
    for (i = 0; i < septet_len; i++) {
        acc |= (unsigned)(rdata[i] & 0x7fu) << bits;
        bits += 7;
        while (bits >= 8) {
            result[z++] = (uint8_t)(acc & 0xffu);
            acc >>= 8;
            bits -= 8;
        }
    }
    if (bits > 0) {
        result[z++] = (uint8_t)(acc & 0xffu);
    }
    return (int)z;
}

int gsm_7bit_decode_n(char *decoded, size_t n, const uint8_t *user_data, uint8_t length) {
    uint8_t sept[256];
    size_t i = 0;
    size_t o = 0;
    if (decoded == NULL || n == 0) {
        return 0;
    }
    decoded[0] = '\0';
    if (user_data == NULL || unpack_septets(user_data, length, sept) != 0) {
        return 0;
    }
    while (i < length && o + 1 < n) {
        if (sept[i] == 0x1bu && i + 1 < length) {
            decoded[o++] = (char)ext_char(sept[i + 1]);
            i += 2;
            continue;
        }
        decoded[o++] = (char)k_dec[sept[i] & 0x7fu];
        i++;
    }
    decoded[o] = '\0';
    return (int)o;
}

static size_t encode_byte(unsigned char c, uint8_t *dst) {
    if (k_enc_n[c] == 0) {
        return 0;
    }
    dst[0] = k_enc_a[c];
    if (k_enc_n[c] > 1) {
        dst[1] = k_enc_b[c];
        return 2;
    }
    return 1;
}

int gsm_7bit_encode_n(uint8_t *result, size_t n, const char *data, int *octets) {
    size_t len;
    size_t y = 0;
    size_t i;
    size_t max_septets;
    uint8_t *raw;
    int packed;
    if (octets != NULL) {
        *octets = 0;
    }
    if (result == NULL || n == 0 || data == NULL) {
        return 0;
    }
    len = strlen(data);
    raw = calloc(len * 2u + 1u, 1u);
    if (raw == NULL) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        uint8_t pair[2];
        size_t got = encode_byte((unsigned char)data[i], pair);
        if (got == 0 || y + got > len * 2u) {
            break;
        }
        memcpy(raw + y, pair, got);
        y += got;
    }
    max_septets = n * 8u / 7u;
    if (y > max_septets) {
        y = max_septets;
    }
    packed = gsm_septet_pack(result, raw, y, 0);
    free(raw);
    if (octets != NULL) {
        *octets = packed;
    }
    return (int)y;
}

static int ensure_gst(void) {
    GError *err = NULL;
    if (gst_is_initialized()) {
        return 0;
    }
    if (!gst_init_check(NULL, NULL, &err)) {
        if (err != NULL) {
            g_error_free(err);
        }
        return -1;
    }
    return 0;
}

static int plain_device(const char *device) {
    return device == NULL || device[0] == '\0' || strcmp(device, "default") == 0;
}

static int element_for(char *out, size_t n, const char *device, int capture) {
    const char *automatic = capture ? "autoaudiosrc" : "autoaudiosink";
    const char *named = capture ? "pulsesrc" : "pulsesink";
    const char *fake = capture ? "audiotestsrc is-live=true" : "fakesink sync=false";
    const char *p;
    int wrote;
    if (out == NULL || n == 0) {
        return -1;
    }
    if (plain_device(device)) {
        wrote = snprintf(out, n, "%s", automatic);
    } else if (strcmp(device, "fakesink") == 0 || strcmp(device, "fakesrc") == 0) {
        wrote = snprintf(out, n, "%s", fake);
    } else {
        for (p = device; *p != '\0'; p++) {
            unsigned char c = (unsigned char)*p;
            if (c < 0x20u || c == '"' || c == '\\' || c == '!') {
                return -1;
            }
        }
        if (strlen(device) > 200) {
            return -1;
        }
        wrote = snprintf(out, n, "%s device=\"%s\"", named, device);
    }
    if (wrote < 0 || (size_t)wrote >= n) {
        return -1;
    }
    return 0;
}

static void call_shutdown(client_call *st) {
    if (st == NULL) {
        return;
    }
    if (st->pipe != NULL) {
        gst_element_set_state(st->pipe, GST_STATE_NULL);
    }
    if (st->src != NULL) {
        gst_object_unref(st->src);
        st->src = NULL;
    }
    if (st->sink != NULL) {
        gst_object_unref(st->sink);
        st->sink = NULL;
    }
    if (st->pipe != NULL) {
        gst_object_unref(st->pipe);
        st->pipe = NULL;
    }
    st->pts = 0;
    st->cap_len = 0;
}

static int bus_failed(GstElement *pipe) {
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

static int push_frame(client_call *st, const void *data, size_t n) {
    GstBuffer *buf;
    GstFlowReturn flow;
    if (st == NULL || data == NULL || st->src == NULL || n != CLIENT_FRAME) {
        return -1;
    }
    buf = gst_buffer_new_allocate(NULL, n, NULL);
    if (buf == NULL) {
        return -1;
    }
    gst_buffer_fill(buf, 0, data, n);
    GST_BUFFER_PTS(buf) = st->pts;
    GST_BUFFER_DTS(buf) = GST_CLOCK_TIME_NONE;
    GST_BUFFER_DURATION(buf) = 20 * GST_MSECOND;
    flow = gst_app_src_push_buffer(GST_APP_SRC(st->src), buf);
    if (flow != GST_FLOW_OK) {
        return -1;
    }
    st->pts += 20 * GST_MSECOND;
    return (int)n;
}

static int call_to_playing(client_call *st) {
    GstStateChangeReturn change;
    GstState cur = GST_STATE_NULL;
    uint8_t silence[CLIENT_FRAME];
    if (st == NULL || st->pipe == NULL) {
        return -1;
    }
    change = gst_element_set_state(st->pipe, GST_STATE_PLAYING);
    if (change == GST_STATE_CHANGE_FAILURE || bus_failed(st->pipe)) {
        return -1;
    }
    if (change == GST_STATE_CHANGE_SUCCESS || change == GST_STATE_CHANGE_NO_PREROLL) {
        return 0;
    }
    memset(silence, 0, sizeof silence);
    if (push_frame(st, silence, sizeof silence) < 0) {
        return -1;
    }
    change = gst_element_get_state(st->pipe, &cur, NULL, 2 * GST_SECOND);
    if (change == GST_STATE_CHANGE_FAILURE || bus_failed(st->pipe) || cur != GST_STATE_PLAYING) {
        return -1;
    }
    return 0;
}

static int open_pair(client_call *st, const char *play, const char *cap) {
    char play_el[320];
    char cap_el[320];
    char desc[1024];
    GstElement *pipe;
    GstElement *src;
    GstElement *sink;
    GError *err = NULL;
    int wrote;
    if (element_for(play_el, sizeof play_el, play, 0) != 0 || element_for(cap_el, sizeof cap_el, cap, 1) != 0) {
        return -1;
    }
    wrote = snprintf(desc, sizeof desc,
                     "appsrc name=callplay is-live=true format=time "
                     "caps=audio/x-raw,format=S16LE,rate=%d,channels=1,layout=interleaved ! "
                     "audioconvert ! audioresample ! %s "
                     "%s ! audioconvert ! audioresample ! "
                     "audio/x-raw,format=S16LE,rate=%d,channels=1,layout=interleaved ! "
                     "appsink name=callcap",
                     CLIENT_RATE, play_el, cap_el, CLIENT_RATE);
    if (wrote < 0 || (size_t)wrote >= sizeof desc || ensure_gst() != 0) {
        return -1;
    }
    pipe = gst_parse_launch(desc, &err);
    if (err != NULL) {
        g_error_free(err);
        if (pipe != NULL) {
            gst_object_unref(pipe);
        }
        return -1;
    }
    if (pipe == NULL) {
        return -1;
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
        return -1;
    }
    g_object_set(src, "is-live", TRUE, "format", GST_FORMAT_TIME, "block", FALSE, "stream-type",
                 GST_APP_STREAM_TYPE_STREAM, "leaky-type", GST_APP_LEAKY_TYPE_DOWNSTREAM, "max-bytes",
                 (guint64)CLIENT_FRAME * 8u, NULL);
    g_object_set(sink, "sync", FALSE, "drop", TRUE, "max-buffers", 8, "emit-signals", FALSE, NULL);
    st->pipe = pipe;
    st->src = src;
    st->sink = sink;
    st->pts = 0;
    st->cap_len = 0;
    if (call_to_playing(st) != 0) {
        call_shutdown(st);
        return -1;
    }
    return 0;
}

static int audio_pcm_open(void *ctx, const char *playback, const char *capture, int rate_hz) {
    client_state *st = ctx;
    if (st == NULL || rate_hz != CLIENT_RATE) {
        return -1;
    }
    call_shutdown(&st->call);
    if (open_pair(&st->call, playback, capture) == 0) {
        return 0;
    }
    if (plain_device(playback) && plain_device(capture)) {
        return -1;
    }
    return open_pair(&st->call, NULL, NULL);
}

static int audio_pcm_write(void *ctx, const void *data, size_t n) {
    client_state *st = ctx;
    if (st == NULL) {
        return -1;
    }
    return push_frame(&st->call, data, n);
}

static void cap_append(client_call *st, const uint8_t *bytes, size_t n) {
    size_t cap = sizeof st->cap;
    size_t drop;
    if (n >= cap) {
        memcpy(st->cap, bytes + (n - cap), cap);
        st->cap_len = cap;
        return;
    }
    if (st->cap_len + n > cap) {
        drop = st->cap_len + n - cap;
        memmove(st->cap, st->cap + drop, st->cap_len - drop);
        st->cap_len -= drop;
    }
    memcpy(st->cap + st->cap_len, bytes, n);
    st->cap_len += n;
}

static int audio_pcm_read(void *ctx, void *data, size_t n) {
    client_state *st = ctx;
    if (st == NULL || data == NULL || st->call.sink == NULL || n < CLIENT_FRAME) {
        return -1;
    }
    while (st->call.cap_len < CLIENT_FRAME) {
        GstSample *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(st->call.sink), 0);
        GstBuffer *buf;
        GstMapInfo map;
        if (sample == NULL) {
            break;
        }
        buf = gst_sample_get_buffer(sample);
        if (buf != NULL && gst_buffer_map(buf, &map, GST_MAP_READ)) {
            cap_append(&st->call, map.data, map.size);
            gst_buffer_unmap(buf, &map);
        }
        gst_sample_unref(sample);
    }
    if (st->call.cap_len < CLIENT_FRAME) {
        return 0;
    }
    memcpy(data, st->call.cap, CLIENT_FRAME);
    st->call.cap_len -= CLIENT_FRAME;
    if (st->call.cap_len > 0) {
        memmove(st->call.cap, st->call.cap + CLIENT_FRAME, st->call.cap_len);
    }
    return (int)CLIENT_FRAME;
}

static int play_once(const char *device, const void *data, size_t bytes, int rate) {
    char sink[320];
    char desc[768];
    GstElement *pipe;
    GstElement *src;
    GstBuffer *buf;
    GstBus *bus;
    GstMessage *msg;
    GError *err = NULL;
    GstClockTime wait;
    int wrote;
    int ok;
    if (data == NULL || bytes < 2 || (bytes % 2u) != 0 || rate <= 0 || ensure_gst() != 0) {
        return -1;
    }
    if (element_for(sink, sizeof sink, device, 0) != 0) {
        return -1;
    }
    wrote = snprintf(desc, sizeof desc,
                     "appsrc name=tone format=time caps=audio/x-raw,format=S16LE,rate=%d,channels=1,layout=interleaved ! "
                     "audioconvert ! audioresample ! %s",
                     rate, sink);
    if (wrote < 0 || (size_t)wrote >= sizeof desc) {
        return -1;
    }
    pipe = gst_parse_launch(desc, &err);
    if (err != NULL) {
        g_error_free(err);
        if (pipe != NULL) {
            gst_object_unref(pipe);
        }
        return -1;
    }
    if (pipe == NULL) {
        return -1;
    }
    src = gst_bin_get_by_name(GST_BIN(pipe), "tone");
    if (src == NULL) {
        gst_object_unref(pipe);
        return -1;
    }
    buf = gst_buffer_new_allocate(NULL, bytes, NULL);
    if (buf == NULL) {
        gst_object_unref(src);
        gst_object_unref(pipe);
        return -1;
    }
    gst_buffer_fill(buf, 0, data, bytes);
    GST_BUFFER_PTS(buf) = 0;
    wait = gst_util_uint64_scale((guint64)(bytes / 2u), GST_SECOND, (guint64)rate);
    GST_BUFFER_DURATION(buf) = wait;
    wait += 2 * GST_SECOND;
    if (gst_element_set_state(pipe, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        gst_buffer_unref(buf);
        gst_element_set_state(pipe, GST_STATE_NULL);
        gst_object_unref(src);
        gst_object_unref(pipe);
        return -1;
    }
    if (gst_app_src_push_buffer(GST_APP_SRC(src), buf) != GST_FLOW_OK) {
        gst_element_set_state(pipe, GST_STATE_NULL);
        gst_object_unref(src);
        gst_object_unref(pipe);
        return -1;
    }
    gst_app_src_end_of_stream(GST_APP_SRC(src));
    bus = gst_element_get_bus(pipe);
    msg = bus != NULL ? gst_bus_timed_pop_filtered(bus, wait, GST_MESSAGE_EOS | GST_MESSAGE_ERROR) : NULL;
    if (bus != NULL) {
        gst_object_unref(bus);
    }
    ok = msg != NULL && GST_MESSAGE_TYPE(msg) == GST_MESSAGE_EOS;
    if (msg != NULL) {
        gst_message_unref(msg);
    }
    gst_element_set_state(pipe, GST_STATE_NULL);
    gst_object_unref(src);
    gst_object_unref(pipe);
    return ok ? 0 : -1;
}

static int audio_chime(void *ctx, const char *device) {
    int16_t pcm[1280];
    size_t n;
    if (ctx == NULL) {
        return -1;
    }
    n = chime_pcm(pcm, 1280);
    if (n == 0) {
        return -1;
    }
    return play_once(device, pcm, n * sizeof pcm[0], CLIENT_RATE);
}

static unsigned le_u32(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static unsigned le_u16(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static int load_wav(const char *path, uint8_t **out, size_t *out_n, int *rate_hz) {
    FILE *fp;
    unsigned char lead[12];
    int fmt_ok = 0;
    unsigned rate = 0;
    uint8_t *data = NULL;
    if (rate_hz != NULL) {
        *rate_hz = 0;
    }
    if (path == NULL || path[0] == '\0' || out == NULL || out_n == NULL) {
        return -1;
    }
    *out = NULL;
    *out_n = 0;
    fp = fopen(path, "rb");
    if (fp == NULL) {
        return -1;
    }
    if (fread(lead, 1, sizeof lead, fp) != sizeof lead || memcmp(lead, "RIFF", 4) != 0 || memcmp(lead + 8, "WAVE", 4) != 0) {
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
            rate = le_u32(fmt + 4);
            fmt_ok = le_u16(fmt) == 1 && le_u16(fmt + 2) == 1 && (rate == 8000 || rate == 16000) && le_u16(fmt + 14) == 16;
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
    if (rate_hz != NULL) {
        *rate_hz = (int)rate;
    }
    return 0;
}

typedef struct {
    uint8_t *pcm;
    size_t n;
    int rate;
    char device[128];
} wav_job;

static gpointer wav_thread_main(gpointer user) {
    wav_job *job = user;
    (void)play_once(job->device, job->pcm, job->n, job->rate);
    free(job->pcm);
    free(job);
    return NULL;
}

static void join_wav(client_state *st) {
    if (st == NULL || st->wav_thread == NULL) {
        return;
    }
    g_thread_join(st->wav_thread);
    st->wav_thread = NULL;
}

static int audio_play_wav(void *ctx, const char *path, const char *device) {
    client_state *st = ctx;
    wav_job *job;
    uint8_t *pcm = NULL;
    size_t n = 0;
    int rate = 0;
    GError *err = NULL;
    if (st == NULL || load_wav(path, &pcm, &n, &rate) != 0) {
        return -1;
    }
    job = calloc(1, sizeof *job);
    if (job == NULL) {
        free(pcm);
        return -1;
    }
    job->pcm = pcm;
    job->n = n;
    job->rate = rate;
    if (device != NULL && strlen(device) < sizeof job->device) {
        memcpy(job->device, device, strlen(device) + 1);
    }
    join_wav(st);
    st->wav_thread = g_thread_try_new("client-wav", wav_thread_main, job, &err);
    if (st->wav_thread == NULL) {
        if (err != NULL) {
            g_error_free(err);
        }
        free(job->pcm);
        free(job);
        return -1;
    }
    return 0;
}

static int copy_label(char *dst, size_t n, const char *src) {
    size_t len;
    if (dst == NULL || n == 0) {
        return -1;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return 0;
    }
    len = strlen(src);
    if (len >= n) {
        len = n - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
    return 0;
}

static int audio_devices(void *ctx, int capture, char ids[][128], char labels[][128], int max, int *count) {
    GstDeviceMonitor *mon;
    GList *list;
    GList *it;
    const char *klass = capture ? "Audio/Source" : "Audio/Sink";
    (void)ctx;
    if (ids == NULL || labels == NULL || count == NULL || max <= 0) {
        return -1;
    }
    *count = 0;
    if (ensure_gst() != 0) {
        return -1;
    }
    mon = gst_device_monitor_new();
    if (mon == NULL || gst_device_monitor_add_filter(mon, klass, NULL) == 0 || !gst_device_monitor_start(mon)) {
        if (mon != NULL) {
            gst_object_unref(mon);
        }
        return -1;
    }
    list = gst_device_monitor_get_devices(mon);
    for (it = list; it != NULL && *count < max; it = it->next) {
        GstDevice *dev = it->data;
        GstStructure *props = gst_device_get_properties(dev);
        gchar *display = gst_device_get_display_name(dev);
        const char *id = NULL;
        if (props != NULL) {
            id = gst_structure_get_string(props, "device.name");
        }
        if (id == NULL || id[0] == '\0') {
            id = display;
        }
        if (copy_label(ids[*count], 128, id) == 0 && copy_label(labels[*count], 128, display) == 0) {
            *count += 1;
        }
        g_free(display);
        if (props != NULL) {
            gst_structure_free(props);
        }
        gst_object_unref(dev);
    }
    g_list_free(list);
    gst_device_monitor_stop(mon);
    gst_object_unref(mon);
    return 0;
}

static void audio_pcm_close(void *ctx) {
    client_state *st = ctx;
    if (st == NULL) {
        return;
    }
    join_wav(st);
    if (gst_is_initialized()) {
        call_shutdown(&st->call);
    }
}

int client_audio(platform *io) {
    client_state *st;
    if (io == NULL) {
        return -1;
    }
    st = calloc(1, sizeof *st);
    if (st == NULL) {
        return -1;
    }
    memset(io, 0, sizeof *io);
    io->ctx = st;
    io->chime = audio_chime;
    io->pcm_open = audio_pcm_open;
    io->pcm_write = audio_pcm_write;
    io->pcm_read = audio_pcm_read;
    io->pcm_close = audio_pcm_close;
    io->play_wav = audio_play_wav;
    io->audio_devices = audio_devices;
    return 0;
}
