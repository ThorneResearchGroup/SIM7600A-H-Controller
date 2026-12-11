#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <string.h>

static const char *http_verbs[] = {
    "HTTPINIT", "HTTPPARA", "HTTPDATA", "HTTPACTION", "HTTPREAD", "HTTPHEAD", "HTTPTERM", "CSSLCFG", "SHSSL", NULL
};

int http_allowed(const char *command) {
    char verb[32];
    size_t i;
    size_t o = 0;
    const char *p;
    if (command == NULL) {
        return 0;
    }
    if (strchr(command, '\r') != NULL || strchr(command, '\n') != NULL || strchr(command, ';') != NULL) {
        return 0;
    }
    p = command;
    if (sim_has(p, "AT+")) {
        p += 3;
    } else if (p[0] == '+') {
        p++;
    }
    while (p[o] != '\0' && p[o] != '=' && p[o] != '?' && o + 1 < sizeof verb) {
        if (p[o] < 'A' || p[o] > 'Z') {
            return 0;
        }
        verb[o] = p[o];
        o++;
    }
    verb[o] = '\0';
    if (o == 0) {
        return 0;
    }
    for (i = 0; http_verbs[i] != NULL; i++) {
        if (sim_eq(verb, http_verbs[i])) {
            return 1;
        }
    }
    return 0;
}

static sim_status http_add_url(cmd_list *out, const char *url) {
    char quoted[SIM_CMD_LEN];
    char line[SIM_CMD_LEN];
    const char *prefix = "AT+HTTPPARA=\"URL\",";
    sim_status st;
    size_t need;
    st = at_quote(url, quoted, sizeof quoted);
    if (st == SIM_TRUNCATED) {
        return SIM_TRUNCATED;
    }
    if (st != SIM_OK) {
        return st == SIM_DENIED ? SIM_DENIED : SIM_ERR;
    }
    need = strlen(prefix) + strlen(quoted);
    if (need >= SIM_CMD_LEN || quoted[strlen(quoted) - 1] != '"') {
        return SIM_TRUNCATED;
    }
    sim_fmt(line, sizeof line, "%s%s", prefix, quoted);
    if (strlen(line) != need || line[need - 1] != '"') {
        return SIM_TRUNCATED;
    }
    return cmd_add(out, line);
}

sim_status http_form(const char *method, const char *url, const char *headers, const char *body, cmd_list *out) {
    char q[SIM_CMD_LEN];
    char line[SIM_CMD_LEN];
    int action = 0;
    if (out == NULL || url == NULL || url[0] == '\0') {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (sim_eq(method, "GET")) {
        action = 0;
    } else if (sim_eq(method, "POST")) {
        action = 1;
    } else if (sim_eq(method, "HEAD")) {
        action = 2;
    } else {
        return SIM_DENIED;
    }
    if (cmd_add(out, "AT+HTTPINIT") != SIM_OK) {
        return SIM_ERR;
    }
    {
        sim_status st = http_add_url(out, url);
        if (st != SIM_OK) {
            return st;
        }
    }
    if (headers != NULL && headers[0] != '\0') {
        if (quoted_copy(headers, q, sizeof q) != 0) {
            return SIM_DENIED;
        }
        sim_fmt(line, sizeof line, "AT+HTTPPARA=\"USERDATA\",%s", q);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    if (action == 1) {
        size_t len = body == NULL ? 0 : strlen(body);
        if (len >= sizeof out->payload) {
            return SIM_TRUNCATED;
        }
        if (cmd_add(out, "AT+HTTPPARA=\"CONTENT\",\"text/plain\"") != SIM_OK) {
            return SIM_ERR;
        }
        sim_fmt(line, sizeof line, "AT+HTTPDATA=%d,10000", (int)len);
        out->prompt = out->n;
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
        if (body != NULL) {
            memcpy(out->payload, body, len);
        }
        out->payload_len = (int)len;
    }
    sim_fmt(line, sizeof line, "AT+HTTPACTION=%d", action);
    if (cmd_add(out, line) != SIM_OK || cmd_add(out, "AT+HTTPREAD") != SIM_OK || cmd_add(out, "AT+HTTPTERM") != SIM_OK) {
        return SIM_ERR;
    }
    return SIM_OK;
}

static int split_proxy(const char *proxy, char *host, size_t host_n, char *port, size_t port_n) {
    const char *colon;
    const char *p;
    size_t hlen;
    unsigned value = 0;
    if (proxy == NULL || proxy[0] == '\0') {
        return 0;
    }
    colon = strchr(proxy, ':');
    if (colon == NULL || colon == proxy || colon[1] == '\0' || strchr(colon + 1, ':') != NULL) {
        return -1;
    }
    hlen = (size_t)(colon - proxy);
    if (hlen >= host_n) {
        return -1;
    }
    memcpy(host, proxy, hlen);
    host[hlen] = '\0';
    for (p = host; *p != '\0'; p++) {
        if ((unsigned char)*p <= ' ' || *p == '"' || *p == '\\' || *p == ',') {
            return -1;
        }
    }
    p = colon + 1;
    if (strlen(p) >= port_n) {
        return -1;
    }
    while (*p != '\0') {
        if (*p < '0' || *p > '9') {
            return -1;
        }
        value = value * 10u + (unsigned)(*p - '0');
        if (value > 65535u) {
            return -1;
        }
        p++;
    }
    if (value < 1u) {
        return -1;
    }
    memcpy(port, colon + 1, strlen(colon + 1) + 1);
    return 1;
}

sim_status http_form_body(const char *method, const char *url, const char *content_type, const void *body, int body_len,
                          const char *proxy, cmd_list *out) {
    char q[SIM_CMD_LEN];
    char line[SIM_CMD_LEN];
    char host[128];
    char port[16];
    int action = 0;
    int prox;
    if (out == NULL || url == NULL || url[0] == '\0' || body == NULL || body_len < 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (sim_eq(method, "GET")) {
        action = 0;
    } else if (sim_eq(method, "POST")) {
        action = 1;
    } else if (sim_eq(method, "HEAD")) {
        action = 2;
    } else {
        return SIM_DENIED;
    }
    if (cmd_add(out, "AT+HTTPINIT") != SIM_OK) {
        return SIM_ERR;
    }
    {
        sim_status st = http_add_url(out, url);
        if (st != SIM_OK) {
            return st;
        }
    }
    prox = split_proxy(proxy, host, sizeof host, port, sizeof port);
    if (prox < 0) {
        return SIM_DENIED;
    }
    if (action == 1) {
        if (content_type == NULL || content_type[0] == '\0') {
            return SIM_ERR;
        }
        if (quoted_copy(content_type, q, sizeof q) != 0) {
            return SIM_DENIED;
        }
        sim_fmt(line, sizeof line, "AT+HTTPPARA=\"CONTENT\",%s", q);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
        if (prox == 1) {
            if (quoted_copy(host, q, sizeof q) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+HTTPPARA=\"PROIP\",%s", q);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
            if (quoted_copy(port, q, sizeof q) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+HTTPPARA=\"PROPORT\",%s", q);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
        }
        sim_fmt(line, sizeof line, "AT+HTTPDATA=%d,10000", body_len);
        out->prompt = out->n;
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
    }
    sim_fmt(line, sizeof line, "AT+HTTPACTION=%d", action);
    if (cmd_add(out, line) != SIM_OK || cmd_add(out, "AT+HTTPREAD") != SIM_OK || cmd_add(out, "AT+HTTPTERM") != SIM_OK) {
        return SIM_ERR;
    }
    return SIM_OK;
}
