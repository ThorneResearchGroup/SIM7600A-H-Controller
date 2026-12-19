#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"

#include <string.h>

sim_status data_up_plan(const app_config *cfg, int internal, cmd_list *out) {
    char qapn[160];
    char quser[160];
    char qpass[160];
    char line[SIM_CMD_LEN];
    if (cfg == NULL || out == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (quoted_copy(cfg->apn, qapn, sizeof qapn) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(line, sizeof line, "AT+CGDCONT=1,\"IPV4V6\",%s", qapn);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    if (cfg->apn_auth != 0) {
        if (quoted_copy(cfg->apn_user, quser, sizeof quser) != 0 || quoted_copy(cfg->apn_password, qpass, sizeof qpass) != 0) {
            return SIM_DENIED;
        }
        sim_fmt(line, sizeof line, "AT+CGAUTH=1,%d,%s,%s", cfg->apn_auth, quser, qpass);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    if (internal == 2) {
        if (cmd_add(out, "AT+CGACT=1,1") != SIM_OK) {
            return SIM_ERR;
        }
        return cmd_add(out, "AT+CGPADDR=1");
    }
    if (internal) {
        if (cmd_add(out, "AT+NETOPEN") != SIM_OK) {
            return SIM_ERR;
        }
        return cmd_add(out, "AT+CGPADDR=1");
    }
    return cmd_add(out, "AT$QCRMCALL=1,1");
}

sim_status data_down_plan(int internal, cmd_list *out) {
    if (out == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (internal == 2) {
        return cmd_add(out, "AT+CGACT=0,1");
    }
    if (internal) {
        return cmd_add(out, "AT+NETCLOSE");
    }
    return cmd_add(out, "AT$QCRMCALL=0,1");
}

static int push_arg(host_argv *argv, const char *text) {
    if (argv->argc >= 16 || text == NULL) {
        return -1;
    }
    sim_copy(argv->arg[argv->argc], sizeof argv->arg[argv->argc], text);
    argv->argc++;
    return 0;
}

sim_status data_host_plan(const char *iface, int route, host_plan *out) {
    char metric[16];
    if (iface == NULL || iface[0] == '\0' || out == NULL) {
        return SIM_ERR;
    }
    if (route < 0 || route > 2) {
        return SIM_DENIED;
    }
    memset(out, 0, sizeof *out);
    out->metric = route == 1 ? 50 : 700;
    out->never_default = route == 2;
    if (push_arg(&out->step[0], "nmcli") || push_arg(&out->step[0], "connection") || push_arg(&out->step[0], "delete") ||
        push_arg(&out->step[0], "sim7600-lte")) {
        return SIM_ERR;
    }
    if (push_arg(&out->step[1], "nmcli") || push_arg(&out->step[1], "connection") || push_arg(&out->step[1], "add") ||
        push_arg(&out->step[1], "type") || push_arg(&out->step[1], "ethernet") || push_arg(&out->step[1], "ifname") ||
        push_arg(&out->step[1], iface) || push_arg(&out->step[1], "con-name") || push_arg(&out->step[1], "sim7600-lte") ||
        push_arg(&out->step[1], "ipv4.method") || push_arg(&out->step[1], "auto") || push_arg(&out->step[1], "ipv6.method") ||
        push_arg(&out->step[1], "auto")) {
        return SIM_ERR;
    }
    sim_fmt(metric, sizeof metric, "%d", out->metric);
    if (out->never_default) {
        if (push_arg(&out->step[2], "nmcli") || push_arg(&out->step[2], "connection") || push_arg(&out->step[2], "modify") ||
            push_arg(&out->step[2], "sim7600-lte") || push_arg(&out->step[2], "ipv4.never-default") ||
            push_arg(&out->step[2], "yes") || push_arg(&out->step[2], "ipv6.never-default") || push_arg(&out->step[2], "yes")) {
            return SIM_ERR;
        }
    } else if (push_arg(&out->step[2], "nmcli") || push_arg(&out->step[2], "connection") || push_arg(&out->step[2], "modify") ||
               push_arg(&out->step[2], "sim7600-lte") || push_arg(&out->step[2], "ipv4.route-metric") ||
               push_arg(&out->step[2], metric) || push_arg(&out->step[2], "ipv6.route-metric") ||
               push_arg(&out->step[2], metric)) {
        return SIM_ERR;
    }
    if (push_arg(&out->step[3], "nmcli") || push_arg(&out->step[3], "connection") || push_arg(&out->step[3], "up") ||
        push_arg(&out->step[3], "sim7600-lte")) {
        return SIM_ERR;
    }
    out->n = 4;
    return SIM_OK;
}

sim_status data_dhcp_plan(const char *iface, int which, host_argv *out) {
    if (iface == NULL || iface[0] == '\0' || out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    if (which == 0) {
        if (push_arg(out, "dhcpcd") || push_arg(out, iface)) {
            return SIM_ERR;
        }
        return SIM_OK;
    }
    if (which == 1) {
        if (push_arg(out, "udhcpc") || push_arg(out, "-i") || push_arg(out, iface) || push_arg(out, "-q")) {
            return SIM_ERR;
        }
        return SIM_OK;
    }
    return SIM_DENIED;
}

int data_registered(int stat) {
    if (stat == 1 || stat == 5) {
        return 1;
    }
    return 0;
}

const char *data_ipv6_note(void) {
    return "IPv6 was not configured";
}

static char noted_addr[64];

void data_note_addr(const char *ip) {
    noted_addr[0] = '\0';
    if (ip == NULL || ip[0] == '\0' || strlen(ip) >= sizeof noted_addr) {
        return;
    }
    sim_copy(noted_addr, sizeof noted_addr, ip);
}

const char *data_modem_addr(void) {
    return noted_addr;
}
