#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"

const char *ftp_active_note(void) {
    return "Active mode asks the server to connect back to the modem. Carrier NAT often blocks that.";
}

sim_status ftp_plan(const app_config *cfg, int action, int active, int resume, const char *remote, cmd_list *out) {
    char host[160];
    char user[160];
    char pass[160];
    char path[SIM_CMD_LEN];
    char line[SIM_CMD_LEN];
    if (cfg == NULL || out == NULL || cfg->ftp_host[0] == '\0') {
        return SIM_ERR;
    }
    if (action < FTP_LIST || action > FTP_PUT) {
        return SIM_DENIED;
    }
    cmd_list_init(out);
    if (quoted_copy(cfg->ftp_host, host, sizeof host) != 0 || quoted_copy(cfg->ftp_user, user, sizeof user) != 0 ||
        quoted_copy(cfg->ftp_password, pass, sizeof pass) != 0) {
        return SIM_DENIED;
    }
    if (cmd_add(out, "AT+CFTPSSTART") != SIM_OK) {
        return SIM_ERR;
    }
    /* Fifth argument is FTP server type 0, not active mode. */
    (void)active;
    sim_fmt(line, sizeof line, "AT+CFTPSLOGIN=%s,%d,%s,%s,0", host, cfg->ftp_port, user, pass);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    if (action == FTP_LIST) {
        if (cmd_add(out, "AT+CFTPSLIST") != SIM_OK) {
            return SIM_ERR;
        }
    } else {
        if (remote == NULL || remote[0] == '\0' || quoted_copy(remote, path, sizeof path) != 0) {
            return SIM_DENIED;
        }
        /* Directory 1 from the start. resume has no file size, so no byte offset. */
        (void)resume;
        if (action == FTP_GET) {
            sim_fmt(line, sizeof line, "AT+CFTPSGETFILE=%s,1", path);
        } else {
            sim_fmt(line, sizeof line, "AT+CFTPSPUTFILE=%s,1", path);
        }
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    if (cmd_add(out, "AT+CFTPSLOGOUT") != SIM_OK || cmd_add(out, "AT+CFTPSSTOP") != SIM_OK) {
        return SIM_ERR;
    }
    return SIM_OK;
}
