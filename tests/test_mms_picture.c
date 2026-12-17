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

static const uint8_t mms_ud[] = {
    0x06, 0x05, 0x04, 0x0B, 0x84, 0x23, 0xF0, 0x01, 0x06, 0x20, 'a',  'p',  'p',  'l',  'i',  'c',  'a',  't',  'i',  'o',
    'n',  '/',  'v',  'n',  'd',  '.',  'w',  'a',  'p',  '.',  'm',  'm',  's',  '-',  'm',  'e',  's',  's',  'a',  'g',
    'e',  0x00, 0x8C, 0x82, 0x98, '1',  0x00, 0x8D, 0x90, 0x89, 0x15, 0x80, '+',  '1',  '5',  '5',  '5',  '1',  '2',  '1',
    '2',  '/',  'T',  'Y',  'P',  'E',  '=',  'P',  'L',  'M',  'N',  0x00, 0x8A, 0x80, 0x8E, 0x01, 0x64, 0x83, 'h',  't',
    't',  'p',  ':',  '/',  '/',  'm',  'm',  's',  'c',  '.',  'e',  'x',  'a',  'm',  'p',  'l',  'e',  '/',  'a',  '.',
    'b',  'i',  'n',  0x00};

static const uint8_t mms_retrieve_body[] = {
    0x8C, 0x84, 0x98, '1',  0x00, 0x8D, 0x90, 0x96, 'h',  'e',  'l',  'l',  'o',  0x00, 0x84, 0xA3, 0x02, 0x01, 0x05, 0x83,
    'h',  'e',  'l',  'l',  'o',  0x01, 0x2B, 0x9D, 0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0x80, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x21, 0xF9, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x01, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3B};

static const uint8_t mms_html_body[] = {0x8C, 0x84, 0x8D, 0x90, 0x84, 0xA3, 0x01, 0x01, 0x04, 0x82, 'x', 'x', 'x', 'x'};

