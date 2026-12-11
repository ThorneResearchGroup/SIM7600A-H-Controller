#include "sim7600/modem.h"

#include "sim7600/str.h"

#include <string.h>

void caps_init(modem_caps *caps) {
    if (caps == NULL) {
        return;
    }
    memset(caps, 0, sizeof *caps);
    caps->links = MODEM_LINKS_DEFAULT;
}

void caps_apply(modem_caps *caps, const char *command, int ok) {
    if (caps == NULL || command == NULL || !ok) {
        return;
    }
    if (sim_has(command, "CGPS")) {
        caps->gps = 1;
    }
    if (sim_has(command, "HTTP")) {
        caps->http = 1;
    }
    if (sim_has(command, "CFTP") || sim_has(command, "FTP")) {
        caps->ftp = 1;
    }
    if (sim_has(command, "SMTP") || sim_has(command, "POP3")) {
        caps->mail = 1;
    }
    if (sim_has(command, "QCRMCALL")) {
        caps->data = 1;
    }
    if (sim_has(command, "CIP")) {
        caps->socket = 1;
    }
}
