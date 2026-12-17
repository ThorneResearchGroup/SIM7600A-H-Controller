#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/alloc.h"
#include "sim7600/str.h"

#include <curl/curl.h>
#include <stdio.h>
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

struct mail_sink {
    uint8_t *out;
    size_t cap;
    size_t len;
    int overflow;
};

struct mail_src {
    const char *data;
    size_t len;
    size_t pos;
};

static size_t mail_capture(char *ptr, size_t size, size_t nmemb, void *userdata) {
    struct mail_sink *sink = userdata;
    size_t n;
    size_t room;
    if (size != 0 && nmemb > (size_t)-1 / size) {
        sink->overflow = 1;
        return 0;
    }
    n = size * nmemb;
    if (sink->out == NULL || sink->len >= sink->cap) {
        sink->overflow = 1;
        return 0;
    }
    room = sink->cap - sink->len;
    if (n > room) {
        memcpy(sink->out + sink->len, ptr, room);
        sink->len += room;
        sink->overflow = 1;
        return 0;
    }
    if (n > 0) {
        memcpy(sink->out + sink->len, ptr, n);
        sink->len += n;
    }
    return n;
}

static size_t mail_read(char *ptr, size_t size, size_t nmemb, void *userdata) {
    struct mail_src *src = userdata;
    size_t room;
    size_t left;
    if (size != 0 && nmemb > (size_t)-1 / size) {
        return 0;
    }
    room = size * nmemb;
    left = src->len - src->pos;
    if (left == 0 || room == 0) {
        return 0;
    }
    if (room > left) {
        room = left;
    }
    memcpy(ptr, src->data + src->pos, room);
    src->pos += room;
    return room;
}

static int mail_host_ok(const char *host) {
    const char *p;
    if (host == NULL || host[0] == '\0') {
        return 0;
    }
    for (p = host; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= ' ' || c == '/' || c == '\\' || c == '"' || c == '@') {
            return 0;
        }
    }
    return 1;
}

static int mail_plain(const char *text) {
    if (text == NULL) {
        return 1;
    }
    return strpbrk(text, "\r\n") == NULL;
}

static sim_status mail_ready(void) {
    static int ready;
    if (ready) {
        return SIM_OK;
    }
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != 0) {
        return SIM_ERR;
    }
    ready = 1;
    return SIM_OK;
}

static void mail_common(CURL *curl, const char *url) {
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "smtp,smtps,pop3,pop3s");
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
    curl_easy_setopt(curl, CURLOPT_PROXY, "");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 1000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 10000L);
    curl_easy_setopt(curl, CURLOPT_NETRC, CURL_NETRC_IGNORED);
}

static sim_status mail_load(const char *path, uint8_t **out, size_t *out_len) {
    FILE *fp;
    long sz;
    uint8_t *buf;
    if (path == NULL || path[0] == '\0') {
        *out = NULL;
        *out_len = 0;
        return SIM_OK;
    }
    fp = fopen(path, "rb");
    if (fp == NULL) {
        return SIM_ERR;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return SIM_ERR;
    }
    sz = ftell(fp);
    if (sz < 0 || (size_t)sz > (size_t)SIM_STAGE_MAX) {
        fclose(fp);
        return sz < 0 ? SIM_ERR : SIM_TRUNCATED;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return SIM_ERR;
    }
    buf = sim_alloc((size_t)sz + 1);
    if (buf == NULL) {
        fclose(fp);
        return SIM_ERR;
    }
    if (sz > 0 && fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
        sim_free(buf);
        fclose(fp);
        return SIM_ERR;
    }
    fclose(fp);
    *out = buf;
    *out_len = (size_t)sz;
    return SIM_OK;
}

