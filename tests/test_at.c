#include <cmocka.h>
#include <stdio.h>
#include <string.h>

#include "sim7600/alloc.h"
#include "sim7600/at.h"
#include "sim7600/modem.h"

sim_status manual_family(const char *family, const char *text, int confirmed, char *out, size_t n);

typedef struct {
    int64_t now;
    unsigned char rx[8192];
    size_t rx_len;
    size_t rx_pos;
    unsigned char tx[8192];
    size_t tx_len;
    int write_max;
    int fail_write;
    int fail_read;
    int extra_write;
    int extra_read;
} fake;

static int64_t fake_now(void *ctx) {
    return ((fake *)ctx)->now;
}

static int fake_write(void *ctx, int fd, const void *data, size_t n) {
    fake *f = ctx;
    size_t allow = n;
    (void)fd;
    if (f->fail_write) {
        f->fail_write = 0;
        return -1;
    }
    if (f->extra_write) {
        f->extra_write = 0;
        return (int)n + 5;
    }
    if (f->write_max == 0) {
        return 0;
    }
    if (f->write_max > 0 && (size_t)f->write_max < allow) {
        allow = (size_t)f->write_max;
    }
    memcpy(f->tx + f->tx_len, data, allow);
    f->tx_len += allow;
    return (int)allow;
}

static int fake_read(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    fake *f = ctx;
    size_t avail;
    (void)fd;
    (void)timeout_ms;
    if (f->fail_read) {
        f->fail_read = 0;
        return -1;
    }
    if (f->extra_read) {
        f->extra_read = 0;
        return (int)n + 5;
    }
    avail = f->rx_len - f->rx_pos;
    if (avail > n) {
        avail = n;
    }
    memcpy(data, f->rx + f->rx_pos, avail);
    f->rx_pos += avail;
    return (int)avail;
}

static void fake_init(fake *f, platform *io) {
    memset(f, 0, sizeof *f);
    f->write_max = -1;
    memset(io, 0, sizeof *io);
    io->ctx = f;
    io->mono_ms = fake_now;
    io->serial_write = fake_write;
    io->serial_read = fake_read;
}

static void push(fake *f, const void *data, size_t n) {
    memcpy(f->rx + f->rx_len, data, n);
    f->rx_len += n;
}

static void push_str(fake *f, const char *text) {
    push(f, text, strlen(text));
}

static at_engine *open_engine(fake *f, platform *io) {
    at_engine *at;
    fake_init(f, io);
    at = at_new(io);
    assert_non_null(at);
    at_bind(at, 3);
    return at;
}

static int pump(at_engine *at, at_event *ev) {
    int i;
    for (i = 0; i < 48; i++) {
        if (at_poll(at, ev) == 1) {
            return 1;
        }
    }
    return 0;
}