void test_mms_picture(void **state) {
    uint8_t pdu[160];
    size_t n = 0;
    char hex[400];
    char rawhex[900];
    char url[128];
    char from[64];
    char dir[] = "/tmp/sim7600-mms-found-XXXXXX";
    char path[512];
    char bak[520];
    pdu_message msg;
    mms_picture pic;
    store *db;
    store_message messages[2];
    store_contact contacts[2];
    const char *eight = "004008915155212100040000000000000008050003AB0201DEAD";
    (void)state;
    assert_int_equal(sizeof mms_ud, 104);
    assert_int_equal(sizeof mms_retrieve_body, 71);
    assert_int_equal(mms_notification(mms_ud, sizeof mms_ud, url, sizeof url, from, sizeof from), SIM_OK);
    assert_string_equal(url, "http://mmsc.example/a.bin");
    assert_string_equal(from, "+15551212");
    assert_int_equal(mms_notification(mms_ud, 0, url, sizeof url, from, sizeof from), SIM_ERR);
    assert_int_equal(mms_is_notification(mms_ud, sizeof mms_ud, 2948), 1);
    assert_int_equal(mms_is_notification(mms_ud, sizeof mms_ud, 0), 1);
    {
        static const uint8_t not_mms[] = {0x01, 0x02, 0x03, 0x04};
        static const uint8_t plain_utf[] = {0x8C, 0x84, 0x8D, 0x90, 0x84, 0xA3, 0x01, 0x01, 0x02, 0x83, 0xC3, 0xA9};
        assert_int_equal(mms_is_notification(not_mms, sizeof not_mms, 2948), 0);
        memset(&pic, 0, sizeof pic);
        assert_int_equal(mms_retrieve(plain_utf, sizeof plain_utf, &pic), SIM_OK);
        assert_string_equal(pic.text, "\xc3\xa9");
    }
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
    pdu[n++] = (uint8_t)sizeof mms_ud;
    memcpy(pdu + n, mms_ud, sizeof mms_ud);
    n += sizeof mms_ud;
    assert_int_equal(hex_encode(pdu, n, hex, sizeof hex), SIM_OK);
    assert_int_equal(pdu_decode(hex, &msg), SIM_OK);
    assert_int_equal(msg.alphabet, 8);
    assert_int_equal(msg.dest_port, 2948);
    assert_int_equal(msg.orig_port, 9200);
    assert_string_equal(msg.number, "+15551212");
    assert_int_equal(msg.ud_raw_len, (int)(sizeof mms_ud - 7));
    assert_memory_equal(msg.ud_raw, mms_ud + 7, (size_t)msg.ud_raw_len);
    assert_int_equal(hex_encode(msg.ud_raw, (size_t)msg.ud_raw_len, rawhex, sizeof rawhex), SIM_OK);
    assert_string_equal(msg.text, rawhex);
    assert_int_equal(mms_notification(msg.ud_raw, (size_t)msg.ud_raw_len, url, sizeof url, from, sizeof from), SIM_OK);
    assert_string_equal(url, "http://mmsc.example/a.bin");
    assert_string_equal(from, "+15551212");
    assert_int_equal(pdu_decode(eight, &msg), SIM_OK);
    assert_string_equal(msg.text, "DEAD");
    assert_int_equal(msg.ud_raw_len, 2);
    assert_int_equal(msg.ud_raw[0], 0xDE);
    assert_int_equal(msg.ud_raw[1], 0xAD);
    assert_int_equal(msg.dest_port, 0);
    memset(&pic, 0, sizeof pic);
    {
        static const uint8_t not_retrieve[] = {0x8C, 0x80};
        assert_int_equal(mms_retrieve(not_retrieve, sizeof not_retrieve, &pic), SIM_ERR);
    }
    memset(&pic, 0, sizeof pic);
    assert_int_equal(mms_retrieve(mms_retrieve_body, sizeof mms_retrieve_body, &pic), SIM_OK);
    assert_string_equal(pic.text, "hello");
    assert_int_equal(pic.image_kind, MMS_IMG_GIF);
    assert_int_equal((int)pic.image_len, 43);
    assert_non_null(pic.image);
    assert_memory_equal(pic.image, "GIF89a", 6);
    memset(&pic, 0, sizeof pic);
    assert_int_equal(mms_retrieve(mms_html_body, sizeof mms_html_body, &pic), SIM_OK);
    assert_string_equal(pic.text, "Picture");
    assert_int_equal((int)pic.image_len, 0);
    assert_non_null(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/fresh.sqlite3", dir);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_mms(db, "+15551212", "hello", "/tmp/pic.gif", "2026-01-01T00:00:00Z", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 2), 1);
    assert_string_equal(messages[0].body, "hello");
    assert_string_equal(messages[0].image, "/tmp/pic.gif");
    assert_string_equal(messages[0].direction, "in");
    assert_string_equal(messages[0].status, "received");
    assert_int_equal(messages[0].segments, 1);
    assert_string_equal(messages[0].refs, "");
    assert_int_equal(store_contacts(db, contacts, 2), 1);
    assert_string_equal(contacts[0].preview, "hello");
    store_close(db);
    assert_int_equal(pragma_user_version(path), 3);
    remove(path);
    snprintf(path, sizeof path, "%s/audio.sqlite3", dir);
    assert_int_equal(exec_sql(path,
                              "PRAGMA user_version=2;"
                              "CREATE TABLE messages(id INTEGER PRIMARY KEY, peer TEXT NOT NULL, direction TEXT NOT NULL, "
                              "body TEXT NOT NULL, created TEXT NOT NULL, status TEXT NOT NULL, segment_count INTEGER "
                              "NOT NULL, delivery_refs TEXT NOT NULL, audio TEXT NOT NULL DEFAULT '');"
                              "INSERT INTO messages(peer,direction,body,created,status,segment_count,delivery_refs,audio) "
                              "VALUES('+15551212','in','old','2026-01-01T00:00:00Z','received',1,'','');"),
                     0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_messages(db, "+15551212", messages, 2), 1);
    assert_string_equal(messages[0].body, "old");
    assert_string_equal(messages[0].image, "");
    assert_string_equal(messages[0].audio, "");
    store_close(db);
    assert_int_equal(pragma_user_version(path), 3);
    snprintf(bak, sizeof bak, "%s.bak", path);
    assert_int_equal(access(bak, F_OK), -1);
    remove(path);
    snprintf(path, sizeof path, "%s/idonly.sqlite3", dir);
    assert_int_equal(exec_sql(path, "PRAGMA user_version=2; CREATE TABLE messages(id INTEGER);"), 0);
    db = store_open(path);
    assert_non_null(db);
    store_close(db);
    snprintf(bak, sizeof bak, "%s.bak", path);
    assert_int_equal(access(bak, F_OK), 0);
    remove(path);
    remove(bak);
    rmdir(dir);
    printf("mms picture hello\n");
}

int contains_bytes(const uint8_t *hay, size_t n, const void *needle, size_t m) {
    size_t i;
    if (m == 0 || m > n) {
        return 0;
    }
    for (i = 0; i + m <= n; i++) {
        if (memcmp(hay + i, needle, m) == 0) {
            return 1;
        }
    }
    return 0;
}

