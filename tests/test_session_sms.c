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

#include <sqlite3.h>

#include "session_fake.h"
#include "../src/core/session_internal.h"

void hold_sms(session *s, const char *note);
void sms_kick(session *s);
int submit_sms_part(session *s);
int store_load_sending(store *db, store_message *out, int max);
void store_sending_sql(const char *sql);
void send_first_cmgs(session *s);
int session_at_hold(const at_engine *at);
void session_at_clear(const at_engine *at);

static int count_at(const char *sent, const char *cmd) {
    int n = 0;
    const char *p = sent;
    size_t len;
    if (sent == NULL || cmd == NULL) {
        return 0;
    }
    len = strlen(cmd);
    while ((p = strstr(p, cmd)) != NULL) {
        n++;
        p += len;
    }
    return n;
}

#pragma message "cnmi fallback"

static void assert_cnmi_boot(int mode, int want_fallback) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    store *db;
    sim_request req;
    session_event ev;
    session_info info;
    char dir[] = "/tmp/sim7600-cnmi-XXXXXX";
    char db_path[256];
    int ready = 0;
    int spins;
    const char *pref;
    const char *fall;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    fake.cnmi_fail = mode;
    arm_platform(&io, &fake);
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
    for (spins = 0; spins < 400 && !ready; spins++) {
        int rc = session_poll(modem, &ev);
        session_info_copy(modem, &info);
        assert_null(strstr(info.error, "CMS"));
        assert_null(strstr(info.error, "Operation not supported"));
        if (rc == 1 && ev.kind == EV_DISCONNECTED) {
            fail_msg("cnmi disconnected: %s", ev.text);
        }
        if (rc == 1 && ev.kind == EV_READY) {
            ready = 1;
        }
    }
    assert_int_equal(ready, 1);
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_string_equal(info.error, "");
    pref = strstr(fake.sent, "AT+CNMI=2,1,0,1,0\n");
    fall = strstr(fake.sent, "AT+CNMI=2,1,0,2,0\n");
    assert_non_null(pref);
    if (want_fallback) {
        assert_non_null(fall);
        assert_true(fall > pref);
        assert_non_null(strstr(fall, "AT+CLIP=1\n"));
    } else {
        assert_null(fall);
    }
    session_free(modem);
    store_close(db);
}

