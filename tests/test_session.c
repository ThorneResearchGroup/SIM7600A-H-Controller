#define _XOPEN_SOURCE 700

#include <cmocka.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/pdu.h"
#include "sim7600/session.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

typedef struct {
    int64_t now;
    char rx[16384];
    size_t rx_len;
    char acc[512];
    size_t acc_len;
    int reads;
    char saved_port[64];
    char sent[32768];
    size_t sent_len;
    char inject[800];
    char pdu[400];
    int bin_left;
    int plan;
    int cip_mode;
    int net_mode;
    int stat_mode;
    int fsmem_mode;
    int http_mode;
    int http_fail;
    int gen_body;
    int gen_ok;
    int cpms_sm;
    int cipmux_range;
    int fd_next;
    int gnss_fd;
    int gnss_fd_set;
    int pcm_fd;
    int pcm_fd_set;
    int read_gnss;
    int read_pcm;
    int gnss_starts;
    int gnss_stops;
    int pcm_starts;
    int pcm_stops;
    int pcm_to_dev;
    int pcm_to_modem;
    int pcm_from_dev;
    int pcm_reg_error;
    int pcm_frm_error;
    int pcm_short;
    int pcm_zero_left;
    uint8_t pcm_acc[320];
    int pcm_acc_n;
    int ccfc_error;
    int radio_error;
    int pcm_last_n;
    uint8_t pcm_last[320];
    int pcm_mic_set;
    int pcm_mic_sample;
    uint8_t pcm_played[320];
    int pcm_played_n;
    char clcc[180];
    char scan_usb[64];
    int canon_fail;
    int seq;
    int spawn_n;
    int spawn_seq;
    int open_ok;
    int open_seq;
    int open_fail;
    char spawn_arg[4][SIM_PATH_MAX];
    char cimi[24];
    char cops_line[80];
    char csvm_line[80];
    int at_wrote;
    int at_answer_n;
    int at_silent;
    int reset_n;
    int opens;
    int opens_at_ok;
    char first_ok[16];
    char spawn_line[6][SIM_PATH_MAX];
    int spawn_lines;
} fake_io;

static int64_t fake_now(void *ctx) {
    return ((fake_io *)ctx)->now;
}

static void fake_iso(void *ctx, char *buf, size_t n) {
    (void)ctx;
    sim_copy(buf, n, "2026-01-01T00:00:00Z");
}

static void queue_text(fake_io *fake, const char *text) {
    size_t n = strlen(text);
    if (fake->rx_len + n >= sizeof fake->rx) {
        return;
    }
    memcpy(fake->rx + fake->rx_len, text, n);
    fake->rx_len += n;
}

static void queue_bytes(fake_io *fake, const void *data, size_t n) {
    if (fake->rx_len + n >= sizeof fake->rx) {
        return;
    }
    memcpy(fake->rx + fake->rx_len, data, n);
    fake->rx_len += n;
}

static const uint8_t mms_retrieve_body[] = {
    0x8C, 0x84, 0x98, '1',  0x00, 0x8D, 0x90, 0x96, 'h',  'e',  'l',  'l',  'o',  0x00, 0x84, 0xA3, 0x02, 0x01, 0x05, 0x83,
    'h',  'e',  'l',  'l',  'o',  0x01, 0x2B, 0x9D, 0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0x80, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x21, 0xF9, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x01, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3B};

static int plan_reply(fake_io *fake, const char *cmd) {
    if (!fake->plan) {
        return 0;
    }
    if (strcmp(cmd, "AT+CIPOPEN=?") == 0) {
        if (fake->cip_mode == 1) {
            queue_text(fake, "\r\n+CIPOPEN: (0-4),(\"TCP\",\"UDP\")\r\n\r\nOK\r\n");
            return 1;
        }
        if (fake->cip_mode == 2) {
            queue_text(fake, "\r\nERROR\r\n");
            return 1;
        }
    }
    if (strcmp(cmd, "AT+CIPMUX?") == 0 && fake->cipmux_range) {
        queue_text(fake, "\r\n+CIPMUX: (0-7)\r\n\r\nOK\r\n");
        return 1;
    }
    if (strcmp(cmd, "AT+NETOPEN=?") == 0 && fake->net_mode != 0) {
        queue_text(fake, "\r\nERROR\r\n");
        return 1;
    }
    if (strcmp(cmd, "AT+CGACT=?") == 0 && fake->net_mode == 2) {
        queue_text(fake, "\r\nERROR\r\n");
        return 1;
    }
    if (strcmp(cmd, "AT$QCRMCALL?") == 0 && fake->stat_mode == 1) {
        queue_text(fake, "\r\n$QCRMCALL: 1\r\n\r\nOK\r\n");
        return 1;
    }
    if (strcmp(cmd, "AT+NETOPEN?") == 0 && fake->stat_mode == 2) {
        queue_text(fake, "\r\n+NETOPEN: 1\r\n\r\nOK\r\n");
        return 1;
    }
    if (strcmp(cmd, "AT+CGACT?") == 0 && fake->stat_mode == 3) {
        queue_text(fake, "\r\n+CGACT: 1,1\r\n\r\nOK\r\n");
        return 1;
    }
    if (strcmp(cmd, "AT+FSMEM") == 0) {
        if (fake->fsmem_mode == 1) {
            queue_text(fake, "\r\n+FSMEM: C:(100, 98)\r\n\r\nOK\r\n");
        } else if (fake->fsmem_mode == 2) {
            queue_text(fake, "\r\n+FSMEM: C:(8000000, 100)\r\n\r\nOK\r\n");
        } else if (fake->fsmem_mode == 3) {
            queue_text(fake, "\r\n+FSMEM: D:(10, 1)\r\n\r\nOK\r\n");
        } else {
            queue_text(fake, "\r\nOK\r\n");
        }
        return 1;
    }
    if (strcmp(cmd, "AT+HTTPREAD") == 0 && fake->http_mode != 0) {
        if (fake->http_mode == 1) {
            queue_text(fake, "\r\n+HTTPREAD: 10\r\nhello\r\nworld\r\n\r\nOK\r\n");
        } else if (fake->http_mode == 4) {
            queue_bytes(fake, "\r\n+HTTPREAD: 71\r\n", strlen("\r\n+HTTPREAD: 71\r\n"));
            queue_bytes(fake, mms_retrieve_body, sizeof mms_retrieve_body);
            queue_text(fake, "\r\nOK\r\n");
        } else if (fake->http_mode == 5) {
            static const uint8_t mms_send_ok[] = {0x8C, 0x81, 0x98, 0x31, 0x00, 0x8D, 0x90, 0x92, 0x80};
            queue_bytes(fake, "\r\n+HTTPREAD: 9\r\n", strlen("\r\n+HTTPREAD: 9\r\n"));
            queue_bytes(fake, mms_send_ok, sizeof mms_send_ok);
            queue_text(fake, "\r\nOK\r\n");
        } else if (fake->http_mode == 2) {
            queue_text(fake, "\r\n+HTTPREAD: 1048800\r\n");
            fake->gen_body = 1048800;
            fake->gen_ok = 1;
        } else {
            sim_alloc_fail_from(0);
            queue_text(fake, "\r\n+HTTPREAD: 4\r\nbody\r\n\r\nOK\r\n");
        }
        return 1;
    }
    if (strncmp(cmd, "AT+CPMS=", 8) == 0) {
        fake->cpms_sm = strstr(cmd, "\"SM\"") != NULL;
        return 0;
    }
    if (strcmp(cmd, "AT+CMGL=4") == 0 && fake->pdu[0] != '\0') {
        if (fake->cpms_sm) {
            queue_text(fake, "\r\n+CMGL: 9,1,,20\r\n\r\nOK\r\n");
        } else {
            queue_text(fake, "\r\n+CMGL: 4,1,,20\r\n\r\nOK\r\n");
        }
        return 1;
    }
    if (strncmp(cmd, "AT+CMGR=", 8) == 0 && fake->pdu[0] != '\0') {
        char buf[700];
        snprintf(buf, sizeof buf, "\r\n+CMGR: 0,,%d\r\n%s\r\n\r\nOK\r\n", (int)(strlen(fake->pdu) / 2), fake->pdu);
        queue_text(fake, buf);
        return 1;
    }
    return 0;
}

static int prompt_command(fake_io *fake, const char *cmd) {
    int n = -1;
    if (strncmp(cmd, "AT+CFTRANRX=", 12) == 0) {
        const char *p = strrchr(cmd, ',');
        if (p != NULL) {
            n = atoi(p + 1);
        }
    } else if (strncmp(cmd, "AT+SMTPBODY=", 12) == 0) {
        n = atoi(cmd + 12);
    } else if (strncmp(cmd, "AT+CIPSEND=", 11) == 0) {
        const char *p = strrchr(cmd, ',');
        if (p != NULL) {
            n = atoi(p + 1);
        }
    } else if (strncmp(cmd, "AT+HTTPDATA=", 12) == 0) {
        n = atoi(cmd + 12);
    }
    if (n < 0) {
        return 0;
    }
    fake->bin_left = n;
    queue_text(fake, "\r\n> ");
    return 1;
}

static void reply_for(fake_io *fake, const char *cmd) {
    if (fake->http_fail && strncmp(cmd, "AT+HTTPACTION=", 14) == 0) {
        queue_text(fake, "\r\nERROR\r\n");
        return;
    }
    if (plan_reply(fake, cmd) || prompt_command(fake, cmd)) {
        return;
    }
    if (strcmp(cmd, "AT+CPIN?") == 0) {
        queue_text(fake, "\r\n+CPIN: READY\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CNUM") == 0) {
        queue_text(fake, "\r\n+CNUM: \"\",\"+15551212\",145\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CSQ") == 0) {
        queue_text(fake, "\r\n+CSQ: 18,0\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CIMI") == 0) {
        char buf[80];
        const char *imsi = fake->cimi[0] != '\0' ? fake->cimi : "001010123456789";
        snprintf(buf, sizeof buf, "\r\n%s\r\n\r\nOK\r\n", imsi);
        queue_text(fake, buf);
    } else if (strcmp(cmd, "AT+CSVM?") == 0) {
        if (fake->csvm_line[0] != '\0') {
            char buf[120];
            snprintf(buf, sizeof buf, "\r\n%s\r\n\r\nOK\r\n", fake->csvm_line);
            queue_text(fake, buf);
        } else {
            queue_text(fake, "\r\nOK\r\n");
        }
    } else if (strncmp(cmd, "AT+COPS", 7) == 0) {
        if (fake->cops_line[0] != '\0') {
            char buf[120];
            snprintf(buf, sizeof buf, "\r\n%s\r\n\r\nOK\r\n", fake->cops_line);
            queue_text(fake, buf);
        } else {
            queue_text(fake, "\r\n+COPS: 0,0,\"TestNet\",7\r\n\r\nOK\r\n");
        }
    } else if (strncmp(cmd, "AT+CEREG", 8) == 0) {
        queue_text(fake, "\r\n+CEREG: 0,1\r\n\r\nOK\r\n");
    } else if (strncmp(cmd, "AT+CREG", 7) == 0) {
        queue_text(fake, "\r\n+CREG: 0,1\r\n\r\nOK\r\n");
    } else if (strncmp(cmd, "AT+CMGS=", 8) == 0) {
        queue_text(fake, "\r\n> ");
    } else if (strcmp(cmd, "AT+CEER") == 0) {
        queue_text(fake, "\r\n+CEER: \"Normal call clearing\"\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CLCC") == 0) {
        if (fake->clcc[0] != '\0') {
            queue_text(fake, fake->clcc);
            fake->clcc[0] = '\0';
        }
        queue_text(fake, "\r\nOK\r\n");
    } else if (fake->pcm_frm_error && strcmp(cmd, "AT+CPCMFRM=0") == 0) {
        queue_text(fake, "\r\nERROR\r\n");
    } else if (fake->pcm_reg_error && strncmp(cmd, "AT+CPCMREG=", 11) == 0) {
        queue_text(fake, "\r\nERROR\r\n");
    } else if (fake->ccfc_error && strncmp(cmd, "AT+CCFC=", 8) == 0) {
        queue_text(fake, "\r\nERROR\r\n");
    } else if (fake->radio_error && strncmp(cmd, "AT+CFUN=", 8) == 0) {
        queue_text(fake, "\r\nERROR\r\n");
    } else if (strcmp(cmd, "AT+CFUN?") == 0) {
        queue_text(fake, "\r\n+CFUN: 1\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CNMP?") == 0) {
        queue_text(fake, "\r\n+CNMP: 38\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CPSI?") == 0) {
        queue_text(fake, "\r\n+CPSI: LTE,Online,310-260\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CGSN") == 0) {
        queue_text(fake, "\r\n356789012345678\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CICCID") == 0) {
        queue_text(fake, "\r\n+CICCID: 89014103211118510720\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CCLK?") == 0) {
        queue_text(fake, "\r\n+CCLK: \"24/12/05,12:00:00-20\"\r\n\r\nOK\r\n");
    } else {
        if (fake->inject[0] != '\0') {
            int carrier = strstr(fake->inject, "NO CARRIER") != NULL;
            queue_text(fake, fake->inject);
            fake->inject[0] = '\0';
            if (carrier) {
                return;
            }
        }
        queue_text(fake, "\r\nOK\r\n");
    }
}

