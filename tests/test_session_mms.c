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

const uint8_t mms_retrieve_body[] = {
    0x8C, 0x84, 0x98, '1',  0x00, 0x8D, 0x90, 0x96, 'h',  'e',  'l',  'l',  'o',  0x00, 0x84, 0xA3, 0x02, 0x01, 0x05, 0x83,
    'h',  'e',  'l',  'l',  'o',  0x01, 0x2B, 0x9D, 0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0x80, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x21, 0xF9, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x01, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3B};

int fake_mkdirs(void *ctx, const char *path, int mode) {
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

void test_session_mms(void **state) {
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

    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_OPEN;
    req.n1 = 0;
    req.n2 = 1;
    req.n3 = SOCKF_TRANSPARENT;
    sim_copy(req.extra, sizeof req.extra, "127.0.0.1");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int saw_error = 0;
        int saw_socket = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) != 1) {
                if (saw_error) {
                    break;
                }
                continue;
            }
            if (ev.kind == EV_SOCKET) {
                saw_socket = 1;
            }
            if (ev.kind == EV_ERROR && strcmp(ev.text, "Transparent mode is not available on this computer") == 0) {
                saw_error = 1;
            }
        }
        assert_int_equal(saw_error, 1);
        assert_int_equal(saw_socket, 0);
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);

    fake.http_mode = 1;
    fake.http_fail = 0;
    {
        char hello_path[512];
        char url[576];
        FILE *fp;
        snprintf(hello_path, sizeof hello_path, "%s/hello.txt", dir);
        fp = fopen(hello_path, "wb");
        assert_non_null(fp);
        assert_int_equal(fwrite("hello\nworld", 1, 11, fp), 11);
        fclose(fp);
        snprintf(url, sizeof url, "file://%s", hello_path);
        clear_sent(&fake);
        memset(&req, 0, sizeof req);
        req.kind = REQ_HTTP;
        sim_copy(req.name, sizeof req.name, "GET");
        sim_copy(req.extra, sizeof req.extra, url);
        assert_int_equal(session_request(modem, &req), SIM_OK);
        assert_int_equal(pump_some(modem, 80, &ev, EV_HTTP, NULL), 1);
        payload = session_payload(modem, &payload_n);
        assert_non_null(payload);
        assert_int_equal(payload_n, 11);
        assert_memory_equal(payload, "hello\nworld", 11);
        assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
        unlink(hello_path);
    }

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
    {
        int saw = 0;
        for (i = 0; i < 100; i++) {
            if (session_poll(modem, &ev) == 1 && strcmp(ev.text, "No network interface for the modem") == 0) {
                saw = 1;
            }
            if (saw && strstr(fake.sent, "AT$QCRMCALL=1,1\n") != NULL) {
                break;
            }
        }
        assert_int_equal(saw, 1);
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.data_up, 0);
    assert_int_equal(info.data_internal, 0);
    assert_non_null(strstr(fake.sent, "AT$QCRMCALL=1,1\n"));
    clear_sent(&fake);
    queue_cmt(&fake, hex);
    n = pump_new(modem, "Picture message", messages, 16, extra, sizeof extra, err, sizeof err, 40);
    assert_true(n > 0);
    assert_string_equal(messages[n - 1].body, "Picture message");
    assert_string_equal(err, "Could not read the picture message");
    assert_non_null(strstr(fake.sent, "AT+HTTPINIT\n"));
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

void test_session_mms_send(void **state) {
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
    assert_true(n >= 1);
    assert_string_equal(messages[n - 1].status, "failed");
    assert_string_equal(messages[n - 1].body, "hello");
    assert_string_equal(messages[n - 1].direction, "out");
    assert_gif(messages[n - 1].image);
    assert_string_equal(err, "MMS service is not available");
    assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    assert_null(strstr(fake.sent, "http://mmsc.example"));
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
    {
        int saw = 0;
        for (i = 0; i < 100; i++) {
            if (session_poll(modem, &ev) == 1 && strcmp(ev.text, "No network interface for the modem") == 0) {
                saw = 1;
            }
            if (saw && strstr(fake.sent, "AT$QCRMCALL=1,1\n") != NULL) {
                break;
            }
        }
        assert_int_equal(saw, 1);
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.data_up, 0);
    assert_int_equal(info.data_internal, 0);
    assert_non_null(strstr(fake.sent, "AT$QCRMCALL=1,1\n"));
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
    assert_string_equal(err, "MMS service is not available");
    assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.data_up, 0);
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
        if (n >= 1 && strcmp(messages[n - 1].status, "failed") == 0 && err[0] != '\0') {
            break;
        }
    }
    assert_string_equal(messages[n - 1].status, "failed");
    assert_string_equal(err, "MMS service is not available");
    assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
    assert_null(strstr(fake.sent, "AT+NETCLOSE\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.data_internal, 1);
    session_free(modem);

    modem = boot_mms(&fake, &io, &cfg, db, dir);
    bring_internal(modem, &fake);
    sim_copy(cfg.mail_smtp, sizeof cfg.mail_smtp, "127.0.0.1");
    cfg.mail_smtp_port = 1;
    sim_copy(cfg.mail_from, sizeof cfg.mail_from, "me@example.com");
    session_set_config(modem, &cfg);
    {
        char huge[512];
        int huge_fd;
        int saw = 0;
        snprintf(huge, sizeof huge, "%s/huge.bin", dir);
        huge_fd = open(huge, O_CREAT | O_TRUNC | O_WRONLY, 0600);
        assert_true(huge_fd >= 0);
        assert_int_equal(ftruncate(huge_fd, (off_t)SIM_STAGE_MAX + 1), 0);
        close(huge_fd);
        memset(&req, 0, sizeof req);
        req.kind = REQ_MAIL_SEND;
        sim_copy(req.extra, sizeof req.extra, "a@b.c");
        sim_copy(req.name, sizeof req.name, "Hi");
        sim_copy(req.text, sizeof req.text, "body");
        sim_copy(req.path, sizeof req.path, huge);
        assert_int_equal(session_request(modem, &req), SIM_OK);
        err[0] = '\0';
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
                sim_copy(err, sizeof err, ev.text);
                if (strcmp(err, "File is larger than the 5 MiB staging cap") == 0) {
                    saw = 1;
                    break;
                }
            }
        }
        assert_int_equal(saw, 1);
        assert_string_equal(err, "File is larger than the 5 MiB staging cap");
        session_info_copy(modem, &info);
        assert_int_equal(info.connected, 1);
        assert_int_equal(info.data_internal, 1);
        unlink(huge);
    }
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

void test_session_picture_chat(void **state) {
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
