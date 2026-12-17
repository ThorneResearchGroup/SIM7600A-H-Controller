#define _XOPEN_SOURCE 700
#include <cmocka.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/chime.h"
#include "sim7600/config.h"
#include "sim7600/log.h"
#include "sim7600/mms.h"
#include "sim7600/session.h"
#include "sim7600/pdu.h"
#include "sim7600/sms.h"
#include "sim7600/str.h"
#include "sim7600/text.h"
#include "sim7600/store.h"
#include "sim7600/wav.h"

#include "foundation_fake.h"

#pragma message "mmsd send"

void test_mms_send(void **state) {
    static const uint8_t gif[] = {'G', 'I', 'F', '8', '9', 'a'};
    static const uint8_t okconf[] = {0x8C, 0x81, 0x98, 0x31, 0x00, 0x8D, 0x90, 0x92, 0x80};
    uint8_t bad[9];
    uint8_t pdu[1024];
    size_t n = 0;
    app_config cfg;
    app_config again;
    char text[4096];
    store *db;
    store_message messages[4];
    char dir[] = "/tmp/sim7600-mms-send-XXXXXX";
    char path[512];
    int64_t id = 0;
    char service[64];
    char interface[64];
    char method[32];
    (void)state;
    assert_int_equal(mms_send_request("+15551212", "hello", "/tmp/pic.gif", service, sizeof service, interface,
                                      sizeof interface, method, sizeof method),
                     SIM_OK);
    assert_string_equal(service, "org.ofono.mms");
    assert_string_equal(interface, "org.ofono.mms.Service");
    assert_string_equal(method, "SendMessage");
    assert_int_equal(mms_send_request("", "hello", "/tmp/pic.gif", service, sizeof service, interface, sizeof interface,
                                      method, sizeof method),
                     SIM_ERR);
    assert_int_equal(mms_build_send("+15551212", "", NULL, 0, MMS_IMG_NONE, pdu, sizeof pdu, &n), SIM_ERR);
    assert_int_equal(mms_build_send("+15551212", "hello", gif, sizeof gif, MMS_IMG_GIF, pdu, sizeof pdu, &n), SIM_OK);
    {
        uint8_t one[1];
        size_t one_n = 0;
        assert_int_equal(mms_build_send("+15551212", "hello", NULL, 0, MMS_IMG_NONE, one, 1, &one_n), SIM_TRUNCATED);
    }
    assert_true(n >= 2);
    assert_int_equal(pdu[0], 0x8C);
    assert_int_equal(pdu[1], 0x80);
    assert_true(contains_bytes(pdu, n, "+15551212/TYPE=PLMN", strlen("+15551212/TYPE=PLMN")));
    assert_true(contains_bytes(pdu, n, "hello", 5));
    assert_true(contains_bytes(pdu, n, "GIF89a", 6));
    assert_int_equal(mms_send_status(okconf, sizeof okconf), SIM_OK);
    memcpy(bad, okconf, sizeof okconf);
    bad[8] = 0x81;
    assert_int_equal(mms_send_status(bad, sizeof bad), SIM_ERR);
    assert_int_equal(mms_send_status(NULL, 0), SIM_ERR);
    config_init(&cfg);
    assert_string_equal(cfg.mmsc, "");
    assert_string_equal(cfg.mms_proxy, "");
    assert_int_equal(config_parse(&cfg, "baud=115200\n"), SIM_OK);
    assert_string_equal(cfg.mmsc, "");
    assert_string_equal(cfg.mms_proxy, "");
    sim_copy(cfg.mmsc, sizeof cfg.mmsc, "http://mmsc.example");
    sim_copy(cfg.mms_proxy, sizeof cfg.mms_proxy, "10.0.0.1:8080");
    assert_int_equal(config_format(&cfg, text, sizeof text), SIM_OK);
    config_init(&again);
    assert_int_equal(config_parse(&again, text), SIM_OK);
    assert_string_equal(again.mmsc, "http://mmsc.example");
    assert_string_equal(again.mms_proxy, "10.0.0.1:8080");
    assert_non_null(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/out.sqlite3", dir);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_outgoing_mms(db, "+15551212", "hello", "/tmp/pic.gif", "2026-01-01T00:00:00Z", &id),
                     SIM_OK);
    assert_true(id > 0);
    assert_int_equal(store_messages(db, "+15551212", messages, 4), 1);
    assert_string_equal(messages[0].body, "hello");
    assert_string_equal(messages[0].image, "/tmp/pic.gif");
    assert_string_equal(messages[0].direction, "out");
    assert_string_equal(messages[0].status, "sending");
    assert_int_equal(store_add_outgoing_mms(db, "+15551212", "", "/tmp/pic.gif", "2026-01-01T00:00:01Z", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 4), 2);
    assert_string_equal(messages[1].body, "Picture");
    assert_string_equal(messages[1].direction, "out");
    assert_string_equal(messages[1].status, "sending");
    store_close(db);
    remove(path);
    rmdir(dir);
    printf("mms send hello\n");
}

