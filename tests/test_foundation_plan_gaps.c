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

void foundation_plan_gaps(void **state) {
    pdu_message msg;
    app_config cfg;
    sms_assembly box;
    char text[64];
    int indexes[10];
    int nindex = 0;
    int i;
    const char *eight =
        "004008915155212100040000000000000008050003AB0201DEAD";
    const char *wide =
        "00400891515521210004000000000000000906080412340302AABB";
    (void)state;
    assert_int_equal(pdu_decode(eight, &msg), SIM_OK);
    assert_int_equal(msg.alphabet, 8);
    assert_int_equal(msg.has_concat, 1);
    assert_string_equal(msg.text, "DEAD");
    assert_null(strstr(msg.text, "050003AB0201"));
    assert_int_equal(pdu_decode(wide, &msg), SIM_OK);
    assert_int_equal(msg.has_concat, 1);
    assert_int_equal(msg.ref, 0x1234);
    assert_int_equal(msg.total, 3);
    assert_int_equal(msg.seq, 2);
    assert_string_equal(msg.text, "AABB");
    assert_null(strstr(msg.text, "06080412340302"));
    config_init(&cfg);
    assert_int_equal(config_parse(&cfg, "apn_auth=0\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 0);
    assert_int_equal(config_parse(&cfg, "apn_auth=1\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 1);
    assert_int_equal(config_parse(&cfg, "apn_auth=2\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 2);
    assert_int_equal(config_parse(&cfg, "apn_auth=none\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 0);
    assert_int_equal(config_parse(&cfg, "apn_auth=pap\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 1);
    assert_int_equal(config_parse(&cfg, "apn_auth=chap\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 2);
    sms_assembly_init(&box);
    memset(&msg, 0, sizeof msg);
    msg.has_concat = 1;
    msg.total = 2;
    msg.seq = 1;
    sim_copy(msg.number, sizeof msg.number, "+15551212");
    sim_copy(msg.text, sizeof msg.text, "aa");
    for (i = 0; i < 16; i++) {
        msg.ref = i;
        assert_int_equal(sms_assemble(&box, &msg, i, text, sizeof text, indexes, &nindex), SMS_NEED);
    }
    msg.ref = 16;
    assert_int_equal(sms_assemble(&box, &msg, 16, text, sizeof text, indexes, &nindex), SMS_DROP);
    msg.ref = 0;
    msg.total = 3;
    assert_int_equal(sms_assemble(&box, &msg, 20, text, sizeof text, indexes, &nindex), SMS_DROP);
    msg.total = 2;
    msg.seq = 2;
    sim_copy(msg.text, sizeof msg.text, "bb");
    assert_int_equal(sms_assemble(&box, &msg, 21, text, sizeof text, indexes, &nindex), SMS_NEED);
}

