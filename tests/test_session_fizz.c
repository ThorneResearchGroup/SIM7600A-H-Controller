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

void test_session_fizz(void **state) {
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
