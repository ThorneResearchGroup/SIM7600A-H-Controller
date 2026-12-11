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

void test_pdu_and_sms(void **state) {
    uint8_t sept[32];
    uint8_t packed[32];
    size_t n = 0;
    size_t packed_n = 0;
    char text[64];
    sms_plan comp;
    char hex[10][400];
    int count = 0;
    pdu_message msg;
    sms_assembly box;
    int indexes[10];
    int nindex = 0;
    char refs[64];
    char status[16];
    int mrs[2];
    char long_text[200];
    (void)state;
    assert_int_equal(gsm7_from_utf8(NULL, sept, sizeof sept, &n), SIM_ERR);
    assert_int_equal(gsm7_from_utf8("hello", sept, sizeof sept, &n), SIM_OK);
    assert_int_equal(n, 5);
    assert_int_equal(gsm7_pack(sept, n, packed, sizeof packed, &packed_n), SIM_OK);
    assert_int_equal(packed_n, 5);
    assert_int_equal(packed[0], 0xE8);
    assert_int_equal(gsm7_to_utf8(sept, n, text, sizeof text), SIM_OK);
    assert_string_equal(text, "hello");
    assert_int_equal(gsm7_can("hello"), 1);
    assert_int_equal(gsm7_can("你"), 0);
    assert_int_equal(gsm7_can(NULL), 0);
    assert_int_equal(gsm7_from_utf8("€", sept, sizeof sept, &n), SIM_OK);
    assert_int_equal(n, 2);
    assert_int_equal(sept[0], 0x1B);
    assert_int_equal(gsm7_to_utf8(sept, 2, text, sizeof text), SIM_OK);
    assert_string_equal(text, "€");
    sept[0] = 0x1B;
    assert_int_equal(gsm7_to_utf8(sept, 1, text, sizeof text), SIM_OK);
    sept[0] = 0x1B;
    sept[1] = 0x01;
    assert_int_equal(gsm7_to_utf8(sept, 2, text, sizeof text), SIM_OK);
    assert_int_equal(gsm7_from_utf8("\xff", sept, sizeof sept, &n), SIM_DENIED);
    assert_int_equal(gsm7_from_utf8("hello", sept, 2, &n), SIM_TRUNCATED);
    assert_int_equal(gsm7_pack(sept, 1, packed, 0, &packed_n), SIM_TRUNCATED);
    assert_int_equal(gsm7_unpack(packed, 0, 1, sept, sizeof sept), SIM_TRUNCATED);
    assert_int_equal(sms_compose(NULL, &comp), SIM_ERR);
    assert_int_equal(sms_compose("", &comp), SIM_OK);
    assert_int_equal(comp.parts, 0);
    assert_int_equal(sms_compose("hello", &comp), SIM_OK);
    assert_int_equal(comp.alphabet, 7);
    assert_int_equal(comp.parts, 1);
    assert_int_equal(comp.left_in_last, 155);
    memset(long_text, 'a', 161);
    long_text[161] = '\0';
    assert_int_equal(sms_compose(long_text, &comp), SIM_OK);
    assert_int_equal(comp.parts, 2);
    assert_int_equal(sms_compose("你", &comp), SIM_OK);
    assert_int_equal(comp.alphabet, 16);
    assert_int_equal(comp.parts, 1);
    assert_int_equal(pdu_build_submits("+15551212", "hello", 1, hex, &count), SIM_OK);
    assert_int_equal(count, 1);
    assert_int_equal(pdu_decode(hex[0], &msg), SIM_OK);
    assert_string_equal(msg.text, "hello");
    assert_string_equal(msg.number, "+15551212");
    assert_int_equal(pdu_build_submits("12", "hello", 0, hex, &count), SIM_DENIED);
    assert_int_equal(pdu_build_submits("+15551212", "", 0, hex, &count), SIM_ERR);
    assert_int_equal(pdu_decode("zz", &msg), SIM_DENIED);
    assert_int_equal(pdu_decode(NULL, &msg), SIM_ERR);
    sms_assembly_init(NULL);
    sms_assembly_init(&box);
    msg.has_concat = 0;
    sim_copy(msg.text, sizeof msg.text, "one");
    assert_int_equal(sms_assemble(&box, &msg, 4, text, sizeof text, indexes, &nindex), SMS_DONE);
    assert_int_equal(indexes[0], 4);
    msg.has_concat = 1;
    msg.total = 2;
    msg.seq = 1;
    msg.ref = 7;
    sim_copy(msg.number, sizeof msg.number, "+15551212");
    sim_copy(msg.text, sizeof msg.text, "aa");
    assert_int_equal(sms_assemble(&box, &msg, 1, text, sizeof text, indexes, &nindex), SMS_NEED);
    msg.seq = 1;
    assert_int_equal(sms_assemble(&box, &msg, 1, text, sizeof text, indexes, &nindex), SMS_NEED);
    msg.seq = 2;
    sim_copy(msg.text, sizeof msg.text, "bb");
    assert_int_equal(sms_assemble(&box, &msg, 2, text, sizeof text, indexes, &nindex), SMS_DONE);
    assert_string_equal(text, "aabb");
    msg.total = 11;
    assert_int_equal(sms_assemble(&box, &msg, 3, text, sizeof text, indexes, &nindex), SMS_DROP);
    sms_assembly_clear(&box);
    assert_int_equal(sms_parse_mr("+CMGS: 12"), 12);
    assert_int_equal(sms_parse_mr("OK"), -1);
    assert_int_equal(sms_parse_mr("+CMGS: 999"), -1);
    assert_int_equal(sms_parse_cmti("+CMTI: \"SM\",3"), 3);
    assert_int_equal(sms_parse_cmti("RING"), -1);
    assert_int_equal(sms_parse_cmgl_index("+CMGL: 8,0,,20"), 8);
    assert_int_equal(sms_parse_cmgl_index(NULL), -1);
    mrs[0] = 1;
    mrs[1] = 2;
    assert_int_equal(sms_refs_set(refs, sizeof refs, mrs, 2), SIM_OK);
    assert_string_equal(refs, "1,2");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 1, 1, status, sizeof status), SIM_OK);
    assert_string_equal(status, "sent");
    assert_string_equal(refs, "2");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 2, 1, status, sizeof status), SIM_OK);
    assert_string_equal(status, "delivered");
    sim_copy(refs, sizeof refs, "4");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 4, 0, status, sizeof status), SIM_OK);
    assert_string_equal(status, "failed");
    sim_copy(refs, sizeof refs, "9");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 3, 1, status, sizeof status), SIM_OK);
    assert_string_equal(status, "sent");
    assert_int_equal(sms_assemble(NULL, &msg, 1, text, sizeof text, indexes, &nindex), SMS_DROP);
}

