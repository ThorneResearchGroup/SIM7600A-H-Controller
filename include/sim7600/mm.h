#ifndef SIM7600_MM_H
#define SIM7600_MM_H

#include "sim7600/platform.h"
#include "sim7600/types.h"

typedef struct {
    int pid;
    int fd;
    int held;
} mm_lease;

int mm_inhibited(const char *text);
int mm_reset_ok(const char *text);
sim_status mm_argv(int which, const char *device, char *arg, size_t arg_n, char **argv, int argv_n);
sim_status mm_claim(const platform *io, const char *device, mm_lease *out);
sim_status mm_reset(const platform *io);
void mm_release(const platform *io, mm_lease *lease);
const char *mm_registration_label(int state);
unsigned mm_signal_percent(unsigned quality);
sim_status mm_sms_fields(const char *number, const char *text, const char **number_out, const char **text_out);
sim_status mm_bearer_apn(const char *apn, const char **apn_out);

#endif
