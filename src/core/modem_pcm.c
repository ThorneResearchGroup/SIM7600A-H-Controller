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
                uint8_t *frame, size_t frame_n) {
    const uint8_t *bytes = in;
    size_t take;
    if (used != NULL) {
        *used = 0;
    }
    if (rest == NULL || rest_len == NULL || frame == NULL || frame_n == 0 || rest_cap < frame_n ||
        *rest_len > rest_cap) {
        return -1;
    }
    if (in_len > 0 && bytes == NULL) {
        return -1;
    }
    if (in_len == 0) {
        if (*rest_len < frame_n) {
            return 0;
        }
    } else {
        take = rest_cap - *rest_len;
        if (take > in_len) {
            take = in_len;
        }
        if (take == 0) {
            if (*rest_len < frame_n) {
                return -1;
            }
        } else {
            memcpy(rest + *rest_len, bytes, take);
            *rest_len += take;
            if (used != NULL) {
                *used = take;
            }
            if (*rest_len < frame_n) {
                return 0;
            }
        }
    }
    memcpy(frame, rest, frame_n);
    *rest_len -= frame_n;
    if (*rest_len > 0) {
        memmove(rest, rest + frame_n, *rest_len);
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

enum { PCM_DESK_FRAMES = 8 };

struct pcm_desktop {
    pthread_mutex_t mu;
    size_t frame_n;
    size_t ring_n;
    uint8_t *cap;
    size_t cap_len;
    uint8_t *play;
    int play_head;
    int play_n;
};

pcm_desktop *pcm_desktop_open(size_t frame_n) {
    pcm_desktop *desk;
    if (frame_n != 320 && frame_n != 640) {
        return NULL;
    }
    desk = calloc(1, sizeof(*desk));
    if (desk == NULL) {
        return NULL;
    }
    desk->frame_n = frame_n;
    desk->ring_n = frame_n * PCM_DESK_FRAMES;
    desk->cap = calloc(1, desk->ring_n);
    desk->play = calloc(PCM_DESK_FRAMES, frame_n);
    if (desk->cap == NULL || desk->play == NULL || pthread_mutex_init(&desk->mu, NULL) != 0) {
        free(desk->cap);
        free(desk->play);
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
    free(desk->cap);
    free(desk->play);
    free(desk);
}

int pcm_desktop_capture(pcm_desktop *desk, const void *data, size_t n) {
    const uint8_t *bytes = data;
    size_t ring;
    if (desk == NULL || (n > 0 && bytes == NULL)) {
        return -1;
    }
    ring = desk->ring_n;
    pthread_mutex_lock(&desk->mu);
    if (n >= ring) {
        memcpy(desk->cap, bytes + (n - ring), ring);
        desk->cap_len = ring;
    } else if (n > 0) {
        if (desk->cap_len + n > ring) {
            size_t drop = desk->cap_len + n - ring;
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
    size_t frame_n;
    if (desk == NULL || dst == NULL) {
        return -1;
    }
    frame_n = desk->frame_n;
    if (n < frame_n) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (desk->cap_len < frame_n) {
        pthread_mutex_unlock(&desk->mu);
        return 0;
    }
    memcpy(dst, desk->cap, frame_n);
    desk->cap_len -= frame_n;
    if (desk->cap_len > 0) {
        memmove(desk->cap, desk->cap + frame_n, desk->cap_len);
    }
    pthread_mutex_unlock(&desk->mu);
    return (int)frame_n;
}

int pcm_desktop_play(pcm_desktop *desk, const void *frame, size_t n) {
    const uint8_t *src = frame;
    int slot;
    size_t frame_n;
    if (desk == NULL || src == NULL) {
        return -1;
    }
    frame_n = desk->frame_n;
    if (n != frame_n) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (desk->play_n == PCM_DESK_FRAMES) {
        desk->play_head = (desk->play_head + 1) % PCM_DESK_FRAMES;
        desk->play_n--;
    }
    slot = (desk->play_head + desk->play_n) % PCM_DESK_FRAMES;
    memcpy(desk->play + (size_t)slot * frame_n, src, frame_n);
    desk->play_n++;
    pthread_mutex_unlock(&desk->mu);
    return (int)frame_n;
}

int pcm_desktop_speaker(pcm_desktop *desk, void *out, size_t n) {
    uint8_t *dst = out;
    size_t frame_n;
    if (desk == NULL || dst == NULL) {
        return -1;
    }
    frame_n = desk->frame_n;
    if (n < frame_n) {
        return -1;
    }
    pthread_mutex_lock(&desk->mu);
    if (desk->play_n == 0) {
        pthread_mutex_unlock(&desk->mu);
        return 0;
    }
    memcpy(dst, desk->play + (size_t)desk->play_head * frame_n, frame_n);
    desk->play_head = (desk->play_head + 1) % PCM_DESK_FRAMES;
    desk->play_n--;
    pthread_mutex_unlock(&desk->mu);
    return (int)frame_n;
}