static int fake_open(void *ctx, const char *path, int baud, int *fd) {
    fake_io *fake = ctx;
    (void)baud;
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    sim_copy(fake->saved_port, sizeof fake->saved_port, path);
    if (fake->fd_next < 3) {
        fake->fd_next = 3;
    }
    *fd = fake->fd_next++;
    if (strstr(path, "ttyUSB3") != NULL) {
        fake->gnss_fd = *fd;
        fake->gnss_fd_set = 1;
    }
    if (strstr(path, "ttyUSB4") != NULL) {
        fake->pcm_fd = *fd;
        fake->pcm_fd_set = 1;
    }
    return 0;
}

static void fake_close(void *ctx, int fd) {
    (void)ctx;
    (void)fd;
}

static int fake_write(void *ctx, int fd, const void *data, size_t n) {
    fake_io *fake = ctx;
    const char *bytes = data;
    size_t i;
    if (fake->pcm_fd_set && fd == fake->pcm_fd) {
        size_t take = n;
        if (fake->pcm_zero_left > 0) {
            fake->pcm_zero_left--;
            return 0;
        }
        if (fake->pcm_short > 0 && take > (size_t)fake->pcm_short) {
            take = (size_t)fake->pcm_short;
        }
        if (fake->pcm_acc_n < 320) {
            int room = 320 - fake->pcm_acc_n;
            int copy = (int)take < room ? (int)take : room;
            if (copy > 0) {
                memcpy(fake->pcm_acc + fake->pcm_acc_n, data, (size_t)copy);
                fake->pcm_acc_n += copy;
            }
        }
        fake->pcm_to_modem += (int)take;
        if (fake->pcm_acc_n == 320) {
            memcpy(fake->pcm_last, fake->pcm_acc, 320);
            fake->pcm_last_n = 320;
            fake->pcm_acc_n = 0;
        }
        return (int)take;
    }
    (void)fd;
    if (fake->bin_left > 0) {
        if ((size_t)fake->bin_left <= n) {
            fake->bin_left = 0;
        } else {
            fake->bin_left -= (int)n;
        }
        if (fake->bin_left == 0) {
            queue_text(fake, "\r\nOK\r\n");
        }
        return (int)n;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)bytes[i];
        if (c == '\r') {
            fake->acc[fake->acc_len] = '\0';
            if (fake->sent_len + fake->acc_len + 2 < sizeof fake->sent) {
                memcpy(fake->sent + fake->sent_len, fake->acc, fake->acc_len);
                fake->sent_len += fake->acc_len;
                fake->sent[fake->sent_len++] = '\n';
                fake->sent[fake->sent_len] = '\0';
            }
            reply_for(fake, fake->acc);
            fake->acc_len = 0;
        } else if (c == 0x1a) {
            fake->acc_len = 0;
            queue_text(fake, "\r\n+CMGS: 7\r\n\r\nOK\r\n");
        } else if (fake->acc_len + 1 < sizeof fake->acc) {
            fake->acc[fake->acc_len++] = (char)c;
        }
    }
    return (int)n;
}

static int fake_read(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    fake_io *fake = ctx;
    size_t take;
    (void)timeout_ms;
    if (fake->gnss_fd_set && fd == fake->gnss_fd) {
        fake->read_gnss++;
    }
    if (fake->pcm_fd_set && fd == fake->pcm_fd) {
        fake->read_pcm++;
    }
    if (fake->rx_len == 0 && (fake->gen_body > 0 || fake->gen_ok)) {
        char chunk[256];
        size_t o = 0;
        while (fake->gen_body > 0 && o + 202 <= n && o + 202 <= sizeof chunk) {
            int width = fake->gen_body > 200 ? 200 : fake->gen_body;
            int c;
            for (c = 0; c < width; c++) {
                chunk[o++] = 'B';
            }
            chunk[o++] = '\r';
            chunk[o++] = '\n';
            fake->gen_body -= width;
        }
        if (fake->gen_body == 0 && fake->gen_ok && o + 6 <= n) {
            memcpy(chunk + o, "\r\nOK\r\n", 6);
            o += 6;
            fake->gen_ok = 0;
        }
        if (o == 0) {
            return 0;
        }
        memcpy(data, chunk, o);
        fake->reads++;
        return (int)o;
    }
    if (fake->rx_len == 0) {
        return 0;
    }
    take = fake->rx_len < n ? fake->rx_len : n;
    memcpy(data, fake->rx, take);
    memmove(fake->rx, fake->rx + take, fake->rx_len - take);
    fake->rx_len -= take;
    fake->reads++;
    return (int)take;
}

static int fake_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    (void)ctx;
    (void)argv;
    *pid = 42;
    *out_fd = 7;
    return 0;
}

static int fake_read_fd(void *ctx, int fd, char *buf, size_t n) {
    const char *msg = "successfully inhibited\n";
    size_t len = strlen(msg);
    (void)ctx;
    (void)fd;
    if (len > n) {
        len = n;
    }
    memcpy(buf, msg, len);
    return (int)len;
}

static int fake_signal(void *ctx, int pid, int sig) {
    (void)ctx;
    (void)pid;
    (void)sig;
    return 0;
}

static int fake_wait(void *ctx, int pid, int timeout_ms, int *status) {
    (void)ctx;
    (void)pid;
    (void)timeout_ms;
    if (status != NULL) {
        *status = 0;
    }
    return 0;
}

static void test_session_sms(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    store *db;
    sim_request req;
    session_event ev;
    store_message messages[4];
    char dir[] = "/tmp/sim7600-sess-XXXXXX";
    char db_path[256];
    int ready = 0;
    int i;
    int spins;
    char last[160];
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    memset(&io, 0, sizeof io);
    io.ctx = &fake;
    io.mono_ms = fake_now;
    io.iso_utc = fake_iso;
    io.serial_open = fake_open;
    io.serial_close = fake_close;
    io.serial_write = fake_write;
    io.serial_read = fake_read;
    io.spawn = fake_spawn;
    io.read_fd = fake_read_fd;
    io.signal_pid = fake_signal;
    io.wait_pid = fake_wait;
    assert_non_null(mkdtemp(dir));
    snprintf(db_path, sizeof db_path, "%s/messenger.sqlite3", dir);
    db = store_open(db_path);
    assert_non_null(db);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    modem = session_new(&io, &cfg, db);
    assert_non_null(modem);
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    last[0] = '\0';
    for (spins = 0; spins < 400 && !ready; spins++) {
        int rc = session_poll(modem, &ev);
        if (rc == 1 && ev.kind == EV_READY) {
            ready = 1;
        } else if (rc == 1 && (ev.kind == EV_DISCONNECTED || ev.kind == EV_ERROR)) {
            sim_copy(last, sizeof last, ev.text);
        }
    }
    assert_string_equal(last, "");
    assert_int_equal(ready, 1);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_SMS;
    sim_copy(req.text, sizeof req.text, "hello");
    sim_copy(req.extra, sizeof req.extra, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (spins = 0; spins < 200; spins++) {
        session_poll(modem, &ev);
        i = session_messages(modem, "+15551212", messages, 4);
        if (i == 1 && strcmp(messages[0].status, "sent") == 0) {
            break;
        }
    }
    assert_int_equal(session_messages(modem, "+15551212", messages, 4), 1);
    assert_string_equal(messages[0].status, "sent");
    assert_string_equal(messages[0].body, "hello");
    assert_string_equal(messages[0].refs, "7");
    memset(&req, 0, sizeof req);
    req.kind = REQ_QUIT;
    session_request(modem, &req);
    for (spins = 0; spins < 50; spins++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_QUIT) {
            break;
        }
    }
    assert_int_equal(ev.kind, EV_QUIT);
    session_free(modem);
    store_close(db);
}

static int fake_file_size(void *ctx, const char *path, int64_t *out) {
    struct stat st;
    (void)ctx;
    if (path == NULL || out == NULL || stat(path, &st) != 0) {
        return -1;
    }
    *out = (int64_t)st.st_size;
    return 0;
}

static int fake_read_file(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    FILE *file;
    size_t got;
    (void)ctx;
    if (path == NULL || buf == NULL || out == NULL || n < 2) {
        return -1;
    }
    file = fopen(path, "rb");
    if (file == NULL) {
        return -1;
    }
    got = fread(buf, 1, n - 1, file);
    fclose(file);
    buf[got] = '\0';
    *out = got;
    return 0;
}

static void arm_platform(platform *io, fake_io *fake) {
    memset(io, 0, sizeof *io);
    io->ctx = fake;
    io->mono_ms = fake_now;
    io->iso_utc = fake_iso;
    io->serial_open = fake_open;
    io->serial_close = fake_close;
    io->serial_write = fake_write;
    io->serial_read = fake_read;
    io->spawn = fake_spawn;
    io->read_fd = fake_read_fd;
    io->signal_pid = fake_signal;
    io->wait_pid = fake_wait;
    io->file_size = fake_file_size;
    io->read_file = fake_read_file;
}

static int list_has(const cmd_list *list, const char *text) {
    int i;
    for (i = 0; i < list->n; i++) {
        if (strstr(list->cmd[i], text) != NULL) {
            return 1;
        }
    }
    return 0;
}

static void clear_sent(fake_io *fake) {
    fake->sent_len = 0;
    fake->sent[0] = '\0';
}

static int pump_some(session *modem, int spins, session_event *hit, int kind, const char *text) {
    int i;
    for (i = 0; i < spins; i++) {
        session_event ev;
        if (session_poll(modem, &ev) != 1) {
            continue;
        }
        if (hit != NULL && ev.kind == kind && (text == NULL || strcmp(ev.text, text) == 0)) {
            *hit = ev;
            return 1;
        }
    }
    return 0;
}

static void expect_now(session *modem, const sim_request *req, const char *text) {
    session_event ev;
    assert_int_equal(session_request(modem, req), SIM_OK);
    assert_int_equal(pump_some(modem, 30, &ev, EV_ERROR, text), 1);
    assert_string_equal(ev.text, text);
}

static int fake_start_gnss(void *ctx, session *sess, int fd) {
    fake_io *fake = ctx;
    (void)sess;
    fake->gnss_starts++;
    fake->gnss_fd = fd;
    fake->gnss_fd_set = 1;
    return 0;
}

static void fake_stop_gnss(void *ctx) {
    fake_io *fake = ctx;
    fake->gnss_stops++;
}

static int fake_start_pcm(void *ctx, session *sess, int fd) {
    fake_io *fake = ctx;
    (void)sess;
    fake->pcm_starts++;
    fake->pcm_fd = fd;
    fake->pcm_fd_set = 1;
    return 0;
}

static void fake_stop_pcm(void *ctx) {
    fake_io *fake = ctx;
    fake->pcm_stops++;
}

static int fake_pcm_open(void *ctx, const char *playback, const char *capture) {
    (void)ctx;
    (void)playback;
    (void)capture;
    return 0;
}

static void fill_le_frame(uint8_t *data, size_t n, int sample) {
    size_t i;
    uint16_t bits = (uint16_t)(int16_t)sample;
    for (i = 0; i + 1 < n; i += 2) {
        data[i] = (uint8_t)(bits & 0xffu);
        data[i + 1] = (uint8_t)(bits >> 8);
    }
}

