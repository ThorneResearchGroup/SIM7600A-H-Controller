#include "sim7600/store.h"

#include "sim7600/alloc.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct store {
    sqlite3 *db;
    int has_audio;
    int has_image;
};

static int version_of(sqlite3 *db, int *version) {
    sqlite3_stmt *st = NULL;
    int rc;
    *version = 0;
    rc = sqlite3_prepare_v2(db, "PRAGMA user_version", -1, &st, NULL);
    if (rc != SQLITE_OK) {
        sqlite3_finalize(st);
        return -1;
    }
    rc = sqlite3_step(st);
    if (rc != SQLITE_ROW) {
        sqlite3_finalize(st);
        return -1;
    }
    *version = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return 0;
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
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " peer TEXT NOT NULL,"
        " direction TEXT NOT NULL,"
        " body TEXT NOT NULL,"
        " created TEXT NOT NULL,"
        " status TEXT NOT NULL,"
        " segment_count INTEGER NOT NULL,"
        " delivery_refs TEXT NOT NULL,"
        " audio TEXT NOT NULL DEFAULT '',"
        " image TEXT NOT NULL DEFAULT '');"
        "CREATE INDEX messages_peer ON messages(peer, id);"
        "CREATE TABLE calls ("
        " id INTEGER PRIMARY KEY,"
        " peer TEXT,"
        " direction TEXT NOT NULL,"
        " result TEXT NOT NULL,"
        " started TEXT NOT NULL,"
        " ended TEXT);"
        "CREATE INDEX calls_started ON calls(started);"
        "PRAGMA user_version = 3;";
    char *err = NULL;
    if (sqlite3_exec(db, sql, NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
        return SIM_ERR;
    }
    return SIM_OK;
}

static int move_aside(const char *path) {
    char bak[SIM_PATH_MAX];
    sim_fmt(bak, sizeof bak, "%s.bak", path);
    return rename(path, bak);
}

static int has_column(sqlite3 *db, const char *name) {
    sqlite3_stmt *st = NULL;
    int found = 0;
    int rc;
    rc = sqlite3_prepare_v2(db, "PRAGMA table_info(messages)", -1, &st, NULL);
    if (rc != SQLITE_OK) {
        sqlite3_finalize(st);
        return -1;
    }
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        const char *col = (const char *)sqlite3_column_text(st, 1);
        if (col != NULL && sim_eq(col, name)) {
            found = 1;
            break;
        }
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) {
        return -1;
    }
    return found;
}

