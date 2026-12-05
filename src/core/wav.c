#include "sim7600/wav.h"

#include "sim7600/alloc.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct wav_file {
    FILE *fp;
    uint32_t data_bytes;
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

static void fill_header(unsigned char hdr[44], uint32_t data_bytes) {
    memset(hdr, 0, 44);
    memcpy(hdr, "RIFF", 4);
    put_le32(hdr + 4, 36u + data_bytes);
    memcpy(hdr + 8, "WAVE", 4);
    memcpy(hdr + 12, "fmt ", 4);
    put_le32(hdr + 16, 16);
    put_le16(hdr + 20, 1);
    put_le16(hdr + 22, 1);
    put_le32(hdr + 24, 8000);
    put_le32(hdr + 28, 16000);
    put_le16(hdr + 32, 2);
    put_le16(hdr + 34, 16);
    memcpy(hdr + 36, "data", 4);
    put_le32(hdr + 40, data_bytes);
}

wav_file *wav_create(const char *path) {
    wav_file *w;
    unsigned char hdr[44];
    if (path == NULL || path[0] == '\0') {
        return NULL;
    }
    w = sim_alloc(sizeof(*w));
    if (w == NULL) {
        return NULL;
    }
    w->fp = fopen(path, "wb");
    if (w->fp == NULL) {
        sim_free(w);
        return NULL;
    }
    fill_header(hdr, 0);
    if (fwrite(hdr, 1, sizeof hdr, w->fp) != sizeof hdr) {
        fclose(w->fp);
        sim_free(w);
        remove(path);
        return NULL;
    }
    return w;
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
    put = fwrite(pcm, 1, n, w->fp);
    w->data_bytes += (uint32_t)put;
    if (put != n) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status wav_finish(wav_file *w) {
    unsigned char hdr[44];
    sim_status status = SIM_OK;
    if (w == NULL || w->fp == NULL) {
        sim_free(w);
        return SIM_ERR;
    }
    fill_header(hdr, w->data_bytes);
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
