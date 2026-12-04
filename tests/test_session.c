#define _XOPEN_SOURCE 700

#include <cmocka.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/session.h"
#include "sim7600/str.h"

typedef struct {
    int64_t now;
    char rx[16384];
    size_t rx_len;
    char acc[512];
    size_t acc_len;
    int reads;
    char saved_port[64];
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

static void reply_for(fake_io *fake, const char *cmd) {
    if (strcmp(cmd, "AT+CPIN?") == 0) {
        queue_text(fake, "\r\n+CPIN: READY\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CNUM") == 0) {
        queue_text(fake, "\r\n+CNUM: \"\",\"+15551212\",145\r\n\r\nOK\r\n");
    } else if (strcmp(cmd, "AT+CSQ") == 0) {
        queue_text(fake, "\r\n+CSQ: 18,0\r\n\r\nOK\r\n");
    } else if (strncmp(cmd, "AT+COPS", 7) == 0) {
        queue_text(fake, "\r\n+COPS: 0,0,\"TestNet\",7\r\n\r\nOK\r\n");
    } else if (strncmp(cmd, "AT+CEREG", 8) == 0) {
        queue_text(fake, "\r\n+CEREG: 0,1\r\n\r\nOK\r\n");
    } else if (strncmp(cmd, "AT+CREG", 7) == 0) {
        queue_text(fake, "\r\n+CREG: 0,1\r\n\r\nOK\r\n");
    } else if (strncmp(cmd, "AT+CMGS=", 8) == 0) {
        queue_text(fake, "\r\n> ");
    } else {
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
    *fd = 3;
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
    (void)fd;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)bytes[i];
        if (c == '\r') {
            fake->acc[fake->acc_len] = '\0';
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
    (void)fd;
    (void)timeout_ms;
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

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_session_sms),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
