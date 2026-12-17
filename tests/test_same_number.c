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

void test_same_number(void **state) {
    char dir[] = "/tmp/sim7600-same-XXXXXX";
    char path[512];
    store *db;
    store_message messages[4];
    store_contact contacts[4];
    (void)state;
    assert_int_equal(numbers_same(NULL, "4164537757"), 0);
    assert_int_equal(numbers_same("+14164537757", NULL), 0);
    assert_int_equal(numbers_same("12", "12"), 1);
    assert_int_equal(numbers_same("+14164537757", "4164537757"), 1);
    assert_int_equal(numbers_same("4164537757", "+14164537757"), 1);
    assert_int_equal(numbers_same("2025550199", "+12025550199"), 1);
    assert_int_equal(numbers_same("+12025550199", "2025550199"), 1);
    assert_int_equal(numbers_same("+15551212", "15551212"), 1);
    assert_int_equal(numbers_same("+447911123456", "7911123456"), 0);
    assert_int_equal(numbers_same("+17911123456", "7911123456"), 0);
    assert_non_null(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/one.sqlite3", dir);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "4164537757", "out", "on my way", "2026-04-01T00:00:00Z", "sent", 1, "", NULL),
                     SIM_OK);
    assert_int_equal(
        store_add_message(db, "+14164537757", "in", "here", "2026-04-01T00:00:01Z", "received", 1, "", NULL), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 2);
    assert_string_equal(messages[0].direction, "out");
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].direction, "in");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(store_messages(db, "+14164537757", messages, 4), 2);
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(store_messages_tail(db, "+14164537757", messages, 2), 2);
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(store_save_contact(db, "+14164537757", "Sam", "2026-04-01T00:00:02Z"), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_string_equal(contacts[0].name, "Sam");
    assert_int_equal(store_set_unread(db, "+14164537757", 4), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_int_equal(contacts[0].unread, 4);
    assert_int_equal(store_set_unread(db, "+14164537757", 0), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_int_equal(contacts[0].unread, 0);
    assert_string_equal(contacts[0].name, "Sam");
    assert_int_equal(store_delete_messages(db, "+14164537757"), SIM_OK);
    assert_int_equal(store_messages(db, "+14164537757", messages, 4), 0);
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 0);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    store_close(db);

    snprintf(path, sizeof path, "%s/both.sqlite3", dir);
    assert_int_equal(exec_sql(path,
                              "PRAGMA user_version=1;"
                              "CREATE TABLE contacts(number TEXT PRIMARY KEY, name TEXT NOT NULL, updated TEXT NOT NULL, "
                              "unread INTEGER NOT NULL DEFAULT 0);"
                              "CREATE TABLE messages(id INTEGER PRIMARY KEY, peer TEXT NOT NULL, direction TEXT NOT NULL, "
                              "body TEXT NOT NULL, created TEXT NOT NULL, status TEXT NOT NULL, segment_count INTEGER "
                              "NOT NULL, delivery_refs TEXT NOT NULL);"
                              "INSERT INTO contacts(number,name,updated,unread) VALUES"
                              "('4164537757','4164537757','2026-04-02T00:00:00Z',1),"
                              "('+14164537757','Sam','2026-04-02T00:00:05Z',4);"
                              "INSERT INTO messages(id,peer,direction,body,created,status,segment_count,delivery_refs) VALUES"
                              "(1,'4164537757','out','on my way','2026-04-02T00:00:00Z','sent',1,''),"
                              "(2,'+14164537757','in','here','2026-04-02T00:00:01Z','received',1,'');"),
                     0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_string_equal(contacts[0].name, "Sam");
    assert_int_equal(contacts[0].unread, 5);
    assert_string_equal(contacts[0].preview, "here");
    assert_string_equal(contacts[0].updated, "2026-04-02T00:00:05Z");
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 2);
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(store_messages(db, "+14164537757", messages, 4), 2);
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(
        store_add_message(db, "+14164537757", "in", "again", "2026-04-02T00:00:06Z", "received", 1, "", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 3);
    assert_string_equal(messages[2].peer, "+14164537757");
    assert_string_equal(messages[2].body, "again");
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_int_equal(store_save_contact(db, "+14164537757", "Pat", "2026-04-02T00:00:07Z"), SIM_OK);
    assert_int_equal(store_set_unread(db, "+14164537757", 0), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].name, "Pat");
    assert_int_equal(contacts[0].unread, 0);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_int_equal(store_delete_messages(db, "+14164537757"), SIM_OK);
    assert_int_equal(store_messages(db, "+14164537757", messages, 4), 0);
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 0);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    store_close(db);
    remove(path);
    snprintf(path, sizeof path, "%s/one.sqlite3", dir);
    remove(path);
    rmdir(dir);
    printf("same-number +14164537757 4164537757\n");
}

