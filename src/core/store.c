#include "sim7600/store.h"

#include "sim7600/alloc.h"
#include "sim7600/str.h"

#include <sqlite3.h>
#include <stdio.h>
#include <string.h>

struct store {
    sqlite3 *db;
};

static int version_of(sqlite3 *db) {
    sqlite3_stmt *st = NULL;
    int version = 0;
    if (sqlite3_prepare_v2(db, "PRAGMA user_version", -1, &st, NULL) != SQLITE_OK) {
        return -1;
    }
    if (sqlite3_step(st) == SQLITE_ROW) {
        version = sqlite3_column_int(st, 0);
    }
    sqlite3_finalize(st);
    return version;
}

static int has_messages(sqlite3 *db) {
    sqlite3_stmt *st = NULL;
    int found = 0;
    if (sqlite3_prepare_v2(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name='messages'", -1, &st, NULL) != SQLITE_OK) {
        return 0;
    }
    if (sqlite3_step(st) == SQLITE_ROW) {
        found = 1;
    }
    sqlite3_finalize(st);
    return found;
}

static sim_status create_schema(sqlite3 *db) {
    const char *sql =
        "PRAGMA journal_mode=WAL;"
        "CREATE TABLE contacts ("
        " number TEXT PRIMARY KEY,"
        " name TEXT NOT NULL,"
        " updated TEXT NOT NULL,"
        " unread INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE messages ("
        " id INTEGER PRIMARY KEY,"
        " peer TEXT NOT NULL,"
        " direction TEXT NOT NULL,"
        " body TEXT NOT NULL,"
        " created TEXT NOT NULL,"
        " status TEXT NOT NULL,"
        " segment_count INTEGER NOT NULL,"
        " delivery_refs TEXT NOT NULL);"
        "CREATE INDEX messages_peer ON messages(peer, id);"
        "CREATE TABLE calls ("
        " id INTEGER PRIMARY KEY,"
        " peer TEXT,"
        " direction TEXT NOT NULL,"
        " result TEXT NOT NULL,"
        " started TEXT NOT NULL,"
        " ended TEXT);"
        "CREATE INDEX calls_started ON calls(started);"
        "PRAGMA user_version = 1;";
    char *err = NULL;
    if (sqlite3_exec(db, sql, NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
        return SIM_ERR;
    }
    return SIM_OK;
}

static int move_aside(const char *path) {
    char bak[SIM_PATH_MAX];
    if (strlen(path) + 5 >= sizeof bak) {
        return -1;
    }
    sim_fmt(bak, sizeof bak, "%s.bak", path);
    return rename(path, bak);
}

static store *wrap(sqlite3 *db) {
    store *dbw = sim_alloc(sizeof(*dbw));
    if (dbw == NULL) {
        sqlite3_close(db);
        return NULL;
    }
    dbw->db = db;
    return dbw;
}

store *store_open(const char *path) {
    sqlite3 *db = NULL;
    int version;
    if (path == NULL || path[0] == '\0' || strlen(path) > 480) {
        return NULL;
    }
    if (sqlite3_open(path, &db) != SQLITE_OK) {
        sqlite3_close(db);
        return NULL;
    }
    version = version_of(db);
    if (version == 1) {
        return wrap(db);
    }
    if (version == 0 && !has_messages(db)) {
        if (create_schema(db) != SIM_OK) {
            sqlite3_close(db);
            return NULL;
        }
        return wrap(db);
    }
    sqlite3_close(db);
    db = NULL;
    if (move_aside(path) != 0) {
        return NULL;
    }
    if (sqlite3_open(path, &db) != SQLITE_OK) {
        sqlite3_close(db);
        return NULL;
    }
    if (create_schema(db) != SIM_OK) {
        sqlite3_close(db);
        return NULL;
    }
    return wrap(db);
}

void store_close(store *db) {
    if (db == NULL) {
        return;
    }
    sqlite3_close(db->db);
    db->db = NULL;
    sim_free(db);
}

sim_status store_set_query_only(store *db, int on) {
    if (db == NULL || db->db == NULL) {
        return SIM_ERR;
    }
    if (sqlite3_exec(db->db, on ? "PRAGMA query_only=ON" : "PRAGMA query_only=OFF", NULL, NULL, NULL) != SQLITE_OK) {
        return SIM_ERR;
    }
    return SIM_OK;
}

sim_status store_probe_sql(store *db, const char *sql) {
    sqlite3_stmt *st = NULL;
    if (db == NULL || db->db == NULL || sql == NULL) {
        return SIM_ERR;
    }
    if (sqlite3_prepare_v2(db->db, sql, -1, &st, NULL) != SQLITE_OK) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    return SIM_OK;
}

static sim_status prep(store *db, const char *sql, sqlite3_stmt **st) {
    if (db == NULL || db->db == NULL || sql == NULL || st == NULL) {
        return SIM_ERR;
    }
    if (sqlite3_prepare_v2(db->db, sql, -1, st, NULL) != SQLITE_OK) {
        return SIM_ERR;
    }
    return SIM_OK;
}

static int bad_text(const char *text, size_t max_len) {
    return text == NULL || text[0] == '\0' || strlen(text) >= max_len;
}

sim_status store_add_message(store *db, const char *peer, const char *direction, const char *body,
                             const char *created, const char *status, int segments, const char *refs,
                             int64_t *id) {
    sqlite3_stmt *st = NULL;
    const char *use_refs = refs != NULL ? refs : "";
    if (bad_text(peer, SIM_NUM_MAX) || bad_text(created, 40) || bad_text(status, 16) || body == NULL) {
        return SIM_ERR;
    }
    if (strlen(body) >= SIM_BODY_MAX || (segments < 1 || segments > SIM_PARTS_MAX)) {
        return SIM_ERR;
    }
    if (!sim_eq(direction, "in") && !sim_eq(direction, "out")) {
        return SIM_ERR;
    }
    if (prep(db, "INSERT INTO contacts(number,name,updated,unread) VALUES(?,?,?,0) "
                 "ON CONFLICT(number) DO UPDATE SET updated=excluded.updated", &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, created, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    if (prep(db, "INSERT INTO messages(peer,direction,body,created,status,segment_count,delivery_refs) "
                 "VALUES(?,?,?,?,?,?,?)", &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, direction, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, body, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, created, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, status, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 6, segments);
    sqlite3_bind_text(st, 7, use_refs, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    if (id != NULL) {
        *id = sqlite3_last_insert_rowid(db->db);
    }
    return SIM_OK;
}

sim_status store_update_message(store *db, int64_t id, const char *status, const char *refs) {
    sqlite3_stmt *st = NULL;
    if (bad_text(status, 16) || refs == NULL || id <= 0) {
        return SIM_ERR;
    }
    if (prep(db, "UPDATE messages SET status=?, delivery_refs=? WHERE id=?", &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_text(st, 1, status, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, refs, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, id);
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    return SIM_OK;
}

sim_status store_delete_messages(store *db, const char *peer) {
    sqlite3_stmt *st = NULL;
    if (bad_text(peer, SIM_NUM_MAX)) {
        return SIM_ERR;
    }
    if (prep(db, "DELETE FROM messages WHERE peer=?", &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    return SIM_OK;
}

static void copy_message(sqlite3_stmt *st, store_message *msg) {
    memset(msg, 0, sizeof(*msg));
    msg->id = sqlite3_column_int64(st, 0);
    sim_copy(msg->peer, sizeof msg->peer, (const char *)sqlite3_column_text(st, 1));
    sim_copy(msg->direction, sizeof msg->direction, (const char *)sqlite3_column_text(st, 2));
    sim_copy(msg->body, sizeof msg->body, (const char *)sqlite3_column_text(st, 3));
    sim_copy(msg->created, sizeof msg->created, (const char *)sqlite3_column_text(st, 4));
    sim_copy(msg->status, sizeof msg->status, (const char *)sqlite3_column_text(st, 5));
    msg->segments = sqlite3_column_int(st, 6);
    sim_copy(msg->refs, sizeof msg->refs, (const char *)sqlite3_column_text(st, 7));
}

int store_messages(store *db, const char *peer, store_message *out, int max) {
    sqlite3_stmt *st = NULL;
    int count = 0;
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (peer == NULL) {
        if (prep(db, "SELECT id,peer,direction,body,created,status,segment_count,delivery_refs "
                     "FROM messages ORDER BY id ASC", &st) != SIM_OK) {
            return -1;
        }
    } else {
        if (prep(db, "SELECT id,peer,direction,body,created,status,segment_count,delivery_refs "
                     "FROM messages WHERE peer=? ORDER BY id ASC", &st) != SIM_OK) {
            return -1;
        }
        sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
    }
    while (sqlite3_step(st) == SQLITE_ROW && count < max) {
        copy_message(st, &out[count]);
        count++;
    }
    sqlite3_finalize(st);
    return count;
}

int store_messages_tail(store *db, const char *peer, store_message *out, int max) {
    sqlite3_stmt *st = NULL;
    int count = 0;
    int i;
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (peer == NULL) {
        if (prep(db, "SELECT id,peer,direction,body,created,status,segment_count,delivery_refs "
                     "FROM messages ORDER BY id DESC",
                 &st) != SIM_OK) {
            return -1;
        }
    } else {
        if (prep(db, "SELECT id,peer,direction,body,created,status,segment_count,delivery_refs "
                     "FROM messages WHERE peer=? ORDER BY id DESC",
                 &st) != SIM_OK) {
            return -1;
        }
        sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
    }
    while (sqlite3_step(st) == SQLITE_ROW && count < max) {
        copy_message(st, &out[count]);
        count++;
    }
    sqlite3_finalize(st);
    for (i = 0; i < count / 2; i++) {
        store_message tmp = out[i];
        out[i] = out[count - 1 - i];
        out[count - 1 - i] = tmp;
    }
    return count;
}

int store_search(store *db, const char *like, store_message *out, int max) {
    sqlite3_stmt *st = NULL;
    int count = 0;
    if (db == NULL || like == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, "SELECT id,peer,direction,body,created,status,segment_count,delivery_refs "
                 "FROM messages WHERE body LIKE ? ESCAPE '\\' ORDER BY id ASC", &st) != SIM_OK) {
        return -1;
    }
    sqlite3_bind_text(st, 1, like, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW && count < max) {
        copy_message(st, &out[count]);
        count++;
    }
    sqlite3_finalize(st);
    return count;
}

sim_status store_save_contact(store *db, const char *number, const char *name, const char *updated) {
    sqlite3_stmt *st = NULL;
    if (bad_text(number, SIM_NUM_MAX) || bad_text(name, SIM_NAME_MAX) || bad_text(updated, 40)) {
        return SIM_ERR;
    }
    if (prep(db, "INSERT INTO contacts(number,name,updated,unread) VALUES(?,?,?,0) "
                 "ON CONFLICT(number) DO UPDATE SET name=excluded.name, updated=excluded.updated", &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_text(st, 1, number, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, updated, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    return SIM_OK;
}

int store_contacts(store *db, store_contact *out, int max) {
    sqlite3_stmt *st = NULL;
    int count = 0;
    const char *sql =
        "SELECT c.number, c.name, c.unread, c.updated, "
        "IFNULL((SELECT body FROM messages m WHERE m.peer=c.number ORDER BY m.id DESC LIMIT 1), '') "
        "FROM contacts c "
        "ORDER BY c.unread DESC, "
        "IFNULL((SELECT MAX(id) FROM messages m WHERE m.peer=c.number), -1) DESC, c.name ASC";
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, sql, &st) != SIM_OK) {
        return -1;
    }
    while (sqlite3_step(st) == SQLITE_ROW && count < max) {
        memset(&out[count], 0, sizeof(out[count]));
        sim_copy(out[count].number, sizeof out[count].number, (const char *)sqlite3_column_text(st, 0));
        sim_copy(out[count].name, sizeof out[count].name, (const char *)sqlite3_column_text(st, 1));
        out[count].unread = sqlite3_column_int(st, 2);
        sim_copy(out[count].updated, sizeof out[count].updated, (const char *)sqlite3_column_text(st, 3));
        sim_copy(out[count].preview, sizeof out[count].preview, (const char *)sqlite3_column_text(st, 4));
        count++;
    }
    sqlite3_finalize(st);
    return count;
}

sim_status store_set_unread(store *db, const char *number, int unread) {
    sqlite3_stmt *st = NULL;
    if (bad_text(number, SIM_NUM_MAX) || unread < 0) {
        return SIM_ERR;
    }
    if (prep(db, "UPDATE contacts SET unread=? WHERE number=?", &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_int(st, 1, unread);
    sqlite3_bind_text(st, 2, number, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    return SIM_OK;
}

sim_status store_add_call(store *db, const char *peer, const char *direction, const char *result,
                          const char *started, int64_t *id) {
    sqlite3_stmt *st = NULL;
    if (bad_text(direction, 8) || bad_text(result, 16) || bad_text(started, 40)) {
        return SIM_ERR;
    }
    if (prep(db, "INSERT INTO calls(peer,direction,result,started,ended) VALUES(?,?,?,?,NULL)", &st) != SIM_OK) {
        return SIM_ERR;
    }
    if (peer == NULL) {
        sqlite3_bind_null(st, 1);
    } else {
        sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
    }
    sqlite3_bind_text(st, 2, direction, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, result, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, started, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    if (id != NULL) {
        *id = sqlite3_last_insert_rowid(db->db);
    }
    return SIM_OK;
}

sim_status store_finish_call(store *db, int64_t id, const char *result, const char *ended) {
    sqlite3_stmt *st = NULL;
    if (id <= 0 || bad_text(result, 16) || bad_text(ended, 40)) {
        return SIM_ERR;
    }
    if (prep(db, "UPDATE calls SET result=?, ended=? WHERE id=?", &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_text(st, 1, result, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, ended, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, id);
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    return SIM_OK;
}

int store_calls(store *db, store_call *out, int max) {
    sqlite3_stmt *st = NULL;
    int count = 0;
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, "SELECT id,IFNULL(peer,''),direction,result,started,IFNULL(ended,'') "
                 "FROM calls ORDER BY id ASC", &st) != SIM_OK) {
        return -1;
    }
    while (sqlite3_step(st) == SQLITE_ROW && count < max) {
        memset(&out[count], 0, sizeof(out[count]));
        out[count].id = sqlite3_column_int64(st, 0);
        sim_copy(out[count].peer, sizeof out[count].peer, (const char *)sqlite3_column_text(st, 1));
        sim_copy(out[count].direction, sizeof out[count].direction, (const char *)sqlite3_column_text(st, 2));
        sim_copy(out[count].result, sizeof out[count].result, (const char *)sqlite3_column_text(st, 3));
        sim_copy(out[count].started, sizeof out[count].started, (const char *)sqlite3_column_text(st, 4));
        sim_copy(out[count].ended, sizeof out[count].ended, (const char *)sqlite3_column_text(st, 5));
        count++;
    }
    sqlite3_finalize(st);
    return count;
}
