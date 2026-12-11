#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"

const char *sock_cgnat_note(void) {
    return "This listens on the modem address. Carrier NAT often blocks inbound connections.";
}

sim_status sock_open_plan(const sock_request *req, cmd_list *out) {
    char host[160];
    char line[SIM_CMD_LEN];
    const char *proto;
    if (req == NULL || out == NULL) {
        return SIM_ERR;
    }
    if (req->link < 0 || req->link >= MODEM_LINKS_DEFAULT) {
        return SIM_DENIED;
    }
    cmd_list_init(out);
    if (req->listen && (req->tls || req->port < 1 || req->port > 65535)) {
        return SIM_DENIED;
    }
    if (req->tls) {
        sim_fmt(line, sizeof line, "AT+CSSLCFG=\"authmode\",%d,%d", req->link, req->verify ? 2 : 0);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
        if (req->ca[0] != '\0') {
            if (quoted_copy(req->ca, host, sizeof host) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+CSSLCFG=\"cacert\",%d,%s", req->link, host);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
        }
        if (req->cert[0] != '\0') {
            if (quoted_copy(req->cert, host, sizeof host) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+CSSLCFG=\"clientcert\",%d,%s", req->link, host);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
        }
    }
    if (req->transparent) {
        if (cmd_add(out, "AT+CIPMODE=1") != SIM_OK) {
            return SIM_ERR;
        }
    } else if (cmd_add(out, "AT+CIPMODE=0") != SIM_OK) {
        return SIM_ERR;
    }
    if (req->listen) {
        sim_fmt(line, sizeof line, "AT+CIPSERVER=1,%d", req->port);
        return cmd_add(out, line);
    }
    if (req->host[0] == '\0' || req->port <= 0 || req->port > 65535) {
        return SIM_DENIED;
    }
    if (quoted_copy(req->host, host, sizeof host) != 0) {
        return SIM_DENIED;
    }
    proto = req->udp ? "UDP" : "TCP";
    if (req->tls) {
        sim_fmt(line, sizeof line, "AT+CCHOPEN=%d,%s,%d,2", req->link, host, req->port);
    } else {
        sim_fmt(line, sizeof line, "AT+CIPOPEN=%d,\"%s\",%s,%d", req->link, proto, host, req->port);
    }
    return cmd_add(out, line);
}

sim_status sock_send_plan(int link, int nbytes, cmd_list *out) {
    char line[SIM_CMD_LEN];
    if (out == NULL || link < 0 || nbytes <= 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    sim_fmt(line, sizeof line, "AT+CIPSEND=%d,%d", link, nbytes);
    out->prompt = 0;
    return cmd_add(out, line);
}

sim_status sock_close_plan(int link, cmd_list *out) {
    char line[SIM_CMD_LEN];
    if (out == NULL || link < 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    sim_fmt(line, sizeof line, "AT+CIPCLOSE=%d", link);
    return cmd_add(out, line);
}