static int le_sample_at(const uint8_t *data) {
    return (int16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

static int fake_pcm_write(void *ctx, const void *data, size_t n) {
    fake_io *fake = ctx;
    size_t copy = n;
    if (copy > sizeof fake->pcm_played) {
        copy = sizeof fake->pcm_played;
    }
    if (data != NULL && copy > 0) {
        memcpy(fake->pcm_played, data, copy);
        fake->pcm_played_n = (int)copy;
    }
    fake->pcm_to_dev += (int)n;
    return (int)n;
}

static int fake_pcm_read_dev(void *ctx, void *data, size_t n) {
    fake_io *fake = ctx;
    if (data == NULL || n != 320) {
        return -1;
    }
    if (fake->pcm_mic_set) {
        fill_le_frame(data, n, fake->pcm_mic_sample);
    } else {
        memset(data, 0x11, 320);
    }
    fake->pcm_from_dev += 320;
    return 320;
}

static void fake_pcm_close(void *ctx) {
    (void)ctx;
}

static session *boot_modem(fake_io *fake, platform *io, app_config *cfg, store *db, int *saw_data) {
    session *modem;
    sim_request req;
    session_event ev;
    int ready = 0;
    int spins;
    char err[160];
    (void)fake;
    modem = session_new(io, cfg, db);
    assert_non_null(modem);
    err[0] = '\0';
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (spins = 0; spins < 500 && !ready; spins++) {
        if (session_poll(modem, &ev) != 1) {
            continue;
        }
        if (ev.kind == EV_DATA && saw_data != NULL) {
            *saw_data = 1;
        }
        if (ev.kind == EV_READY) {
            ready = 1;
        }
        if (ev.kind == EV_ERROR || ev.kind == EV_DISCONNECTED) {
            sim_copy(err, sizeof err, ev.text);
        }
    }
    assert_string_equal(err, "");
    assert_int_equal(ready, 1);
    return modem;
}

static void session_plan_gaps(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    store *db;
    sim_request req;
    session_event ev;
    session_info info;
    store_message messages[8];
    store_call calls[8];
    cmd_list list;
    char dir[] = "/tmp/sim7600-gaps-XXXXXX";
    char db_path[256];
    char small_path[256];
    char big_path[256];
    char number[SIM_NUM_MAX];
    char hex[10][400];
    pdu_message decoded;
    const char *payload;
    size_t payload_n = 0;
    int count = 0;
    int saw_data = 0;
    int notifies = 0;
    int i;
    int64_t id = 0;
    char *fsmem;
    char *tran;
    (void)state;
    sim_alloc_reset();
    assert_int_equal(at_number("12", number, sizeof number), SIM_DENIED);
    assert_int_equal(dial_command("12", number, sizeof number), SIM_DENIED);
    assert_int_equal(pdu_build_submits("12", "hello", 0, hex, &count), SIM_DENIED);
    assert_int_equal(call_result("NO CARRIER", number, sizeof number), 1);
    assert_string_equal(number, "ended");

    config_init(&cfg);
    sim_copy(cfg.apn, sizeof cfg.apn, "internet");
    assert_int_equal(data_up_plan(&cfg, 0, &list), SIM_OK);
    assert_non_null(strstr(list.cmd[list.n - 1], "QCRMCALL=1,1"));
    assert_int_equal(data_up_plan(&cfg, 1, &list), SIM_OK);
    assert_string_equal(list.cmd[list.n - 1], "AT+CGPADDR=1");
    assert_int_equal(list_has(&list, "AT+NETOPEN"), 1);
    assert_int_equal(data_up_plan(&cfg, 2, &list), SIM_OK);
    assert_string_equal(list.cmd[list.n - 1], "AT+CGPADDR=1");
    assert_int_equal(list_has(&list, "AT+CGACT=1,1"), 1);
    assert_int_equal(data_down_plan(1, &list), SIM_OK);
    assert_string_equal(list.cmd[0], "AT+NETCLOSE");
    assert_int_equal(data_down_plan(2, &list), SIM_OK);
    assert_string_equal(list.cmd[0], "AT+CGACT=0,1");

    sim_copy(cfg.mail_smtp, sizeof cfg.mail_smtp, "smtp.example.com");
    cfg.mail_smtp_port = 465;
    sim_copy(cfg.mail_from, sizeof cfg.mail_from, "me@example.com");
    cfg.mail_ssl = 0;
    assert_int_equal(mail_send_plan(&cfg, "a@b.c", "Hi", "body", NULL, &list), SIM_OK);
    assert_int_equal(list_has(&list, "AT+EMAILSSL=0"), 1);
    cfg.mail_ssl = 1;
    assert_int_equal(mail_send_plan(&cfg, "a@b.c", "Hi", "body", NULL, &list), SIM_OK);
    assert_int_equal(list_has(&list, "AT+EMAILSSL=1"), 1);
    cfg.mail_ssl = 2;
    assert_int_equal(mail_send_plan(&cfg, "a@b.c", "Hi", "body", NULL, &list), SIM_OK);
    assert_int_equal(list_has(&list, "AT+EMAILSSL=2"), 1);

    assert_non_null(mkdtemp(dir));
    snprintf(db_path, sizeof db_path, "%s/messenger.sqlite3", dir);
    snprintf(small_path, sizeof small_path, "%s/note.txt", dir);
    snprintf(big_path, sizeof big_path, "%s/big.bin", dir);
    db = store_open(db_path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "12", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", &id), SIM_OK);
    assert_int_equal(pdu_build_submits("+15551212", "hello", 0, hex, &count), SIM_OK);
    assert_int_equal(pdu_decode(hex[0], &decoded), SIM_OK);
    assert_string_equal(decoded.number, "+15551212");

    {
        FILE *out = fopen(small_path, "wb");
        int big;
        assert_non_null(out);
        assert_int_equal(fwrite("abc", 1, 3, out), 3);
        fclose(out);
        big = open(big_path, O_CREAT | O_TRUNC | O_WRONLY, 0600);
        assert_true(big >= 0);
        assert_int_equal(ftruncate(big, 5242881), 0);
        close(big);
    }

    memset(&fake, 0, sizeof fake);
    sim_copy(fake.pdu, sizeof fake.pdu, hex[0]);
    fake.plan = 1;
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.apn, sizeof cfg.apn, "internet");
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    session_info_copy(modem, &info);
    assert_int_equal(info.caps.links, 10);
    assert_int_equal(info.data_internal, 0);

    memset(&req, 0, sizeof req);
    req.kind = REQ_HTTP;
    sim_copy(req.name, sizeof req.name, "GET");
    sim_copy(req.extra, sizeof req.extra, "https://example.com");
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_HTTP_CONSOLE;
    sim_copy(req.text, sizeof req.text, "AT+HTTPINIT");
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_FTP;
    req.n1 = FTP_LIST;
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_MAIL_SEND;
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_OPEN;
    req.n2 = 80;
    sim_copy(req.extra, sizeof req.extra, "example.com");
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_LISTEN;
    req.n2 = 80;
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_SEND;
    sim_copy(req.text, sizeof req.text, "hi");
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_CLOSE;
    expect_now(modem, &req, "Start the modem data stack first");

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 80; i++) {
        if (session_poll(modem, &ev) == 1 && strcmp(ev.text, "Disconnect the modem data stack first") == 0) {
            assert_true(0);
        }
        session_info_copy(modem, &info);
        if (info.data_internal) {
            break;
        }
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.data_up, 1);
    assert_int_equal(info.data_internal, 1);
    assert_non_null(strstr(fake.sent, "AT+NETOPEN\n"));
    assert_non_null(strstr(fake.sent, "AT+CGPADDR=1\n"));

    clear_sent(&fake);
    fake.http_mode = 0;
    memset(&req, 0, sizeof req);
    req.kind = REQ_HTTP;
    sim_copy(req.name, sizeof req.name, "GET");
    sim_copy(req.extra, sizeof req.extra, "https://example.com");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 80, &ev, EV_HTTP, NULL), 1);
    assert_non_null(strstr(fake.sent, "AT+HTTPINIT\n"));

    fake.http_mode = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 80, &ev, EV_ERROR, "HTTP response could not be stored"), 1);
    assert_string_equal(ev.text, "HTTP response could not be stored");
    sim_alloc_reset();
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
    }

    fake.http_mode = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 80, &ev, EV_HTTP, NULL), 1);
    payload = session_payload(modem, &payload_n);
    assert_non_null(payload);
    assert_int_equal(payload_n, 10);
    assert_memory_equal(payload, "helloworld", 10);

    fake.http_mode = 2;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 20000, &ev, EV_HTTP, NULL), 1);
    assert_non_null(strstr(ev.text, "Choose a file"));
    payload = session_payload(modem, &payload_n);
    assert_non_null(payload);
    assert_true(payload_n > (size_t)SIM_HTTP_SHOW);
    assert_int_equal(payload[0], 'B');
    assert_null(memchr(payload, '\n', payload_n));
    fake.http_mode = 0;

    sim_copy(cfg.ftp_host, sizeof cfg.ftp_host, "ftp.example.com");
    cfg.ftp_port = 21;
    sim_copy(cfg.mail_smtp, sizeof cfg.mail_smtp, "smtp.example.com");
    cfg.mail_smtp_port = 465;
    sim_copy(cfg.mail_from, sizeof cfg.mail_from, "me@example.com");
    cfg.mail_ssl = 2;
    session_set_config(modem, &cfg);

    clear_sent(&fake);
    fake.fsmem_mode = 0;
    memset(&req, 0, sizeof req);
    req.kind = REQ_FTP;
    req.n1 = FTP_PUT;
    sim_copy(req.path, sizeof req.path, small_path);
    sim_copy(req.extra, sizeof req.extra, "note.txt");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 80, &ev, EV_FTP, NULL), 1);
    fsmem = strstr(fake.sent, "AT+FSMEM\n");
    tran = strstr(fake.sent, "AT+CFTRANRX=");
    assert_non_null(fsmem);
    assert_non_null(tran);
    assert_true(fsmem < tran);

    clear_sent(&fake);
    fake.fsmem_mode = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 40, &ev, EV_ERROR, "File is larger than the modem free space"), 1);
    assert_string_equal(ev.text, "File is larger than the modem free space");
    assert_null(strstr(fake.sent, "AT+CFTRANRX="));

    clear_sent(&fake);
    fake.fsmem_mode = 2;
    sim_copy(req.path, sizeof req.path, big_path);
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 40, &ev, EV_ERROR, "File is larger than the modem free space"), 1);
    assert_null(strstr(fake.sent, "AT+CFTRANRX="));

    clear_sent(&fake);
    fake.fsmem_mode = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 40, &ev, EV_ERROR, "File is larger than the 5 MiB staging cap"), 1);
    assert_string_equal(ev.text, "File is larger than the 5 MiB staging cap");

    clear_sent(&fake);
    fake.fsmem_mode = 2;
    memset(&req, 0, sizeof req);
    req.kind = REQ_MAIL_SEND;
    sim_copy(req.extra, sizeof req.extra, "a@b.c");
    sim_copy(req.name, sizeof req.name, "Hi");
    sim_copy(req.text, sizeof req.text, "hi");
    sim_copy(req.path, sizeof req.path, small_path);
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 120, &ev, EV_MAIL, NULL), 1);
    assert_non_null(strstr(fake.sent, "AT+EMAILSSL=2\n"));
    fsmem = strstr(fake.sent, "AT+FSMEM\n");
    tran = strstr(fake.sent, "AT+CFTRANRX=");
    assert_non_null(fsmem);
    assert_non_null(tran);
    assert_true(fsmem < tran);

    memset(&req, 0, sizeof req);
    req.kind = REQ_SAVE_CONTACT;
    sim_copy(req.text, sizeof req.text, "+15551212");
    sim_copy(req.name, sizeof req.name, "Ada");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    pump_some(modem, 10, NULL, 0, NULL);

    notifies = 0;
    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_NOTIFY) {
            notifies++;
        }
    }
    assert_int_equal(notifies, 0);

    notifies = 0;
    sim_copy(fake.inject, sizeof fake.inject, "\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    memset(&ev, 0, sizeof ev);
    for (i = 0; i < 30; i++) {
        session_event got;
        if (session_poll(modem, &got) == 1 && got.kind == EV_NOTIFY) {
            notifies++;
            ev = got;
        }
    }
    assert_int_equal(notifies, 1);
    assert_string_equal(ev.text, "Ada");
    assert_string_equal(ev.extra, "+15551212");

    sim_copy(fake.inject, sizeof fake.inject, "\r\nNO CARRIER\r\n");
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    assert_true(session_calls(modem, calls, 8) >= 1);
    assert_string_equal(calls[0].result, "missed");

    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 2);
    assert_non_null(strstr(fake.sent, "ATA\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
    }
    count = session_calls(modem, calls, 8);
    assert_true(count >= 2);
    assert_string_equal(calls[count - 1].result, "answered");
    assert_non_null(strstr(fake.sent, "AT+CHUP\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));

    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DECLINE;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
    }
    count = session_calls(modem, calls, 8);
    assert_string_equal(calls[count - 1].result, "declined");
    assert_non_null(strstr(fake.sent, "AT+CHUP\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    clear_sent(&fake);
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 20; i++) {
        session_poll(modem, &ev);
    }
    assert_null(strstr(fake.sent, "AT+CPCMREG"));

    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    sim_copy(fake.inject, sizeof fake.inject, "\r\nNO CARRIER\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
    }
    count = session_calls(modem, calls, 8);
    assert_string_equal(calls[count - 1].result, "answered");

    notifies = 0;
    sim_copy(fake.inject, sizeof fake.inject, "\r\n+CLIP: \"+15550001\",145,,,,0\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    memset(&ev, 0, sizeof ev);
    for (i = 0; i < 30; i++) {
        session_event got;
        if (session_poll(modem, &got) == 1 && got.kind == EV_NOTIFY) {
            notifies++;
            ev = got;
        }
    }
    assert_int_equal(notifies, 1);
    assert_string_equal(ev.text, "+15550001");
    assert_string_equal(ev.extra, "+15550001");

    memset(&req, 0, sizeof req);
    req.kind = REQ_SEEN;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    pump_some(modem, 10, NULL, 0, NULL);
    notifies = 0;
    snprintf(fake.inject, sizeof fake.inject, "\r\n+CMT: ,%d\r\n%s\r\n", (int)(strlen(fake.pdu) / 2), fake.pdu);
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_NOTIFY) {
            notifies++;
        }
    }
    assert_int_equal(notifies, 0);

    memset(&req, 0, sizeof req);
    req.kind = REQ_SEEN;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    pump_some(modem, 10, NULL, 0, NULL);
    notifies = 0;
    snprintf(fake.inject, sizeof fake.inject, "\r\n+CMT: ,%d\r\n%s\r\n", (int)(strlen(fake.pdu) / 2), fake.pdu);
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    memset(&ev, 0, sizeof ev);
    for (i = 0; i < 40; i++) {
        session_event got;
        if (session_poll(modem, &got) == 1 && got.kind == EV_NOTIFY) {
            notifies++;
            ev = got;
        }
    }
    assert_int_equal(notifies, 1);
    assert_string_equal(ev.text, "Ada");
    assert_string_equal(ev.extra, "+15551212");

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SYNC_SMS;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 200, &ev, EV_REFRESH, "SMS sync finished"), 1);
    assert_non_null(strstr(fake.sent, "AT+CMGD=4\n"));
    assert_null(strstr(fake.sent, "AT+CMGD=9\n"));
    assert_int_equal(session_messages(modem, "+15551212", messages, 8) > 0, 1);

    clear_sent(&fake);
    snprintf(fake.inject, sizeof fake.inject, "\r\n+CMTI: \"ME\",2\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 80 && strstr(fake.sent, "AT+CMGD=2\n") == NULL; i++) {
        session_poll(modem, &ev);
    }
    assert_non_null(strstr(fake.sent, "AT+CMGD=2\n"));

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 0;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 100; i++) {
        if (session_poll(modem, &ev) == 1 && strstr(ev.text, "Disconnect") != NULL) {
            assert_string_equal(ev.text, "");
        }
        session_info_copy(modem, &info);
        if (info.data_up && !info.data_internal && strstr(fake.sent, "AT$QCRMCALL=1,1\n") != NULL) {
            break;
        }
    }
    assert_non_null(strstr(fake.sent, "AT+NETCLOSE\n"));
    fsmem = strstr(fake.sent, "AT+NETCLOSE\n");
    tran = strstr(fake.sent, "AT$QCRMCALL=1,1\n");
    assert_non_null(tran);
    assert_true(fsmem < tran);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.cip_mode = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    session_info_copy(modem, &info);
    assert_int_equal(info.caps.links, 5);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.cip_mode = 2;
    fake.cipmux_range = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    session_info_copy(modem, &info);
    assert_int_equal(info.caps.links, 10);
    assert_non_null(strstr(fake.sent, "AT+CIPMUX?"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.stat_mode = 1;
    arm_platform(&io, &fake);
    saw_data = 0;
    modem = boot_modem(&fake, &io, &cfg, db, &saw_data);
    session_info_copy(modem, &info);
    assert_int_equal(saw_data, 1);
    assert_int_equal(info.data_up, 1);
    assert_int_equal(info.data_internal, 0);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.stat_mode = 2;
    arm_platform(&io, &fake);
    saw_data = 0;
    modem = boot_modem(&fake, &io, &cfg, db, &saw_data);
    session_info_copy(modem, &info);
    assert_int_equal(saw_data, 1);
    assert_int_equal(info.data_up, 1);
    assert_int_equal(info.data_internal, 1);
    assert_non_null(strstr(fake.sent, "AT+NETOPEN?\n"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.net_mode = 1;
    fake.stat_mode = 3;
    arm_platform(&io, &fake);
    saw_data = 0;
    modem = boot_modem(&fake, &io, &cfg, db, &saw_data);
    session_info_copy(modem, &info);
    assert_int_equal(info.data_internal, 1);
    assert_non_null(strstr(fake.sent, "AT+CGACT?\n"));
    assert_null(strstr(fake.sent, "AT+NETOPEN?\n"));
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
    }
    assert_non_null(strstr(fake.sent, "AT+CGACT=1,1\n"));
    assert_non_null(strstr(fake.sent, "AT+CGPADDR=1\n"));
    assert_null(strstr(fake.sent, "AT+NETOPEN\n"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.net_mode = 2;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    assert_non_null(strstr(fake.sent, "AT$QCRMCALL?\n"));
    assert_null(strstr(fake.sent, "AT+NETOPEN?\n"));
    assert_null(strstr(fake.sent, "AT+CGACT?\n"));
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    expect_now(modem, &req, "This modem does not support that tool");
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 0;
    clear_sent(&fake);
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
    }
    assert_non_null(strstr(fake.sent, "AT$QCRMCALL=1,1\n"));
    session_free(modem);
    store_close(db);
    unlink(small_path);
    unlink(big_path);
    unlink(db_path);
    rmdir(dir);
}

static void session_nmea_ingest(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    session_event ev;
    session_info info;
    sim_request req;
    uint8_t frame[320];
    int i;
    const char *gga = "$GPGGA,092750.000,5321.6802,N,00630.3372,W,1,08,1.03,61.7,M,55.2,M,,*46";
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    config_init(&cfg);
    modem = session_new(&io, &cfg, NULL);
    assert_non_null(modem);
    session_on_nmea(modem, gga);
    assert_int_equal(session_poll(modem, &ev), 1);
    assert_int_equal(ev.kind, EV_GPS);
    session_info_copy(modem, &info);
    assert_int_equal(info.gps.valid, 1);
    session_on_nmea(modem, "not-a-sentence");
    assert_int_equal(session_poll(modem, &ev), 0);
    session_on_pcm(modem, frame, 10);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.start_gnss = fake_start_gnss;
    io.stop_gnss = fake_stop_gnss;
    io.start_pcm = fake_start_pcm;
    io.stop_pcm = fake_stop_pcm;
    io.pcm_open = fake_pcm_open;
    io.pcm_write = fake_pcm_write;
    io.pcm_read = fake_pcm_read_dev;
    io.pcm_close = fake_pcm_close;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.gnss_port, sizeof cfg.gnss_port, "/dev/ttyUSB3");
    sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
    cfg.audio_pi = 1;
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_non_null(strstr(fake.sent, "AT+CLVL=4"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    assert_int_equal(fake.gnss_starts, 0);
    assert_int_equal(fake.read_gnss, 0);
    assert_int_equal(fake.read_pcm, 0);

    memset(&req, 0, sizeof req);
    req.kind = REQ_GPS_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.gps_on = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.gps_on) {
            break;
        }
    }
    assert_int_equal(info.gps_on, 1);
    assert_int_equal(fake.gnss_starts, 1);
    for (i = 0; i < 8; i++) {
        session_poll(modem, &ev);
    }
    assert_int_equal(fake.read_gnss, 0);
    assert_int_equal(fake.read_pcm, 0);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_state = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    assert_int_equal(info.call_state, 2);
    assert_non_null(strstr(fake.sent, "ATA\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    assert_int_equal(fake.pcm_starts, 0);
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 40; i++) {
        const char *frm = strstr(fake.sent, "AT+CPCMFRM=0\n");
        const char *reg = strstr(fake.sent, "AT+CPCMREG=1\n");
        session_poll(modem, &ev);
        if (frm != NULL && reg != NULL && frm < reg && fake.pcm_starts == 1) {
            break;
        }
    }
    {
        const char *frm = strstr(fake.sent, "AT+CPCMFRM=0\n");
        const char *reg = strstr(fake.sent, "AT+CPCMREG=1\n");
        assert_non_null(frm);
        assert_non_null(reg);
        assert_true(frm < reg);
    }
    assert_int_equal(fake.pcm_starts, 1);
#pragma message "pcm frame clock"
    printf("pcm frame clock\n");
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.call_state, 2);
    assert_null(strstr(fake.sent, "AT+CPCMREG=0"));
    assert_int_equal(fake.pcm_stops, 0);
    for (i = 0; i < 8; i++) {
        session_poll(modem, &ev);
    }
    assert_int_equal(fake.read_gnss, 0);
    assert_int_equal(fake.read_pcm, 0);

    memset(frame, 0x22, sizeof frame);
    session_on_pcm(modem, frame, 16);
    assert_int_equal(fake.pcm_to_dev, 0);
    assert_int_equal(fake.pcm_to_modem, 0);
    assert_int_equal(session_pcm_uplink(modem, NULL), 320);
    assert_int_equal(fake.pcm_to_dev, 0);
    assert_int_equal(fake.pcm_from_dev, 320);
    assert_int_equal(fake.pcm_to_modem, 320);
    assert_int_equal(fake.pcm_last_n, 320);
    assert_int_equal(fake.pcm_last[0], 0x11);
    assert_int_equal(fake.pcm_last[319], 0x11);
    session_on_pcm(modem, frame, 320);
    assert_int_equal(fake.pcm_to_dev, 320);
    assert_int_equal(fake.pcm_from_dev, 320);
    assert_int_equal(fake.pcm_to_modem, 320);
    assert_int_equal(fake.read_pcm, 0);
    fake.pcm_short = 11;
    fake.pcm_zero_left = 1;
    fake.pcm_from_dev = 0;
    fake.pcm_to_modem = 0;
    fake.pcm_last_n = 0;
    fake.pcm_acc_n = 0;
    assert_int_equal(session_pcm_uplink(modem, NULL), 320);
    assert_int_equal(fake.pcm_to_modem, 320);
    assert_int_equal(fake.pcm_from_dev, 320);
    assert_int_equal(fake.pcm_last_n, 320);
    assert_int_equal(fake.pcm_last[0], 0x11);
    assert_int_equal(fake.pcm_last[160], 0x11);
    assert_int_equal(fake.pcm_last[319], 0x11);
    fake.pcm_short = 0;
    fake.pcm_zero_left = 0;
    {
        uint8_t rest[640];
        uint8_t got[320];
        uint8_t chunk[400];
        size_t len = 0;
        size_t used = 9;
        memset(chunk, 0x5a, sizeof chunk);
        memset(rest, 0xee, sizeof rest);
        assert_int_equal(pcm_collect(rest, &len, sizeof rest, chunk, 100, &used, got), 0);
        assert_int_equal(len, 100);
        assert_int_equal(used, 100);
        assert_int_equal(rest[0], 0x5a);
        assert_int_equal(rest[99], 0x5a);
        used = 9;
        assert_int_equal(pcm_collect(rest, &len, sizeof rest, chunk, 0, &used, got), 0);
        assert_int_equal(len, 100);
        assert_int_equal(used, 0);
        assert_int_equal(rest[0], 0x5a);
        assert_int_equal(rest[99], 0x5a);
        assert_int_equal(pcm_collect(rest, &len, sizeof rest, chunk, 300, &used, got), 1);
        assert_int_equal(len, 80);
        assert_int_equal(got[0], 0x5a);
        assert_int_equal(got[319], 0x5a);
        assert_int_equal(rest[0], 0x5a);
        assert_int_equal(rest[79], 0x5a);
        used = 9;
        assert_int_equal(pcm_collect(rest, &len, sizeof rest, NULL, 0, &used, got), 0);
        assert_int_equal(len, 80);
        assert_int_equal(used, 0);
    }

    fake.pcm_mic_set = 1;
    fake.pcm_mic_sample = 20000;
    assert_int_equal(session_pcm_uplink(modem, NULL), 320);
    assert_int_equal(le_sample_at(fake.pcm_last), 20000);
    memset(frame, 0, sizeof frame);
    assert_int_equal(session_on_pcm(modem, frame, 320), 320);
    assert_int_equal(fake.pcm_played_n, 320);
    assert_int_equal(le_sample_at(fake.pcm_played), 5000);
    fill_le_frame(frame, sizeof frame, 30000);
    assert_int_equal(session_on_pcm(modem, frame, 320), 320);
    assert_int_equal(le_sample_at(fake.pcm_played), 32767);
    fill_le_frame(frame, sizeof frame, -30000);
    fake.pcm_mic_sample = -20000;
    assert_int_equal(session_pcm_uplink(modem, NULL), 320);
    assert_int_equal(session_on_pcm(modem, frame, 320), 320);
    assert_int_equal(le_sample_at(fake.pcm_played), -32768);
    fake.pcm_mic_set = 0;
#pragma message "pcm sidetone"
    printf("pcm sidetone\n");

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0 && fake.pcm_stops > 0) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);
    {
        const char *chup = strstr(fake.sent, "AT+CHUP\n");
        const char *reg = chup != NULL ? strstr(chup, "AT+CPCMREG=0\n") : NULL;
        assert_non_null(chup);
        assert_non_null(reg);
        assert_null(strstr(fake.sent, "AT+CPCMFRM"));
    }
    assert_int_equal(fake.pcm_starts, 1);
    assert_int_equal(fake.pcm_stops, 1);
    assert_int_equal(fake.read_gnss, 0);
    assert_int_equal(fake.read_pcm, 0);

    clear_sent(&fake);
    fake.pcm_reg_error = 0;
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int errors = 0;
        int starts = fake.pcm_starts;
        info.call_state = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
                errors++;
            }
            session_info_copy(modem, &info);
            if (info.call_state == 2) {
                break;
            }
        }
        assert_int_equal(info.call_state, 2);
        assert_int_equal(info.connected, 1);
        assert_int_equal(errors, 0);
        assert_non_null(strstr(fake.sent, "ATA\n"));
        assert_null(strstr(fake.sent, "AT+CPCMREG"));
        fake.pcm_reg_error = 1;
        queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
                errors++;
            }
            session_info_copy(modem, &info);
        }
        assert_int_equal(errors, 1);
        assert_int_equal(info.connected, 1);
        assert_int_equal(info.call_state, 2);
        assert_int_equal(fake.pcm_starts, starts);
    }
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int errors = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
                errors++;
            }
            session_info_copy(modem, &info);
            if (info.call_state == 0) {
                break;
            }
        }
        assert_int_equal(info.call_state, 0);
        assert_int_equal(info.connected, 1);
        assert_int_equal(errors, 1);
        {
            const char *chup = strstr(fake.sent, "AT+CHUP\n");
            const char *reg = chup != NULL ? strstr(chup, "AT+CPCMREG=0\n") : NULL;
            assert_non_null(chup);
            assert_non_null(reg);
        }
    }
    fake.pcm_reg_error = 0;
    fake.pcm_frm_error = 1;
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int errors = 0;
        int starts = fake.pcm_starts;
        info.call_state = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
                errors++;
            }
            session_info_copy(modem, &info);
            if (info.call_state == 2) {
                break;
            }
        }
        assert_int_equal(info.call_state, 2);
        assert_int_equal(errors, 0);
        queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
        for (i = 0; i < 40; i++) {
            const char *reg = strstr(fake.sent, "AT+CPCMREG=1\n");
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
                errors++;
            }
            session_info_copy(modem, &info);
            if (reg != NULL && fake.pcm_starts > starts) {
                break;
            }
        }
        assert_int_equal(errors, 0);
        assert_int_equal(info.connected, 1);
        assert_int_equal(info.call_state, 2);
        assert_true(fake.pcm_starts > starts);
        {
            const char *frm = strstr(fake.sent, "AT+CPCMFRM=0\n");
            const char *reg = strstr(fake.sent, "AT+CPCMREG=1\n");
            assert_non_null(frm);
            assert_non_null(reg);
            assert_true(frm < reg);
        }
    }
    fake.pcm_frm_error = 0;
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);
    assert_non_null(strstr(fake.sent, "AT+CPCMREG=0\n"));
    assert_null(strstr(fake.sent, "AT+CPCMFRM"));
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_state = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    assert_int_equal(info.call_state, 2);
    assert_non_null(strstr(fake.sent, "ATD+15551212;\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        if (strstr(fake.sent, "AT+CPCMREG=1\n") != NULL) {
            break;
        }
    }
    assert_non_null(strstr(fake.sent, "AT+CPCMREG=1\n"));
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);
    session_free(modem);
    assert_int_equal(fake.gnss_stops, 1);
}

