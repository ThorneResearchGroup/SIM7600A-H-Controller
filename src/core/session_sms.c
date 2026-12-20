#define _XOPEN_SOURCE 700

#include "session_internal.h"

#include "sim7600/alloc.h"
#include "sim7600/at.h"
#include "sim7600/log.h"
#include "sim7600/mm.h"
#include "sim7600/mms.h"
#include "sim7600/pdu.h"
#include "sim7600/ports.h"
#include "sim7600/sms.h"
#include "sim7600/str.h"
#include "sim7600/text.h"
#include "sim7600/wav.h"

#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int store_load_sending(store *db, store_message *out, int max);

void sms_clear_slot(session *s) {
    memset(s->sms_hex, 0, sizeof s->sms_hex);
    memset(s->sms_mrs, 0, sizeof s->sms_mrs);
    s->sms_parts = 0;
    s->sms_part = 0;
    s->sms_mr_cur = -1;
    s->sms_failed = 0;
    s->sms_id = 0;
    s->sms_peer[0] = '\0';
}

static void on_status_report(session *s, const pdu_message *msg) {
    int i;
    for (i = 0; i < 32; i++) {
        char status[16];
        if (!s->reports[i].live || !refs_have(s->reports[i].refs, msg->mr)) {
            continue;
        }
        if (msg->status_pending) {
            return;
        }
        if (sms_refs_apply(s->reports[i].refs, sizeof s->reports[i].refs, msg->mr, msg->status_ok, status,
                           sizeof status) != SIM_OK) {
            continue;
        }
        if (s->db != NULL) {
            store_update_message(s->db, s->reports[i].id, status, s->reports[i].refs);
        }
        if (sim_eq(status, "delivered") || sim_eq(status, "failed")) {
            s->reports[i].live = 0;
        }
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->reports[i].id);
        return;
    }
}

static int same_incoming(session *s, const char *peer, const char *body, const char *when) {
    store_message *rows;
    int n;
    int i;
    int hit = 0;
    if (s->db == NULL || when == NULL || when[0] == '\0') {
        return 0;
    }
    rows = sim_alloc(sizeof(*rows) * 32);
    if (rows == NULL) {
        return 0;
    }
    n = store_messages_tail(s->db, peer, rows, 32);
    if (n > 0) {
        for (i = 0; i < n; i++) {
            if (sim_eq(rows[i].direction, "in") && sim_eq(rows[i].body, body) && sim_eq(rows[i].created, when)) {
                hit = 1;
                break;
            }
        }
    }
    sim_free(rows);
    return hit;
}

static void preload_other_parts(session *s, const pdu_message *msg) {
    store_sms_part_row *rows;
    int n;
    int i;
    rows = sim_alloc(sizeof(*rows) * 128);
    if (rows == NULL) {
        return;
    }
    n = store_sms_load(s->db, rows, 128);
    if (n > 0) {
        for (i = 0; i < n; i++) {
            if (!sim_eq(rows[i].peer, msg->number) || rows[i].ref != msg->ref || rows[i].seq == msg->seq) {
                continue;
            }
            sms_restore_part(&s->assembly, rows[i].peer, rows[i].ref, rows[i].total, rows[i].seq, rows[i].body);
        }
    }
    sim_free(rows);
}

