#include "sim7600/wav.h"

#include "sim7600/alloc.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

struct wav_file {
    FILE *fp;
    uint32_t data_bytes;
    uint32_t rate;
    wav_writer writer;
    void *writer_ctx;
};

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

static uint32_t wav_rate_of(int rate_hz) {
    return rate_hz == 16000 ? 16000u : 8000u;
}

static void fill_header(unsigned char hdr[44], uint32_t rate, uint32_t data_bytes) {
    memset(hdr, 0, 44);
    memcpy(hdr, "RIFF", 4); // NOLINT(bugprone-not-null-terminated): tags are not C strings
    put_le32(hdr + 4, 36u + data_bytes);
    memcpy(hdr + 8, "WAVE", 4); // NOLINT(bugprone-not-null-terminated): tags are not C strings
    memcpy(hdr + 12, "fmt ", 4); // NOLINT(bugprone-not-null-terminated): tags are not C strings
    put_le32(hdr + 16, 16);
    put_le16(hdr + 20, 1);
    put_le16(hdr + 22, 1);
    put_le32(hdr + 24, rate);
    put_le32(hdr + 28, rate * 2u);
    put_le16(hdr + 32, 2);
    put_le16(hdr + 34, 16);
    memcpy(hdr + 36, "data", 4); // NOLINT(bugprone-not-null-terminated): tags are not C strings
    put_le32(hdr + 40, data_bytes);
}

wav_file *wav_create(const char *path, int rate_hz) {
    wav_file *w;
    unsigned char hdr[44];
    if (path == NULL || path[0] == '\0') {
        return NULL;
    }
    w = sim_alloc(sizeof(*w));
    if (w == NULL) {
        return NULL;
    }
    w->rate = wav_rate_of(rate_hz);
    w->writer = NULL;
    w->writer_ctx = NULL;
    w->fp = fopen(path, "wb");
    if (w->fp == NULL) {
        sim_free(w);
        return NULL;
    }
    fill_header(hdr, w->rate, 0);
    if (fwrite(hdr, 1, sizeof hdr, w->fp) != sizeof hdr) {
        fclose(w->fp);
        sim_free(w);
        remove(path);
        return NULL;
    }
    (void)chmod(path, 0600);
    return w;
}

void wav_set_rate(wav_file *w, int rate_hz) {
    if (w == NULL) {
        return;
    }
    w->rate = wav_rate_of(rate_hz);
}

void wav_set_writer(wav_file *w, wav_writer writer, void *ctx) {
    if (w == NULL) {
        return;
    }
    w->writer = writer;
    w->writer_ctx = ctx;
}

sim_status wav_write(wav_file *w, const void *pcm, size_t n) {
    size_t put;
    if (w == NULL || w->fp == NULL || (pcm == NULL && n > 0)) {
        return SIM_ERR;
    }
    if (n == 0) {
        return SIM_OK;
    }
    if ((uint32_t)n > UINT32_MAX - w->data_bytes) {
        return SIM_ERR;
    }
    if (w->writer != NULL) {
        put = w->writer(pcm, n, w->writer_ctx);
    } else {
        put = fwrite(pcm, 1, n, w->fp);
    }
    if (put != n) {
        return SIM_ERR;
    }
    w->data_bytes += (uint32_t)n;
    return SIM_OK;
}

sim_status wav_finish(wav_file *w) {
    unsigned char hdr[44];
    sim_status status = SIM_OK;
    if (w == NULL || w->fp == NULL) {
        sim_free(w);
        return SIM_ERR;
    }
    fill_header(hdr, w->rate == 0 ? 8000u : w->rate, w->data_bytes);
    if (fseek(w->fp, 0, SEEK_SET) != 0 || fwrite(hdr, 1, sizeof hdr, w->fp) != sizeof hdr) {
        status = SIM_ERR;
    }
    if (fclose(w->fp) != 0) {
        status = SIM_ERR;
    }
    w->fp = NULL;
    sim_free(w);
    return status;
}
