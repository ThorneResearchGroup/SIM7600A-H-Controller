#ifndef SIM7600_CHIME_H
#define SIM7600_CHIME_H

#include <stddef.h>
#include <stdint.h>

int chime_hz(void);
size_t chime_pcm(int16_t *dst, size_t max_samples);

#endif
