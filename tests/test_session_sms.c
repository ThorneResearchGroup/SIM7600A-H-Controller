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
