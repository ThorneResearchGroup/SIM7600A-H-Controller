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

void test_text(void **state) {
    char out[64];
    uint8_t raw[8];
    size_t n = 0;
    uint32_t cp = 0;
    size_t adv = 0;
    char utf[16];
    uint8_t u16[8];
    (void)state;
    assert_int_equal(at_quote(NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(at_quote("a", out, 2), SIM_ERR);
    assert_int_equal(at_quote("a\nb", out, sizeof out), SIM_DENIED);
    assert_int_equal(at_quote("a\"b", out, sizeof out), SIM_OK);
    assert_string_equal(out, "\"a\\\"b\"");
    assert_int_equal(at_quote("abcd", out, 4), SIM_TRUNCATED);
    assert_int_equal(at_number(NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(at_number("+123", out, sizeof out), SIM_DENIED);
    assert_int_equal(at_number("1234567890123456", out, sizeof out), SIM_DENIED);
    assert_int_equal(at_number("+15551212", out, sizeof out), SIM_OK);
    assert_int_equal(at_number("12a4", out, sizeof out), SIM_DENIED);
    assert_int_equal(number_normalize(NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(number_normalize("+1 (555) 121-2", out, sizeof out), SIM_OK);
    assert_string_equal(out, "+15551212");
    assert_int_equal(number_normalize("12", out, sizeof out), SIM_DENIED);
    assert_int_equal(ussd_text(NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(ussd_text("", out, sizeof out), SIM_ERR);
    assert_int_equal(ussd_text("*#12#", out, sizeof out), SIM_OK);
    assert_int_equal(ussd_text("hi", out, sizeof out), SIM_DENIED);
    assert_int_equal(ussd_text("*100#", out, 3), SIM_TRUNCATED);
    assert_int_equal(hex_encode(NULL, 1, out, sizeof out), SIM_ERR);
    assert_int_equal(hex_encode(NULL, 0, out, sizeof out), SIM_OK);
    raw[0] = 0x1a;
    raw[1] = 0x0f;
    assert_int_equal(hex_encode(raw, 2, out, sizeof out), SIM_OK);
    assert_string_equal(out, "1A0F");
    assert_int_equal(hex_decode(NULL, raw, sizeof raw, NULL), SIM_ERR);
    assert_int_equal(hex_decode("1A0", raw, sizeof raw, &n), SIM_DENIED);
    assert_int_equal(hex_decode("1A0G", raw, sizeof raw, &n), SIM_DENIED);
    assert_int_equal(hex_decode("1A0F", raw, 1, &n), SIM_TRUNCATED);
    assert_int_equal(hex_decode("", raw, sizeof raw, &n), SIM_OK);
    assert_int_equal(hex_decode("1a0F", raw, sizeof raw, &n), SIM_OK);
    assert_int_equal(n, 2);
    assert_int_equal(utf8_next(NULL, 1, &cp, &adv), -1);
    assert_int_equal(utf8_next("A", 1, &cp, &adv), 0);
    assert_int_equal(cp, 'A');
    assert_int_equal(utf8_next("\xc3\xa9", 2, &cp, &adv), 0);
    assert_int_equal(utf8_next("\xe4\xbd\xa0", 3, &cp, &adv), 0);
    assert_int_equal(utf8_next("\xf0\x9f\x98\x80", 4, &cp, &adv), 0);
    assert_int_equal(utf8_next("\x80", 1, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xc3", 1, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xc3\x00", 2, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xc0\x80", 2, &cp, &adv), -1);
    assert_int_equal(utf8_encode(0x41, NULL, 4), -1);
    assert_int_equal(utf8_encode(0x41, utf, 0), -1);
    assert_int_equal(utf8_encode(0x41, utf, 1), 1);
    assert_int_equal(utf8_encode(0xe9, utf, 1), -1);
    assert_int_equal(utf8_encode(0xe9, utf, 2), 2);
    assert_int_equal(utf8_encode(0x4f60, utf, 2), -1);
    assert_int_equal(utf8_encode(0x4f60, utf, 3), 3);
    assert_int_equal(utf8_encode(0xd800, utf, 4), -1);
    assert_int_equal(utf8_encode(0x1f600, utf, 3), -1);
    assert_int_equal(utf8_encode(0x1f600, utf, 4), 4);
    assert_int_equal(utf8_encode(0x110000, utf, 4), -1);
    assert_int_equal(utf16be_from_utf8(NULL, u16, sizeof u16, &n), SIM_ERR);
    assert_int_equal(utf16be_from_utf8("A", u16, 1, &n), SIM_TRUNCATED);
    assert_int_equal(utf16be_from_utf8("A", u16, sizeof u16, &n), SIM_OK);
    assert_int_equal(utf16be_from_utf8("\xf0\x9f\x98\x80", u16, 2, &n), SIM_TRUNCATED);
    assert_int_equal(utf16be_from_utf8("\xf0\x9f\x98\x80", u16, sizeof u16, &n), SIM_OK);
    assert_int_equal(n, 2);
    assert_int_equal(utf16be_from_utf8("\xff", u16, sizeof u16, &n), SIM_DENIED);
    assert_int_equal(utf8_from_utf16be(NULL, 1, utf, sizeof utf), SIM_ERR);
    assert_int_equal(utf8_from_utf16be(u16, 1, utf, sizeof utf), SIM_DENIED);
    u16[0] = 0x00;
    u16[1] = 0x41;
    assert_int_equal(utf8_from_utf16be(u16, 2, utf, 1), SIM_TRUNCATED);
    assert_int_equal(utf8_from_utf16be(u16, 2, utf, sizeof utf), SIM_OK);
    u16[0] = 0xdc;
    u16[1] = 0x00;
    assert_int_equal(utf8_from_utf16be(u16, 2, utf, sizeof utf), SIM_DENIED);
    u16[0] = 0xd8;
    u16[1] = 0x3d;
    u16[2] = 0x00;
    u16[3] = 0x41;
    assert_int_equal(utf8_from_utf16be(u16, 4, utf, sizeof utf), SIM_DENIED);
    u16[2] = 0xde;
    u16[3] = 0x00;
    assert_int_equal(utf8_from_utf16be(u16, 2, utf, sizeof utf), SIM_DENIED);
    assert_int_equal(utf8_from_utf16be(u16, 4, utf, sizeof utf), SIM_OK);
    assert_int_equal(utf8_from_utf16be(u16, 0, utf, 0), SIM_TRUNCATED);
    assert_int_equal(utf8_from_utf16be(u16, 0, utf, 1), SIM_OK);
    search_like(NULL, NULL, 0);
    search_like(NULL, out, sizeof out);
    assert_string_equal(out, "");
    search_like("a%b_c\\d", out, sizeof out);
    assert_string_equal(out, "%a\\%b\\_c\\\\d%");
    search_like("hello", out, 3);
    assert_string_equal(out, "%%");
    assert_int_equal(contact_visible("Ada", "+1", ""), 1);
    assert_int_equal(contact_visible("Ada", "+1", NULL), 1);
    assert_int_equal(contact_visible("Ada", "+1555", "ada"), 1);
    assert_int_equal(contact_visible(NULL, "+1555", "555"), 1);
    assert_int_equal(contact_visible("Ada", "+1555", "zzz"), 0);
}