static int migrate_v1_audio(sqlite3 *db) {
    char *err = NULL;
    int body;
    int audio;
    if (!has_messages(db)) {
        return 0;
    }
    body = has_column(db, "body");
    audio = has_column(db, "audio");
    if (body < 0 || audio < 0) {
        return -1;
    }
    if (body == 0 || audio == 1) {
        return 0;
    }
    if (sqlite3_exec(db, "ALTER TABLE messages ADD COLUMN audio TEXT NOT NULL DEFAULT ''", NULL, NULL, &err) !=
        SQLITE_OK) {
        sqlite3_free(err);
        return 0;
    }
    sqlite3_free(err);
    err = NULL;
    if (sqlite3_exec(db, "PRAGMA user_version = 2", NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
    }
    return 0;
}

static int migrate_image(sqlite3 *db) {
    char *err = NULL;
    int body;
    int image;
    if (!has_messages(db)) {
        return 0;
    }
    body = has_column(db, "body");
    image = has_column(db, "image");
    if (body < 0 || image < 0) {
        return -1;
    }
    if (body == 0 || image == 1) {
        return 0;
    }
    if (sqlite3_exec(db, "ALTER TABLE messages ADD COLUMN image TEXT NOT NULL DEFAULT ''", NULL, NULL, &err) !=
        SQLITE_OK) {
        sqlite3_free(err);
        return 0;
    }
    sqlite3_free(err);
    err = NULL;
    if (sqlite3_exec(db, "PRAGMA user_version = 3", NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
    }
    return 0;
}

static void set_version_3(sqlite3 *db) {
    char *err = NULL;
    if (sqlite3_exec(db, "PRAGMA user_version = 3", NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
    }
}

static void ensure_sms_parts(sqlite3 *db) {
    sqlite3_exec(db,
                 "CREATE TABLE IF NOT EXISTS sms_parts ("
                 "peer TEXT NOT NULL,"
                 "ref INTEGER NOT NULL,"
                 "total INTEGER NOT NULL,"
                 "seq INTEGER NOT NULL,"
                 "body TEXT NOT NULL,"
                 "UNIQUE(peer, ref, seq));",
                 NULL, NULL, NULL);
}

static store *wrap(sqlite3 *db, int has_audio, int has_image) {
    store *dbw = sim_alloc(sizeof(*dbw));
    if (dbw == NULL) {
        sqlite3_close(db);
        return NULL;
    }
    ensure_sms_parts(db);
    dbw->db = db;
    dbw->has_audio = has_audio;
    dbw->has_image = has_image;
    return dbw;
}

store *store_open(const char *path) {
    sqlite3 *db = NULL;
    int version = 0;
    int audio;
    int image;
    if (path == NULL || path[0] == '\0' || strlen(path) > 480) {
        return NULL;
    }
    if (sqlite3_open(path, &db) != SQLITE_OK) {
        sqlite3_close(db);
        return NULL;
    }
    if (version_of(db, &version) != 0) {
        sqlite3_close(db);
        return NULL;
    }
    if (version == 3) {
        image = has_column(db, "image");
        if (image < 0) {
            sqlite3_close(db);
            return NULL;
        }
        if (image == 1) {
            audio = has_column(db, "audio");
            if (audio < 0) {
                sqlite3_close(db);
                return NULL;
            }
            return wrap(db, audio, 1);
        }
    } else if (version == 2) {
        audio = has_column(db, "audio");
        if (audio < 0) {
            sqlite3_close(db);
            return NULL;
        }
        if (audio == 1) {
            image = has_column(db, "image");
            if (image < 0) {
                sqlite3_close(db);
                return NULL;
            }
            if (image == 1) {
                set_version_3(db);
            } else if (migrate_image(db) != 0) {
                sqlite3_close(db);
                return NULL;
            }
            image = has_column(db, "image");
            if (image < 0) {
                sqlite3_close(db);
                return NULL;
            }
            return wrap(db, 1, image);
        }
    } else if (version == 1) {
        if (migrate_v1_audio(db) != 0 || migrate_image(db) != 0) {
            sqlite3_close(db);
            return NULL;
        }
        audio = has_column(db, "audio");
        image = has_column(db, "image");
        if (audio < 0 || image < 0) {
            sqlite3_close(db);
            return NULL;
        }
        return wrap(db, audio, image);
    } else if (version == 0 && !has_messages(db)) {
        if (create_schema(db) != SIM_OK) {
            sqlite3_close(db);
            return NULL;
        }
        return wrap(db, 1, 1);
    }
    sqlite3_close(db);
    db = NULL;
    if (move_aside(path) != 0) {
        return NULL;
    }
    (void)sqlite3_open(path, &db);
    (void)create_schema(db);
    return wrap(db, 1, 1);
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
    if (db == NULL) {
        return SIM_ERR;
    }
    (void)sqlite3_exec(db->db, on ? "PRAGMA query_only=ON" : "PRAGMA query_only=OFF", NULL, NULL, NULL);
    return SIM_OK;
}

sim_status store_probe_sql(store *db, const char *sql) {
    sqlite3_stmt *st = NULL;
    if (db == NULL || sql == NULL) {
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
    if (db == NULL) {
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

typedef struct {
    char number[SIM_NUM_MAX];
} peer_slot;

static int digit_count(const char *text) {
    int n = 0;
    if (text == NULL) {
        return 0;
    }
    if (text[0] == '+') {
        text++;
    }
    while (text[0] >= '0' && text[0] <= '9') {
        n++;
        text++;
    }
    return n;
}

static int pure_digits(const char *number, char *out, size_t n) {
    size_t i = 0;
    size_t o = 0;
    if (number == NULL || number[0] == '\0') {
        return 0;
    }
    if (number[0] == '+') {
        i = 1;
    }
    if (number[i] == '\0') {
        return 0;
    }
    for (; number[i] != '\0'; i++) {
        if (number[i] < '0' || number[i] > '9' || o + 1 >= n) {
            return 0;
        }
        out[o++] = number[i];
    }
    out[o] = '\0';
    return 1;
}

static int nanp_national_digits(const char *digits) {
    size_t len = strlen(digits);
    if (len < 4) {
        return 0;
    }
    if (len != 10 || digits[0] < '2' || digits[0] > '9' || digits[3] < '2' || digits[3] > '9') {
        return 0;
    }
    return 1;
}

static const char *shorter_national(const char *a, const char *b) {
    char da[SIM_NUM_MAX];
    char db[SIM_NUM_MAX];
    if (!pure_digits(a, da, sizeof da) || !pure_digits(b, db, sizeof db)) {
        return NULL;
    }
    if (strlen(da) == 11 && da[0] == '1' && strcmp(da + 1, db) == 0 && nanp_national_digits(db)) {
        return b;
    }
    if (strlen(db) == 11 && db[0] == '1' && strcmp(db + 1, da) == 0 && nanp_national_digits(da)) {
        return a;
    }
    return NULL;
}

static int saved_name(const char *name, const char *number) {
    if (name == NULL || name[0] == '\0') {
        return 0;
    }
    return !numbers_same(name, number);
}

static int collect_same(store *db, const char *sql, const char *peer, peer_slot **out, int *count) {
    sqlite3_stmt *st = NULL;
    peer_slot *list = NULL;
    int n = 0;
    int cap = 0;
    int rc;
    *out = NULL;
    *count = 0;
    if (prep(db, sql, &st) != SIM_OK) {
        return -1;
    }
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        char number[SIM_NUM_MAX];
        peer_slot *next;
        int next_cap;
        sim_copy(number, sizeof number, (const char *)sqlite3_column_text(st, 0));
        if (!numbers_same(number, peer)) {
            continue;
        }
        if (n == cap) {
            next_cap = cap == 0 ? 8 : cap * 2;
            next = sim_alloc((size_t)next_cap * sizeof(*next));
            if (next == NULL) {
                sqlite3_finalize(st);
                sim_free(list);
                return -1;
            }
            if (list != NULL) {
                memcpy(next, list, (size_t)n * sizeof(*next));
                sim_free(list);
            }
            list = next;
            cap = next_cap;
        }
        sim_copy(list[n].number, sizeof list[n].number, number);
        n++;
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        sim_free(list);
        return -1;
    }
    *out = list;
    *count = n;
    return 0;
}

static int best_contact(store *db, const char *peer, char *out, size_t out_n) {
    sqlite3_stmt *st = NULL;
    int found = 0;
    int rc;
    out[0] = '\0';
    if (prep(db, "SELECT number FROM contacts", &st) != SIM_OK) {
        return -1;
    }
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        char number[SIM_NUM_MAX];
        sim_copy(number, sizeof number, (const char *)sqlite3_column_text(st, 0));
        if (!numbers_same(number, peer)) {
            continue;
        }
        if (!found || sim_eq(number, peer) || (!sim_eq(out, peer) && digit_count(number) < digit_count(out))) {
            sim_copy(out, out_n, number);
            found = 1;
        }
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        return -1;
    }
    return found;
}

static void tx_rollback(sqlite3 *db) {
    (void)sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
}

static sim_status add_message(store *db, const char *peer, const char *direction, const char *body,
                              const char *created, const char *status, int segments, const char *refs,
                              const char *audio, const char *image, int64_t *id) {
    sqlite3_stmt *st = NULL;
    char stored[SIM_NUM_MAX];
    const char *use_peer = peer;
    const char *use_refs = refs != NULL ? refs : "";
    const char *use_audio = audio != NULL ? audio : "";
    const char *use_image = image != NULL ? image : "";
    const char *insert_sql =
        "INSERT INTO messages(peer,direction,body,created,status,segment_count,delivery_refs,audio) "
        "VALUES(?,?,?,?,?,?,?,?)";
    int have;
    if (db == NULL || bad_text(peer, SIM_NUM_MAX) || bad_text(created, 40) || bad_text(status, 16) || body == NULL) {
        return SIM_ERR;
    }
    if (strlen(body) >= SIM_BODY_MAX || (segments < 1 || segments > SIM_PARTS_MAX)) {
        return SIM_ERR;
    }
    if (strlen(use_audio) >= SIM_PATH_MAX || strlen(use_image) >= SIM_PATH_MAX) {
        return SIM_ERR;
    }
    if (!sim_eq(direction, "in") && !sim_eq(direction, "out")) {
        return SIM_ERR;
    }
    if (sqlite3_exec(db->db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) {
        return SIM_ERR;
    }
    have = best_contact(db, peer, stored, sizeof stored);
    if (have < 0) {
        tx_rollback(db->db);
        return SIM_ERR;
    }
    if (have == 1) {
        use_peer = stored;
        if (prep(db, "UPDATE contacts SET updated=? WHERE number=?", &st) != SIM_OK) {
            tx_rollback(db->db);
            return SIM_ERR;
        }
        sqlite3_bind_text(st, 1, created, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, stored, -1, SQLITE_TRANSIENT);
    } else {
        if (prep(db, "INSERT INTO contacts(number,name,updated,unread) VALUES(?,?,?,0) "
                     "ON CONFLICT(number) DO UPDATE SET updated=excluded.updated", &st) != SIM_OK) {
            tx_rollback(db->db);
            return SIM_ERR;
        }
        sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, created, -1, SQLITE_TRANSIENT);
    }
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        tx_rollback(db->db);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    st = NULL;
    if (db->has_audio && db->has_image) {
        insert_sql = "INSERT INTO messages(peer,direction,body,created,status,segment_count,delivery_refs,audio,image) "
                     "VALUES(?,?,?,?,?,?,?,?,?)";
    } else if (db->has_image) {
        insert_sql = "INSERT INTO messages(peer,direction,body,created,status,segment_count,delivery_refs,image) "
                     "VALUES(?,?,?,?,?,?,?,?)";
    }
    if (prep(db, insert_sql, &st) != SIM_OK) {
        tx_rollback(db->db);
        return SIM_ERR;
    }
    sqlite3_bind_text(st, 1, use_peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, direction, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, body, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, created, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, status, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 6, segments);
    sqlite3_bind_text(st, 7, use_refs, -1, SQLITE_TRANSIENT);
    if (db->has_audio && db->has_image) {
        sqlite3_bind_text(st, 8, use_audio, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 9, use_image, -1, SQLITE_TRANSIENT);
    } else if (db->has_image) {
        sqlite3_bind_text(st, 8, use_image, -1, SQLITE_TRANSIENT);
    } else {
        sqlite3_bind_text(st, 8, use_audio, -1, SQLITE_TRANSIENT);
    }
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        tx_rollback(db->db);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    if (sqlite3_exec(db->db, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
        tx_rollback(db->db);
        return SIM_ERR;
    }
    if (id != NULL) {
        *id = sqlite3_last_insert_rowid(db->db);
    }
    return SIM_OK;
}

sim_status store_add_message(store *db, const char *peer, const char *direction, const char *body,
                             const char *created, const char *status, int segments, const char *refs,
                             int64_t *id) {
    return add_message(db, peer, direction, body, created, status, segments, refs, "", "", id);
}

sim_status store_add_mms(store *db, const char *peer, const char *body, const char *image, const char *created,
                         int64_t *id) {
    if (db != NULL && db->has_image == 0 && image != NULL && image[0] != '\0') {
        return SIM_ERR;
    }
    return add_message(db, peer, "in", body, created, "received", 1, "", "", image, id);
}

sim_status store_add_outgoing_mms(store *db, const char *peer, const char *body, const char *image, const char *created,
                                  int64_t *id) {
    const char *caption = (body == NULL || body[0] == '\0') ? "Picture" : body;
    if (db != NULL && db->has_image == 0 && image != NULL && image[0] != '\0') {
        return SIM_ERR;
    }
    return add_message(db, peer, "out", caption, created, "sending", 1, "", "", image, id);
}

sim_status store_add_voicemail(store *db, const char *peer, const char *path, const char *created, int64_t *id) {
    if (bad_text(path, SIM_PATH_MAX)) {
        return SIM_ERR;
    }
    return add_message(db, peer, "in", "Voicemail", created, "received", 1, "", path, "", id);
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

static void unlink_peer_audio(store *db, const char *peer) {
    sqlite3_stmt *st = NULL;
    if (prep(db, "SELECT audio FROM messages WHERE peer=?", &st) != SIM_OK) {
        return;
    }
    sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
        const char *audio = (const char *)sqlite3_column_text(st, 0);
        if (audio != NULL && strstr(audio, "/voicemail/") != NULL) {
            (void)unlink(audio);
        }
    }
    sqlite3_finalize(st);
}

sim_status store_delete_messages(store *db, const char *peer) {
    sqlite3_stmt *st = NULL;
    peer_slot *list = NULL;
    int n = 0;
    int i;
    if (bad_text(peer, SIM_NUM_MAX)) {
        return SIM_ERR;
    }
    if (collect_same(db, "SELECT DISTINCT peer FROM messages", peer, &list, &n) != 0) {
        return SIM_ERR;
    }
    if (n == 0) {
        sim_free(list);
        return SIM_OK;
    }
    for (i = 0; i < n; i++) {
        unlink_peer_audio(db, list[i].number);
    }
    if (prep(db, "DELETE FROM messages WHERE peer=?", &st) != SIM_OK) {
        sim_free(list);
        return SIM_ERR;
    }
    for (i = 0; i < n; i++) {
        sqlite3_reset(st);
        sqlite3_clear_bindings(st);
        sqlite3_bind_text(st, 1, list[i].number, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) != SQLITE_DONE) {
            sqlite3_finalize(st);
            sim_free(list);
            return SIM_ERR;
        }
    }
    sqlite3_finalize(st);
    sim_free(list);
    return SIM_OK;
}

static const char *message_select(const store *db, int tail, int search) {
    static char sql[420];
    char cols[180];
    const char *where = "";
    const char *order = " ORDER BY id ASC";
    sim_copy(cols, sizeof cols, "id,peer,direction,body,created,status,segment_count,delivery_refs");
    if (db->has_audio) {
        sim_copy(cols + strlen(cols), sizeof cols - strlen(cols), ",audio");
    }
    if (db->has_image) {
        sim_copy(cols + strlen(cols), sizeof cols - strlen(cols), ",image");
    }
    if (search) {
        where = " WHERE body LIKE ? ESCAPE '\\'";
    } else if (tail) {
        order = " ORDER BY id DESC";
    }
    sim_fmt(sql, sizeof sql, "SELECT %s FROM messages%s%s", cols, where, order);
    return sql;
}

static void copy_message(sqlite3_stmt *st, store_message *msg, int with_audio, int with_image) {
    int col = 8;
    memset(msg, 0, sizeof(*msg));
    msg->id = sqlite3_column_int64(st, 0);
    sim_copy(msg->peer, sizeof msg->peer, (const char *)sqlite3_column_text(st, 1));
    sim_copy(msg->direction, sizeof msg->direction, (const char *)sqlite3_column_text(st, 2));
    sim_copy(msg->body, sizeof msg->body, (const char *)sqlite3_column_text(st, 3));
    sim_copy(msg->created, sizeof msg->created, (const char *)sqlite3_column_text(st, 4));
    sim_copy(msg->status, sizeof msg->status, (const char *)sqlite3_column_text(st, 5));
    msg->segments = sqlite3_column_int(st, 6);
    sim_copy(msg->refs, sizeof msg->refs, (const char *)sqlite3_column_text(st, 7));
    if (with_audio) {
        sim_copy(msg->audio, sizeof msg->audio, (const char *)sqlite3_column_text(st, col));
        col++;
    }
    if (with_image) {
        sim_copy(msg->image, sizeof msg->image, (const char *)sqlite3_column_text(st, col));
    }
}

static int scan_failed(int rc) {
    return rc != SQLITE_ROW && rc != SQLITE_DONE;
}

static const char k_sending_sql[] =
    "SELECT id,peer,direction,body,created,status,segment_count,delivery_refs,image "
    "FROM messages WHERE direction='out' AND status='sending' AND image='' "
    "ORDER BY id ASC";

static const char *sending_sql = k_sending_sql;

void store_sending_sql(const char *sql) {
    if (sql != NULL && sql[0] != '\0') {
        sending_sql = sql;
        return;
    }
    sending_sql = k_sending_sql;
}

int store_load_sending(store *db, store_message *out, int max) {
    sqlite3_stmt *st = NULL;
    int count = 0;
    int rc = SQLITE_DONE;
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, sending_sql, &st) != SIM_OK) {
        sqlite3_finalize(st);
        return -1;
    }
    while ((rc = sqlite3_step(st)) == SQLITE_ROW && count < max) {
        copy_message(st, &out[count], 0, 1);
        count++;
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return -1;
    }
    return count;
}

int store_messages(store *db, const char *peer, store_message *out, int max) {
    sqlite3_stmt *st = NULL;
    int count = 0;
    int rc = SQLITE_DONE;
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, message_select(db, 0, 0), &st) != SIM_OK) {
        return -1;
    }
    while ((rc = sqlite3_step(st)) == SQLITE_ROW && count < max) {
        const char *row_peer = (const char *)sqlite3_column_text(st, 1);
        if (peer != NULL && !numbers_same(row_peer, peer)) {
            continue;
        }
        copy_message(st, &out[count], db->has_audio, db->has_image);
        count++;
    }
    sqlite3_finalize(st);
    if (scan_failed(rc)) {
        return -1;
    }
    return count;
}

