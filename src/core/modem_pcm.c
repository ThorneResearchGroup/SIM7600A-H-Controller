#include "sim7600/modem.h"

#include "sim7600/str.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

const char *pcm_reg_command(int on) {
    if (on) {
        return "AT+CPCMREG=1";
    }
    return "AT+CPCMREG=0";
}

const char *pcm_frm_command(void) {
    return "AT+CPCMFRM=0";
}

int64_t pcm_uplink_deadline(int64_t started_ms, int64_t finished_ms) {
    if (finished_ms >= started_ms + 15) {
        return finished_ms;
    }
    return started_ms + 20;
}

void pcm_mix_sidetone(const void *down, const void *mic, void *out) {
    const unsigned char *d = down;
    const unsigned char *m = mic;
    unsigned char *o = out;
    int i;
    if (d == NULL || m == NULL || o == NULL) {
        return;
    }
    for (i = 0; i < 160; i++) {
        int ds = (int)d[i * 2] | ((int)d[i * 2 + 1] << 8);
        int ms = (int)m[i * 2] | ((int)m[i * 2 + 1] << 8);
        int sum;
        uint16_t bits;
        if (ds & 0x8000) {
            ds -= 65536;
        }
        if (ms & 0x8000) {
            ms -= 65536;
        }
        sum = ds + ms / 4;
        if (sum > 32767) {
            sum = 32767;
        }
        if (sum < -32768) {
            sum = -32768;
        }
        bits = (uint16_t)sum;
        o[i * 2] = (unsigned char)(bits & 0xffu);
        o[i * 2 + 1] = (unsigned char)(bits >> 8);
    }
}

int pcm_sample_peak(const void *data, size_t n) {
    const unsigned char *b = data;
    size_t i;
    int peak = 0;
    if (b == NULL || n < 2) {
        return 0;
    }
    for (i = 0; i + 1 < n; i += 2) {
        int sample = (int)b[i] | ((int)b[i + 1] << 8);
        if (sample & 0x8000) {
            sample -= 65536;
        }
        if (sample < 0) {
            sample = -sample;
        }
        if (sample > peak) {
            peak = sample;
        }
    }
    return peak;
}

int pcm_collect(uint8_t *rest, size_t *rest_len, size_t rest_cap, const void *in, size_t in_len, size_t *used,
                uint8_t *frame) {
    const uint8_t *bytes = in;
    size_t take;
    if (used != NULL) {
        *used = 0;
    }
    if (rest == NULL || rest_len == NULL || frame == NULL || rest_cap < 320 || *rest_len > rest_cap) {
        return -1;
    }
    if (in_len > 0 && bytes == NULL) {
        return -1;
    }
    if (in_len == 0) {
        if (*rest_len < 320) {
            return 0;
        }
    } else {
        take = rest_cap - *rest_len;
        if (take > in_len) {
            take = in_len;
        }
        if (take == 0) {
            if (*rest_len < 320) {
                return -1;
            }
        } else {
            memcpy(rest + *rest_len, bytes, take);
            *rest_len += take;
            if (used != NULL) {
                *used = take;
            }
            if (*rest_len < 320) {
                return 0;
            }
        }
    }
    memcpy(frame, rest, 320);
    *rest_len -= 320;
    if (*rest_len > 0) {
        memmove(rest, rest + 320, *rest_len);
    }
    return 1;
}

int pcm_level_line(char *out, size_t n, int down_bytes, int down_peak, int up_bytes, int up_peak) {
    if (out == NULL || n == 0) {
        return -1;
    }
    sim_fmt(out, n, "pcm down=%d peak=%d up=%d peak=%d", down_bytes, down_peak, up_bytes, up_peak);
    return out[0] == '\0' ? -1 : 0;
}

enum { PCM_FRAME_BYTES = 320, PCM_DESK_RING = 2560, PCM_DESK_FRAMES = 8 };

struct pcm_desktop {
    pthread_mutex_t mu;
    uint8_t cap[PCM_DESK_RING];
    size_t cap_len;
    uint8_t play[PCM_DESK_FRAMES][PCM_FRAME_BYTES];
    int play_head;
    int play_n;
};

pcm_desktop *pcm_desktop_open(void) {
    pcm_desktop *desk = calloc(1, sizeof(*desk));
    if (desk == NULL) {
        return NULL;
    }
    if (pthread_mutex_init(&desk->mu, NULL) != 0) {
        free(desk);
        return NULL;
    }
    return desk;
}

void pcm_desktop_close(pcm_desktop *desk) {
    if (desk == NULL) {
        return;
    }
    pthread_mutex_destroy(&desk->mu);
    free(desk);
}

int pcm_desktop_capture(pcm_desktop *desk, const void *data, size_t n) {
    const uint8_t *bytes = data;
    if (desk == NULL || (n > 0 && bytes == NULL)) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (n >= PCM_DESK_RING) {
        memcpy(desk->cap, bytes + (n - PCM_DESK_RING), PCM_DESK_RING);
        desk->cap_len = PCM_DESK_RING;
    } else if (n > 0) {
        if (desk->cap_len + n > PCM_DESK_RING) {
            size_t drop = desk->cap_len + n - PCM_DESK_RING;
            memmove(desk->cap, desk->cap + drop, desk->cap_len - drop);
            desk->cap_len -= drop;
        }
        memcpy(desk->cap + desk->cap_len, bytes, n);
        desk->cap_len += n;
    }
    pthread_mutex_unlock(&desk->mu);
    return 0;
}

int pcm_desktop_uplink(pcm_desktop *desk, void *out, size_t n) {
    uint8_t *dst = out;
    if (desk == NULL || dst == NULL || n < PCM_FRAME_BYTES) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (desk->cap_len < PCM_FRAME_BYTES) {
        pthread_mutex_unlock(&desk->mu);
        return 0;
    }
    memcpy(dst, desk->cap, PCM_FRAME_BYTES);
    desk->cap_len -= PCM_FRAME_BYTES;
    if (desk->cap_len > 0) {
        memmove(desk->cap, desk->cap + PCM_FRAME_BYTES, desk->cap_len);
    }
    pthread_mutex_unlock(&desk->mu);
    return PCM_FRAME_BYTES;
}

int pcm_desktop_play(pcm_desktop *desk, const void *frame, size_t n) {
    const uint8_t *src = frame;
    int slot;
    if (desk == NULL || src == NULL || n != PCM_FRAME_BYTES) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (desk->play_n == PCM_DESK_FRAMES) {
        desk->play_head = (desk->play_head + 1) % PCM_DESK_FRAMES;
        desk->play_n--;
    }
    slot = (desk->play_head + desk->play_n) % PCM_DESK_FRAMES;
    memcpy(desk->play[slot], src, PCM_FRAME_BYTES);
    desk->play_n++;
    pthread_mutex_unlock(&desk->mu);
    return PCM_FRAME_BYTES;
}

int pcm_desktop_speaker(pcm_desktop *desk, void *out, size_t n) {
    uint8_t *dst = out;
    if (desk == NULL || dst == NULL || n < PCM_FRAME_BYTES) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (desk->play_n == 0) {
        pthread_mutex_unlock(&desk->mu);
        return 0;
    }
    memcpy(dst, desk->play[desk->play_head], PCM_FRAME_BYTES);
    desk->play_head = (desk->play_head + 1) % PCM_DESK_FRAMES;
    desk->play_n--;
    pthread_mutex_unlock(&desk->mu);
    return PCM_FRAME_BYTES;
}
