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

#pragma message "gsm7 libosmocore"
#pragma message "scts sign nibble"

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
    assert_int_equal(msg.kind, 2);
    assert_int_equal(msg.service_time[0], '\0');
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

    {
        char letters[1600];
        char brace[200];
        char ucs_body[80];
        char accent[1840];
        char joined[SIM_BODY_MAX];
        uint8_t sept7[8];
        uint8_t packed7[8];
        uint8_t extra[8];
        uint8_t frame[64];
        char pdu_hex[180];
        int ref_a;
        int ref_b;
        int part;
        size_t packed7_n = 0;
        memset(letters, 'A', 401);
        letters[401] = '\0';
        assert_int_equal(sms_compose(letters, &comp), SIM_OK);
        assert_int_equal(comp.alphabet, 7);
        assert_true(comp.parts > 1);
        memset(letters, 'A', 1530);
        letters[1530] = '\0';
        assert_int_equal(sms_compose(letters, &comp), SIM_OK);
        assert_int_equal(comp.alphabet, 7);
        assert_int_equal(comp.parts, 10);
        assert_int_equal(comp.too_long, 0);
        letters[1530] = 'A';
        letters[1531] = '\0';
        assert_int_equal(sms_compose(letters, &comp), SIM_OK);
        assert_int_equal(comp.alphabet, 7);
        assert_int_equal(comp.too_long, 1);

        memset(letters, 'B', 200);
        letters[200] = '\0';
        assert_int_equal(pdu_build_submits("+15551212", letters, 0, hex, &count), SIM_OK);
        assert_true(count > 1);
        assert_int_equal(pdu_decode(hex[0], &msg), SIM_OK);
        ref_a = msg.ref;
        assert_int_equal(pdu_build_submits("+15551212", letters, 0, hex, &count), SIM_OK);
        assert_int_equal(pdu_decode(hex[0], &msg), SIM_OK);
        ref_b = msg.ref;
        assert_int_not_equal(ref_a, ref_b);
        assert_int_not_equal(ref_a, 0);
        assert_int_not_equal(ref_b, 0);

        memset(brace, 'A', 152);
        brace[152] = '{';
        memset(brace + 153, 'B', 20);
        brace[173] = '\0';
        assert_int_equal(pdu_build_submits("+15551212", brace, 0, hex, &count), SIM_OK);
        assert_int_equal(count, 2);
        assert_int_equal(pdu_decode(hex[1], &msg), SIM_OK);
        assert_int_equal(msg.text[0], '{');
        assert_int_not_equal(msg.text[0], '(');

        memset(ucs_body, 'A', 66);
        memcpy(ucs_body + 66, "\xf0\x9f\x98\x80", 4);
        memset(ucs_body + 70, 'B', 5);
        ucs_body[75] = '\0';
        assert_int_equal(pdu_build_submits("+15551212", ucs_body, 0, hex, &count), SIM_OK);
        assert_int_equal(count, 2);
        assert_int_equal(pdu_decode(hex[0], &msg), SIM_OK);
        assert_int_equal((int)strlen(msg.text), 66);
        assert_int_equal(pdu_decode(hex[1], &msg), SIM_OK);
        assert_string_equal(msg.text, "\xf0\x9f\x98\x80" "BBBBB");

        memset(sept7, 0x41, 7);
        assert_int_equal(gsm7_pack(sept7, 7, packed7, sizeof packed7, &packed7_n), SIM_OK);
        assert_true(packed7_n > 0);
        assert_int_equal(packed7[packed7_n - 1] & (uint8_t)(0x0d << 1), (uint8_t)(0x0d << 1));
        assert_int_equal(gsm7_unpack(packed7, packed7_n, 8, extra, sizeof extra), SIM_OK);
        assert_int_equal(extra[7], 0x0d);
        assert_int_equal(pdu_build_submits("+15551212", "AAAAAAA", 0, hex, &count), SIM_OK);
        assert_int_equal(pdu_decode(hex[0], &msg), SIM_OK);
        assert_string_equal(msg.text, "AAAAAAA");

        for (part = 0; part < 918; part++) {
            accent[(size_t)part * 2] = (char)0xc3;
            accent[(size_t)part * 2 + 1] = (char)0xa9;
        }
        accent[918 * 2] = '\0';
        assert_int_equal(pdu_build_submits("+15551212", accent, 0, hex, &count), SIM_OK);
        assert_int_equal(count, 6);
        sms_assembly_init(&box);
        for (part = 0; part < count; part++) {
            int got;
            assert_int_equal(pdu_decode(hex[part], &msg), SIM_OK);
            got = sms_assemble(&box, &msg, part, joined, sizeof joined, indexes, &nindex);
            if (part + 1 < count) {
                assert_int_equal(got, SMS_NEED);
            } else {
                assert_int_equal(got, SMS_DROP);
            }
        }
        assert_int_equal(pdu_decode(hex[0], &msg), SIM_OK);
        assert_int_equal(sms_assemble(&box, &msg, 9, joined, sizeof joined, indexes, &nindex), SMS_NEED);

        memset(frame, 0, sizeof frame);
        frame[0] = 0x00;
        frame[1] = 0x00;
        frame[2] = 0x08;
        frame[3] = 0x91;
        frame[4] = 0x51;
        frame[5] = 0x55;
        frame[6] = 0x21;
        frame[7] = 0x21;
        frame[8] = 0x00;
        frame[9] = 0x00;
        frame[10] = 0x42;
        frame[11] = 0x30;
        frame[12] = 0x51;
        frame[13] = 0x41;
        frame[14] = 0x03;
        frame[15] = 0x54;
        frame[16] = 0x00;
        assert_int_equal(gsm7_from_utf8("hello", sept7, sizeof sept7, &packed7_n), SIM_OK);
        assert_int_equal(gsm7_pack(sept7, packed7_n, packed7, sizeof packed7, &packed7_n), SIM_OK);
        frame[17] = (uint8_t)packed7_n;
        memcpy(frame + 18, packed7, packed7_n);
        assert_int_equal(hex_encode(frame, 18 + packed7_n, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_string_equal(msg.text, "hello");
        assert_string_equal(msg.service_time, "2024-03-15T14:30:45Z");
        {
            char errbuf[1024];
            FILE *cap;
            int saved;
            int decoded;
            size_t got;
            frame[16] = 0x0A;
            assert_int_equal(hex_encode(frame, 18 + packed7_n, pdu_hex, sizeof pdu_hex), SIM_OK);
            fflush(stderr);
            saved = dup(fileno(stderr));
            cap = tmpfile();
            assert_true(saved >= 0);
            assert_non_null(cap);
            assert_int_equal(dup2(fileno(cap), fileno(stderr)), fileno(stderr));
            decoded = pdu_decode(pdu_hex, &msg);
            fflush(stderr);
            dup2(saved, fileno(stderr));
            close(saved);
            rewind(cap);
            got = fread(errbuf, 1, sizeof errbuf - 1, cap);
            errbuf[got] = '\0';
            fclose(cap);
            assert_int_equal(decoded, SIM_OK);
            assert_null(strstr(errbuf, "too big nibble"));
            assert_string_equal(msg.service_time, "2024-03-15T14:30:45-05:00");
            assert_string_equal(msg.text, "hello");
            assert_string_equal(msg.number, "+15551212");
            frame[16] = 0x00;
        }
        frame[9] = 0xd0;
        assert_int_equal(hex_encode(frame, 18 + packed7_n, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_string_equal(msg.text, "hello");
        frame[9] = 0xe0;
        frame[17] = 0x02;
        frame[18] = 0x00;
        frame[19] = 0x41;
        assert_int_equal(hex_encode(frame, 20, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_string_equal(msg.text, "A");
        frame[9] = 0x20;
        assert_int_equal(hex_encode(frame, 20, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_DENIED);

        memset(frame, 0, sizeof frame);
        frame[1] = 0x00;
        frame[2] = 0x02;
        frame[3] = 0xd0;
        frame[4] = 0x41;
        frame[14] = 0x00;
        assert_int_equal(hex_encode(frame, 15, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_string_equal(msg.number, "A");

        assert_int_equal(pdu_decode("0002", &msg), SIM_TRUNCATED);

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
        assert_int_equal(hex_encode(frame, 24, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.status_pending, 1);
        assert_int_equal(msg.status_ok, 0);
        frame[23] = 0x00;
        assert_int_equal(hex_encode(frame, 24, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.status_ok, 1);
        assert_int_equal(msg.status_pending, 0);
        frame[23] = 0x10;
        assert_int_equal(hex_encode(frame, 24, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.status_ok, 0);
        assert_int_equal(msg.status_pending, 0);
    }
}