sim_status store_message_by_id(store *db, int64_t id, store_message *out) {
    sqlite3_stmt *st = NULL;
    char sql[256];
    if (db == NULL || out == NULL || id <= 0) {
        return SIM_ERR;
    }
    sim_fmt(sql, sizeof sql, "SELECT %s FROM messages WHERE id=?",
            "id,peer,direction,body,created,status,segment_count,delivery_refs");
    if (db->has_audio && db->has_image) {
        sim_fmt(sql, sizeof sql,
                "SELECT id,peer,direction,body,created,status,segment_count,delivery_refs,audio,image "
                "FROM messages WHERE id=?");
    } else if (db->has_audio) {
        sim_fmt(sql, sizeof sql,
                "SELECT id,peer,direction,body,created,status,segment_count,delivery_refs,audio "
                "FROM messages WHERE id=?");
    } else if (db->has_image) {
        sim_fmt(sql, sizeof sql,
                "SELECT id,peer,direction,body,created,status,segment_count,delivery_refs,image "
                "FROM messages WHERE id=?");
    }
    if (prep(db, sql, &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_int64(st, 1, id);
    if (sqlite3_step(st) != SQLITE_ROW) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    copy_message(st, out, db->has_audio, db->has_image);
    sqlite3_finalize(st);
    return SIM_OK;
}

int store_messages_tail(store *db, const char *peer, store_message *out, int max) {
    sqlite3_stmt *st = NULL;
    int count = 0;
    int rc = SQLITE_DONE;
    int i;
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, message_select(db, 1, 0), &st) != SIM_OK) {
        return -1;
    }
    while ((rc = sqlite3_step(st)) == SQLITE_ROW && count < max) {
        const char *row_peer = (const char *)sqlite3_column_text(st, 1);
        if (peer != NULL && !numbers_same(row_peer, peer)) {
            continue;
        }
        copy_message(st, &out[count], db->has_audio, db->has_image);
        count++;
    }
    sqlite3_finalize(st);
    if (scan_failed(rc)) {
        return -1;
    }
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
    int rc = SQLITE_DONE;
    if (db == NULL || like == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, message_select(db, 0, 1), &st) != SIM_OK) {
        return -1;
    }
    sqlite3_bind_text(st, 1, like, -1, SQLITE_TRANSIENT);
    while ((rc = sqlite3_step(st)) == SQLITE_ROW && count < max) {
        copy_message(st, &out[count], db->has_audio, db->has_image);
        count++;
    }
    sqlite3_finalize(st);
    if (scan_failed(rc)) {
        return -1;
    }
    return count;
}

