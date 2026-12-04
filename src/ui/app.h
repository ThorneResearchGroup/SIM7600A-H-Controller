#ifndef SIM7600_APP_H
#define SIM7600_APP_H

#include "sim7600/config.h"
#include "sim7600/session.h"

int app_run(int argc, char **argv, session *sess, app_config *cfg, const platform *io);

#endif
