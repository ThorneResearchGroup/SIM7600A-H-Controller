#ifndef SIM7600_APP_H
#define SIM7600_APP_H

#include "sim7600/config.h"
#include "sim7600/session.h"

/* Port and baud loaded from the config file, before one-launch --port and --baud. */
void app_note_file_modem(const char *port, int baud);

int app_run(int argc, char **argv, session *sess, app_config *cfg, const platform *io);

#endif