sim_status store_save_contact(store *db, const char *number, const char *name, const char *updated) {
    sqlite3_stmt *st = NULL;
    peer_slot *list = NULL;
    int n = 0;
    int i;
    if (bad_text(number, SIM_NUM_MAX) || bad_text(name, SIM_NAME_MAX) || bad_text(updated, 40)) {
        return SIM_ERR;
    }
    if (collect_same(db, "SELECT number FROM contacts", number, &list, &n) != 0) {
        return SIM_ERR;
    }
    if (n == 0) {
        sim_free(list);
        if (prep(db, "INSERT INTO contacts(number,name,updated,unread) VALUES(?,?,?,0) "
                     "ON CONFLICT(number) DO UPDATE SET name=excluded.name, updated=excluded.updated",
                 &st) != SIM_OK) {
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
    if (prep(db, "UPDATE contacts SET name=?, updated=? WHERE number=?", &st) != SIM_OK) {
        sim_free(list);
        return SIM_ERR;
    }
    for (i = 0; i < n; i++) {
        sqlite3_reset(st);
        sqlite3_clear_bindings(st);
        sqlite3_bind_text(st, 1, name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, updated, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, list[i].number, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) != SQLITE_DONE) {
            sqlite3_finalize(st);
            sim_free(list);
            return SIM_ERR;
        }
    }
    sqlite3_finalize(st);
    sim_free(list);
    return SIM_OK;
}

typedef struct {
    store_contact row;
    int64_t last_id;
} contact_row;

static void merge_contact(contact_row *dst, const contact_row *src) {
    const char *shown;
    if (saved_name(src->row.name, src->row.number) &&
        (!saved_name(dst->row.name, dst->row.number) || strcmp(src->row.updated, dst->row.updated) > 0)) {
        sim_copy(dst->row.name, sizeof dst->row.name, src->row.name);
    }
    if (strcmp(src->row.updated, dst->row.updated) > 0) {
        sim_copy(dst->row.updated, sizeof dst->row.updated, src->row.updated);
        sim_copy(dst->row.preview, sizeof dst->row.preview, src->row.preview);
    }
    shown = shorter_national(dst->row.number, src->row.number);
    if (shown != NULL) {
        sim_copy(dst->row.number, sizeof dst->row.number, shown);
    }
    dst->row.unread += src->row.unread;
    if (src->last_id > dst->last_id) {
        dst->last_id = src->last_id;
    }
}

static int contact_cmp(const void *va, const void *vb) {
    const contact_row *a = va;
    const contact_row *b = vb;
    if (a->row.unread != b->row.unread) {
        return (a->row.unread < b->row.unread) - (a->row.unread > b->row.unread);
    }
    if (a->last_id != b->last_id) {
        return (a->last_id < b->last_id) - (a->last_id > b->last_id);
    }
    return strcmp(a->row.name, b->row.name);
}

static int take_contact(contact_row **rows, int *n, int *cap, const contact_row *src) {
    int i;
    for (i = 0; i < *n; i++) {
        if (numbers_same((*rows)[i].row.number, src->row.number)) {
            merge_contact(&(*rows)[i], src);
            return 0;
        }
    }
    if (*n == *cap) {
        int next_cap = *cap == 0 ? 8 : *cap * 2;
        contact_row *next = sim_alloc((size_t)next_cap * sizeof(*next));
        if (next == NULL) {
            return -1;
        }
        if (*rows != NULL) {
            memcpy(next, *rows, (size_t)(*n) * sizeof(*next));
            sim_free(*rows);
        }
        *rows = next;
        *cap = next_cap;
    }
    (*rows)[*n] = *src;
    (*n)++;
    return 0;
}

int store_contacts(store *db, store_contact *out, int max) {
    sqlite3_stmt *st = NULL;
    contact_row *rows = NULL;
    int n = 0;
    int cap = 0;
    int rc;
    int i;
    const char *sql =
        "SELECT c.number, c.name, c.unread, c.updated, "
        "IFNULL((SELECT body FROM messages m WHERE m.peer=c.number ORDER BY m.id DESC LIMIT 1), ''), "
        "IFNULL((SELECT MAX(id) FROM messages m WHERE m.peer=c.number), -1) "
        "FROM contacts c "
        "ORDER BY c.unread DESC, "
        "IFNULL((SELECT MAX(id) FROM messages m WHERE m.peer=c.number), -1) DESC, c.name ASC";
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, sql, &st) != SIM_OK) {
        return -1;
    }
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        contact_row src;
        memset(&src, 0, sizeof src);
        sim_copy(src.row.number, sizeof src.row.number, (const char *)sqlite3_column_text(st, 0));
        sim_copy(src.row.name, sizeof src.row.name, (const char *)sqlite3_column_text(st, 1));
        src.row.unread = sqlite3_column_int(st, 2);
        sim_copy(src.row.updated, sizeof src.row.updated, (const char *)sqlite3_column_text(st, 3));
        sim_copy(src.row.preview, sizeof src.row.preview, (const char *)sqlite3_column_text(st, 4));
        src.last_id = sqlite3_column_int64(st, 5);
        if (take_contact(&rows, &n, &cap, &src) != 0) {
            sqlite3_finalize(st);
            sim_free(rows);
            return -1;
        }
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        sim_free(rows);
        return -1;
    }
    if (n > 1) {
        qsort(rows, (size_t)n, sizeof(*rows), contact_cmp);
    }
    if (n > max) {
        n = max;
    }
    for (i = 0; i < n; i++) {
        out[i] = rows[i].row;
    }
    sim_free(rows);
    return n;
}