static void test_at_lifecycle(void **state) {
    fake f;
    platform io;
    platform bare;
    at_engine *at;
    at_event ev;
    char long_cmd[SIM_CMD_LEN + 2];
    (void)state;
    assert_null(at_new(NULL));
    sim_alloc_fail_from(0);
    fake_init(&f, &io);
    assert_null(at_new(&io));
    sim_alloc_reset();
    at_close(NULL);
    at_reset(NULL);
    at_bind(NULL, 1);
    at_set_transparent(NULL, 1);
    assert_int_equal(at_busy(NULL), 0);
    assert_int_equal(at_paused(NULL), 0);
    assert_int_equal(at_poll(NULL, &ev), -1);
    at = open_engine(&f, &io);
    assert_int_equal(at_poll(at, NULL), -1);
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(at_write(at, "Z", 1), SIM_BUSY);
    at_reset(at);
    at_bind(at, -1);
    assert_int_equal(at_poll(at, &ev), 0);
    at_bind(at, 3);
    assert_int_equal(at_poll(at, &ev), 0);
    assert_int_equal(at_command(NULL, "AT", 1000), SIM_ERR);
    assert_int_equal(at_command(at, NULL, 1000), SIM_ERR);
    assert_int_equal(at_command(at, "", 1000), SIM_ERR);
    assert_int_equal(at_command(at, "A\rT", 1000), SIM_ERR);
    assert_int_equal(at_command(at, "A\nT", 1000), SIM_ERR);
    memset(long_cmd, 'A', sizeof long_cmd);
    long_cmd[SIM_CMD_LEN] = '\0';
    assert_int_equal(at_command(at, long_cmd, 1000), SIM_ERR);
    long_cmd[SIM_CMD_LEN - 1] = '\0';
    assert_int_equal(at_command(at, long_cmd, 1000), SIM_OK);
    assert_int_equal(at_busy(at), 1);
    assert_int_equal(at_command(at, "AT", 1000), SIM_BUSY);
    at_reset(at);
    assert_int_equal(at_busy(at), 0);
    at_set_transparent(at, 1);
    assert_int_equal(at_paused(at), 1);
    assert_int_equal(at_command(at, "AT", 1000), SIM_BUSY);
    at_set_transparent(at, 0);
    assert_int_equal(at_paused(at), 0);
    assert_int_equal(at_command(at, "AT", -1), SIM_ERR);
    assert_int_equal(at_command(at, "AT", 180001), SIM_ERR);
    memset(&bare, 0, sizeof bare);
    bare.serial_write = fake_write;
    bare.serial_read = fake_read;
    bare.ctx = &f;
    at_close(at);
    at = at_new(&bare);
    at_bind(at, 3);
    assert_int_equal(at_command(at, "AT", 1000), SIM_ERR);
    at_close(at);
}

static void test_at_results(void **state) {
    fake f;
    platform io;
    at_engine *at;
    at_event ev;
    static const char *errors[] = {
        "ERROR",
        "BUSY",
        "NO ANSWER",
        "NO CARRIER",
        "NO DIALTONE",
        "COMMAND NOT SUPPORT",
        "CONNECT",
        "CONNECT 115200",
        "CONNECTED",
    };
    size_t i;
    (void)state;
    at = open_engine(&f, &io);
    push_str(&f, "AT\r\n \r\nOK\r\n");
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);
    assert_int_equal(at_busy(at), 0);
    assert_memory_equal(f.tx, "AT\r", 3);

    push_str(&f, "OK\n");
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    push_str(&f, "OK\r");
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    push_str(&f, "OK\rX\n");
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_URC);
    assert_string_equal(ev.text, "X");

    push_str(&f, "NO CARRIER\r\n");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_URC);
    assert_string_equal(ev.text, "NO CARRIER");

    for (i = 0; i < sizeof errors / sizeof errors[0]; i++) {
        char line[64];
        snprintf(line, sizeof line, "%s\r\n", errors[i]);
        push_str(&f, line);
        assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
        assert_int_equal(pump(at, &ev), 1);
        if (strcmp(errors[i], "CONNECTED") == 0) {
            assert_int_equal(ev.kind, AT_LINE);
            push_str(&f, "OK\r\n");
            assert_int_equal(pump(at, &ev), 1);
            assert_int_equal(ev.kind, AT_OK);
        } else if (strcmp(errors[i], "OK") == 0) {
            assert_int_equal(ev.kind, AT_OK);
        } else {
            assert_int_equal(ev.kind, AT_ERROR);
            assert_int_equal(ev.code, -1);
        }
    }
    at_close(at);
}