static int inhibit_list(void *ctx, const char *path, char names[][64], int max, int *count) {
    fake_io *fake = ctx;
    char dev[SIM_PATH_MAX];
    char iface[SIM_PATH_MAX];
    if (path == NULL || names == NULL || count == NULL || max < 1 || fake->scan_usb[0] == '\0') {
        return -1;
    }
    *count = 0;
    snprintf(dev, sizeof dev, "/sys/bus/usb/devices/%s", fake->scan_usb);
    snprintf(iface, sizeof iface, "/sys/bus/usb/devices/%s/%s:1.2", fake->scan_usb, fake->scan_usb);
    if (strcmp(path, "/sys/bus/usb/devices") == 0) {
        sim_copy(names[0], 64, fake->scan_usb);
        *count = 1;
        return 0;
    }
    if (strcmp(path, dev) == 0) {
        size_t ulen = strlen(fake->scan_usb);
        if (ulen + 5 > 64) {
            return -1;
        }
        memcpy(names[0], fake->scan_usb, ulen);
        memcpy(names[0] + ulen, ":1.2", 5);
        *count = 1;
        return 0;
    }
    if (strcmp(path, iface) == 0) {
        sim_copy(names[0], 64, "ttyUSB2");
        *count = 1;
        return 0;
    }
    return -1;
}