static sim_status mail_send(const app_config *cfg, const char *to, const char *subject, const char *body,
                            const char *attach, uint8_t *out, size_t cap, size_t *out_len) {
    CURL *curl;
    struct curl_slist *rcpt = NULL;
    struct mail_sink sink;
    struct mail_src src;
    uint8_t *file = NULL;
    size_t file_len = 0;
    char *message = NULL;
    char url[320];
    const char *scheme;
    const char *file_name = "attachment";
    int port;
    int ssl;
    int wrote;
    size_t body_len;
    size_t need;
    sim_status loaded;
    CURLcode code;
    long status = 0;
    if (!mail_host_ok(cfg->mail_smtp) || cfg->mail_from[0] == '\0' || to == NULL || to[0] == '\0' || body == NULL) {
        return SIM_ERR;
    }
    if (!mail_plain(to) || !mail_plain(subject) || !mail_plain(cfg->mail_from) || !mail_plain(body)) {
        return SIM_DENIED;
    }
    body_len = strlen(body);
    if (body_len >= SIM_BODY_MAX) {
        return SIM_TRUNCATED;
    }
    loaded = mail_load(attach, &file, &file_len);
    if (loaded != SIM_OK) {
        return loaded;
    }
    if (attach != NULL && attach[0] != '\0') {
        const char *slash = strrchr(attach, '/');
        if (slash != NULL && slash[1] != '\0' && mail_plain(slash + 1) && strchr(slash + 1, '"') == NULL) {
            file_name = slash + 1;
        }
    }
    need = 768 + body_len + file_len;
    message = sim_alloc(need);
    if (message == NULL) {
        sim_free(file);
        return SIM_ERR;
    }
    if (file_len > 0) {
        wrote = snprintf(message, need,
                         "From: %s\r\nTo: %s\r\nSubject: %s\r\nMIME-Version: 1.0\r\n"
                         "Content-Type: multipart/mixed; boundary=\"sim7600\"\r\n\r\n"
                         "--sim7600\r\nContent-Type: text/plain\r\n\r\n%s\r\n"
                         "--sim7600\r\nContent-Type: application/octet-stream\r\n"
                         "Content-Disposition: attachment; filename=\"%s\"\r\n\r\n",
                         cfg->mail_from, to, subject == NULL ? "" : subject, body, file_name);
        if (wrote < 0 || (size_t)wrote >= need || (size_t)wrote + file_len + 16 >= need) {
            sim_free(message);
            sim_free(file);
            return SIM_TRUNCATED;
        }
        memcpy(message + wrote, file, file_len);
        memcpy(message + wrote + file_len, "\r\n--sim7600--\r\n", 15); // NOLINT(bugprone-not-null-terminated): the suffix is counted
        src.len = (size_t)wrote + file_len + 15;
    } else {
        wrote = snprintf(message, need, "From: %s\r\nTo: %s\r\nSubject: %s\r\n\r\n%s", cfg->mail_from, to,
                         subject == NULL ? "" : subject, body);
        if (wrote < 0 || (size_t)wrote >= need) {
            sim_free(message);
            sim_free(file);
            return SIM_TRUNCATED;
        }
        src.len = (size_t)wrote;
    }
    sim_free(file);
    src.data = message;
    src.pos = 0;
    port = cfg->mail_smtp_port > 0 ? cfg->mail_smtp_port : 587;
    ssl = cfg->mail_ssl;
    scheme = ssl == 1 ? "smtps" : "smtp";
    wrote = snprintf(url, sizeof url, "%s://%s:%d", scheme, cfg->mail_smtp, port);
    if (wrote < 0 || (size_t)wrote >= sizeof url) {
        sim_free(message);
        return SIM_TRUNCATED;
    }
    if (mail_ready() != SIM_OK) {
        sim_free(message);
        return SIM_ERR;
    }
    curl = curl_easy_init();
    rcpt = curl_slist_append(NULL, to);
    if (curl == NULL || rcpt == NULL) {
        curl_slist_free_all(rcpt);
        if (curl != NULL) {
            curl_easy_cleanup(curl);
        }
        sim_free(message);
        return SIM_ERR;
    }
    memset(&sink, 0, sizeof sink);
    sink.out = out;
    sink.cap = cap;
    mail_common(curl, url);
    curl_easy_setopt(curl, CURLOPT_USERNAME, cfg->mail_user);
    curl_easy_setopt(curl, CURLOPT_PASSWORD, cfg->mail_password);
    curl_easy_setopt(curl, CURLOPT_USE_SSL, ssl == 0 ? (long)CURLUSESSL_NONE : (long)CURLUSESSL_ALL);
    curl_easy_setopt(curl, CURLOPT_MAIL_FROM, cfg->mail_from);
    curl_easy_setopt(curl, CURLOPT_MAIL_RCPT, rcpt);
    curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(curl, CURLOPT_READFUNCTION, mail_read);
    curl_easy_setopt(curl, CURLOPT_READDATA, &src);
    curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE, (curl_off_t)src.len);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mail_capture);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    code = curl_easy_perform(curl);
    if (code == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }
    curl_slist_free_all(rcpt);
    curl_easy_cleanup(curl);
    sim_free(message);
    *out_len = sink.len;
    if (sink.overflow) {
        return SIM_TRUNCATED;
    }
    if (code != CURLE_OK || status >= 400) {
        return SIM_ERR;
    }
    return SIM_OK;
}