static void test_at_cme_and_urc(void **state) {
    fake f;
    platform io;
    at_engine *at;
    at_event ev;
    static const char *urcs[] = {
        "RING",
        "+CRING: VOICE",
        "+CLIP: \"1\",129",
        "+CMTI: \"SM\",1",
        "+CMT: \"1\",,4",
        "+CDS: 6",
        "+CDSI: \"SM\",3",
        "+CUSD: 1,\"hi\",15",
        "+RECEIVE,1,5",
        "+CIPRXGET: 1,0",
        "+IPD15",
        "+HTTPACTION: 0,200,10",
        "+FTPGET: 1,0",
        "+FTPPUT: 1,0",
    };
    static const struct {
        const char *line;
        int code;
    } cmes[] = {
        {"+CME ERROR: 10", 10},
        {"+CME ERROR:8", 8},
        {"+CME ERROR:  7", 7},
        {"+CME ERROR: 0", 0},
        {"+CMS ERROR: 500", 500},
        {"+CME ERROR:", -1},
        {"+CME ERROR:   ", -1},
        {"+CME ERROR: abc", -1},
        {"+CME ERROR: 12x", -1},
        {"+CME ERROR: -2", -1},
        {"+CME ERROR: 10000", -1},
        {"+CME ERROR: 999999999999999999999999999999", -1},
    };
    size_t i;
    char blob[1024];
    size_t used = 0;
    (void)state;
    at = open_engine(&f, &io);
    blob[0] = '\0';
    for (i = 0; i < sizeof urcs / sizeof urcs[0]; i++) {
        used += (size_t)snprintf(blob + used, sizeof blob - used, "%s\r\n", urcs[i]);
    }
    snprintf(blob + used, sizeof blob - used, "+CSQ: 15,99\r\nOK\r\n");
    push_str(&f, blob);
    assert_int_equal(at_command(at, "AT+CSQ", 1000), SIM_OK);
    for (i = 0; i < sizeof urcs / sizeof urcs[0]; i++) {
        assert_int_equal(pump(at, &ev), 1);
        assert_int_equal(ev.kind, AT_URC);
        assert_string_equal(ev.text, urcs[i]);
    }
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_LINE);
    assert_string_equal(ev.text, "+CSQ: 15,99");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    push_str(&f, "RING\r\n");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_URC);
    assert_string_equal(ev.text, "RING");

    for (i = 0; i < sizeof cmes / sizeof cmes[0]; i++) {
        char line[128];
        snprintf(line, sizeof line, "%s\r\n", cmes[i].line);
        push_str(&f, line);
        assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
        assert_int_equal(pump(at, &ev), 1);
        assert_int_equal(ev.kind, AT_ERROR);
        assert_int_equal(ev.code, cmes[i].code);
    }
    at_close(at);
}

