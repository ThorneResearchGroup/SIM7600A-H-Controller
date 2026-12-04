#ifndef SIM7600_CLI_H
#define SIM7600_CLI_H

#include "sim7600/types.h"

typedef struct {
    int help;
    int version;
    int baud;
    char port[SIM_PATH_MAX];
    char error[160];
} cli_opts;

sim_status cli_parse(int argc, char **argv, unsigned uid, cli_opts *out);

#endif
