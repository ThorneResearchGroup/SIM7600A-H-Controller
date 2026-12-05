#ifndef SIM7600_WAV_H
#define SIM7600_WAV_H

#include "sim7600/types.h"

#include <stddef.h>

typedef struct wav_file wav_file;

wav_file *wav_create(const char *path);
sim_status wav_write(wav_file *w, const void *pcm, size_t n);
sim_status wav_finish(wav_file *w);

#endif