static void test_at_prompt_payload_transparent(void **state) {
    fake f;
    platform io;
    at_engine *at;
    at_event ev;
    unsigned char body[200];
    unsigned char big[1025];
    unsigned char raw[200];
    size_t got;
    char pdu[8];
    (void)state;
    at = open_engine(&f, &io);
    push_str(&f, "\r\n> ");
    assert_int_equal(at_command(at, "AT+CMGS=4", 1000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_PROMPT);
    pdu[0] = 'A';
    pdu[1] = 'B';
    pdu[2] = 0x1a;
    assert_int_equal(at_payload(NULL, pdu, 3), SIM_ERR);
    assert_int_equal(at_payload(at, NULL, 3), SIM_ERR);
    assert_int_equal(at_payload(at, NULL, 0), SIM_OK);
    assert_int_equal(at_payload(at, pdu, 3), SIM_OK);
    push_str(&f, "\r\n+CMGS: 7\r\nOK\r\n");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_LINE);
    assert_string_equal(ev.text, "+CMGS: 7");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    f.tx_len = 0;
    push_str(&f, ">");
    assert_int_equal(at_command(at, "AT+CMGS=1", 1000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_PROMPT);
    at_reset(at);

    push_str(&f, ">X\r\n");
    assert_int_equal(at_command(at, "AT+CMGS=1", 1000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_PROMPT);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_LINE);
    assert_string_equal(ev.text, "X");
    push_str(&f, "OK\r\n");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    push_str(&f, "A>B\r\nOK\r\n");
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_LINE);
    assert_string_equal(ev.text, "A>B");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    push_str(&f, ">\r\n");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_URC);
    assert_string_equal(ev.text, ">");

    push_str(&f, "+HTTPREAD: 4\r\nWXYZOK\r\n");
    assert_int_equal(at_command(at, "AT+HTTPREAD", 1000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_LINE);
    assert_int_equal(at_want_payload(NULL, 4), SIM_ERR);
    assert_int_equal(at_want_payload(at, 4), SIM_OK);
    assert_int_equal(at_want_payload(at, 4), SIM_BUSY);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_PAYLOAD);
    assert_int_equal(ev.raw_len, 4);
    assert_int_equal(ev.code, 0);
    assert_memory_equal(ev.raw, "WXYZ", 4);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    memset(body, 'a', sizeof body);
    push(&f, body, 50);
    assert_int_equal(at_want_payload(at, 0), SIM_OK);
    assert_int_equal(at_want_payload(at, 200), SIM_OK);
    assert_int_equal(at_command(at, "AT", 1000), SIM_BUSY);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_DATA);
    assert_int_equal(ev.raw_len, 50);
    assert_int_equal(ev.code, 150);
    push(&f, body, 150);
    got = 0;
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_DATA);
    memcpy(raw, ev.raw, ev.raw_len);
    got = ev.raw_len;
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_PAYLOAD);
    assert_int_equal(ev.code, 0);
    memcpy(raw + got, ev.raw, ev.raw_len);
    got += ev.raw_len;
    assert_int_equal(got, 150);

    assert_int_equal(at_want_payload(at, 8u * 1024u * 1024u + 1u), SIM_ERR);
    at_set_transparent(at, 1);
    assert_int_equal(at_want_payload(at, 4), SIM_BUSY);
    push(&f, body, 20);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_DATA);
    assert_int_equal(ev.raw_len, 20);
    assert_int_equal(ev.code, -1);
    push(&f, body, 200);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_DATA);
    assert_int_equal(ev.raw_len, 128);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_DATA);
    assert_int_equal(ev.raw_len, 72);
    assert_int_equal(at_write(NULL, "+++", 3), SIM_ERR);
    assert_int_equal(at_write(at, NULL, 3), SIM_ERR);
    assert_int_equal(at_write(at, NULL, 0), SIM_OK);
    assert_int_equal(at_write(at, "+++", 3), SIM_OK);
    assert_memory_equal(f.tx + f.tx_len - 3, "+++", 3);
    at_set_transparent(at, 0);
    push_str(&f, "RING\r\n");
    assert_int_equal(pump(at, &ev), 1);
    assert_string_equal(ev.text, "RING");

    memset(big, 'B', sizeof big);
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(at_payload(at, big, 1024), SIM_OK);
    assert_int_equal(at_payload(at, big, 1025), SIM_TRUNCATED);
    at_close(at);
}

