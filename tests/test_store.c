#define _XOPEN_SOURCE 700
#include <cmocka.h>
#include <sqlite3.h>
#include <errno.h>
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
    {
        store_message one;
        store_sms_part_row parts[8];
        sms_assembly box;
        char body[SIM_BODY_MAX];
        char vm[256];
        char keep[256];
        FILE *vf;
        int i;
        assert_int_equal(store_message_by_id(NULL, 1, &one), SIM_ERR);
        assert_int_equal(store_message_by_id(db, 0, &one), SIM_ERR);
        assert_int_equal(store_add_message(db, "+15551212", "in", "hello", "2026-01-01T00:00:20Z", "received", 1, "", &id), SIM_OK);
        assert_int_equal(store_message_by_id(db, id, &one), SIM_OK);
        assert_string_equal(one.body, "hello");
        assert_int_equal(store_message_by_id(db, 999999, &one), SIM_ERR);
        assert_int_equal(store_sms_part(NULL, "+1", 1, 1, 1, "a"), SIM_ERR);
        assert_int_equal(store_sms_part(db, NULL, 1, 1, 1, "a"), SIM_ERR);
        assert_int_equal(store_sms_part(db, "+1", 1, 0, 1, "a"), SIM_ERR);
        assert_int_equal(store_sms_part(db, "+1555", 4, 2, 1, "aa"), SIM_OK);
        assert_int_equal(store_sms_part(db, "+1555", 4, 2, 1, "aa"), SIM_BUSY);
        assert_int_equal(store_sms_load(NULL, parts, 4), -1);
        assert_int_equal(store_sms_load(db, parts, 0), -1);
        assert_true(store_sms_load(db, parts, 8) >= 1);
        assert_int_equal(store_sms_clear(NULL, "+1555", 4), SIM_ERR);
        assert_int_equal(store_sms_clear(db, "+1555", 4), SIM_OK);
        assert_int_equal(store_sms_part(db, "+1555", 9, 2, 1, "hi"), SIM_OK);
        assert_int_equal(store_sms_part(db, "+1555", 9, 2, 2, "there"), SIM_OK);
        assert_int_equal(store_sms_commit(NULL, "2026-01-01T00:00:00Z"), SIM_ERR);
        assert_int_equal(store_sms_commit(db, NULL), SIM_OK);
        assert_int_equal(store_messages(db, "+1555", messages, 4), 1);
        assert_string_equal(messages[0].created, "1970-01-01T00:00:00Z");
        assert_int_equal(store_sms_commit(db, "2026-01-01T00:00:00Z"), SIM_OK);
        assert_int_equal(store_messages(db, "+1555", messages, 4), 1);
        assert_int_equal(store_sms_part(db, "+1666", 1, 2, 1, "only"), SIM_OK);
        assert_int_equal(store_sms_part(db, "+1777", 1, 2, 1, "other"), SIM_OK);
        assert_int_equal(store_sms_commit(db, "2026-01-02T00:00:00Z"), SIM_OK);
        assert_int_equal(store_messages(db, "+1666", messages, 4), 0);
        assert_true(store_sms_load(db, parts, 8) >= 2);
        assert_int_equal(store_sms_clear(db, "+1666", 1), SIM_OK);
        assert_int_equal(store_sms_clear(db, "+1777", 1), SIM_OK);
        memset(body, 'B', 1000);
        body[1000] = '\0';
        assert_int_equal(store_sms_part(db, "+1888", 3, 2, 1, body), SIM_OK);
        assert_int_equal(store_sms_part(db, "+1888", 3, 2, 2, body), SIM_OK);
        assert_int_equal(store_sms_commit(db, "2026-01-03T00:00:00Z"), SIM_TRUNCATED);
        assert_int_equal(store_sms_clear(db, "+1888", 3), SIM_OK);
        {
            sqlite3 *raw = NULL;
            assert_int_equal(sqlite3_open(path, &raw), SQLITE_OK);
            assert_int_equal(sqlite3_exec(raw, "INSERT INTO sms_parts(peer,ref,total,seq,body) VALUES('+1999',1,0,1,'z')", NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(raw);
        }
        assert_int_equal(store_sms_commit(db, "2026-01-04T00:00:00Z"), SIM_TRUNCATED);
        assert_int_equal(store_sms_clear(db, "+1999", 1), SIM_OK);
        assert_int_equal(store_sms_part(db, "+1444", 2, 1, 1, "solo"), SIM_OK);
        assert_int_equal(store_set_query_only(db, 1), SIM_OK);
        assert_int_equal(store_sms_commit(db, "2026-01-06T00:00:00Z"), SIM_ERR);
        assert_int_equal(store_set_query_only(db, 0), SIM_OK);
        assert_int_equal(store_sms_clear(db, "+1444", 2), SIM_OK);
        assert_int_equal(store_sms_part(db, "+1333", 2, 1, 1, "gone"), SIM_OK);
        {
            sqlite3 *raw = NULL;
            assert_int_equal(sqlite3_open(path, &raw), SQLITE_OK);
            assert_int_equal(sqlite3_exec(raw, "CREATE TRIGGER abort_sms BEFORE DELETE ON sms_parts BEGIN SELECT RAISE(ABORT,'no'); END", NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(raw);
        }
        assert_int_equal(store_sms_commit(db, "2026-01-07T00:00:00Z"), SIM_ERR);
        {
            sqlite3 *raw = NULL;
            assert_int_equal(sqlite3_open(path, &raw), SQLITE_OK);
            assert_int_equal(sqlite3_exec(raw, "DROP TRIGGER abort_sms", NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(raw);
        }
        assert_int_equal(store_sms_clear(db, "+1333", 2), SIM_OK);
        assert_int_equal(store_set_query_only(db, 1), SIM_OK);
        assert_int_equal(store_sms_part(db, "+1555", 1, 1, 1, "q"), SIM_ERR);
        assert_int_equal(store_set_query_only(db, 0), SIM_OK);
        sim_alloc_fail_from(0);
        assert_int_equal(store_sms_commit(db, "2026-01-01T00:00:00Z"), SIM_ERR);
        sim_alloc_reset();
        snprintf(vm, sizeof vm, "%s/voicemail", dir);
        snprintf(keep, sizeof keep, "%s/keep.wav", dir);
        assert_int_equal(mkdir(vm, 0755) == 0 || errno == EEXIST, 1);
        {
            char clip[300];
            int64_t kid = 0;
            snprintf(clip, sizeof clip, "%s/voicemail/clip.wav", dir);
            vf = fopen(clip, "w");
            assert_non_null(vf);
            fputs("wav", vf);
            fclose(vf);
            vf = fopen(keep, "w");
            assert_non_null(vf);
            fputs("stay", vf);
            fclose(vf);
            assert_int_equal(store_add_voicemail(db, "+15551212", clip, "2026-01-05T00:00:00Z", NULL), SIM_OK);
            assert_int_equal(store_add_message(db, "+15551212", "in", "plain", "2026-01-05T00:00:01Z", "received", 1, "", &kid), SIM_OK);
            {
                sqlite3 *raw = NULL;
                char sql[700];
                assert_int_equal(sqlite3_open(path, &raw), SQLITE_OK);
                snprintf(sql, sizeof sql, "UPDATE messages SET audio='%s' WHERE id=%lld", keep, (long long)kid);
                assert_int_equal(sqlite3_exec(raw, sql, NULL, NULL, NULL), SQLITE_OK);
                sqlite3_close(raw);
            }
            assert_int_equal(store_delete_messages(db, "+15551212"), SIM_OK);
            assert_int_not_equal(access(clip, F_OK), 0);
            assert_int_equal(access(keep, F_OK), 0);
            remove(keep);
        }
        sms_assembly_init(&box);
        assert_int_equal(sms_restore_part(NULL, "+1", 1, 2, 1, "a"), SMS_DROP);
        assert_int_equal(sms_restore_part(&box, NULL, 1, 2, 1, "a"), SMS_DROP);
        assert_int_equal(sms_restore_part(&box, "+1", 1, 0, 1, "a"), SMS_DROP);
        assert_int_equal(sms_restore_part(&box, "+1", 1, 2, 1, "a"), SMS_NEED);
        assert_int_equal(sms_restore_part(&box, "+1", 1, 2, 1, "b"), SMS_NEED);
        assert_int_equal(box.slot[0].got, 1);
        assert_int_equal(sms_restore_part(&box, "+1", 1, 3, 1, "c"), SMS_DROP);
        for (i = 0; i < 16; i++) {
            char num[8];
            snprintf(num, sizeof num, "+%d", 2000 + i);
            assert_int_equal(sms_restore_part(&box, num, i + 1, 1, 1, "p"), SMS_NEED);
        }
        assert_int_equal(sms_restore_part(&box, "+2999", 99, 1, 1, "full"), SMS_DROP);
        (void)vm;
    }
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
    {
        const char *schemas[] = {
            "PRAGMA user_version=2; CREATE TABLE messages(peer TEXT, audio TEXT NOT NULL DEFAULT '');",
            "PRAGMA user_version=3; CREATE TABLE messages(peer TEXT, image TEXT NOT NULL DEFAULT '');",
            "PRAGMA user_version=1; CREATE TABLE messages(peer TEXT);"
        };
        int s;
        for (s = 0; s < 3; s++) {
            sqlite3 *raw = NULL;
            store *alt;
            store_message row;
            snprintf(path, sizeof path, "%s/alt-%d.sqlite3", dir, s);
            assert_int_equal(sqlite3_open(path, &raw), SQLITE_OK);
            assert_int_equal(sqlite3_exec(raw, schemas[s], NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(raw);
            alt = store_open(path);
            assert_non_null(alt);
            assert_int_equal(store_message_by_id(alt, 1, &row), SIM_ERR);
            store_close(alt);
            remove(path);
        }
    }
    rmdir(dir);
}