static sim_status mail_pop(const app_config *cfg, int op, int index, uint8_t *out, size_t cap, size_t *out_len) {
    CURL *curl;
    struct mail_sink sink;
    char url[320];
    const char *scheme;
    int port;
    int wrote;
    CURLcode code;
    long status = 0;
    if (!mail_host_ok(cfg->mail_pop)) {
        return SIM_ERR;
    }
    if ((op == MAIL_OP_READ || op == MAIL_OP_DELETE) && index <= 0) {
        return SIM_ERR;
    }
    port = cfg->mail_pop_port > 0 ? cfg->mail_pop_port : (cfg->mail_ssl == 1 ? 995 : 110);
    scheme = cfg->mail_ssl == 1 ? "pop3s" : "pop3";
    if (op == MAIL_OP_LIST) {
        wrote = snprintf(url, sizeof url, "%s://%s:%d/", scheme, cfg->mail_pop, port);
    } else {
        wrote = snprintf(url, sizeof url, "%s://%s:%d/%d", scheme, cfg->mail_pop, port, index);
    }
    if (wrote < 0 || (size_t)wrote >= sizeof url) {
        return SIM_TRUNCATED;
    }
    if (mail_ready() != SIM_OK) {
        return SIM_ERR;
    }
    curl = curl_easy_init();
    if (curl == NULL) {
        return SIM_ERR;
    }
    memset(&sink, 0, sizeof sink);
    sink.out = out;
    sink.cap = cap;
    mail_common(curl, url);
    curl_easy_setopt(curl, CURLOPT_USERNAME, cfg->mail_user);
    curl_easy_setopt(curl, CURLOPT_PASSWORD, cfg->mail_password);
    curl_easy_setopt(curl, CURLOPT_USE_SSL, cfg->mail_ssl == 0 ? (long)CURLUSESSL_NONE : (long)CURLUSESSL_ALL);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mail_capture);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    if (op == MAIL_OP_DELETE) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "DELE");
    }
    code = curl_easy_perform(curl);
    if (code == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }
    curl_easy_cleanup(curl);
    *out_len = sink.len;
    if (sink.overflow) {
        return SIM_TRUNCATED;
    }
    if (code != CURLE_OK || status >= 400) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status mail_deliver(const app_config *cfg, int op, const char *to, const char *subject, const char *body,
                        const char *attach, int index, uint8_t *out, size_t cap, size_t *out_len) {
    if (out_len == NULL || cfg == NULL) {
        return SIM_ERR;
    }
    *out_len = 0;
    if (op != MAIL_OP_SEND && out == NULL) {
        return SIM_ERR;
    }
    if (op == MAIL_OP_SEND) {
        return mail_send(cfg, to, subject, body, attach, out, cap, out_len);
    }
    if (op == MAIL_OP_LIST || op == MAIL_OP_READ || op == MAIL_OP_DELETE) {
        return mail_pop(cfg, op, index, out, cap, out_len);
    }
    return SIM_DENIED;
}
