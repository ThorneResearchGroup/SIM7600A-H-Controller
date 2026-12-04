#ifndef SIM7600_LOG_H
#define SIM7600_LOG_H

#include "sim7600/platform.h"
#include "sim7600/types.h"

#define SIM_LOG_LIMIT 1048576

void log_redact(const char *in, char *out, size_t out_n);
int log_should_rotate(int64_t size);
void log_sms_line(const char *peer, size_t length, char *out, size_t out_n);
sim_status log_append(const platform *io, const char *path, const char *level, const char *msg);
void log_bind(const platform *io, const char *path);
void log_debug(const char *msg);

#endif
