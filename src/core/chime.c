#define _POSIX_C_SOURCE 200809L

#include "sim7600/chime.h"

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Platform replaces this with the default computer playback device. */
__attribute__((weak)) int alert_write_default(const void *samples, size_t bytes) {
    const char *path;
    int fd;
    ssize_t wr;
    if (samples == NULL || bytes == 0) {
        return -1;
    }
    path = getenv("SIM7600_ALERT_SINK");
    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -1;
    }
    wr = write(fd, samples, bytes);
    close(fd);
    return wr == (ssize_t)bytes ? 0 : -1;
}

int chime_hz(void) {
    return 880;
}

size_t chime_pcm(int16_t *dst, size_t max_samples) {
    const size_t total = 1280;
    size_t n;
    size_t i;
    if (dst == NULL || max_samples == 0) {
        return 0;
    }
    n = max_samples < total ? max_samples : total;
    for (i = 0; i < n; i++) {
        double hz = i < 640 ? 880.0 : 660.0;
        double sample = 8000.0 * sin((2.0 * 3.141592653589793 * hz * (double)i) / 8000.0);
        dst[i] = (int16_t)sample;
    }
    return n;
}

static void message_pcm(int16_t *dst) {
    size_t i;
    for (i = 0; i < 160; i++) {
        double sample = 2000.0 * sin((2.0 * 3.141592653589793 * 440.0 * (double)i) / 8000.0);
        dst[i] = (int16_t)sample;
    }
}

static int take_pcm_port(const char *text, char *dst, size_t n) {
    const char *line = text;
    while (*line != '\0') {
        const char *end = strchr(line, '\n');
        size_t len = end != NULL ? (size_t)(end - line) : strlen(line);
        if (len >= 9 && memcmp(line, "pcm_port=", 9) == 0) {
            const char *val = line + 9;
            size_t vn = len - 9;
            if (vn > 0 && val[vn - 1] == '\r') {
                vn--;
            }
            if (vn == 0 || vn >= n) {
                return -1;
            }
            memcpy(dst, val, vn);
            dst[vn] = '\0';
            return 0;
        }
        if (end == NULL) {
            break;
        }
        line = end + 1;
    }
    return -1;
}

static int configured_pcm_node(char *dst, size_t n) {
    const char *env = getenv("SIM7600_PCM_NODE");
    const char *cfg_path;
    FILE *fp;
    char buf[1024];
    size_t got;
    if (env != NULL && env[0] != '\0') {
        if (strlen(env) >= n) {
            return -1;
        }
        memcpy(dst, env, strlen(env) + 1);
        return 0;
    }
    cfg_path = getenv("SIM7600_CONFIG");
    if (cfg_path == NULL || cfg_path[0] == '\0') {
        cfg_path = "/etc/sim7600-messenger/config";
    }
    fp = fopen(cfg_path, "r");
    if (fp == NULL) {
        return -1;
    }
    got = fread(buf, 1, sizeof buf - 1, fp);
    if (got == sizeof buf - 1 && fgetc(fp) != EOF) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    buf[got] = '\0';
    return take_pcm_port(buf, dst, n);
}

static void write_pcm_node(const void *samples, size_t bytes) {
    char node[512];
    int fd;
    if (configured_pcm_node(node, sizeof node) != 0) {
        return;
    }
    fd = open(node, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return;
    }
    (void)write(fd, samples, bytes);
    close(fd);
}

void alerts_play(int kind) {
    int16_t samples[1280];
    size_t n = 0;
    if (kind == 1) {
        n = chime_pcm(samples, 1280);
    } else if (kind == 2) {
        message_pcm(samples);
        n = 160;
    } else {
        return;
    }
    (void)alert_write_default(samples, n * sizeof samples[0]);
    write_pcm_node(samples, n * sizeof samples[0]);
}
