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

#include "session_fake.h"

int64_t fake_now(void *ctx) {
    return ((fake_io *)ctx)->now;
}

void fake_iso(void *ctx, char *buf, size_t n) {
    (void)ctx;
    sim_copy(buf, n, "2026-01-01T00:00:00Z");
}

void queue_text(fake_io *fake, const char *text) {
    size_t n = strlen(text);
    if (fake->rx_len + n >= sizeof fake->rx) {
        return;
    }
    memcpy(fake->rx + fake->rx_len, text, n);
    fake->rx_len += n;
}

void queue_bytes(fake_io *fake, const void *data, size_t n) {
    if (fake->rx_len + n >= sizeof fake->rx) {
        return;
    }
    memcpy(fake->rx + fake->rx_len, data, n);
    fake->rx_len += n;
}

int plan_reply(fake_io *fake, const char *cmd) {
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

int prompt_command(fake_io *fake, const char *cmd) {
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

static int inject_held(const fake_io *fake) {
    if (strcmp(fake->inject, "cereg5") == 0) {
        return 1;
    }
    return strstr(fake->inject, "+NETOPEN:") != NULL;
}

void reply_for(fake_io *fake, const char *cmd) {
    if (fake->withhold_ok > 0) {
        fake->withhold_ok--;
        return;
    }
    if (fake->next_error) {
        fake->next_error = 0;
        queue_text(fake, "\r\nERROR\r\n");
        return;
    }
    if (strcmp(cmd, "AT+CNMI=2,2,0,1,0") == 0 && fake->cnmi_fail != 0) {
        queue_text(fake, "\r\n+CMS ERROR: Operation not supported\r\n");
        return;
    }
    if (strcmp(cmd, "AT+CNMI=2,2,0,2,0") == 0 && fake->cnmi_fail == 2) {
        queue_text(fake, "\r\n+CMS ERROR: Operation not supported\r\n");
        return;
    }
    if (fake->next_no_carrier) {
        fake->next_no_carrier = 0;
        queue_text(fake, "\r\nNO CARRIER\r\n");
        return;
    }
    if (strncmp(cmd, "AT+HTTPACTION=", 14) == 0) {
        int action = atoi(cmd + 14);
        char buf[96];
        if (fake->http_fail) {
            queue_text(fake, "\r\nERROR\r\n");
            return;
        }
        if (fake->http_mode == 6) {
            queue_text(fake, "\r\nOK\r\n");
            return;
        }
        if (fake->http_mode == 7) {
            snprintf(buf, sizeof buf, "\r\nOK\r\n\r\n+HTTPACTION: %d,404,0\r\n", action);
            queue_text(fake, buf);
            return;
        }
        snprintf(buf, sizeof buf, "\r\nOK\r\n\r\n+HTTPACTION: %d,200,10\r\n", action);
        queue_text(fake, buf);
        return;
    }
    if (strcmp(cmd, "AT+NETOPEN") == 0) {
        if (strstr(fake->inject, "+NETOPEN:") != NULL) {
            queue_text(fake, "\r\nOK\r\n");
            queue_text(fake, fake->inject);
            fake->inject[0] = '\0';
            return;
        }
        queue_text(fake, "\r\nOK\r\n\r\n+NETOPEN: 0\r\n");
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
        if (strcmp(fake->inject, "cereg5") == 0) {
            queue_text(fake, "\r\n+CEREG: 0,5\r\n\r\nOK\r\n");
        } else {
            queue_text(fake, "\r\n+CEREG: 0,1\r\n\r\nOK\r\n");
        }
    } else if (strncmp(cmd, "AT+CREG", 7) == 0) {
        if (strcmp(fake->inject, "cereg5") == 0) {
            queue_text(fake, "\r\n+CREG: 0,5\r\n\r\nOK\r\n");
            fake->inject[0] = '\0';
        } else {
            queue_text(fake, "\r\n+CREG: 0,1\r\n\r\nOK\r\n");
        }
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
    } else if (strcmp(cmd, "AT+CPCMFRM?") == 0) {
        if (fake->pcm_query_error) {
            queue_text(fake, "\r\nERROR\r\n");
        } else if (fake->pcm_frm_query == 1) {
            queue_text(fake, "\r\n+CPCMFRM: 1\r\n\r\nOK\r\n");
        } else if (fake->pcm_frm_query == 2) {
            queue_text(fake, "\r\n+CPCMFRM: 0\r\n\r\nOK\r\n");
        } else {
            queue_text(fake, "\r\nOK\r\n");
        }
    } else if (strncmp(cmd, "AT+CPCMBANDWIDTH=", 17) == 0) {
        if (fake->pcm_bw_error) {
            queue_text(fake, "\r\nERROR\r\n");
        } else {
            queue_text(fake, "\r\nOK\r\n");
        }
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
        if (fake->inject[0] != '\0' && !inject_held(fake)) {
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

int fake_open(void *ctx, const char *path, int baud, int *fd) {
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

void fake_close(void *ctx, int fd) {
    (void)ctx;
    (void)fd;
}

int fake_write(void *ctx, int fd, const void *data, size_t n) {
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
        {
            int frame_n = fake->pcm_rate == 16000 ? 640 : 320;
            if (fake->pcm_acc_n < frame_n) {
                int room = frame_n - fake->pcm_acc_n;
                int copy = (int)take < room ? (int)take : room;
                if (copy > 0) {
                    memcpy(fake->pcm_acc + fake->pcm_acc_n, data, (size_t)copy);
                    fake->pcm_acc_n += copy;
                }
            }
            fake->pcm_to_modem += (int)take;
            if ((int)take > fake->pcm_write_max) {
                fake->pcm_write_max = (int)take;
            }
            if (fake->pcm_acc_n == frame_n) {
                memcpy(fake->pcm_last, fake->pcm_acc, (size_t)frame_n);
                fake->pcm_last_n = frame_n;
                fake->pcm_acc_n = 0;
            }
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
            if (fake->inject[0] != '\0' && !inject_held(fake)) {
                queue_text(fake, fake->inject);
                fake->inject[0] = '\0';
            } else {
                queue_text(fake, "\r\n+CMGS: 7\r\n\r\nOK\r\n");
            }
        } else if (fake->acc_len + 1 < sizeof fake->acc) {
            fake->acc[fake->acc_len++] = (char)c;
        }
    }
    return (int)n;
}

int fake_read(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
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

int fake_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    (void)ctx;
    (void)argv;
    *pid = 42;
    *out_fd = 7;
    return 0;
}

int fake_read_fd(void *ctx, int fd, char *buf, size_t n) {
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

int fake_signal(void *ctx, int pid, int sig) {
    (void)ctx;
    (void)pid;
    (void)sig;
    return 0;
}

int fake_wait(void *ctx, int pid, int timeout_ms, int *status) {
    (void)ctx;
    (void)pid;
    (void)timeout_ms;
    if (status != NULL) {
        *status = 0;
    }
    return 0;
}

int fake_file_size(void *ctx, const char *path, int64_t *out) {
    struct stat st;
    (void)ctx;
    if (path == NULL || out == NULL || stat(path, &st) != 0) {
        return -1;
    }
    *out = (int64_t)st.st_size;
    return 0;
}

int fake_read_file(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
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

void arm_platform(platform *io, fake_io *fake) {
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

int list_has(const cmd_list *list, const char *text) {
    int i;
    for (i = 0; i < list->n; i++) {
        if (strstr(list->cmd[i], text) != NULL) {
            return 1;
        }
    }
    return 0;
}

void clear_sent(fake_io *fake) {
    fake->sent_len = 0;
    fake->sent[0] = '\0';
}

int pump_some(session *modem, int spins, session_event *hit, int kind, const char *text) {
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

void expect_now(session *modem, const sim_request *req, const char *text) {
    session_event ev;
    assert_int_equal(session_request(modem, req), SIM_OK);
    assert_int_equal(pump_some(modem, 30, &ev, EV_ERROR, text), 1);
    assert_string_equal(ev.text, text);
}

int fake_start_gnss(void *ctx, session *sess, int fd) {
    fake_io *fake = ctx;
    (void)sess;
    fake->gnss_starts++;
    fake->gnss_fd = fd;
    fake->gnss_fd_set = 1;
    return 0;
}

void fake_stop_gnss(void *ctx) {
    fake_io *fake = ctx;
    fake->gnss_stops++;
}

int fake_start_pcm(void *ctx, session *sess, int fd) {
    fake_io *fake = ctx;
    (void)sess;
    fake->pcm_starts++;
    fake->pcm_fd = fd;
    fake->pcm_fd_set = 1;
    return 0;
}

void fake_stop_pcm(void *ctx) {
    fake_io *fake = ctx;
    fake->pcm_stops++;
}

int fake_pcm_open(void *ctx, const char *playback, const char *capture, int rate_hz) {
    fake_io *fake = ctx;
    (void)playback;
    (void)capture;
    if (fake != NULL) {
        fake->pcm_rate = rate_hz;
    }
    return 0;
}

void fill_le_frame(uint8_t *data, size_t n, int sample) {
    size_t i;
    uint16_t bits = (uint16_t)(int16_t)sample;
    for (i = 0; i + 1 < n; i += 2) {
        data[i] = (uint8_t)(bits & 0xffu);
        data[i + 1] = (uint8_t)(bits >> 8);
    }
}

int le_sample_at(const uint8_t *data) {
    return (int16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

int fake_pcm_write(void *ctx, const void *data, size_t n) {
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

int fake_pcm_read_dev(void *ctx, void *data, size_t n) {
    fake_io *fake = ctx;
    {
        int frame_n = fake->pcm_rate == 16000 ? 640 : 320;
        if (data == NULL || (int)n != frame_n) {
            return -1;
        }
        if (fake->pcm_mic_set) {
            fill_le_frame(data, n, fake->pcm_mic_sample);
        } else {
            memset(data, 0x11, (size_t)frame_n);
        }
        fake->pcm_from_dev += frame_n;
        return frame_n;
    }
}

void fake_pcm_close(void *ctx) {
    (void)ctx;
}

session *boot_modem(fake_io *fake, platform *io, app_config *cfg, store *db, int *saw_data) {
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
