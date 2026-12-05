#include "sim7600/chime.h"

#include <math.h>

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
