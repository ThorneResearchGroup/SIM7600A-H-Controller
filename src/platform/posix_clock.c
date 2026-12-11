#define _GNU_SOURCE

#include "posix_internal.h"

int64_t posix_mono(void *ctx) {
    struct timespec ts;
    (void)ctx;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000 + (int64_t)ts.tv_nsec / 1000000;
}

void posix_iso(void *ctx, char *buf, size_t n) {
    time_t now;
    struct tm gm;
    (void)ctx;
    if (buf == NULL || n == 0) {
        return;
    }
    now = time(NULL);
    if (gmtime_r(&now, &gm) == NULL) {
        buf[0] = '\0';
        return;
    }
    if (strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &gm) == 0) {
        buf[0] = '\0';
    }
}
