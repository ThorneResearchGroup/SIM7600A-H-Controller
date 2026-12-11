#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"

#include <string.h>

static sim_status mail_login(const app_config *cfg, cmd_list *out) {
    char host[160];
    char user[160];
    char pass[160];
    char from[160];
    char line[SIM_CMD_LEN];
    if (cfg->mail_smtp[0] == '\0') {
        return SIM_ERR;
    }
    if (quoted_copy(cfg->mail_smtp, host, sizeof host) != 0 || quoted_copy(cfg->mail_user, user, sizeof user) != 0 ||
        quoted_copy(cfg->mail_password, pass, sizeof pass) != 0 || quoted_copy(cfg->mail_from, from, sizeof from) != 0) {
        return SIM_DENIED;
    }
    if (cmd_add(out, cfg->mail_ssl == 0 ? "AT+EMAILSSL=0" : (cfg->mail_ssl == 2 ? "AT+EMAILSSL=2" : "AT+EMAILSSL=1")) !=
        SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(line, sizeof line, "AT+SMTPSRV=%s,%d", host, cfg->mail_smtp_port);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(line, sizeof line, "AT+SMTPAUTH=1,%s,%s", user, pass);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(line, sizeof line, "AT+SMTPFROM=%s,%s", from, from);
    return cmd_add(out, line);
}

sim_status mail_send_plan(const app_config *cfg, const char *to, const char *subject, const char *body,
                          const char *attach, cmd_list *out) {
    char qto[160];
    char qsub[160];
    char line[SIM_CMD_LEN];
    size_t len;
    sim_status st;
    if (cfg == NULL || out == NULL || to == NULL || to[0] == '\0' || body == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    st = mail_login(cfg, out);
    if (st != SIM_OK) {
        return st;
    }
    if (quoted_copy(to, qto, sizeof qto) != 0 || quoted_copy(subject == NULL ? "" : subject, qsub, sizeof qsub) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(line, sizeof line, "AT+SMTPRCPT=0,0,%s,%s", qto, qto);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(line, sizeof line, "AT+SMTPSUB=%s", qsub);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    len = strlen(body);
    if (len >= sizeof out->payload) {
        return SIM_TRUNCATED;
    }
    sim_fmt(line, sizeof line, "AT+SMTPBODY=%d", (int)len);
    out->prompt = out->n;
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    memcpy(out->payload, body, len);
    out->payload_len = (int)len;
    if (attach != NULL && attach[0] != '\0') {
        char qf[160];
        if (quoted_copy(attach, qf, sizeof qf) != 0) {
            return SIM_DENIED;
        }
        sim_fmt(line, sizeof line, "AT+SMTPFILE=1,%s,1", qf);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    return cmd_add(out, "AT+SMTPSEND");
}

static sim_status pop_login(const app_config *cfg, cmd_list *out) {
    char host[160];
    char user[160];
    char pass[160];
    char line[SIM_CMD_LEN];
    if (cfg == NULL || cfg->mail_pop[0] == '\0') {
        return SIM_ERR;
    }
    if (quoted_copy(cfg->mail_pop, host, sizeof host) != 0 || quoted_copy(cfg->mail_user, user, sizeof user) != 0 ||
        quoted_copy(cfg->mail_password, pass, sizeof pass) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(line, sizeof line, "AT+POP3SRV=%s,%s,%s,%d", host, user, pass, cfg->mail_pop_port);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    return cmd_add(out, "AT+POP3IN");
}

sim_status mail_list_plan(const app_config *cfg, cmd_list *out) {
    sim_status st;
    if (out == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    st = pop_login(cfg, out);
    if (st != SIM_OK) {
        return st;
    }
    if (cmd_add(out, "AT+POP3LIST") != SIM_OK) {
        return SIM_ERR;
    }
    return cmd_add(out, "AT+POP3OUT");
}

sim_status mail_read_plan(const app_config *cfg, int index, cmd_list *out) {
    char line[SIM_CMD_LEN];
    sim_status st;
    if (out == NULL || index <= 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    st = pop_login(cfg, out);
    if (st != SIM_OK) {
        return st;
    }
    sim_fmt(line, sizeof line, "AT+POP3CMD=4,%d", index);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    return cmd_add(out, "AT+POP3OUT");
}

sim_status mail_delete_plan(const app_config *cfg, int index, cmd_list *out) {
    char line[SIM_CMD_LEN];
    sim_status st;
    if (out == NULL || index <= 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    st = pop_login(cfg, out);
    if (st != SIM_OK) {
        return st;
    }
    sim_fmt(line, sizeof line, "AT+POP3DEL=%d", index);
    if (cmd_add(out, line) != SIM_OK) {
        return SIM_ERR;
    }
    return cmd_add(out, "AT+POP3OUT");
}