static int inhibit_read(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    fake_io *fake = ctx;
    char vendor[SIM_PATH_MAX];
    char product[SIM_PATH_MAX];
    const char *text = NULL;
    size_t len;
    if (path == NULL || buf == NULL || out == NULL || n < 2) {
        return -1;
    }
    snprintf(vendor, sizeof vendor, "/sys/bus/usb/devices/%s/idVendor", fake->scan_usb);
    snprintf(product, sizeof product, "/sys/bus/usb/devices/%s/idProduct", fake->scan_usb);
    if (strcmp(path, vendor) == 0) {
        text = "1e0e\n";
    } else if (strcmp(path, product) == 0) {
        text = "9001\n";
    } else {
        return -1;
    }
    len = strlen(text);
    if (len >= n) {
        return -1;
    }
    memcpy(buf, text, len + 1);
    *out = len;
    return 0;
}

static int inhibit_canon(void *ctx, const char *path, char *out, size_t n) {
    fake_io *fake = ctx;
    if (fake->canon_fail) {
        return -1;
    }
    if (path != NULL && strcmp(path, "/sys/bus/usb/devices/3-10") == 0) {
        sim_copy(out, n, "/sys/devices/pci0000:80/0000:80:14.0/usb3/3-10");
        return 0;
    }
    return -1;
}

static int atreset_open(void *ctx, const char *path, int baud, int *fd) {
    fake_io *fake = ctx;
    fake->opens++;
    return fake_open(ctx, path, baud, fd);
}

static int atreset_write(void *ctx, int fd, const void *data, size_t n) {
    fake_io *fake = ctx;
    (void)fd;
    if (n > 0 && memchr(data, '\r', n) != NULL) {
        fake->at_wrote = 1;
    }
    return (int)n;
}

static int atreset_read(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    fake_io *fake = ctx;
    const char *ok = "\r\nOK\r\n";
    size_t len = strlen(ok);
    (void)fd;
    (void)timeout_ms;
    if (!fake->at_wrote) {
        return 0;
    }
    fake->at_wrote = 0;
    fake->at_answer_n++;
    if (fake->at_silent || fake->at_answer_n == 1) {
        return 0;
    }
    if (n < len) {
        return 0;
    }
    memcpy(data, ok, len);
    if (fake->at_answer_n == 2) {
        sim_copy(fake->first_ok, sizeof fake->first_ok, ok);
        fake->opens_at_ok = fake->opens;
    }
    return (int)len;
}

static int atreset_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    fake_io *fake = ctx;
    int i;
    if (fake->spawn_lines < 6 && argv != NULL) {
        char *dst = fake->spawn_line[fake->spawn_lines];
        size_t used = 0;
        dst[0] = '\0';
        for (i = 0; argv[i] != NULL; i++) {
            size_t len = strlen(argv[i]);
            if (used != 0 && used + 1 < SIM_PATH_MAX) {
                dst[used++] = ' ';
            }
            if (used + len >= SIM_PATH_MAX) {
                break;
            }
            memcpy(dst + used, argv[i], len);
            used += len;
            dst[used] = '\0';
        }
        fake->spawn_lines++;
    }
    if (argv != NULL) {
        for (i = 0; argv[i] != NULL; i++) {
            if (strcmp(argv[i], "--reset") == 0) {
                fake->reset_n++;
            }
        }
    }
    return fake_spawn(ctx, argv, pid, out_fd);
}

static int atreset_read_fd(void *ctx, int fd, char *buf, size_t n) {
    fake_io *fake = ctx;
    const char *msg = "successfully inhibited\n";
    size_t len;
    (void)fd;
    if (fake->spawn_lines > 0 && strstr(fake->spawn_line[fake->spawn_lines - 1], "--reset") != NULL) {
        msg = "successfully reset\n";
    }
    len = strlen(msg);
    if (len > n) {
        len = n;
    }
    memcpy(buf, msg, len);
    return (int)len;
}

static int inhibit_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    fake_io *fake = ctx;
    int i;
    fake->seq++;
    if (fake->spawn_n == 0) {
        fake->spawn_seq = fake->seq;
    }
    if (fake->spawn_n < 4 && argv != NULL) {
        fake->spawn_arg[fake->spawn_n][0] = '\0';
        for (i = 0; argv[i] != NULL; i++) {
            if (strncmp(argv[i], "--inhibit-device=", 17) == 0) {
                sim_copy(fake->spawn_arg[fake->spawn_n], sizeof fake->spawn_arg[0], argv[i]);
                break;
            }
        }
    }
    if (fake->spawn_n < 4) {
        fake->spawn_n++;
    }
    return fake_spawn(ctx, argv, pid, out_fd);
}

static int inhibit_open(void *ctx, const char *path, int baud, int *fd) {
    fake_io *fake = ctx;
    if (fake->spawn_n <= 0) {
        fake->open_fail++;
        return -1;
    }
    fake->seq++;
    if (fake->open_ok == 0) {
        fake->open_seq = fake->seq;
    }
    fake->open_ok++;
    return fake_open(ctx, path, baud, fd);
}

static void drive_inhibit(const char *usb, int mode, const char *uid) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    char expect[SIM_PATH_MAX + 32];
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    sim_copy(fake.scan_usb, sizeof fake.scan_usb, usb);
    fake.canon_fail = mode == 2;
    arm_platform(&io, &fake);
    io.list_dir = inhibit_list;
    io.read_file = inhibit_read;
    io.serial_open = inhibit_open;
    io.spawn = inhibit_spawn;
    io.canon_path = mode == 0 ? NULL : inhibit_canon;
    config_init(&cfg);
    cfg.port[0] = '\0';
    modem = session_new(&io, &cfg, NULL);
    assert_non_null(modem);
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    snprintf(expect, sizeof expect, "--inhibit-device=%s", uid);
    assert_true(fake.spawn_n >= 1);
    assert_string_equal(fake.spawn_arg[0], expect);
    assert_true(fake.open_ok >= 1);
    assert_true(fake.spawn_seq > 0);
    assert_true(fake.open_seq > fake.spawn_seq);
    session_free(modem);
}

static void test_session_inhibit_canonical(void **state) {
    char *usb1;
    char *live;
    const char *missing = "3-10";
    char uid[SIM_PATH_MAX];
    (void)state;
    drive_inhibit("3-10", 1, "/sys/devices/pci0000:80/0000:80:14.0/usb3/3-10");
    drive_inhibit("3-10", 2, "/sys/bus/usb/devices/3-10");
    live = realpath("/sys/bus/usb/devices/3-10", NULL);
    if (live != NULL) {
        missing = "sim7600-missing";
        free(live);
    }
    snprintf(uid, sizeof uid, "/sys/bus/usb/devices/%s", missing);
    assert_null(realpath(uid, NULL));
    drive_inhibit(missing, 0, uid);
    usb1 = realpath("/sys/bus/usb/devices/usb1", NULL);
    assert_non_null(usb1);
    assert_true(strcmp(usb1, "/sys/bus/usb/devices/usb1") != 0);
    drive_inhibit("usb1", 0, usb1);
    free(usb1);
}