void test_session_sms(void **state) {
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
    int not_sent = 0;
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
    assert_non_null(strstr(fake.sent, "AT+CNMI=2,1,0,1,0\n"));
    assert_null(strstr(fake.sent, "AT+CNMI=2,2,0,1,0\n"));
    assert_null(strstr(fake.sent, "AT+CNMI=2,1,0,2,0\n"));
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_SMS;
    sim_copy(req.text, sizeof req.text, "hello");
    sim_copy(req.extra, sizeof req.extra, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (spins = 0; spins < 200; spins++) {
        if (session_poll(modem, &ev) == 1 && strcmp(ev.text, "Message was not sent") == 0) {
            not_sent = 1;
        }
        i = session_messages(modem, "+15551212", messages, 4);
        if (i == 1 && strcmp(messages[0].status, "sent") == 0) {
            break;
        }
    }
    for (spins = 0; spins < 8; spins++) {
        if (session_poll(modem, &ev) == 1 && strcmp(ev.text, "Message was not sent") == 0) {
            not_sent = 1;
        }
    }
    assert_int_equal(not_sent, 0);
    assert_int_equal(session_messages(modem, "+15551212", messages, 4), 1);
    assert_string_equal(messages[0].status, "sent");
    assert_string_equal(messages[0].body, "hello");
    assert_string_equal(messages[0].refs, "7");

    {
        uint8_t frame[32];
        uint8_t sept[8];
        uint8_t packed[8];
        char pdu_hex[80];
        char cds[160];
        size_t nsept = 0;
        size_t npack = 0;
        int ids[32];
        int slot;
        memset(frame, 0, sizeof frame);
        frame[1] = 0x00;
        frame[2] = 0x08;
        frame[3] = 0x91;
        frame[4] = 0x51;
        frame[5] = 0x55;
        frame[6] = 0x00;
        frame[7] = 0x20;
        frame[10] = 0x42;
        frame[11] = 0x30;
        frame[12] = 0x51;
        frame[13] = 0x41;
        frame[14] = 0x03;
        frame[15] = 0x54;
        assert_int_equal(gsm7_from_utf8("hello", sept, sizeof sept, &nsept), SIM_OK);
        assert_int_equal(gsm7_pack(sept, nsept, packed, sizeof packed, &npack), SIM_OK);
        frame[17] = (uint8_t)npack;
        memcpy(frame + 18, packed, npack);
        assert_int_equal(hex_encode(frame, 18 + npack, pdu_hex, sizeof pdu_hex), SIM_OK);
        snprintf(fake.inject, sizeof fake.inject, "\r\n+CMT: ,%d\r\n%s\r\n", (int)(strlen(pdu_hex) / 2), pdu_hex);
        memset(&req, 0, sizeof req);
        req.kind = REQ_VOLUME;
        req.n1 = 3;
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 40; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550002", messages, 4) == 1) {
                break;
            }
        }
        assert_int_equal(session_messages(modem, "+15550002", messages, 4), 1);
        assert_string_equal(messages[0].direction, "in");
        assert_string_equal(messages[0].created, "2024-03-15T14:30:45Z");
        assert_string_equal(messages[0].body, "hello");

        {
            int n_out = session_messages(modem, "+15551212", messages, 4);
            int n_in = session_messages(modem, "+15550002", messages, 4);
            int saw = 0;
            snprintf(fake.inject, sizeof fake.inject, "\r\n+CMT: ,1\r\nzz\r\n");
            memset(&req, 0, sizeof req);
            req.kind = REQ_VOLUME;
            req.n1 = 3;
            assert_int_equal(session_request(modem, &req), SIM_OK);
            for (spins = 0; spins < 40; spins++) {
                if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR &&
                    strcmp(ev.text, "Could not decode the message") == 0) {
                    saw = 1;
                    break;
                }
            }
            assert_int_equal(saw, 1);
            assert_int_equal(session_messages(modem, "+15551212", messages, 4), n_out);
            assert_int_equal(session_messages(modem, "+15550002", messages, 4), n_in);
            assert_string_equal(messages[0].body, "hello");
            assert_string_equal(messages[0].direction, "in");
        }

        {
            char submit[2][400];
            int scount = 0;
            assert_int_equal(pdu_build_submits("+15550003", "hello", 0, submit, &scount), SIM_OK);
            snprintf(fake.inject, sizeof fake.inject, "\r\n+CMT: ,%d\r\n%s\r\n", (int)(strlen(submit[0]) / 2), submit[0]);
            memset(&req, 0, sizeof req);
            req.kind = REQ_VOLUME;
            req.n1 = 3;
            assert_int_equal(session_request(modem, &req), SIM_OK);
            for (spins = 0; spins < 30; spins++) {
                session_poll(modem, &ev);
            }
            assert_int_equal(session_messages(modem, "+15550003", messages, 4), 0);
        }

        memset(frame, 0, sizeof frame);
        frame[1] = 0x02;
        frame[2] = 0x07;
        frame[3] = 0x08;
        frame[4] = 0x91;
        frame[5] = 0x51;
        frame[6] = 0x55;
        frame[7] = 0x21;
        frame[8] = 0x21;
        frame[23] = 0x20;
        assert_int_equal(hex_encode(frame, 24, cds, sizeof cds), SIM_OK);
        snprintf(fake.inject, sizeof fake.inject, "\r\n+CDS: 24\r\n%s\r\n", cds);
        memset(&req, 0, sizeof req);
        req.kind = REQ_VOLUME;
        req.n1 = 3;
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 40; spins++) {
            session_poll(modem, &ev);
        }
        assert_int_equal(session_messages(modem, "+15551212", messages, 4), 1);
        assert_string_equal(messages[0].status, "sent");
        assert_string_equal(messages[0].refs, "7");
        assert_string_equal(messages[0].direction, "out");

        for (slot = 0; slot < 32; slot++) {
            modem->reports[slot].live = 1;
            modem->reports[slot].id = 500 + slot;
            sim_copy(modem->reports[slot].refs, sizeof modem->reports[slot].refs, "3");
            ids[slot] = modem->reports[slot].id;
        }
        memset(&req, 0, sizeof req);
        req.kind = REQ_SEND_SMS;
        sim_copy(req.text, sizeof req.text, "again");
        sim_copy(req.extra, sizeof req.extra, "+15550009");
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 200; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550009", messages, 4) == 1 && strcmp(messages[0].status, "sent") == 0) {
                break;
            }
        }
        assert_int_equal(session_messages(modem, "+15550009", messages, 4), 1);
        for (slot = 0; slot < 32; slot++) {
            assert_int_equal(modem->reports[slot].live, 1);
            assert_int_equal((int)modem->reports[slot].id, ids[slot]);
            assert_string_equal(modem->reports[slot].refs, "3");
        }
    }

    {
        int base = count_at(fake.sent, "AT+CMGS=");
        int saw_fail = 0;
        int queued = 0;
        sim_copy(fake.inject, sizeof fake.inject, "\r\n+CMS ERROR: 500\r\n");
        memset(&req, 0, sizeof req);
        req.kind = REQ_SEND_SMS;
        sim_copy(req.text, sizeof req.text, "nope");
        sim_copy(req.extra, sizeof req.extra, "+15550010");
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 200; spins++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "Message was not sent") == 0) {
                saw_fail = 1;
            }
            if (count_at(fake.sent, "AT+CMGS=") >= base + 1 && modem->phase == PH_WAIT && modem->script_n == 0 &&
                modem->act == ACT_SMS_SEND) {
                break;
            }
        }
        assert_int_equal(saw_fail, 0);
        assert_int_equal(session_messages(modem, "+15550010", messages, 4), 1);
        assert_string_equal(messages[0].status, "sending");
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base + 1);
        memset(&req, 0, sizeof req);
        req.kind = REQ_SEND_SMS;
        sim_copy(req.text, sizeof req.text, "later");
        sim_copy(req.extra, sizeof req.extra, "+15550011");
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 10; spins++) {
            session_poll(modem, &ev);
        }
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base + 1);
        assert_int_equal(session_messages(modem, "+15550011", messages, 4), 0);
        queued = 1;
        assert_int_equal(queued, 1);
        sim_copy(fake.inject, sizeof fake.inject, "\r\n+CMS ERROR: 38\r\n");
        fake.now = 15000;
        for (spins = 0; spins < 200; spins++) {
            if (session_poll(modem, &ev) == 1 && strcmp(ev.text, "Message was not sent") == 0) {
                saw_fail = 1;
            }
            if (count_at(fake.sent, "AT+CMGS=") >= base + 2 && modem->script_n == 0 && modem->phase == PH_WAIT) {
                break;
            }
        }
        assert_int_equal(saw_fail, 0);
        assert_int_equal(session_messages(modem, "+15550010", messages, 4), 1);
        assert_string_equal(messages[0].status, "sending");
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base + 2);
        fake.inject[0] = '\0';
        fake.now = 30000;
        for (spins = 0; spins < 200; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550010", messages, 4) == 1 && strcmp(messages[0].status, "sent") == 0) {
                break;
            }
        }
        assert_string_equal(messages[0].status, "sent");
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base + 3);
        for (spins = 0; spins < 200; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550011", messages, 4) == 1 && strcmp(messages[0].status, "sent") == 0) {
                break;
            }
        }
        assert_int_equal(session_messages(modem, "+15550011", messages, 4), 1);
        assert_string_equal(messages[0].status, "sent");
        base = count_at(fake.sent, "AT+CMGS=");
        fake.now = 90000;
        for (spins = 0; spins < 30; spins++) {
            session_poll(modem, &ev);
        }
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base);
        assert_string_equal(messages[0].status, "sent");
    }

    {
        int base = count_at(fake.sent, "AT+CMGS=");
        sim_copy(fake.inject, sizeof fake.inject, "\r\n+CME ERROR: 10\r\n");
        memset(&req, 0, sizeof req);
        req.kind = REQ_SEND_SMS;
        sim_copy(req.text, sizeof req.text, "cme");
        sim_copy(req.extra, sizeof req.extra, "+15550012");
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 80; spins++) {
            session_poll(modem, &ev);
            if (count_at(fake.sent, "AT+CMGS=") >= base + 1 && modem->script_n == 0 && modem->phase == PH_WAIT) {
                break;
            }
        }
        assert_int_equal(session_messages(modem, "+15550012", messages, 4), 1);
        assert_string_equal(messages[0].status, "sending");
        fake.inject[0] = '\0';
        fake.now = 120000;
        for (spins = 0; spins < 200; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550012", messages, 4) == 1 && strcmp(messages[0].status, "sent") == 0) {
                break;
            }
        }
        assert_string_equal(messages[0].status, "sent");
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base + 2);
    }

    {
        int base = count_at(fake.sent, "AT+CMGS=");
        sim_copy(fake.inject, sizeof fake.inject, "\r\nOK\r\n");
        memset(&req, 0, sizeof req);
        req.kind = REQ_SEND_SMS;
        sim_copy(req.text, sizeof req.text, "bare");
        sim_copy(req.extra, sizeof req.extra, "+15550013");
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 80; spins++) {
            session_poll(modem, &ev);
            if (count_at(fake.sent, "AT+CMGS=") >= base + 1 && modem->script_n == 0 && modem->phase == PH_WAIT) {
                break;
            }
        }
        assert_int_equal(session_messages(modem, "+15550013", messages, 4), 1);
        assert_string_equal(messages[0].status, "sending");
        fake.inject[0] = '\0';
        fake.now = 150000;
        for (spins = 0; spins < 200; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550013", messages, 4) == 1 && strcmp(messages[0].status, "sent") == 0) {
                break;
            }
        }
        assert_string_equal(messages[0].status, "sent");
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base + 2);
    }

    {
        int base = count_at(fake.sent, "AT+CMGS=");
        char long_text[220];
        memset(long_text, 'a', 200);
        long_text[200] = '\0';
        fake.inject[0] = '\0';
        memset(&req, 0, sizeof req);
        req.kind = REQ_SEND_SMS;
        sim_copy(req.text, sizeof req.text, long_text);
        sim_copy(req.extra, sizeof req.extra, "+15550014");
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 200; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550014", messages, 4) == 1 && strcmp(messages[0].status, "sent") == 0) {
                break;
            }
        }
        assert_string_equal(messages[0].status, "sent");
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base + 2);
        base = count_at(fake.sent, "AT+CMGS=");
        fake.now += 15000;
        for (spins = 0; spins < 20; spins++) {
            session_poll(modem, &ev);
        }
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base);
    }

    {
        int base = count_at(fake.sent, "AT+CMGS=");
        fake.inject[0] = '\0';
        memset(&req, 0, sizeof req);
        req.kind = REQ_SEND_SMS;
        sim_copy(req.text, sizeof req.text, "split");
        sim_copy(req.extra, sizeof req.extra, "+15550015");
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 40; spins++) {
            session_poll(modem, &ev);
            if (modem->payload_sent == 1 && modem->act == ACT_SMS_SEND) {
                break;
            }
        }
        assert_int_equal(modem->payload_sent, 1);
        modem->sms_parts = 2;
        modem->sms_hex[1][0] = 'A';
        modem->sms_hex[1][1] = 'A';
        modem->sms_hex[1][2] = '\0';
        for (spins = 0; spins < 40; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550015", messages, 4) == 1 && strcmp(messages[0].status, "failed") == 0) {
                break;
            }
        }
        assert_int_equal(session_messages(modem, "+15550015", messages, 4), 1);
        assert_string_equal(messages[0].status, "failed");
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base + 1);
    }

    {
        int base = count_at(fake.sent, "AT+CMGS=");
        sim_copy(fake.inject, sizeof fake.inject, "\r\n+CMGS: 9\r\nERROR\r\n");
        memset(&req, 0, sizeof req);
        req.kind = REQ_SEND_SMS;
        sim_copy(req.text, sizeof req.text, "refed");
        sim_copy(req.extra, sizeof req.extra, "+15550016");
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 80; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550016", messages, 4) == 1 && strcmp(messages[0].status, "sent") == 0) {
                break;
            }
        }
        assert_string_equal(messages[0].status, "sent");
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base + 1);
        base = count_at(fake.sent, "AT+CMGS=");
        fake.inject[0] = '\0';
        fake.now += 20000;
        for (spins = 0; spins < 20; spins++) {
            session_poll(modem, &ev);
        }
        assert_int_equal(count_at(fake.sent, "AT+CMGS="), base);
    }

    {
        int base = count_at(fake.sent, "AT+CMGS=");
        sim_copy(fake.inject, sizeof fake.inject, "\r\n+CMS ERROR: 21\r\n");
        memset(&req, 0, sizeof req);
        req.kind = REQ_SEND_SMS;
        sim_copy(req.text, sizeof req.text, "drop");
        sim_copy(req.extra, sizeof req.extra, "+15550017");
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 80; spins++) {
            session_poll(modem, &ev);
            if (count_at(fake.sent, "AT+CMGS=") >= base + 1 && modem->script_n == 0 && modem->act == ACT_SMS_SEND) {
                break;
            }
        }
        assert_int_equal(session_messages(modem, "+15550017", messages, 4), 1);
        assert_string_equal(messages[0].status, "sending");
        fake.inject[0] = '\0';
        drop_link(modem, "Modem link failed");
        assert_int_equal(session_messages(modem, "+15550017", messages, 4), 1);
        assert_string_equal(messages[0].status, "sending");
        fake.now += 1000;
        memset(&req, 0, sizeof req);
        req.kind = REQ_RETRY;
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (spins = 0; spins < 800; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550017", messages, 4) == 1 && strcmp(messages[0].status, "sent") == 0) {
                break;
            }
        }
        assert_string_equal(messages[0].status, "sent");
        assert_true(count_at(fake.sent, "AT+CMGS=") > base + 1);
    }

    {
        store_message row;
        store_message rows[2];
        int64_t (*kept_mono)(void *);
        store *kept_db;
        sms_kick(NULL);
        hold_sms(modem, NULL);
        hold_sms(modem, "");
        kept_mono = modem->io.mono_ms;
        modem->io.mono_ms = NULL;
        hold_sms(modem, "CMS 1");
        modem->io.mono_ms = kept_mono;
        assert_int_equal(submit_sms_part(modem), -1);
        modem->sms_part = 0;
        modem->sms_parts = 0;
        assert_int_equal(submit_sms_part(modem), -1);
        modem->sms_part = SIM_PARTS_MAX;
        modem->sms_parts = SIM_PARTS_MAX + 1;
        assert_int_equal(submit_sms_part(modem), -1);
        modem->sms_part = 0;
        modem->sms_parts = 1;
        modem->sms_hex[0][0] = 'A';
        modem->sms_hex[0][1] = 'A';
        modem->sms_hex[0][2] = '\0';
        assert_int_equal(submit_sms_part(modem), -1);
        session_at_hold(NULL);
        session_at_clear(modem->at);
        session_at_hold(modem->at);
        modem->phase = PH_READY;
        modem->act = ACT_NONE;
        modem->pin_wait = 1;
        modem->info.connected = 1;
        modem->info.paused = 0;
        modem->sms_id = 0;
        sms_kick(modem);
        modem->pin_wait = 0;
        modem->info.paused = 1;
        sms_kick(modem);
        modem->info.paused = 0;
        modem->info.connected = 0;
        sms_kick(modem);
        modem->info.connected = 1;
        modem->act = ACT_STATUS;
        sms_kick(modem);
        modem->act = ACT_NONE;
        modem->phase = PH_BACKOFF;
        sms_kick(modem);
        modem->phase = PH_READY;
        modem->catch_sms = 1;
        sms_kick(modem);
        modem->catch_sms = 0;
        modem->sync_step = 3;
        sms_kick(modem);
        modem->sync_step = 0;
        modem->inbox_n = 1;
        sms_kick(modem);
        modem->inbox_n = 0;
        modem->del_n = 1;
        sms_kick(modem);
        modem->del_n = 0;
        modem->req_count = 1;
        sms_kick(modem);
        modem->req_count = 0;
        assert_int_equal(at_command(modem->at, "AT", 1000), SIM_OK);
        sms_kick(modem);
        for (spins = 0; spins < 8; spins++) {
            session_poll(modem, &ev);
        }
        go_ready(modem);
        modem->phase = PH_WAIT;
        modem->act = ACT_SMS_SEND;
        modem->script_n = 1;
        sms_kick(modem);
        modem->script_n = 0;
        modem->phase = PH_READY;
        sms_kick(modem);
        modem->phase = PH_WAIT;
        modem->act = ACT_SMS_SEND;
        modem->script_n = 0;
        modem->info.paused = 1;
        modem->backoff_until = 1;
        sms_kick(modem);
        modem->info.paused = 0;
        assert_int_equal(at_command(modem->at, "AT", 1000), SIM_OK);
        modem->phase = PH_WAIT;
        modem->act = ACT_SMS_SEND;
        modem->script_n = 0;
        modem->backoff_until = fake.now + 15000;
        sms_kick(modem);
        for (spins = 0; spins < 8; spins++) {
            session_poll(modem, &ev);
        }
        go_ready(modem);
        modem->phase = PH_WAIT;
        modem->act = ACT_SMS_SEND;
        modem->script_n = 0;
        modem->info.paused = 0;
        modem->backoff_until = 0;
        modem->sms_id = 0;
        sms_kick(modem);
        modem->backoff_until = fake.now + 15000;
        sms_kick(modem);
        modem->io.mono_ms = NULL;
        modem->backoff_until = 1;
        sms_kick(modem);
        modem->io.mono_ms = kept_mono;
        modem->sms_part = -1;
        modem->sms_parts = 1;
        modem->sms_id = 0;
        modem->backoff_until = 1;
        sms_kick(modem);
        go_ready(modem);
        modem->phase = PH_READY;
        modem->act = ACT_NONE;
        modem->info.connected = 1;
        modem->pin_wait = 0;
        modem->info.paused = 0;
        modem->catch_sms = 0;
        modem->sync_step = 0;
        modem->inbox_n = 0;
        modem->del_n = 0;
        modem->req_count = 0;
        modem->sms_id = -1;
        modem->sms_part = 0;
        modem->sms_parts = 0;
        sms_kick(modem);
        modem->sms_id = 4;
        modem->sms_part = -1;
        modem->sms_parts = 1;
        sms_kick(modem);
        modem->sms_id = 4;
        modem->sms_part = 0;
        modem->sms_parts = 0;
        sms_kick(modem);
        modem->sms_id = 4;
        modem->sms_part = SIM_PARTS_MAX;
        modem->sms_parts = SIM_PARTS_MAX + 1;
        sms_kick(modem);
        modem->sms_id = 4;
        modem->sms_part = 0;
        modem->sms_parts = 1;
        modem->sms_hex[0][0] = '\0';
        sms_kick(modem);
        kept_db = modem->db;
        modem->db = NULL;
        modem->sms_id = 0;
        sms_kick(modem);
        assert_int_equal((int)modem->sms_id, -1);
        modem->db = kept_db;
        modem->sms_id = 0;
        sim_alloc_fail_from(0);
        sms_kick(modem);
        sim_alloc_reset();
        assert_int_equal((int)modem->sms_id, 0);
        assert_int_equal(store_load_sending(NULL, &row, 1), -1);
        assert_int_equal(store_load_sending(db, NULL, 1), -1);
        assert_int_equal(store_load_sending(db, &row, 0), -1);
        assert_int_equal(store_add_message(db, "+15550018", "out", "", "2026-01-01T00:00:00Z", "sending", 1, "", NULL),
                         SIM_OK);
        assert_int_equal(store_add_message(db, "+15550019", "in", "hi", "2026-01-01T00:00:00Z", "received", 1, "", NULL),
                         SIM_OK);
        assert_int_equal(store_add_outgoing_mms(db, "+15550020", "pic", "pic.gif", "2026-01-01T00:00:00Z", NULL), SIM_OK);
        modem->sms_id = 0;
        modem->phase = PH_READY;
        modem->act = ACT_NONE;
        sms_kick(modem);
        assert_int_equal((int)modem->sms_id, -1);
        assert_int_equal(store_add_message(db, "+15550021", "out", "go", "2026-01-01T00:00:01Z", "sending", 1, "", NULL),
                         SIM_OK);
        assert_true(store_load_sending(db, rows, 1) == 1);
        assert_true(store_load_sending(db, rows, 2) >= 1);
        modem->sms_id = 0;
        sms_kick(modem);
        for (spins = 0; spins < 80; spins++) {
            session_poll(modem, &ev);
            if (session_messages(modem, "+15550021", messages, 4) == 1 && strcmp(messages[0].status, "sent") == 0) {
                break;
            }
        }
        assert_string_equal(messages[0].status, "sent");
        {
            sqlite3 *raw = NULL;
            assert_int_equal(sqlite3_open(db_path, &raw), SQLITE_OK);
            assert_int_equal(sqlite3_exec(raw, "DROP TABLE messages", NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(raw);
        }
        modem->sms_id = 0;
        modem->phase = PH_READY;
        modem->act = ACT_NONE;
        modem->info.connected = 1;
        modem->pin_wait = 0;
        modem->info.paused = 0;
        modem->catch_sms = 0;
        modem->sync_step = 0;
        modem->inbox_n = 0;
        modem->del_n = 0;
        modem->req_count = 0;
        sms_kick(modem);
        assert_int_equal((int)modem->sms_id, 0);
        store_sending_sql(NULL);
        store_sending_sql("");
        store_sending_sql("NOT SQL");
        assert_int_equal(store_load_sending(db, &row, 1), -1);
        store_sending_sql(NULL);
        go_ready(modem);
        modem->phase = PH_READY;
        modem->act = ACT_NONE;
        modem->info.connected = 1;
        modem->pin_wait = 0;
        modem->info.paused = 0;
        modem->catch_sms = 0;
        modem->sync_step = 0;
        modem->inbox_n = 0;
        modem->del_n = 0;
        modem->req_count = 0;
        modem->sms_id = 9;
        modem->sms_parts = 1;
        modem->sms_part = 0;
        sim_copy(modem->sms_hex[0], sizeof modem->sms_hex[0], "AA");
        sms_kick(modem);
        modem->sms_parts = 1;
        modem->sms_id = 0;
        sim_copy(modem->sms_hex[0], sizeof modem->sms_hex[0], "AA");
        send_first_cmgs(modem);
        modem->sms_id = -1;
        go_ready(modem);
    }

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
    assert_cnmi_boot(1, 1);
    assert_cnmi_boot(2, 1);
    printf("ready sms stays sent\n");
    fflush(stdout);
}

static void unread_deliver(char *hex, size_t n) {
    uint8_t frame[32];
    uint8_t sept[8];
    uint8_t packed[8];
    size_t nsept = 0;
    size_t npack = 0;
    memset(frame, 0, sizeof frame);
    frame[1] = 0x00;
    frame[2] = 0x08;
    frame[3] = 0x91;
    frame[4] = 0x51;
    frame[5] = 0x55;
    frame[6] = 0x00;
    frame[7] = 0x20;
    frame[10] = 0x42;
    frame[11] = 0x30;
    frame[12] = 0x51;
    frame[13] = 0x41;
    frame[14] = 0x03;
    frame[15] = 0x54;
    assert_int_equal(gsm7_from_utf8("hello", sept, sizeof sept, &nsept), SIM_OK);
    assert_int_equal(gsm7_pack(sept, nsept, packed, sizeof packed, &npack), SIM_OK);
    frame[17] = (uint8_t)npack;
    memcpy(frame + 18, packed, npack);
    assert_int_equal(hex_encode(frame, 18 + npack, hex, n), SIM_OK);
}

static int pump_sync(session *modem, int spins) {
    int i;
    int syncs = 0;
    for (i = 0; i < spins && syncs < 1; i++) {
        session_event ev;
        if (session_poll(modem, &ev) != 1) {
            continue;
        }
        if (ev.kind == EV_DISCONNECTED) {
            fail_msg("disconnected: %s", ev.text);
        }
        if (ev.kind == EV_ERROR) {
            fail_msg("error: %s", ev.text);
        }
        if (ev.kind == EV_REFRESH && strcmp(ev.text, "SMS sync finished") == 0) {
            syncs++;
        }
    }
    return syncs;
}

void test_offline_sms(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    store *db;
    sim_request req;
    store_message messages[4];
    char dir[] = "/tmp/sim7600-offline-XXXXXX";
    char db_path[256];
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    unread_deliver(fake.unread, sizeof fake.unread);
    arm_platform(&io, &fake);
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
    assert_int_equal(pump_sync(modem, 800), 1);
    assert_int_equal(session_messages(modem, "+15550002", messages, 4), 1);
    assert_string_equal(messages[0].direction, "in");
    assert_string_equal(messages[0].body, "hello");
    assert_string_equal(messages[0].created, "2024-03-15T14:30:45Z");
    memset(&req, 0, sizeof req);
    req.kind = REQ_RETRY;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_sync(modem, 800), 1);
    assert_int_equal(session_messages(modem, "+15550002", messages, 4), 1);
    assert_string_equal(messages[0].body, "hello");
    assert_string_equal(messages[0].created, "2024-03-15T14:30:45Z");
    assert_non_null(strstr(fake.sent, "AT+CNMI=2,1,0,1,0\n"));
    assert_null(strstr(fake.sent, "AT+CNMI=2,2,0,1,0\n"));
    assert_non_null(strstr(fake.sent, "AT+CMGL=0\n"));
    assert_non_null(strstr(fake.sent, "AT+CPMS=\"ME\",\"ME\",\"ME\"\n"));
    assert_non_null(strstr(fake.sent, "AT+CPMS=\"SM\",\"SM\",\"SM\"\n"));
    assert_non_null(strstr(fake.sent, "AT+CMGD=3\n"));
    assert_null(strstr(fake.sent, "AT+CMGD=8\n"));
    session_free(modem);
    store_close(db);
    printf("offline sms stored\n");
}