static void test_at_timeouts_and_io(void **state) {
    fake f;
    platform io;
    at_engine *at;
    at_event ev;
    char partial[] = "HEL";
    char huge[SIM_LINE_MAX + 8];
    size_t i;
    (void)state;
    at = open_engine(&f, &io);
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(at_poll(at, &ev), 0);
    assert_int_equal(at_busy(at), 1);
    f.now = 999;
    assert_int_equal(at_poll(at, &ev), 0);
    f.now = 1000;
    assert_int_equal(at_poll(at, &ev), 1);
    assert_int_equal(ev.kind, AT_TIMEOUT);
    assert_int_equal(at_busy(at), 0);

    push_str(&f, "OK\r\n");
    f.now = 5000;
    assert_int_equal(at_command(at, "AT", 0), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    push(&f, partial, 3);
    assert_int_equal(at_poll(at, &ev), 0);
    at_reset(at);
    push_str(&f, "LO\r\n");
    assert_int_equal(pump(at, &ev), 1);
    assert_string_equal(ev.text, "LO");

    push_str(&f, " \r");
    assert_int_equal(at_poll(at, &ev), 0);

    push_str(&f, "OK\r\n");
    f.write_max = 1;
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(at_poll(at, &ev), 0);
    assert_int_equal(at_poll(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);
    f.write_max = -1;
    assert_memory_equal(f.tx + f.tx_len - 3, "AT\r", 3);

    f.write_max = 0;
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    f.fail_write = 1;
    assert_int_equal(at_poll(at, &ev), 1);
    assert_int_equal(ev.kind, AT_IO);
    assert_int_equal(at_poll(at, &ev), 0);
    at_bind(at, 3);
    f.write_max = -1;

    f.extra_write = 1;
    assert_int_equal(at_command(at, "AT", 1000), SIM_ERR);
    assert_int_equal(at_busy(at), 0);
    at_bind(at, 3);

    f.write_max = 0;
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    f.write_max = -1;
    f.extra_write = 1;
    assert_int_equal(at_poll(at, &ev), 1);
    assert_int_equal(ev.kind, AT_IO);
    at_bind(at, 3);

    f.fail_write = 1;
    assert_int_equal(at_command(at, "AT", 1000), SIM_ERR);
    at_bind(at, 3);

    io.serial_write = NULL;
    assert_int_equal(at_command(at, "AT", 1000), SIM_ERR);
    io.serial_write = fake_write;

    at_close(at);
    at = at_new(&io);
    assert_int_equal(at_command(at, "AT", 1000), SIM_ERR);
    at_bind(at, 3);

    f.fail_read = 1;
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(at_poll(at, &ev), 1);
    assert_int_equal(ev.kind, AT_IO);
    assert_int_equal(at_write(at, "+++", 3), SIM_BUSY);
    assert_int_equal(at_command(at, "AT", 1000), SIM_ERR);
    at_bind(at, 3);

    f.extra_read = 1;
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(at_poll(at, &ev), 1);
    assert_int_equal(ev.kind, AT_IO);
    at_bind(at, 3);

    io.serial_read = NULL;
    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    assert_int_equal(at_poll(at, &ev), 1);
    assert_int_equal(ev.kind, AT_IO);
    assert_string_equal(ev.text, "read failed");
    assert_int_equal(at_poll(at, &ev), 0);
    io.serial_read = fake_read;
    at_bind(at, 3);

    f.write_max = 1;
    assert_int_equal(at_command(at, "AT", 50), SIM_OK);
    f.now = 10000;
    assert_int_equal(at_poll(at, &ev), 1);
    assert_int_equal(ev.kind, AT_TIMEOUT);
    f.write_max = -1;

    assert_int_equal(at_command(at, "AT", 1000), SIM_OK);
    f.write_max = 1;
    assert_int_equal(at_payload(at, "hello", 5), SIM_OK);
    assert_int_equal(at_payload(at, "x", 1), SIM_BUSY);
    f.write_max = -1;
    push_str(&f, "OK\r\n");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    assert_int_equal(at_payload(at, "x", 1), SIM_ERR);
    f.write_max = 1;
    assert_int_equal(at_write(at, "AB", 2), SIM_OK);
    assert_int_equal(at_write(at, "Z", 1), SIM_BUSY);
    f.write_max = -1;
    assert_int_equal(at_poll(at, &ev), 0);

    memset(huge, 'C', sizeof huge);
    memcpy(huge + SIM_LINE_MAX - 1, "\r\n", 2);
    push(&f, huge, SIM_LINE_MAX - 1 + 2);
    assert_int_equal(at_command(at, "AT", 5000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_LINE);
    assert_int_equal(strlen(ev.text), SIM_LINE_MAX - 1);
    push_str(&f, "OK\r\n");
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    memset(huge, 'D', SIM_LINE_MAX);
    huge[SIM_LINE_MAX] = '>';
    memcpy(huge + SIM_LINE_MAX + 1, "\r\nOK\r\n", 6);
    push(&f, huge, SIM_LINE_MAX + 1 + 6);
    assert_int_equal(at_command(at, "AT", 5000), SIM_OK);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_TRUNCATED);
    assert_int_equal(at_busy(at), 1);
    assert_int_equal(pump(at, &ev), 1);
    assert_int_equal(ev.kind, AT_OK);

    for (i = 0; i < 3; i++) {
        assert_int_equal(at_poll(at, &ev), 0);
    }
    at_close(at);
}

static void test_manual_family(void **state) {
    static const struct {
        const char *family;
        const char *command;
    } rows[] = {
        {"stk", "AT+STK?"},
        {"filesystem", "AT+FSLS"},
        {"tts", "AT+CTTS?"},
        {"record", "AT+CREC?"},
        {"ssl", "AT+CSSLCFG?"},
        {"sleep", "AT+CSCLK?"},
        {"band", "AT+CNBP?"},
        {"network", "AT+CNMP?"},
        {"clock", "AT+CCLK?"},
        {"firmware", "AT+CGMR"},
    };
    static const char *danger[] = {"AT+CRESET", "AT+CMGD=1", "AT+FSDEL=a", "AT+FSRMDIR=a", "AT+CPIN=\"0000\",\"1234\"",
                                   "AT+CPWD=\"SC\",\"0000\",\"1234\""};
    char out[SIM_CMD_LEN];
    char again[SIM_CMD_LEN];
    char via[64];
    sim_status st;
    size_t i;
    (void)state;
    assert_int_equal(manual_family("stk", NULL, 0, NULL, 8), SIM_ERR);
    assert_int_equal(manual_family("stk", NULL, 0, out, 0), SIM_ERR);
    for (i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        assert_int_equal(manual_family(rows[i].family, NULL, 0, out, sizeof out), SIM_OK);
        assert_string_equal(out, rows[i].command);
        assert_null(strstr(out, "CGMM"));
        assert_int_equal(manual_family(rows[i].family, "", 0, out, sizeof out), SIM_OK);
        assert_string_equal(out, rows[i].command);
    }
    assert_int_equal(manual_family("firmware", "AT+CGMR", 0, out, sizeof out), SIM_OK);
    assert_string_equal(out, "AT+CGMR");
    assert_int_equal(manual_family("firmware", "AT+CGMM", 1, out, sizeof out), SIM_DENIED);
    assert_string_equal(out, "");
    assert_int_equal(manual_family("dual-sim", "AT+CRESET", 1, out, sizeof out), SIM_UNSUPPORTED);
    assert_string_equal(out, "");
    assert_int_equal(manual_family("mqtt", NULL, 0, out, sizeof out), SIM_UNSUPPORTED);
    assert_int_equal(manual_family(NULL, NULL, 0, out, sizeof out), SIM_UNSUPPORTED);
    st = manual_family("stk", "AT+CRESET", 0, out, sizeof out);
    assert_int_equal(st, SIM_CONFIRM);
    assert_int_equal(st == SIM_OK, 0);
    assert_string_equal(out, "AT+CRESET");
    assert_int_equal(manual_family("stk", "AT+CRESET", 1, again, sizeof again), SIM_OK);
    assert_string_equal(again, out);
    assert_int_equal(manual_family("stk", "AT+CRESET", 2, out, sizeof out), SIM_CONFIRM);
    assert_string_equal(out, "AT+CRESET");
    for (i = 0; i < sizeof danger / sizeof danger[0]; i++) {
        assert_int_equal(manual_family("filesystem", danger[i], 0, out, sizeof out), SIM_CONFIRM);
        assert_string_equal(out, danger[i]);
        assert_int_equal(manual_family("filesystem", danger[i], 1, again, sizeof again), SIM_OK);
        assert_string_equal(again, danger[i]);
    }
    assert_int_equal(manual_family("stk", "AT+STK=1", 0, out, sizeof out), SIM_OK);
    assert_string_equal(out, "AT+STK=1");
    assert_int_equal(manual_family("stk", "AT+STGI", 0, out, sizeof out), SIM_OK);
    assert_int_equal(manual_family("filesystem", "AT+CFTRANRX", 0, out, sizeof out), SIM_OK);
    assert_int_equal(manual_family("tts", "AT+CDTAM=1", 0, out, sizeof out), SIM_OK);
    assert_int_equal(manual_family("record", "AT+CREC?", 0, out, sizeof out), SIM_OK);
    assert_int_equal(manual_family("ssl", "AT+CCHSSLCFG?", 0, out, sizeof out), SIM_OK);
    assert_int_equal(manual_family("sleep", "AT+CSCLK=0", 0, out, sizeof out), SIM_OK);
    assert_int_equal(manual_family("band", "AT+CNBP?", 0, out, sizeof out), SIM_OK);
    assert_int_equal(manual_family("stk", "AT+NOPE", 0, out, sizeof out), SIM_DENIED);
    assert_int_equal(manual_family("stk", "nope", 0, out, sizeof out), SIM_DENIED);
    assert_int_equal(manual_family("stk", "AT\r", 0, out, sizeof out), SIM_DENIED);
    assert_int_equal(manual_family("stk", "AT\n", 0, out, sizeof out), SIM_DENIED);
    assert_int_equal(manual_family("stk", "AT;", 0, out, sizeof out), SIM_DENIED);
    assert_int_equal(manual_family("stk", NULL, 0, out, 1), SIM_ERR);
    assert_int_equal(cnmp_command(38, via, sizeof via), SIM_OK);
    assert_int_equal(manual_family("network", "38", 0, out, sizeof out), SIM_OK);
    assert_string_equal(out, via);
    assert_int_equal(manual_family("network", "AT+CNMP?", 0, out, sizeof out), SIM_OK);
    assert_string_equal(out, "AT+CNMP?");
    assert_int_equal(manual_family("network", "AT+CNMP=14", 1, out, sizeof out), SIM_OK);
    assert_string_equal(out, "AT+CNMP=14");
    assert_int_equal(manual_family("network", "7", 0, out, sizeof out), SIM_DENIED);
    assert_int_equal(manual_family("network", "AT+CNMP=", 0, out, sizeof out), SIM_DENIED);
    assert_int_equal(manual_family("network", "AT+CRESET", 0, out, sizeof out), SIM_CONFIRM);
    assert_int_equal(manual_family("network", "AT+CRESET;", 0, out, sizeof out), SIM_DENIED);
    assert_int_equal(manual_family("clock", "AT+CCLK?", 0, out, sizeof out), SIM_OK);
    assert_string_equal(out, "AT+CCLK?");
    assert_int_equal(manual_family("clock", "+CCLK: \"24/12/05,12:00:00-20\"", 0, out, sizeof out), SIM_OK);
    assert_string_equal(out, "AT+CCLK?");
    assert_int_equal(manual_family("clock", "+CCLK: bad", 0, out, sizeof out), SIM_ERR);
    assert_int_equal(manual_family("clock", "AT+CRESET", 1, out, sizeof out), SIM_OK);
    assert_string_equal(out, "AT+CRESET");
    assert_int_equal(manual_family("clock", "AT+CRESET;", 0, out, sizeof out), SIM_DENIED);
    assert_int_equal(manual_family("clock", "AT+NOPE", 0, out, sizeof out), SIM_DENIED);
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_at_lifecycle),
        cmocka_unit_test(test_at_results),
        cmocka_unit_test(test_at_cme_and_urc),
        cmocka_unit_test(test_at_prompt_payload_transparent),
        cmocka_unit_test(test_at_timeouts_and_io),
        cmocka_unit_test(test_manual_family),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