static void test_session_at_reset(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    int resets;
    int saw;
    int i;
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    sim_copy(fake.scan_usb, sizeof fake.scan_usb, "3-10");
    arm_platform(&io, &fake);
    io.list_dir = inhibit_list;
    io.read_file = inhibit_read;
    io.serial_open = atreset_open;
    io.serial_write = atreset_write;
    io.serial_read = atreset_read;
    io.spawn = atreset_spawn;
    io.read_fd = atreset_read_fd;
    io.canon_path = inhibit_canon;
    config_init(&cfg);
    cfg.port[0] = '\0';
    modem = session_new(&io, &cfg, NULL);
    assert_non_null(modem);
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    saw = 0;
    for (i = 0; i < fake.spawn_lines; i++) {
        if (strstr(fake.spawn_line[i], "--reset") != NULL) {
            saw = 1;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(fake.reset_n, 1);
    assert_string_equal(fake.first_ok, "\r\nOK\r\n");
    assert_true(fake.opens > fake.opens_at_ok);
    assert_string_equal(fake.saved_port, "/dev/ttyUSB2");
    resets = fake.reset_n;
    fake.at_silent = 1;
    fake.now = 100000;
    session_poll(modem, &ev);
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    assert_int_equal(fake.reset_n, resets);
    printf("at reset\n");
    fflush(stdout);
    session_free(modem);
}

static int fake_mkdirs(void *ctx, const char *path, int mode) {
    (void)ctx;
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    if (mkdir(path, (mode_t)mode) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static void mms_hex(char *hex, size_t hex_n) {
    static const uint8_t ud[] = {
        0x06, 0x05, 0x04, 0x0B, 0x84, 0x23, 0xF0, 0x01, 0x06, 0x20, 'a',  'p',  'p',  'l',  'i',  'c',  'a',  't',  'i',
        'o',  'n',  '/',  'v',  'n',  'd',  '.',  'w',  'a',  'p',  '.',  'm',  'm',  's',  '-',  'm',  'e',  's',  's',
        'a',  'g',  'e',  0x00, 0x8C, 0x82, 0x98, '1',  0x00, 0x8D, 0x90, 0x89, 0x15, 0x80, '+',  '1',  '5',  '5',  '5',
        '1',  '2',  '1',  '2',  '/',  'T',  'Y',  'P',  'E',  '=',  'P',  'L',  'M',  'N',  0x00, 0x8A, 0x80, 0x8E, 0x01,
        0x64, 0x83, 'h',  't',  't',  'p',  ':',  '/',  '/',  'm',  'm',  's',  'c',  '.',  'e',  'x',  'a',  'm',  'p',
        'l',  'e',  '/',  'a',  '.',  'b',  'i',  'n',  0x00};
    uint8_t pdu[160];
    size_t n = 0;
    pdu[n++] = 0x00;
    pdu[n++] = 0x44;
    pdu[n++] = 0x08;
    pdu[n++] = 0x91;
    pdu[n++] = 0x51;
    pdu[n++] = 0x55;
    pdu[n++] = 0x21;
    pdu[n++] = 0x21;
    pdu[n++] = 0x00;
    pdu[n++] = 0x04;
    memset(pdu + n, 0, 7);
    n += 7;
    pdu[n++] = (uint8_t)sizeof ud;
    memcpy(pdu + n, ud, sizeof ud);
    n += sizeof ud;
    assert_int_equal(hex_encode(pdu, n, hex, hex_n), SIM_OK);
}

static void queue_cmt(fake_io *fake, const char *hex) {
    char line[900];
    snprintf(line, sizeof line, "\r\n+CMT: ,%d\r\n%s\r\n", (int)(strlen(hex) / 2), hex);
    queue_text(fake, line);
}

static int pump_new(session *modem, const char *body, store_message *out, int max, char *extra, size_t extra_n, char *err,
                    size_t err_n, int spins) {
    int before = session_messages(modem, "+15551212", out, max);
    int i;
    int saw = 0;
    int n = before;
    extra[0] = '\0';
    err[0] = '\0';
    for (i = 0; i < spins; i++) {
        session_event ev;
        if (session_poll(modem, &ev) == 1) {
            if (ev.kind == EV_NOTIFY) {
                sim_copy(extra, extra_n, ev.extra);
            } else if (ev.kind == EV_ERROR) {
                sim_copy(err, err_n, ev.text);
            }
        }
        n = session_messages(modem, "+15551212", out, max);
        if (n > before && strcmp(out[n - 1].body, body) == 0) {
            saw = 1;
        }
        if (saw && extra[0] != '\0') {
            return n;
        }
    }
    return saw ? n : -1;
}

static void assert_gif(const char *path) {
    FILE *fp;
    unsigned char magic[6];
    assert_non_null(strstr(path, "/pictures/"));
    assert_non_null(strstr(path, ".gif"));
    fp = fopen(path, "rb");
    assert_non_null(fp);
    assert_int_equal(fread(magic, 1, 6, fp), 6);
    fclose(fp);
    assert_memory_equal(magic, "GIF89a", 6);
}

static void assert_before(const char *sent, const char *a, const char *b) {
    const char *pa = strstr(sent, a);
    const char *pb = strstr(sent, b);
    assert_non_null(pa);
    assert_non_null(pb);
    assert_true(pa < pb);
}

static session *boot_mms(fake_io *fake, platform *io, app_config *cfg, store *db, const char *data_dir) {
    memset(fake, 0, sizeof *fake);
    fake->plan = 1;
    arm_platform(io, fake);
    io->mkdirs = fake_mkdirs;
    config_init(cfg);
    sim_copy(cfg->port, sizeof cfg->port, "/dev/ttyUSB2");
    sim_copy(cfg->apn, sizeof cfg->apn, "internet");
    if (data_dir != NULL) {
        sim_copy(cfg->data_dir, sizeof cfg->data_dir, data_dir);
    }
    return boot_modem(fake, io, cfg, db, NULL);
}

static void test_session_mms(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    store *db;
    sim_request req;
    session_event ev;
    session_info info;
    store_message messages[16];
    char dir[] = "/tmp/sim7600-mms-sess-XXXXXX";
    char db_path[512];
    char pics[512];
    char hex[400];
    char extra[64];
    char err[128];
    const char *payload;
    size_t payload_n = 0;
    int n;
    int i;
    (void)state;
    sim_alloc_reset();
    assert_int_equal(sizeof mms_retrieve_body, 71);
    assert_non_null(mkdtemp(dir));
    snprintf(db_path, sizeof db_path, "%s/one.sqlite3", dir);
    db = store_open(db_path);
    assert_non_null(db);
    assert_int_equal(
        store_add_message(db, "+15551212", "in", "earlier", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_OK);
    mms_hex(hex, sizeof hex);

    modem = boot_mms(&fake, &io, &cfg, db, dir);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.data_internal = 0;
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.data_internal) {
            break;
        }
    }
    assert_int_equal(info.data_internal, 1);
    clear_sent(&fake);
    fake.http_mode = 4;
    queue_cmt(&fake, hex);
    n = pump_new(modem, "hello", messages, 16, extra, sizeof extra, err, sizeof err, 200);
    assert_true(n >= 2);
    assert_string_equal(messages[0].body, "earlier");
    assert_string_equal(messages[0].peer, "+15551212");
    assert_string_equal(messages[n - 1].body, "hello");
    assert_string_equal(messages[n - 1].peer, "+15551212");
    assert_gif(messages[n - 1].image);
    assert_non_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    assert_non_null(strstr(fake.sent, "http://mmsc.example/a.bin"));
    assert_null(strstr(fake.sent, "AT+NETCLOSE\n"));
    assert_string_equal(extra, "+15551212");
    assert_string_equal(err, "");
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.data_internal, 1);

    fake.http_mode = 1;
    fake.http_fail = 0;
    memset(&req, 0, sizeof req);
    req.kind = REQ_HTTP;
    sim_copy(req.name, sizeof req.name, "GET");
    sim_copy(req.extra, sizeof req.extra, "https://example.test/");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 80, &ev, EV_HTTP, NULL), 1);
    payload = session_payload(modem, &payload_n);
    assert_non_null(payload);
    assert_int_equal(payload_n, 10);
    assert_memory_equal(payload, "helloworld", 10);

    clear_sent(&fake);
    fake.http_mode = 0;
    fake.http_fail = 1;
    queue_cmt(&fake, hex);
    n = pump_new(modem, "Picture message", messages, 16, extra, sizeof extra, err, sizeof err, 200);
    assert_true(n >= 3);
    assert_string_equal(messages[n - 1].body, "Picture message");
    assert_string_equal(messages[n - 1].peer, "+15551212");
    assert_string_equal(err, "ERROR");
    assert_string_equal(extra, "+15551212");
    assert_null(strstr(fake.sent, "AT+NETCLOSE\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.data_internal, 1);
    session_free(modem);

    modem = boot_mms(&fake, &io, &cfg, db, dir);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 0;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.data_up = 0;
    for (i = 0; i < 100; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.data_up && !info.data_internal && strstr(fake.sent, "AT$QCRMCALL=1,1\n") != NULL) {
            break;
        }
    }
    assert_int_equal(info.data_up, 1);
    assert_int_equal(info.data_internal, 0);
    clear_sent(&fake);
    queue_cmt(&fake, hex);
    n = pump_new(modem, "Picture message", messages, 16, extra, sizeof extra, err, sizeof err, 40);
    assert_true(n > 0);
    assert_string_equal(messages[n - 1].body, "Picture message");
    assert_string_equal(err, "Start the modem data stack first");
    assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    session_free(modem);

    modem = boot_mms(&fake, &io, &cfg, db, dir);
    clear_sent(&fake);
    fake.http_mode = 4;
    queue_cmt(&fake, hex);
    n = pump_new(modem, "hello", messages, 16, extra, sizeof extra, err, sizeof err, 300);
    assert_true(n > 0);
    assert_string_equal(messages[n - 1].body, "hello");
    assert_gif(messages[n - 1].image);
    assert_string_equal(extra, "+15551212");
    assert_before(fake.sent, "AT+NETOPEN\n", "AT+HTTPINIT\n");
    assert_before(fake.sent, "AT+HTTPINIT\n", "AT+NETCLOSE\n");
    assert_before(fake.sent, "internet", "AT+HTTPINIT\n");
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.net_mode = 2;
    arm_platform(&io, &fake);
    io.mkdirs = fake_mkdirs;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.apn, sizeof cfg.apn, "internet");
    sim_copy(cfg.data_dir, sizeof cfg.data_dir, dir);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    clear_sent(&fake);
    queue_cmt(&fake, hex);
    n = pump_new(modem, "Picture message", messages, 16, extra, sizeof extra, err, sizeof err, 40);
    assert_true(n > 0);
    assert_string_equal(messages[n - 1].body, "Picture message");
    assert_string_equal(err, "This modem does not support that tool");
    assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    session_free(modem);

    modem = boot_mms(&fake, &io, &cfg, db, NULL);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.data_internal = 0;
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.data_internal) {
            break;
        }
    }
    assert_int_equal(info.data_internal, 1);
    clear_sent(&fake);
    fake.http_mode = 4;
    queue_cmt(&fake, hex);
    n = pump_new(modem, "hello", messages, 16, extra, sizeof extra, err, sizeof err, 200);
    assert_true(n > 0);
    assert_string_equal(messages[n - 1].body, "hello");
    assert_string_equal(messages[n - 1].image, "");
    assert_string_equal(err, "Could not save the picture");
    assert_string_equal(extra, "+15551212");
    assert_null(strstr(fake.sent, "AT+NETCLOSE\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    session_free(modem);

    n = store_messages(db, "+15551212", messages, 16);
    for (i = 0; i < n; i++) {
        if (messages[i].image[0] != '\0') {
            remove(messages[i].image);
        }
    }
    store_close(db);
    unlink(db_path);
    snprintf(pics, sizeof pics, "%s/pictures", dir);
    rmdir(pics);
    rmdir(dir);
}

static void write_gif(const char *path) {
    FILE *fp = fopen(path, "wb");
    assert_non_null(fp);
    assert_int_equal(fwrite("GIF89a", 1, 6, fp), 6);
    fclose(fp);
}

static void bring_internal(session *modem, fake_io *fake) {
    sim_request req;
    session_event ev;
    session_info info;
    int i;
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.data_internal = 0;
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.data_internal) {
            break;
        }
    }
    assert_int_equal(info.data_internal, 1);
    clear_sent(fake);
}

