#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <stdlib.h>

sim_status ussd_command(const char *text, char *out, size_t n) {
    char cleaned[64];
    char q[96];
    if (ussd_text(text, cleaned, sizeof cleaned) != SIM_OK) {
        return SIM_DENIED;
    }
    if (quoted_copy(cleaned, q, sizeof q) != 0) {
        return SIM_DENIED;
    }
    sim_fmt(out, n, "AT+CUSD=1,%s,15", q);
    return SIM_OK;
}

sim_status ussd_cancel_command(char *out, size_t n) {
    if (out == NULL) {
        return SIM_ERR;
    }
    sim_copy(out, n, "AT+CUSD=2");
    return SIM_OK;
}

sim_status ussd_parse(const char *line, char *text, size_t n, int *status) {
    const char *p;
    char st[8];
    char payload[512];
    char dcs[8];
    char *end = NULL;
    long code;
    long alphabet;
    if (text == NULL || n == 0 || !sim_has(line, "+CUSD:")) {
        return SIM_ERR;
    }
    p = after_colon(line);
    if (p == NULL || !next_field(&p, st, sizeof st)) {
        return SIM_ERR;
    }
    code = strtol(st, &end, 10);
    if (end == st || *end != '\0') {
        return SIM_ERR;
    }
    if (status != NULL) {
        *status = (int)code;
    }
    if (!next_field(&p, payload, sizeof payload)) {
        text[0] = '\0';
        return SIM_OK;
    }
    alphabet = 15;
    if (next_field(&p, dcs, sizeof dcs)) {
        alphabet = strtol(dcs, NULL, 10);
    }
    if (alphabet == 72 || alphabet == 8) {
        uint8_t raw[256];
        size_t got = 0;
        if (hex_decode(payload, raw, sizeof raw, &got) != SIM_OK) {
            return SIM_DENIED;
        }
        return utf8_from_utf16be(raw, got, text, n);
    }
    sim_copy(text, n, payload);
    return SIM_OK;
}
