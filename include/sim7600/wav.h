#ifndef SIM7600_WAV_H
#define SIM7600_WAV_H

#include "sim7600/types.h"

#include <stddef.h>

typedef struct wav_file wav_file;

typedef size_t (*wav_writer)(const void *data, size_t n, void *ctx);

wav_file *wav_create(const char *path, int rate_hz);
void wav_set_rate(wav_file *w, int rate_hz);
void wav_set_writer(wav_file *w, wav_writer writer, void *ctx);
sim_status wav_write(wav_file *w, const void *pcm, size_t n);
sim_status wav_finish(wav_file *w);

#endif