static void test_session_mms_send(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    store *db;
    sim_request req;
    session_event ev;
    session_info info;
    store_message messages[8];
    char dir[] = "/tmp/sim7600-mms-send-sess-XXXXXX";
    char db_path[512];
    char gif[512];
    char err[160];
    int n;
    int i;
    int saw_sending = 0;
    (void)state;
    sim_alloc_reset();
    assert_non_null(mkdtemp(dir));
    snprintf(db_path, sizeof db_path, "%s/one.sqlite3", dir);
    snprintf(gif, sizeof gif, "%s/tiny.gif", dir);
    write_gif(gif);
    db = store_open(db_path);
    assert_non_null(db);

    modem = boot_mms(&fake, &io, &cfg, db, dir);
    sim_copy(cfg.mmsc, sizeof cfg.mmsc, "http://mmsc.example");
    session_set_config(modem, &cfg);
    bring_internal(modem, &fake);
    fake.http_mode = 5;
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_MMS;
    sim_copy(req.extra, sizeof req.extra, "+15551212");
    sim_copy(req.path, sizeof req.path, gif);
    sim_copy(req.text, sizeof req.text, "hello");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    session_poll(modem, &ev);
    n = session_messages(modem, "+15551212", messages, 8);
    assert_true(n >= 1);
    assert_string_equal(messages[n - 1].direction, "out");
    assert_string_equal(messages[n - 1].body, "hello");
    assert_string_equal(messages[n - 1].status, "sending");
    assert_true(messages[n - 1].image[0] != '\0');
    saw_sending = 1;
    err[0] = '\0';
    for (i = 0; i < 80; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
            sim_copy(err, sizeof err, ev.text);
        }
        n = session_messages(modem, "+15551212", messages, 8);
        if (n >= 1 && strcmp(messages[n - 1].status, "sent") == 0) {
            break;
        }
    }
    assert_string_equal(err, "");
    assert_int_equal(saw_sending, 1);
    assert_string_equal(messages[n - 1].status, "sent");
    assert_string_equal(messages[n - 1].body, "hello");
    assert_string_equal(messages[n - 1].direction, "out");
    assert_gif(messages[n - 1].image);
    assert_non_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    assert_non_null(strstr(fake.sent, "http://mmsc.example"));
    assert_null(strstr(fake.sent, "AT+NETCLOSE\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.data_internal, 1);
    session_free(modem);

    modem = boot_mms(&fake, &io, &cfg, db, dir);
    sim_copy(cfg.mmsc, sizeof cfg.mmsc, "http://mmsc.example");
    session_set_config(modem, &cfg);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 0;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.data_up = 0;
    for (i = 0; i < 100; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.data_up && !info.data_internal && strstr(fake.sent, "AT$QCRMCALL=1,1\n") != NULL) {
            break;
        }
    }
    assert_int_equal(info.data_up, 1);
    assert_int_equal(info.data_internal, 0);
    clear_sent(&fake);
    fake.http_mode = 5;
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_MMS;
    sim_copy(req.extra, sizeof req.extra, "+15551212");
    sim_copy(req.path, sizeof req.path, gif);
    sim_copy(req.text, sizeof req.text, "hello");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    err[0] = '\0';
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
            sim_copy(err, sizeof err, ev.text);
        }
        n = session_messages(modem, "+15551212", messages, 8);
        if (n >= 1 && strcmp(messages[n - 1].status, "failed") == 0 && err[0] != '\0') {
            break;
        }
    }
    assert_string_equal(messages[n - 1].status, "failed");
    assert_string_equal(messages[n - 1].direction, "out");
    assert_string_equal(err, "Start the modem data stack first");
    assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.data_up, 1);
    assert_int_equal(info.data_internal, 0);
    session_free(modem);

    modem = boot_mms(&fake, &io, &cfg, db, dir);
    sim_copy(cfg.mmsc, sizeof cfg.mmsc, "http://mmsc.example");
    session_set_config(modem, &cfg);
    bring_internal(modem, &fake);
    fake.http_mode = 5;
    fake.http_fail = 1;
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_MMS;
    sim_copy(req.extra, sizeof req.extra, "+15551212");
    sim_copy(req.path, sizeof req.path, gif);
    sim_copy(req.text, sizeof req.text, "hello");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    err[0] = '\0';
    for (i = 0; i < 80; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
            sim_copy(err, sizeof err, ev.text);
        }
        n = session_messages(modem, "+15551212", messages, 8);
        if (n >= 1 && strcmp(messages[n - 1].status, "failed") == 0 && strcmp(err, "ERROR") == 0) {
            break;
        }
    }
    assert_string_equal(messages[n - 1].status, "failed");
    assert_string_equal(err, "ERROR");
    assert_null(strstr(fake.sent, "AT+NETCLOSE\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.data_internal, 1);
    session_free(modem);

    n = store_messages(db, "+15551212", messages, 8);
    for (i = 0; i < n; i++) {
        if (messages[i].image[0] != '\0') {
            remove(messages[i].image);
        }
    }
    store_close(db);
    unlink(db_path);
    remove(gif);
    snprintf(gif, sizeof gif, "%s/pictures", dir);
    rmdir(gif);
    rmdir(dir);
}

static void exercise_call_control(int computer) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    uint8_t frame[320];
    const char *clip;
    const char *ccwa;
    const char *chld;
    const char *clcc;
    int i;
    int saw_call;
    int saw_notify;
    int saw_ring;
    int saw_normal;
    int dev_before;
    int from_before;
    int modem_before;
    char vm_root[64];
    vm_root[0] = '\0';
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    if (computer) {
        io.start_pcm = fake_start_pcm;
        io.stop_pcm = fake_stop_pcm;
        io.pcm_open = fake_pcm_open;
        io.pcm_write = fake_pcm_write;
        io.pcm_read = fake_pcm_read_dev;
        io.pcm_close = fake_pcm_close;
    }
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    if (computer) {
        sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
        cfg.audio_pi = 1;
        io.mkdirs = fake_mkdirs;
        sim_copy(vm_root, sizeof vm_root, "/tmp/sim7600-vm-XXXXXX");
        assert_non_null(mkdtemp(vm_root));
        sim_copy(cfg.data_dir, sizeof cfg.data_dir, vm_root);
    }
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    clip = strstr(fake.sent, "AT+CLIP=1\n");
    ccwa = strstr(fake.sent, "AT+CCWA=1\n");
    assert_non_null(clip);
    assert_non_null(ccwa);
    assert_true(clip < ccwa);

    memset(&req, 0, sizeof req);
    req.kind = REQ_MUTE;
    req.n1 = 1;
    expect_now(modem, &req, "The call is not up yet");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SPEAKER_MUTE;
    req.n1 = 1;
    expect_now(modem, &req, "The call is not up yet");
    memset(&req, 0, sizeof req);
    req.kind = REQ_HOLD;
    req.n1 = 2;
    expect_now(modem, &req, "The call is not up yet");

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_state = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);
    assert_non_null(strstr(fake.sent, "ATA\n"));
    assert_null(strstr(fake.sent, "AT+CHLD="));
    if (computer) {
        clear_sent(&fake);
        queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            if (strstr(fake.sent, "AT+CPCMREG=1\n") != NULL && fake.pcm_starts == 1) {
                break;
            }
        }
        assert_int_equal(fake.pcm_starts, 1);
        assert_non_null(strstr(fake.sent, "AT+CPCMFRM=0\n"));
        assert_true(strstr(fake.sent, "AT+CPCMFRM=0\n") < strstr(fake.sent, "AT+CPCMREG=1\n"));
        assert_non_null(strstr(fake.sent, "AT+CPCMREG=1\n"));
        memset(frame, 0x22, sizeof frame);
        fake.pcm_to_dev = 0;
        fake.pcm_from_dev = 0;
        fake.pcm_to_modem = 0;
        fake.pcm_last_n = 0;
        session_on_pcm(modem, frame, 320);
        assert_int_equal(fake.pcm_played[0], 0x22);
        assert_int_equal(fake.pcm_played[319], 0x22);
        assert_int_equal(fake.pcm_to_dev, 320);
        assert_int_equal(fake.pcm_from_dev, 0);
        assert_int_equal(fake.pcm_to_modem, 0);
        assert_int_equal(session_pcm_uplink(modem, NULL), 320);
        assert_int_equal(fake.pcm_from_dev, 320);
        assert_int_equal(fake.pcm_last_n, 320);
        assert_int_equal(fake.pcm_last[0], 0x11);
    } else {
        assert_null(strstr(fake.sent, "AT+CPCMREG"));
        assert_int_equal(fake.pcm_starts, 0);
    }

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_MUTE;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_muted = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_muted) {
            break;
        }
    }
    assert_int_equal(info.call_muted, 1);
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);
    assert_non_null(strstr(fake.sent, "AT+CMUT=1\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    assert_null(strstr(fake.sent, "AT+CHLD="));
    if (computer) {
        from_before = fake.pcm_from_dev;
        dev_before = fake.pcm_to_dev;
        modem_before = fake.pcm_to_modem;
        memset(frame, 0x22, sizeof frame);
        session_on_pcm(modem, frame, 320);
        assert_int_equal(fake.pcm_from_dev, from_before);
        assert_int_equal(fake.pcm_to_dev, dev_before + 320);
        assert_int_equal(fake.pcm_to_modem, modem_before);
        assert_int_equal(session_pcm_uplink(modem, NULL), 320);
        assert_int_equal(fake.pcm_from_dev, from_before);
        assert_int_equal(fake.pcm_last_n, 320);
        assert_int_equal(fake.pcm_last[0], 0);
        assert_int_equal(fake.pcm_last[319], 0);
        memset(frame, 0x22, sizeof frame);
        session_on_pcm(modem, frame, 320);
        assert_int_equal(fake.pcm_played[0], 0x22);
        assert_int_equal(fake.pcm_played[319], 0x22);
        assert_int_equal(fake.pcm_stops, 0);
    }

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SPEAKER_MUTE;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_speaker_muted = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_speaker_muted) {
            break;
        }
    }
    assert_int_equal(info.call_speaker_muted, 1);
    assert_int_equal(info.call_muted, 1);
    assert_non_null(strstr(fake.sent, "AT+VMUTE=1\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    if (computer) {
        dev_before = fake.pcm_to_dev;
        memset(frame, 0x22, sizeof frame);
        session_on_pcm(modem, frame, 320);
        assert_int_equal(fake.pcm_to_dev, dev_before);
        assert_int_equal(fake.pcm_last[0], 0);
        assert_int_equal(fake.pcm_last[319], 0);
        assert_int_equal(fake.pcm_stops, 0);
    }

    clear_sent(&fake);
    sim_copy(fake.clcc, sizeof fake.clcc, "\r\n+CLCC: 1,0,1,0,0,\"+15550099\",145\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_HOLD;
    req.n1 = 2;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_held = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_held) {
            break;
        }
    }
    assert_int_equal(info.call_held, 1);
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);
    chld = strstr(fake.sent, "AT+CHLD=2\n");
    clcc = strstr(fake.sent, "AT+CLCC\n");
    assert_non_null(chld);
    assert_non_null(clcc);
    assert_true(chld < clcc);
    assert_null(strstr(fake.sent, "AT+CHUP"));

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DTMF;
    sim_copy(req.text, sizeof req.text, "5");
    expect_now(modem, &req, "The call is on hold");
    assert_null(strstr(fake.sent, "AT+VTS"));
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.call_held, 1);

    saw_call = 0;
    saw_notify = 0;
    saw_ring = 0;
    queue_text(&fake, "\r\n+CCWA: \"+15551212\",145,1\r\n");
    for (i = 0; i < 30; i++) {
        if (session_poll(modem, &ev) == 1) {
            if (ev.kind == EV_CALL && ev.n1 == 1) {
                saw_ring = 1;
            }
            if (ev.kind == EV_CALL && ev.n1 == 2) {
                saw_call = 1;
            }
            if (ev.kind == EV_NOTIFY && strcmp(ev.extra, "+15551212") == 0) {
                saw_notify = 1;
            }
        }
        session_info_copy(modem, &info);
        if (info.call_waiting[0] != '\0' && saw_call && saw_notify) {
            break;
        }
    }
    assert_int_equal(saw_ring, 0);
    assert_int_equal(saw_call, 1);
    assert_int_equal(saw_notify, 1);
    assert_string_equal(info.call_waiting, "+15551212");
    assert_int_equal(info.call_state, 2);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HOLD;
    req.n1 = 0;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        if (strstr(fake.sent, "AT+CHLD=0\n") != NULL && strstr(fake.sent, "AT+CLCC\n") != NULL) {
            session_info_copy(modem, &info);
            if (info.call_state == 2 && info.call_waiting[0] == '\0') {
                break;
            }
        }
    }
    assert_non_null(strstr(fake.sent, "AT+CHLD=0\n"));
    assert_non_null(strstr(fake.sent, "AT+CLCC\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.call_waiting[0], 0);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HOLD;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "AT+CHLD=3\n") != NULL && strstr(fake.sent, "AT+CLCC\n") != NULL && info.call_state == 2) {
            break;
        }
    }
    chld = strstr(fake.sent, "AT+CHLD=3\n");
    clcc = strstr(fake.sent, "AT+CLCC\n");
    assert_non_null(chld);
    assert_non_null(clcc);
    assert_true(chld < clcc);
    assert_null(strstr(fake.sent, "AT+CHUP"));
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);

    saw_normal = 0;
    clear_sent(&fake);
    queue_text(&fake, "\r\nNO CARRIER\r\n");
    info.call_state = 2;
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strstr(ev.text, "Normal") != NULL) {
            saw_normal = 1;
        }
        session_info_copy(modem, &info);
        if (saw_normal && info.call_state == 0) {
            break;
        }
    }
    assert_int_equal(saw_normal, 1);
    assert_int_equal(info.call_state, 0);
    assert_int_equal(info.connected, 1);
    assert_null(strstr(info.error, "Normal"));
    assert_non_null(strstr(fake.sent, "AT+CEER\n"));
    assert_int_equal(info.call_muted, 0);
    assert_int_equal(info.call_speaker_muted, 0);
    assert_int_equal(info.call_held, 0);
    if (computer) {
        uint8_t modem_frame[320];
        uint8_t disk[368];
        char path[SIM_PATH_MAX];
        int fd;
        int starts;
        ssize_t got;
        queue_text(&fake, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
        info.call_state = 2;
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            session_info_copy(modem, &info);
            if (info.call_state == 1) {
                break;
            }
        }
        assert_int_equal(info.call_state, 1);
        clear_sent(&fake);
        starts = fake.pcm_starts;
        memset(&req, 0, sizeof req);
        req.kind = REQ_VOICEMAIL;
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            session_info_copy(modem, &info);
            if (info.call_state == 2) {
                break;
            }
        }
        assert_int_equal(info.call_state, 2);
        queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            if (fake.pcm_starts > starts) {
                break;
            }
        }
        assert_true(fake.pcm_starts > starts);
        fake.pcm_mic_set = 1;
        fake.pcm_mic_sample = 20000;
        assert_int_equal(session_pcm_uplink(modem, NULL), 320);
        fill_le_frame(modem_frame, sizeof modem_frame, 1000);
        assert_int_equal(session_on_pcm(modem, modem_frame, 320), 320);
        assert_int_equal(le_sample_at(fake.pcm_played), 6000);
        clear_sent(&fake);
        memset(&req, 0, sizeof req);
        req.kind = REQ_HANGUP;
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            session_info_copy(modem, &info);
            if (info.call_state == 0) {
                break;
            }
        }
        assert_int_equal(info.call_state, 0);
        snprintf(path, sizeof path, "%s/voicemail/0-1.wav", vm_root);
        fd = open(path, O_RDONLY);
        assert_true(fd >= 0);
        got = read(fd, disk, sizeof disk);
        close(fd);
        assert_int_equal((int)got, 44 + 320);
        assert_memory_equal(disk + 44, modem_frame, 320);
        remove(path);
        snprintf(path, sizeof path, "%s/voicemail", vm_root);
        rmdir(path);
        rmdir(vm_root);
        fake.pcm_mic_set = 0;
    }
    session_free(modem);
}

