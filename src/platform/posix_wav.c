#define _GNU_SOURCE

#include "posix_internal.h"

static unsigned le_u32(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static unsigned le_u16(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static int load_wav_pcm(const char *path, uint8_t **out, size_t *out_n, int *rate_hz) {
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

void stop_wav_play(posix_state *st) {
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

int posix_play_wav(void *ctx, const char *path, const char *device) {
    posix_state *st = ctx;
    uint8_t *pcm = NULL;
    size_t n = 0;
    int rate = 8000;
    if (st == NULL || load_wav_pcm(path, &pcm, &n, &rate) != 0) {
        return -1;
    }
    stop_wav_play(st);
    if (open_directed(&st->wav_play, &st->wav_pa, device, 0, "voicemail", rate) != 0) {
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

int alert_write_default(const void *samples, size_t bytes) {
    snd_pcm_t *alsa = NULL;
    pa_simple *pa = NULL;
    const int16_t *pcm = samples;
    size_t frames;
    size_t off = 0;
    if (samples == NULL || bytes < 2 || (bytes % 2u) != 0) {
        return -1;
    }
    if (open_directed(&alsa, &pa, "default", 0, "alert", 8000) != 0) {
        return -1;
    }
    frames = bytes / 2u;
    while (off < frames) {
        snd_pcm_sframes_t got = snd_pcm_writei(alsa, pcm + off, frames - off);
        if (got <= 0) {
            snd_pcm_close(alsa);
            return -1;
        }
        off += (size_t)got;
    }
    snd_pcm_drain(alsa);
    snd_pcm_close(alsa);
    return 0;
}

int posix_chime(void *ctx, const char *device) {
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
    if (open_directed(&alsa, &pa, device, 0, "chime", 8000) != 0) {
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
