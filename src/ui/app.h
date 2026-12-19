#ifndef SIM7600_APP_H
#define SIM7600_APP_H

#include "sim7600/config.h"
#include "sim7600/session.h"

/* Port and baud loaded from the config file, before one-launch --port and --baud. */
void app_note_file_modem(const char *port, int baud);

int app_run(int argc, char **argv, session *sess, app_config *cfg, const platform *io);

/* Build one outgoing Picture row, parent it, realize, and destroy. Returns 0. */
int app_realize_outgoing_photo_row(void);

int audio_helper_main(int argc, char **argv);
void single_window_attach(void *ui);

#endif
