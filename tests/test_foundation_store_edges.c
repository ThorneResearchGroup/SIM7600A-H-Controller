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

int exec_sql(const char *path, const char *sql) {
    sqlite3 *raw = NULL;
    char *err = NULL;
    int rc;
    if (sqlite3_open(path, &raw) != SQLITE_OK) {
        sqlite3_close(raw);
        return -1;
    }
    rc = sqlite3_exec(raw, sql, NULL, NULL, &err);
    sqlite3_free(err);
    sqlite3_close(raw);
    return rc == SQLITE_OK ? 0 : -1;
}

void foundation_store_edges(void **state) {
    char dir[] = "/tmp/sim7600-edge-XXXXXX";
    char path[512];
    char peer[32];
    char body[SIM_BODY_MAX + 2];
    char stamp[48];
    store *db;
    store_message messages[4];
    store_contact contacts[2];
    store_call calls[2];
    int64_t id = 0;
    int64_t call_id = 0;
    (void)state;
    assert_non_null(mkdtemp(dir));

    fill_n(path, 481, 'a');
    memcpy(path, "/tmp/", 5);
    assert_null(store_open(path));
    assert_null(store_open(dir));

    snprintf(path, sizeof path, "%s/mig.sqlite3", dir);
    assert_int_equal(exec_sql(path, "PRAGMA user_version=2; CREATE TABLE messages(id INTEGER);"), 0);
    db = store_open(path);
    assert_non_null(db);
    store_close(db);
    remove(path);
    snprintf(path, sizeof path, "%s/mig.sqlite3.bak", dir);
    remove(path);

    snprintf(path, sizeof path, "%s/old.sqlite3", dir);
    assert_int_equal(exec_sql(path, "CREATE TABLE messages(id INTEGER); PRAGMA user_version=0;"), 0);
    db = store_open(path);
    assert_non_null(db);
    store_close(db);
    remove(path);
    snprintf(path, sizeof path, "%s/old.sqlite3.bak", dir);
    remove(path);

    snprintf(path, sizeof path, "%s/ro.sqlite3", dir);
    assert_int_equal(exec_sql(path, "PRAGMA user_version=2;"), 0);
    assert_int_equal(chmod(dir, 0555), 0);
    assert_null(store_open(path));
    assert_int_equal(chmod(dir, 0755), 0);
    remove(path);

    snprintf(path, sizeof path, "%s/contacts.sqlite3", dir);
    assert_int_equal(exec_sql(path,
        "PRAGMA user_version=1;"
        "CREATE TABLE contacts(number TEXT PRIMARY KEY, name TEXT NOT NULL, updated TEXT NOT NULL, unread INTEGER NOT NULL DEFAULT 0);"), 0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_messages(db, NULL, messages, 2), -1);
    assert_int_equal(store_messages_tail(db, "+15551212", messages, 2), -1);
    store_close(db);
    remove(path);

    snprintf(path, sizeof path, "%s/garbage.sqlite3", dir);
    {
        FILE *gf = fopen(path, "wb");
        assert_non_null(gf);
        assert_int_equal(fwrite("not-a-sqlite-database", 1, 21, gf), 21);
        fclose(gf);
    }
    db = store_open(path);
    if (db != NULL) {
        store_close(db);
    }
    remove(path);
    snprintf(path, sizeof path, "%s/garbage.sqlite3.bak", dir);
    remove(path);

    snprintf(path, sizeof path, "%s/empty.sqlite3", dir);
    assert_int_equal(exec_sql(path, "PRAGMA user_version=1;"), 0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_messages(db, "+15551212", messages, 2), -1);
    assert_int_equal(store_messages_tail(db, NULL, messages, 2), -1);
    assert_int_equal(store_search(db, "%", messages, 2), -1);
    assert_int_equal(store_contacts(db, contacts, 2), -1);
    assert_int_equal(store_calls(db, calls, 2), -1);
    assert_int_equal(store_update_message(db, 1, "sent", ""), SIM_ERR);
    assert_int_equal(store_delete_messages(db, "+15551212"), SIM_ERR);
    assert_int_equal(store_save_contact(db, "+15551212", "Ada", "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_set_unread(db, "+15551212", 1), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "in", "missed", "2026-01-01T00:00:00Z", NULL), SIM_ERR);
    assert_int_equal(store_finish_call(db, 1, "done", "2026-01-01T00:00:01Z"), SIM_ERR);
    store_close(db);
    remove(path);

    snprintf(path, sizeof path, "%s/trig.sqlite3", dir);
    assert_int_equal(exec_sql(path,
        "PRAGMA user_version=1;"
        "CREATE TABLE contacts(number TEXT PRIMARY KEY, name TEXT NOT NULL, updated TEXT NOT NULL, unread INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE messages(id INTEGER PRIMARY KEY, peer TEXT NOT NULL, direction TEXT NOT NULL, body TEXT NOT NULL,"
        " created TEXT NOT NULL, status TEXT NOT NULL, segment_count INTEGER NOT NULL, delivery_refs TEXT NOT NULL);"
        "CREATE TRIGGER abort_msg BEFORE INSERT ON messages BEGIN SELECT RAISE(ABORT, 'no'); END;"), 0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", &id), SIM_ERR);
    store_close(db);
    remove(path);

    snprintf(path, sizeof path, "%s/ok.sqlite3", dir);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(NULL, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, NULL, "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", NULL, "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", NULL, "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", NULL, 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 0, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 11, "", NULL), SIM_ERR);
    fill_n(peer, 24, '1');
    assert_int_equal(store_add_message(db, peer, "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    fill_n(body, SIM_BODY_MAX, 'b');
    assert_int_equal(store_add_message(db, "+15551212", "in", body, "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    fill_n(stamp, 40, 't');
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", stamp, "received", 1, "", NULL), SIM_ERR);
    fill_n(stamp, 16, 's');
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", stamp, 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "12", "in", "x", "2026-01-01T00:00:00Z", "received", 1, NULL, &id), SIM_OK);
    assert_int_equal(store_add_message(db, "+15551212", "out", "y", "2026-01-01T00:00:01Z", "sent", 1, "1", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 1), 1);
    assert_int_equal(store_messages(db, NULL, messages, 1), 1);
    assert_int_equal(store_messages(NULL, "+1", messages, 1), -1);
    assert_int_equal(store_messages(db, "+1", NULL, 1), -1);
    assert_int_equal(store_messages(db, "+1", messages, 0), -1);
    assert_int_equal(store_messages_tail(db, "+15551212", messages, 0), -1);
    assert_int_equal(store_search(NULL, "%", messages, 1), -1);
    assert_int_equal(store_search(db, NULL, messages, 1), -1);
    assert_int_equal(store_search(db, "%", NULL, 1), -1);
    assert_int_equal(store_search(db, "%", messages, 0), -1);
    assert_int_equal(store_update_message(db, 0, "sent", ""), SIM_ERR);
    assert_int_equal(store_update_message(db, id, "", ""), SIM_ERR);
    assert_int_equal(store_update_message(db, id, NULL, ""), SIM_ERR);
    assert_int_equal(store_update_message(db, id, "sent", NULL), SIM_ERR);
    assert_int_equal(store_delete_messages(db, NULL), SIM_ERR);
    assert_int_equal(store_delete_messages(db, ""), SIM_ERR);
    assert_int_equal(store_save_contact(db, NULL, "A", "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_save_contact(db, "+15551212", "", "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_save_contact(db, "+15551212", "Ada", ""), SIM_ERR);
    fill_n(body, SIM_NAME_MAX, 'n');
    assert_int_equal(store_save_contact(db, "+15551212", body, "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_set_unread(NULL, "+15551212", 1), SIM_ERR);
    assert_int_equal(store_set_unread(db, "", 1), SIM_ERR);
    assert_int_equal(store_set_unread(db, "+15551212", -1), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "", "missed", "2026-01-01T00:00:00Z", NULL), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "in", "", "2026-01-01T00:00:00Z", NULL), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "in", "missed", "", NULL), SIM_ERR);
    assert_int_equal(store_add_call(db, "+15550000", "in", "missed", "2026-01-01T00:00:02Z", &call_id), SIM_OK);
    assert_int_equal(store_add_call(db, "+15550001", "out", "dialing", "2026-01-01T00:00:03Z", NULL), SIM_OK);
    assert_int_equal(store_finish_call(db, 0, "done", "2026-01-01T00:00:04Z"), SIM_ERR);
    assert_int_equal(store_finish_call(db, call_id, "", "2026-01-01T00:00:04Z"), SIM_ERR);
    assert_int_equal(store_finish_call(db, call_id, "done", ""), SIM_ERR);
    assert_int_equal(store_calls(NULL, calls, 1), -1);
    assert_int_equal(store_calls(db, NULL, 1), -1);
    assert_int_equal(store_calls(db, calls, 0), -1);
    assert_int_equal(store_calls(db, calls, 1), 1);
    assert_int_equal(store_save_contact(db, "+15550002", "Bea", "2026-01-01T00:00:05Z"), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 1), 1);
    assert_int_equal(store_search(db, "%", messages, 1), 1);
    assert_int_equal(store_messages_tail(db, NULL, NULL, 1), -1);
    assert_int_equal(store_contacts(NULL, contacts, 1), -1);
    assert_int_equal(store_contacts(db, NULL, 1), -1);
    assert_int_equal(store_contacts(db, contacts, 0), -1);
    assert_int_equal(store_set_query_only(NULL, 1), SIM_ERR);
    assert_int_equal(store_probe_sql(NULL, "SELECT 1"), SIM_ERR);
    assert_int_equal(store_probe_sql(db, NULL), SIM_ERR);
    assert_int_equal(store_set_query_only(db, 1), SIM_OK);
    assert_int_equal(store_update_message(db, id, "sent", ""), SIM_ERR);
    assert_int_equal(store_delete_messages(db, "+15551212"), SIM_ERR);
    assert_int_equal(store_save_contact(db, "+15551212", "Ada", "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_set_unread(db, "+15551212", 1), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "in", "missed", "2026-01-01T00:00:00Z", NULL), SIM_ERR);
    assert_int_equal(store_finish_call(db, call_id, "done", "2026-01-01T00:00:09Z"), SIM_ERR);
    assert_int_equal(store_set_query_only(db, 0), SIM_OK);
    store_close(db);
    remove(path);
    rmdir(dir);
}

int pragma_user_version(const char *path) {
    sqlite3 *raw = NULL;
    sqlite3_stmt *st = NULL;
    int version = -1;
    if (sqlite3_open(path, &raw) != SQLITE_OK) {
        sqlite3_close(raw);
        return -1;
    }
    if (sqlite3_prepare_v2(raw, "PRAGMA user_version", -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
        version = sqlite3_column_int(st, 0);
    }
    sqlite3_finalize(st);
    sqlite3_close(raw);
    return version;
}

