#define _POSIX_C_SOURCE 200112L

#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"

#include <arpa/inet.h>
#include <curl/curl.h>
#include <stdio.h>
#include <string.h>

const char *data_modem_addr(void);

static int modem_ipv4(const char *ip) {
    struct in_addr addr;
    if (ip == NULL || inet_pton(AF_INET, ip, &addr) != 1) {
        return 0;
    }
    if (addr.s_addr == htonl(INADDR_ANY)) {
        return 0;
    }
    return 1;
}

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

struct ftp_sink {
    uint8_t *out;
    size_t cap;
    size_t len;
    int overflow;
};

static size_t ftp_capture(char *ptr, size_t size, size_t nmemb, void *userdata) {
    struct ftp_sink *sink = userdata;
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

static size_t ftp_discard(char *ptr, size_t size, size_t nmemb, void *userdata) {
    (void)ptr;
    (void)userdata;
    if (size != 0 && nmemb > (size_t)-1 / size) {
        return 0;
    }
    return size * nmemb;
}

static int ftp_host_ok(const char *host) {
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

static int ftp_path_ok(const char *path) {
    const char *p;
    if (path == NULL) {
        return 0;
    }
    for (p = path; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < ' ' || c == '"' || c == ' ') {
            return 0;
        }
    }
    return 1;
}

sim_status ftp_fetch(const app_config *cfg, int action, int active, const char *remote, const char *local, uint8_t *out,
                     size_t cap, size_t *out_len) {
    CURL *curl;
    FILE *upload = NULL;
    struct ftp_sink sink;
    char url[640];
    CURLcode code;
    long status = 0;
    int port;
    int wrote;
    if (out_len == NULL) {
        return SIM_ERR;
    }
    *out_len = 0;
    if (cfg == NULL || !ftp_host_ok(cfg->ftp_host)) {
        return SIM_ERR;
    }
    if (action < FTP_LIST || action > FTP_PUT) {
        return SIM_DENIED;
    }
    if (action != FTP_PUT && out == NULL) {
        return SIM_ERR;
    }
    if (action != FTP_LIST && (remote == NULL || remote[0] == '\0' || !ftp_path_ok(remote))) {
        return SIM_DENIED;
    }
    if (action == FTP_LIST && remote != NULL && remote[0] != '\0' && !ftp_path_ok(remote)) {
        return SIM_DENIED;
    }
    if (action == FTP_PUT && (local == NULL || local[0] == '\0')) {
        return SIM_ERR;
    }
    {
        static int ready;
        if (!ready) {
            if (curl_global_init(CURL_GLOBAL_DEFAULT) != 0) {
                return SIM_ERR;
            }
            ready = 1;
        }
    }
    port = cfg->ftp_port > 0 ? cfg->ftp_port : 21;
    if (remote == NULL || remote[0] == '\0') {
        wrote = snprintf(url, sizeof url, "ftp://%s:%d/", cfg->ftp_host, port);
    } else if (remote[0] == '/') {
        wrote = snprintf(url, sizeof url, "ftp://%s:%d%s", cfg->ftp_host, port, remote);
    } else {
        wrote = snprintf(url, sizeof url, "ftp://%s:%d/%s", cfg->ftp_host, port, remote);
    }
    if (wrote < 0 || (size_t)wrote >= sizeof url) {
        return SIM_TRUNCATED;
    }
    curl = curl_easy_init();
    if (curl == NULL) {
        return SIM_ERR;
    }
    memset(&sink, 0, sizeof sink);
    sink.out = out;
    sink.cap = cap;
    if (action == FTP_PUT) {
        upload = fopen(local, "rb");
        if (upload == NULL) {
            curl_easy_cleanup(curl);
            return SIM_ERR;
        }
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "ftp");
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
    curl_easy_setopt(curl, CURLOPT_PROXY, "");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 1000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 10000L);
    curl_easy_setopt(curl, CURLOPT_NETRC, CURL_NETRC_IGNORED);
    curl_easy_setopt(curl, CURLOPT_USERNAME, cfg->ftp_user);
    curl_easy_setopt(curl, CURLOPT_PASSWORD, cfg->ftp_password);
    if (active) {
        const char *addr = data_modem_addr();
        if (!modem_ipv4(addr)) {
            if (upload != NULL) {
                fclose(upload);
            }
            curl_easy_cleanup(curl);
            return SIM_ERR;
        }
        curl_easy_setopt(curl, CURLOPT_FTPPORT, addr);
    }
    if (action == FTP_PUT) {
        curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(curl, CURLOPT_READDATA, upload);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, ftp_discard);
    } else {
        if (action == FTP_LIST) {
            curl_easy_setopt(curl, CURLOPT_DIRLISTONLY, 1L);
        }
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, ftp_capture);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    }
    code = curl_easy_perform(curl);
    if (code == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }
    if (upload != NULL) {
        fclose(upload);
    }
    curl_easy_cleanup(curl);
    *out_len = sink.len;
    if (sink.overflow) {
        return SIM_TRUNCATED;
    }
    if (code != CURLE_OK || status >= 400) {
        return SIM_ERR;
    }
    if (action == FTP_GET && local != NULL && local[0] != '\0') {
        FILE *saved = fopen(local, "wb");
        if (saved == NULL) {
            return SIM_ERR;
        }
        if (sink.len > 0 && fwrite(out, 1, sink.len, saved) != sink.len) {
            fclose(saved);
            return SIM_ERR;
        }
        fclose(saved);
    }
    return SIM_OK;
}