sim_status store_set_unread(store *db, const char *number, int unread) {
    sqlite3_stmt *st = NULL;
    peer_slot *list = NULL;
    int n = 0;
    int i;
    if (bad_text(number, SIM_NUM_MAX) || unread < 0) {
        return SIM_ERR;
    }
    if (collect_same(db, "SELECT number FROM contacts", number, &list, &n) != 0) {
        return SIM_ERR;
    }
    if (n == 0) {
        sim_free(list);
        return SIM_OK;
    }
    if (prep(db, "UPDATE contacts SET unread=? WHERE number=?", &st) != SIM_OK) {
        sim_free(list);
        return SIM_ERR;
    }
    for (i = 0; i < n; i++) {
        sqlite3_reset(st);
        sqlite3_clear_bindings(st);
        sqlite3_bind_int(st, 1, unread);
        sqlite3_bind_text(st, 2, list[i].number, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) != SQLITE_DONE) {
            sqlite3_finalize(st);
            sim_free(list);
            return SIM_ERR;
        }
    }
    sqlite3_finalize(st);
    sim_free(list);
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
    int rc = SQLITE_DONE;
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, "SELECT id,IFNULL(peer,''),direction,result,started,IFNULL(ended,'') "
                 "FROM calls ORDER BY id ASC", &st) != SIM_OK) {
        return -1;
    }
    while ((rc = sqlite3_step(st)) == SQLITE_ROW && count < max) {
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
    if (scan_failed(rc)) {
        return -1;
    }
    return count;
}