static void session_forward_setup(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    int i;
    int saw = 0;
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    clear_sent(&fake);
    sim_copy(fake.inject, sizeof fake.inject, "\r\n+CCFC: 1,1,\"+15551212\"\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_FORWARD;
    req.n1 = 0;
    req.n2 = 3;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.connected = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "AT+CCFC=0,3,\"+15551212\",145\n") != NULL && info.connected) {
            saw = 1;
            break;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(info.connected, 1);

    clear_sent(&fake);
    fake.ccfc_error = 1;
    memset(&req, 0, sizeof req);
    req.kind = REQ_FORWARD;
    req.n1 = 0;
    req.n2 = 3;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    saw = 0;
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
            saw = 1;
        }
        session_info_copy(modem, &info);
        if (saw) {
            break;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(info.connected, 1);
    assert_non_null(strstr(fake.sent, "AT+CCFC=0,3,\"+15551212\",145\n"));
    session_free(modem);
}

static void session_radio(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    int i;
    int saw = 0;
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_non_null(strstr(fake.sent, "AT+CTZU=1\n"));
    assert_null(strstr(fake.sent, "AT+CFUN"));
    assert_null(strstr(fake.sent, "AT+CNMP"));

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_AIRPLANE;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "AT+CFUN=4\n") != NULL && info.radio_online == 0 && info.connected) {
            saw = 1;
            break;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.radio_online, 0);

    clear_sent(&fake);
    fake.radio_error = 1;
    memset(&req, 0, sizeof req);
    req.kind = REQ_AIRPLANE;
    req.n1 = 0;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    saw = 0;
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
            saw = 1;
        }
        session_info_copy(modem, &info);
        if (saw && strstr(fake.sent, "AT+CFUN=1\n") != NULL) {
            break;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.radio_online, 0);
    assert_non_null(strstr(fake.sent, "AT+CFUN=1\n"));

    fake.radio_error = 0;
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_IDENTITY;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.imei[0] = '\0';
    info.iccid[0] = '\0';
    info.clock[0] = '\0';
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.imei[0] != '\0' && info.iccid[0] != '\0' && info.clock[0] != '\0') {
            break;
        }
    }
    assert_string_equal(info.imei, "356789012345678");
    assert_string_equal(info.iccid, "89014103211118510720");
    assert_string_equal(info.clock, "24/12/05,12:00:00-20");
    assert_int_equal(info.connected, 1);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANDSET;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.cell[0] = '\0';
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "AT+CFUN?\n") != NULL && strstr(fake.sent, "AT+CNMP?\n") != NULL &&
            strstr(fake.sent, "AT+CPSI?\n") != NULL && info.cell[0] != '\0' && info.network_mode == 38 &&
            info.radio_online == 1) {
            break;
        }
    }
    assert_non_null(strstr(fake.sent, "AT+CFUN?\n"));
    assert_non_null(strstr(fake.sent, "AT+CNMP?\n"));
    assert_non_null(strstr(fake.sent, "AT+CPSI?\n"));
    assert_string_equal(info.cell, "LTE,Online,310-260");
    assert_int_equal(info.network_mode, 38);
    assert_int_equal(info.radio_online, 1);
    assert_int_equal(info.connected, 1);
    session_free(modem);
}

static void session_call_control(void **state) {
    (void)state;
    sim_alloc_reset();
    exercise_call_control(1);
    exercise_call_control(0);
}

static void test_session_picture_chat(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    store *db;
    sim_request req;
    session_event ev;
    session_info info;
    store_message messages[8];
    char dir[] = "/tmp/sim7600-picture-chat-sess-XXXXXX";
    char db_path[512];
    char gif[512];
    char err[160];
    int n = 0;
    int i;
    (void)state;
    sim_alloc_reset();
    assert_non_null(mkdtemp(dir));
    snprintf(db_path, sizeof db_path, "%s/one.sqlite3", dir);
    snprintf(gif, sizeof gif, "%s/tiny.gif", dir);
    write_gif(gif);
    db = store_open(db_path);
    assert_non_null(db);
    modem = boot_mms(&fake, &io, &cfg, db, dir);
    assert_string_equal(cfg.mmsc, "");
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_MMS;
    sim_copy(req.extra, sizeof req.extra, "+15551212");
    sim_copy(req.path, sizeof req.path, gif);
    sim_copy(req.text, sizeof req.text, "hello");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    err[0] = '\0';
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
            sim_copy(err, sizeof err, ev.text);
        }
        n = session_messages(modem, "+15551212", messages, 8);
        if (n >= 1 && strcmp(messages[n - 1].direction, "out") == 0 && strcmp(messages[n - 1].body, "hello") == 0 &&
            strcmp(messages[n - 1].status, "failed") == 0 && err[0] != '\0') {
            break;
        }
    }
    assert_true(n >= 1);
    assert_string_equal(messages[n - 1].direction, "out");
    assert_string_equal(messages[n - 1].body, "hello");
    assert_string_equal(messages[n - 1].status, "failed");
    assert_gif(messages[n - 1].image);
    assert_string_equal(err, "Set the MMSC address in Settings");
    assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    session_free(modem);
    n = store_messages(db, "+15551212", messages, 8);
    for (i = 0; i < n; i++) {
        if (messages[i].image[0] != '\0') {
            remove(messages[i].image);
        }
    }
    store_close(db);
    unlink(db_path);
    remove(gif);
    snprintf(gif, sizeof gif, "%s/pictures", dir);
    rmdir(gif);
    rmdir(dir);
    printf("picture in chat\n");
}

static void wait_fizz(session *modem, fake_io *fake, session_info *info) {
    int i;
    fake->now = 20000;
    info->apn[0] = '\0';
    for (i = 0; i < 40; i++) {
        session_event ev;
        session_poll(modem, &ev);
        session_info_copy(modem, info);
        if (strcmp(info->apn, "mobile.bm") == 0 && strcmp(info->mailbox, "+15551212") == 0) {
            break;
        }
    }
}

static void test_session_fizz(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    session_info info;
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    sim_copy(fake.cimi, sizeof fake.cimi, "302500123456789");
    sim_copy(fake.cops_line, sizeof fake.cops_line, "+COPS: 0,0,\"Fizz\",7");
    sim_copy(fake.csvm_line, sizeof fake.csvm_line, "+CSVM: 1,\"+15551212\",145");
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    assert_string_equal(cfg.apn, "");
    assert_string_equal(cfg.mmsc, "");
    assert_string_equal(cfg.mms_proxy, "");
    assert_string_equal(cfg.mailbox, "");
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    wait_fizz(modem, &fake, &info);
    assert_string_equal(info.apn, "mobile.bm");
    assert_string_equal(info.mmsc, "http://mms.mobile.bm");
    assert_string_equal(info.mms_proxy, "mmsproxy.mobile.bm:80");
    assert_string_equal(info.mailbox, "+15551212");
    assert_true(info.carrier_gen > 0);
    assert_int_equal(info.connected, 1);
    assert_non_null(strstr(fake.sent, "AT+CIMI\n"));
    assert_non_null(strstr(fake.sent, "AT+CSVM?\n"));
    assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    assert_null(strstr(fake.sent, "AT+CGDCONT"));
    assert_null(strstr(fake.sent, "AT+CFUN"));
    assert_null(strstr(fake.sent, "AT+CNMP"));

    config_init(&cfg);
    session_set_config(modem, &cfg);
    session_info_copy(modem, &info);
    assert_string_equal(info.apn, "mobile.bm");
    assert_string_equal(info.mmsc, "http://mms.mobile.bm");
    assert_string_equal(info.mms_proxy, "mmsproxy.mobile.bm:80");
    assert_string_equal(info.mailbox, "+15551212");
    session_free(modem);

    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.mmsc, sizeof cfg.mmsc, "http://example.test");
    sim_copy(cfg.mailbox, sizeof cfg.mailbox, "+15550000");
    clear_sent(&fake);
    fake.now = 0;
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    wait_fizz(modem, &fake, &info);
    assert_string_equal(info.apn, "mobile.bm");
    assert_string_equal(info.mms_proxy, "mmsproxy.mobile.bm:80");
    assert_string_equal(info.mmsc, "http://example.test");
    assert_string_equal(info.mailbox, "+15550000");
    assert_int_equal(info.connected, 1);
    assert_non_null(strstr(fake.sent, "AT+CIMI\n"));
    assert_non_null(strstr(fake.sent, "AT+CSVM?\n"));
    assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    session_free(modem);
    printf("fizz ready\n");
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_session_sms),
        cmocka_unit_test(session_plan_gaps),
        cmocka_unit_test(session_nmea_ingest),
        cmocka_unit_test(test_session_inhibit_canonical),
        cmocka_unit_test(test_session_mms),
        cmocka_unit_test(test_session_mms_send),
        cmocka_unit_test(session_call_control),
        cmocka_unit_test(session_forward_setup),
        cmocka_unit_test(session_radio),
        cmocka_unit_test(test_session_picture_chat),
        cmocka_unit_test(test_session_fizz),
        cmocka_unit_test(test_session_at_reset),
    };
    int rc = cmocka_run_group_tests(tests, NULL, NULL);
    if (rc == 0) {
        printf("fizz ready\n");
    }
    return rc;
}
