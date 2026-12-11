#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <stdlib.h>
#include <string.h>

sim_status pb_select_command(const char *memory, char *out, size_t n) {
    if (!sim_eq(memory, "SM") && !sim_eq(memory, "ME")) {
        return SIM_DENIED;
    }
    sim_fmt(out, n, "AT+CPBS=\"%s\"", memory);
    return SIM_OK;
}

sim_status pb_read_command(char *out, size_t n) {
    if (out == NULL || n < 14) {
        return SIM_ERR;
    }
    sim_copy(out, n, "AT+CPBR=1,250");
    return SIM_OK;
}

sim_status pb_write_command(int index, const char *number, const char *name, int *truncated, char *out, size_t n) {
    char norm[SIM_NUM_MAX];
    char shown[MODEM_NAME_MODEM + 1];
    char qn[SIM_NAME_MAX * 2];
    int type;
    if (truncated != NULL) {
        *truncated = 0;
    }
    if (at_number(number, norm, sizeof norm) != SIM_OK || name == NULL || out == NULL) {
        return SIM_DENIED;
    }
    sim_copy(shown, sizeof shown, name);
    if (strlen(name) > MODEM_NAME_MODEM) {
        shown[MODEM_NAME_MODEM] = '\0';
        if (truncated != NULL) {
            *truncated = 1;
        }
    }
    if (quoted_copy(shown, qn, sizeof qn) != 0) {
        return SIM_DENIED;
    }
    type = norm[0] == '+' ? 145 : 129;
    if (index > 0) {
        sim_fmt(out, n, "AT+CPBW=%d,\"%s\",%d,%s", index, norm, type, qn);
    } else {
        sim_fmt(out, n, "AT+CPBW=,\"%s\",%d,%s", norm, type, qn);
    }
    return SIM_OK;
}

sim_status pb_delete_command(int index, char *out, size_t n) {
    if (index <= 0 || out == NULL) {
        return SIM_ERR;
    }
    sim_fmt(out, n, "AT+CPBW=%d", index);
    return SIM_OK;
}

sim_status pb_parse(const char *line, int *index, char *number, size_t number_n, char *name, size_t name_n) {
    const char *p;
    char idx[16];
    char raw[SIM_NUM_MAX];
    char type[8];
    char who[SIM_NAME_MAX];
    char *end = NULL;
    long value;
    if (!sim_has(line, "+CPBR:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL) {
        return SIM_ERR;
    }
    if (!next_field(&p, idx, sizeof idx) || !next_field(&p, raw, sizeof raw) || !next_field(&p, type, sizeof type) ||
        !next_field(&p, who, sizeof who)) {
        return SIM_ERR;
    }
    value = strtol(idx, &end, 10);
    if (end == idx || *end != '\0' || value <= 0 || value > 500) {
        return SIM_ERR;
    }
    if (number_normalize(raw, number, number_n) != SIM_OK) {
        return SIM_ERR;
    }
    sim_copy(name, name_n, who);
    *index = (int)value;
    (void)type;
    return SIM_OK;
}