sim_status store_sms_part(store *db, const char *peer, int ref, int total, int seq, const char *body) {
    sqlite3_stmt *st = NULL;
    int rc;
    if (db == NULL || bad_text(peer, SIM_NUM_MAX) || body == NULL || strlen(body) >= SIM_BODY_MAX) {
        return SIM_ERR;
    }
    if (total < 1 || total > SIM_PARTS_MAX || seq < 1 || seq > total) {
        return SIM_ERR;
    }
    if (prep(db, "INSERT INTO sms_parts(peer,ref,total,seq,body) VALUES(?,?,?,?,?)", &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, ref);
    sqlite3_bind_int(st, 3, total);
    sqlite3_bind_int(st, 4, seq);
    sqlite3_bind_text(st, 5, body, -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc == SQLITE_DONE) {
        return SIM_OK;
    }
    if (sqlite3_errcode(db->db) == SQLITE_CONSTRAINT) {
        return SIM_BUSY;
    }
    return SIM_ERR;
}

int store_sms_load(store *db, store_sms_part_row *out, int max) {
    sqlite3_stmt *st = NULL;
    int n = 0;
    int rc = SQLITE_DONE;
    if (db == NULL || out == NULL || max <= 0) {
        return -1;
    }
    if (prep(db, "SELECT peer,ref,total,seq,body FROM sms_parts ORDER BY peer, ref, seq", &st) != SIM_OK) {
        return -1;
    }
    while ((rc = sqlite3_step(st)) == SQLITE_ROW && n < max) {
        memset(&out[n], 0, sizeof out[n]);
        sim_copy(out[n].peer, sizeof out[n].peer, (const char *)sqlite3_column_text(st, 0));
        out[n].ref = sqlite3_column_int(st, 1);
        out[n].total = sqlite3_column_int(st, 2);
        out[n].seq = sqlite3_column_int(st, 3);
        sim_copy(out[n].body, sizeof out[n].body, (const char *)sqlite3_column_text(st, 4));
        n++;
    }
    sqlite3_finalize(st);
    (void)rc;
    return n;
}

sim_status store_sms_clear(store *db, const char *peer, int ref) {
    sqlite3_stmt *st = NULL;
    if (db == NULL || bad_text(peer, SIM_NUM_MAX)) {
        return SIM_ERR;
    }
    if (prep(db, "DELETE FROM sms_parts WHERE peer=? AND ref=?", &st) != SIM_OK) {
        return SIM_ERR;
    }
    sqlite3_bind_text(st, 1, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, ref);
    if (sqlite3_step(st) != SQLITE_DONE) {
        sqlite3_finalize(st);
        return SIM_ERR;
    }
    sqlite3_finalize(st);
    return SIM_OK;
}

static int group_seen(const store_sms_part_row *rows, int at) {
    int j;
    for (j = 0; j < at; j++) {
        if (rows[j].ref == rows[at].ref && sim_eq(rows[j].peer, rows[at].peer)) {
            return 1;
        }
    }
    return 0;
}

static int group_body(const store_sms_part_row *rows, int n, int at, char *text, size_t text_n) {
    int seq;
    size_t used = 0;
    int total = rows[at].total;
    text[0] = '\0';
    if (total < 1 || total > SIM_PARTS_MAX) {
        return -1;
    }
    for (seq = 1; seq <= total; seq++) {
        int j;
        int found = 0;
        size_t len;
        for (j = 0; j < n; j++) {
            if (rows[j].ref == rows[at].ref && rows[j].seq == seq && sim_eq(rows[j].peer, rows[at].peer)) {
                found = 1;
                len = strlen(rows[j].body);
                if (used + len + 1 > text_n) {
                    return -1;
                }
                memcpy(text + used, rows[j].body, len);
                used += len;
                text[used] = '\0';
                break;
            }
        }
        if (!found) {
            return 0;
        }
    }
    return 1;
}

sim_status store_sms_commit(store *db, const char *created) {
    store_sms_part_row *rows;
    int n;
    int i;
    int truncated = 0;
    const char *when = (created != NULL && created[0] != '\0') ? created : "1970-01-01T00:00:00Z";
    if (db == NULL) {
        return SIM_ERR;
    }
    rows = sim_alloc(sizeof(*rows) * 256);
    if (rows == NULL) {
        return SIM_ERR;
    }
    n = store_sms_load(db, rows, 256);
    if (n < 0) {
        sim_free(rows);
        return SIM_ERR;
    }
    for (i = 0; i < n; i++) {
        char text[SIM_BODY_MAX];
        int ready;
        if (group_seen(rows, i)) {
            continue;
        }
        ready = group_body(rows, n, i, text, sizeof text);
        if (ready < 0) {
            truncated = 1;
            continue;
        }
        if (ready == 0) {
            continue;
        }
        if (store_add_message(db, rows[i].peer, "in", text, when, "received", rows[i].total, "", NULL) != SIM_OK) {
            sim_free(rows);
            return SIM_ERR;
        }
        if (store_sms_clear(db, rows[i].peer, rows[i].ref) != SIM_OK) {
            sim_free(rows);
            return SIM_ERR;
        }
    }
    sim_free(rows);
    if (truncated) {
        return SIM_TRUNCATED;
    }
    return SIM_OK;
}