static void on_deliver(session *s, const pdu_message *msg) {
    char text[SIM_BODY_MAX];
    int indexes[SIM_PARTS_MAX];
    int nindex = 0;
    int assembled;
    int i;
    if (msg->has_concat && s->db != NULL) {
        sim_status put = store_sms_part(s->db, msg->number, msg->ref, msg->total, msg->seq, msg->text);
        if (put == SIM_BUSY) {
            return;
        }
        preload_other_parts(s, msg);
    }
    assembled = sms_assemble(&s->assembly, msg, s->modem_index, text, sizeof text, indexes, &nindex);
    s->modem_index = -1;
    if (assembled == SMS_NEED) {
        return;
    }
    if (assembled != SMS_DONE) {
        emit(s, EV_ERROR, "A multipart SMS was dropped", NULL, 0, 0, 0);
        return;
    }
    if (!msg->has_concat && mms_is_notification(msg->ud_raw, (size_t)msg->ud_raw_len, msg->dest_port)) {
        begin_picture(s, msg, indexes, nindex);
        return;
    }
    if (s->db != NULL && msg->kind == 0 && msg->number[0] != '\0') {
        char when[40];
        char who[SIM_NAME_MAX];
        char line[128];
        int64_t id = 0;
        int focused = numbers_same(s->focus_peer, msg->number);
        int dup = 0;
        if (msg->service_time[0] != '\0') {
            sim_copy(when, sizeof when, msg->service_time);
            dup = same_incoming(s, msg->number, text, msg->service_time);
        } else {
            iso_now(s, when, sizeof when);
        }
        if (!dup && store_add_message(s->db, msg->number, "in", text, when, "received", 1, "", &id) == SIM_OK) {
            if (msg->has_concat) {
                store_sms_clear(s->db, msg->number, msg->ref);
            }
            store_set_unread(s->db, msg->number, focused ? 0 : 1);
            log_sms_line(msg->number, strlen(text), line, sizeof line);
            log_msg(s, line);
            if (notify_should(focused)) {
                contact_label(s, msg->number, who, sizeof who);
                emit(s, EV_NOTIFY, who, msg->number, 0, 0, id);
            }
        }
    }
    if (s->sync_mem != 2) {
        for (i = 0; i < nindex; i++) {
            queue_push(s->delq, &s->del_n, MAINT_MAX, indexes[i]);
        }
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
}

void on_pdu(session *s, const char *hex) {
    pdu_message msg;
    if (pdu_decode(hex, &msg) != SIM_OK) {
        emit(s, EV_ERROR, "Could not decode the message", NULL, 0, 0, 0);
        return;
    }
    if (msg.kind == 1) {
        on_status_report(s, &msg);
        return;
    }
    on_deliver(s, &msg);
}

void session_load_sms_parts(session *s) {
    store_sms_part_row *rows;
    int n;
    int i;
    char when[40];
    if (s == NULL || s->db == NULL) {
        return;
    }
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    store_sms_commit(s->db, when);
    rows = sim_alloc(sizeof(*rows) * 128);
    if (rows == NULL) {
        return;
    }
    n = store_sms_load(s->db, rows, 128);
    if (n > 0) {
        for (i = 0; i < n; i++) {
            sms_restore_part(&s->assembly, rows[i].peer, rows[i].ref, rows[i].total, rows[i].seq, rows[i].body);
        }
    }
    sim_free(rows);
}

void session_ingest_deliver(session *s, const pdu_message *msg) {
    if (s == NULL || msg == NULL) {
        return;
    }
    on_deliver(s, msg);
}

void finish_sms(session *s) {
    char refs[64];
    const char *status = "sent";
    int count = s->sms_part;
    refs[0] = '\0';
    if (s->sms_failed) {
        status = "failed";
    }
    if (count > 0) {
        sms_refs_set(refs, sizeof refs, s->sms_mrs, count);
    }
    if (!s->sms_failed && count > 0) {
        int i;
        for (i = 0; i < 32; i++) {
            if (s->reports[i].live) {
                continue;
            }
            s->reports[i].live = 1;
            s->reports[i].id = s->sms_id;
            sim_copy(s->reports[i].refs, sizeof s->reports[i].refs, refs);
            break;
        }
    }
    if (s->db != NULL && s->sms_id > 0) {
        store_update_message(s->db, s->sms_id, status, refs);
    }
    if (s->sms_failed) {
        emit(s, EV_ERROR, "Message was not sent", NULL, 0, 0, 0);
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->sms_id);
    sms_clear_slot(s);
    go_ready(s);
}

int submit_sms_part(session *s) {
    char cmd[64];
    int len;
    size_t hexlen;
    const char *hex;
    if (s->sms_part < 0 || s->sms_part >= s->sms_parts || s->sms_part >= SIM_PARTS_MAX) {
        return -1;
    }
    hex = s->sms_hex[s->sms_part];
    len = cmgs_tpdu_len(hex);
    if (len < 0) {
        return -1;
    }
    sim_fmt(cmd, sizeof cmd, "AT+CMGS=%d", len);
    hexlen = strlen(hex);
    commands_reset(s);
    memcpy(s->payload, hex, hexlen);
    s->payload[hexlen] = 0x1a;
    s->payload_len = (int)hexlen + 1;
    s->sms_mr_cur = -1;
    s->sms_failed = 0;
    script_add(s, cmd, TAG_CMGS, 60000);
    s->act = ACT_SMS_SEND;
    s->backoff_until = 0;
    send_step(s);
    return 0;
}

void hold_sms(session *s, const char *note) {
    int64_t now = 0;
    const char *line = "no reference";
    if (note != NULL && note[0] != '\0') {
        line = note;
    }
    log_msg(s, line);
    s->sms_failed = 0;
    s->sms_mr_cur = -1;
    commands_reset(s);
    s->phase = PH_WAIT;
    s->act = ACT_SMS_SEND;
    if (s->io.mono_ms != NULL) {
        now = s->io.mono_ms(s->io.ctx);
    }
    s->backoff_until = now + 15000;
}

static int slot_ready(const session *s) {
    if (s->sms_id <= 0 || s->sms_part < 0 || s->sms_part >= s->sms_parts || s->sms_part >= SIM_PARTS_MAX) {
        return 0;
    }
    return s->sms_hex[s->sms_part][0] != '\0';
}

/* 1 = loaded, 0 = nothing sending, -1 = try again later. */
static int load_oldest_sending(session *s) {
    store_message *rows;
    int n;
    int i;
    if (s->db == NULL) {
        return 0;
    }
    rows = sim_alloc(sizeof(*rows) * 8);
    if (rows == NULL) {
        return -1;
    }
    n = store_load_sending(s->db, rows, 8);
    if (n < 0) {
        sim_free(rows);
        return -1;
    }
    for (i = 0; i < n; i++) {
        int count = 0;
        if (pdu_build_submits(rows[i].peer, rows[i].body, 1, s->sms_hex, &count) != SIM_OK) {
            continue;
        }
        s->sms_id = rows[i].id;
        s->sms_parts = count;
        s->sms_part = 0;
        s->sms_failed = 0;
        s->sms_mr_cur = -1;
        memset(s->sms_mrs, 0, sizeof s->sms_mrs);
        sim_copy(s->sms_peer, sizeof s->sms_peer, rows[i].peer);
        sim_free(rows);
        return 1;
    }
    sim_free(rows);
    return 0;
}

static int sms_busy;

void sms_kick(session *s) {
    int64_t now;
    int loaded;
    if (s == NULL || sms_busy) {
        return;
    }
    sms_busy = 1;
    if (s->act == ACT_SMS_SEND && s->phase == PH_WAIT && s->script_n == 0) {
        if (s->info.paused || at_busy(s->at)) {
            sms_busy = 0;
            return;
        }
        now = 0;
        if (s->io.mono_ms != NULL) {
            now = s->io.mono_ms(s->io.ctx);
        }
        if (s->backoff_until > 0 && now >= s->backoff_until) {
            if (submit_sms_part(s) != 0) {
                s->sms_failed = 1;
                finish_sms(s);
            }
        }
        sms_busy = 0;
        return;
    }
    if (s->phase != PH_READY || s->act != ACT_NONE || !s->info.connected || s->pin_wait || s->info.paused) {
        sms_busy = 0;
        return;
    }
    if (s->catch_sms || s->sync_step != 0 || s->inbox_n != 0 || s->del_n != 0 || s->req_count != 0) {
        sms_busy = 0;
        return;
    }
    if (at_busy(s->at)) {
        sms_busy = 0;
        return;
    }
    if (!slot_ready(s)) {
        if (s->sms_id != 0) {
            sms_busy = 0;
            return;
        }
        loaded = load_oldest_sending(s);
        if (loaded != 1) {
            if (loaded == 0) {
                s->sms_id = -1;
            }
            sms_busy = 0;
            return;
        }
    }
    if (submit_sms_part(s) != 0) {
        s->sms_failed = 1;
        finish_sms(s);
    }
    sms_busy = 0;
}

void send_first_cmgs(session *s) {
    s->sms_part = 0;
    s->sms_failed = 0;
    s->sms_mr_cur = -1;
    if (submit_sms_part(s) != 0) {
        s->sms_failed = 1;
        finish_sms(s);
    }
}
