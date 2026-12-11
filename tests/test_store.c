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

void test_store(void **state) {
    char dir[] = "/tmp/sim7600-store-XXXXXX";
    char path[512];
    store *db;
    store_message messages[4];
    store_contact contacts[4];
    store_call calls[4];
    int64_t id = 0;
    int64_t id2 = 0;
    int64_t id3 = 0;
    int64_t call_id = 0;
    char *made;
    (void)state;
    made = mkdtemp(dir);
    assert_non_null(made);
    snprintf(path, sizeof path, "%s/messenger.sqlite3", dir);
    assert_null(store_open(NULL));
    assert_null(store_open(""));
    sim_alloc_fail_from(0);
    db = store_open(path);
    assert_null(db);
    sim_alloc_reset();
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "+15551212", "in", "hello", "2026-01-01T00:00:00Z", "received", 1, "", &id), SIM_OK);
    assert_true(id > 0);
    assert_int_equal(store_add_message(db, "+15551212", "out", "yo", "2026-01-01T00:00:01Z", "sent", 1, "7", &id2), SIM_OK);
    assert_true(id2 > id);
    {
        sqlite3 *raw = NULL;
        char sql[64];
        assert_int_equal(sqlite3_open(path, &raw), SQLITE_OK);
        snprintf(sql, sizeof sql, "DELETE FROM messages WHERE id=%lld", (long long)id2);
        assert_int_equal(sqlite3_exec(raw, sql, NULL, NULL, NULL), SQLITE_OK);
        sqlite3_close(raw);
    }
    assert_int_equal(store_add_message(db, "+15551212", "out", "yo", "2026-01-01T00:00:01Z", "sent", 1, "7", &id3), SIM_OK);
    assert_true(id3 != id2);
    assert_true(id3 > id2);
    assert_int_equal(store_messages(db, "+15551212", messages, 4), 2);
    assert_string_equal(messages[0].body, "hello");
    assert_int_equal(store_messages_tail(db, "+15551212", messages, 1), 1);
    assert_string_equal(messages[0].body, "yo");
    assert_int_equal(store_messages_tail(NULL, NULL, messages, 1), -1);
    assert_true(store_messages_tail(db, NULL, messages, 4) >= 1);
    assert_int_equal(store_save_contact(db, "+15551212", "Ada", "2026-01-01T00:00:02Z"), SIM_OK);
    assert_int_equal(store_set_unread(db, "+15551212", 2), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].name, "Ada");
    assert_int_equal(contacts[0].unread, 2);
    assert_string_equal(contacts[0].preview, "yo");
    assert_int_equal(store_search(db, "%yo%", messages, 4), 1);
    assert_int_equal(store_update_message(db, id, "delivered", ""), SIM_OK);
    assert_int_equal(store_add_call(db, "+15551212", "out", "dialing", "2026-01-01T00:00:03Z", &call_id), SIM_OK);
    assert_int_equal(store_finish_call(db, call_id, "answered", "2026-01-01T00:00:10Z"), SIM_OK);
    assert_int_equal(store_calls(db, calls, 4), 1);
    assert_string_equal(calls[0].result, "answered");
    assert_int_equal(store_add_call(db, NULL, "in", "missed", "2026-01-01T00:00:11Z", NULL), SIM_OK);
    assert_int_equal(store_delete_messages(db, "+15551212"), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 4), 0);
    assert_int_equal(store_add_message(db, "", "in", "x", "t", "s", 1, NULL, NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "sideways", "x", "2026-01-01T00:00:00Z", "s", 1, NULL, NULL), SIM_ERR);
    assert_int_equal(store_set_query_only(db, 1), SIM_OK);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_set_query_only(db, 0), SIM_OK);
    assert_int_equal(store_probe_sql(db, "SELECT 1"), SIM_OK);
    assert_int_equal(store_probe_sql(db, "NOT SQL"), SIM_ERR);
    assert_int_equal(store_messages(NULL, NULL, messages, 1), -1);
    assert_int_equal(store_messages(db, NULL, messages, 4) >= 0, 1);
    store_close(NULL);
    store_close(db);
    {
        char bak[520];
        snprintf(bak, sizeof bak, "%s.bak", path);
        assert_int_not_equal(access(bak, F_OK), 0);
        db = store_open(path);
        assert_non_null(db);
        store_close(db);
        assert_int_not_equal(access(bak, F_OK), 0);
    }
    assert_int_equal(chmod(path, 0444), 0);
    remove(path);
    snprintf(path, sizeof path, "%s/fresh.sqlite3", dir);
    {
        FILE *f = fopen(path, "w");
        assert_non_null(f);
        fclose(f);
    }
    assert_int_equal(chmod(path, 0444), 0);
    assert_null(store_open(path));
    assert_int_equal(chmod(path, 0644), 0);
    remove(path);
    rmdir(dir);
}

