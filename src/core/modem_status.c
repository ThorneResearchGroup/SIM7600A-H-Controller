#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <stdlib.h>

sim_status parse_csq(const char *line, int *rssi) {
    const char *p;
    char field[16];
    char *end = NULL;
    long value;
    if (!sim_has(line, "+CSQ:") || rssi == NULL) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, field, sizeof field)) {
        return SIM_ERR;
    }
    value = strtol(field, &end, 10);
    if (end == field || *end != '\0' || value < 0 || value > 99) {
        return SIM_ERR;
    }
    *rssi = (int)value;
    return SIM_OK;
}

sim_status parse_cops(const char *line, char *name, size_t n) {
    const char *p;
    char mode[8];
    char format[8];
    char op[64];
    if (!sim_has(line, "+COPS:") || name == NULL) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    next_field(&p, mode, sizeof mode);
    next_field(&p, format, sizeof format);
    if (!next_field(&p, op, sizeof op)) {
        name[0] = '\0';
        return SIM_OK;
    }
    sim_copy(name, n, op);
    return SIM_OK;
}

sim_status parse_reg(const char *line, int *stat) {
    const char *p;
    char fields[4][16];
    int nfields = 0;
    char *end = NULL;
    long value;
    int i;
    if (stat == NULL || line == NULL) {
        return SIM_ERR;
    }
    if (!sim_has(line, "+CEREG:") && !sim_has(line, "+CREG:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    while (nfields < 4 && next_field(&p, fields[nfields], sizeof fields[nfields])) {
        if (fields[nfields][0] != '\0') {
            nfields++;
        }
    }
    if (nfields == 0) {
        return SIM_ERR;
    }
    i = nfields == 1 ? 0 : 1;
    value = strtol(fields[i], &end, 10);
    if (end == fields[i] || *end != '\0' || value < 0 || value > 11) {
        return SIM_ERR;
    }
    *stat = (int)value;
    return SIM_OK;
}

sim_status parse_cnum(const char *line, char *number, size_t n) {
    const char *p;
    char alpha[32];
    char raw[SIM_NUM_MAX];
    if (!sim_has(line, "+CNUM:") || number == NULL) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, alpha, sizeof alpha) || !next_field(&p, raw, sizeof raw)) {
        return SIM_ERR;
    }
    if (raw[0] == '\0') {
        number[0] = '\0';
        return SIM_OK;
    }
    return number_normalize(raw, number, n);
}

sim_status parse_cgpaddr(const char *line, char *ip, size_t n) {
    const char *p;
    char cid[8];
    char addr[64];
    if (!sim_has(line, "+CGPADDR:") && !sim_has(line, "+IPADDR:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || ip == NULL) {
        return SIM_ERR;
    }
    if (sim_has(line, "+CGPADDR:")) {
        if (!next_field(&p, cid, sizeof cid)) {
            return SIM_ERR;
        }
    }
    if (!next_field(&p, addr, sizeof addr)) {
        ip[0] = '\0';
        return SIM_OK;
    }
    sim_copy(ip, n, addr);
    return SIM_OK;
}
