#define _XOPEN_SOURCE 700

#include "session_internal.h"

#include "sim7600/alloc.h"
#include "sim7600/at.h"
#include "sim7600/log.h"
#include "sim7600/mm.h"
#include "sim7600/mms.h"
#include "sim7600/pdu.h"
#include "sim7600/ports.h"
#include "sim7600/sms.h"
#include "sim7600/str.h"
#include "sim7600/text.h"
#include "sim7600/wav.h"

#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void http_reset(session *s) {
    s->http_len = 0;
    s->http_overflow = 0;
    s->http_store_fail = 0;
    if (s->http != NULL) {
        s->http[0] = '\0';
    }
}

static void http_fail_store(session *s) {
    if (s->http_store_fail) {
        return;
    }
    s->http_store_fail = 1;
    emit(s, EV_ERROR, "HTTP response could not be stored", NULL, 0, 0, 0);
}

void http_append_bytes(session *s, const void *data, size_t n) {
    size_t need;
    if (data == NULL || n == 0 || s->http_store_fail) {
        return;
    }
    need = s->http_len + n + 1;
    if (s->http_cap < need) {
        size_t cap = s->http_cap == 0 ? 4096 : s->http_cap;
        char *next;
        while (cap < need) {
            if (cap > ((size_t)-1) / 2) {
                http_fail_store(s);
                return;
            }
            cap *= 2;
        }
        next = sim_alloc(cap);
        if (next == NULL) {
            http_fail_store(s);
            return;
        }
        if (s->http != NULL && s->http_len > 0) {
            memcpy(next, s->http, s->http_len);
        }
        sim_free(s->http);
        s->http = next;
        s->http_cap = cap;
    }
    memcpy(s->http + s->http_len, data, n);
    s->http_len += n;
    s->http[s->http_len] = '\0';
    if (s->http_len > (size_t)SIM_HTTP_SHOW) {
        s->http_overflow = 1;
    }
}

void http_append(session *s, const char *text) {
    if (text == NULL || text[0] == '\0' || sim_has(text, "+HTTPREAD:")) {
        return;
    }
    if (s->http_len > 0) {
        http_append_bytes(s, "\n", 1);
    }
    http_append_bytes(s, text, strlen(text));
}

void transcript_add(session *s, const char *text, size_t n) {
    size_t keep;
    if (text == NULL || n == 0) {
        return;
    }
    if (s->sock_log == NULL) {
        s->sock_log = sim_alloc(65536);
        if (s->sock_log == NULL) {
            return;
        }
        s->sock_len = 0;
    }
    if (n >= 65535) {
        text += n - 65535;
        n = 65535;
        s->sock_len = 0;
    }
    if (s->sock_len + n >= 65535) {
        keep = 65535 - n - 1;
        memmove(s->sock_log, s->sock_log + (s->sock_len - keep), keep);
        s->sock_len = keep;
    }
    memcpy(s->sock_log + s->sock_len, text, n);
    s->sock_len += n;
    s->sock_log[s->sock_len] = '\0';
}
