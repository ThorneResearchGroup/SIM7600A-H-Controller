#ifndef SIM7600_AT_H
#define SIM7600_AT_H

#include "sim7600/platform.h"
#include "sim7600/types.h"

#include <stddef.h>
#include <stdint.h>

typedef enum {
    AT_OK = 1,
    AT_ERROR,
    AT_LINE,
    AT_URC,
    AT_PROMPT,
    AT_PAYLOAD,
    AT_DATA,
    AT_TIMEOUT,
    AT_TRUNCATED,
    AT_IO
} at_kind;

typedef struct {
    at_kind kind;
    char text[SIM_LINE_MAX];
    int code;
    uint8_t raw[128];
    size_t raw_len;
} at_event;

typedef struct at_engine at_engine;

at_engine *at_new(const platform *io);
void at_close(at_engine *at);
void at_reset(at_engine *at);
void at_bind(at_engine *at, int fd);

sim_status at_command(at_engine *at, const char *cmd, int timeout_ms);
sim_status at_payload(at_engine *at, const void *data, size_t n);
sim_status at_write(at_engine *at, const void *data, size_t n);
sim_status at_want_payload(at_engine *at, size_t n);
void at_set_transparent(at_engine *at, int on);

int at_busy(const at_engine *at);
int at_paused(const at_engine *at);
int at_poll(at_engine *at, at_event *ev);

#endif
