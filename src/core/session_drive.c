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

static int start_unread_catchup(session *s) {
    s->catch_sms = 0;
    s->sync_unread = 1;
    s->sync_mem = 1;
    s->sync_step = 1;
    s->inbox_n = 0;
    commands_reset(s);
    if (script_add(s, "AT+CPMS=\"ME\",\"ME\",\"ME\"", TAG_NONE, 10000) != 0) {
        s->sync_step = 0;
        s->sync_mem = 0;
        s->sync_unread = 0;
        fail_action(s, "SMS sync failed");
        return 1;
    }
    begin_filled(s, ACT_SMS_SYNC);
    return 1;
}

static int pump_maint(session *s) {
    char cmd[64];
    int idx;
    if (s->phase != PH_READY || !s->info.connected || s->pin_wait || s->info.paused) {
        return 0;
    }
    if (s->req_count > 0) {
        return 0;
    }
    idx = queue_pop(s->delq, &s->del_n);
    if (idx >= 0) {
        sim_fmt(cmd, sizeof cmd, "AT+CMGD=%d", idx);
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 10000);
        begin_filled(s, ACT_MAINT);
        return 1;
    }
    idx = queue_pop(s->inbox, &s->inbox_n);
    if (idx >= 0) {
        s->modem_index = idx;
        sim_fmt(cmd, sizeof cmd, "AT+CMGR=%d", idx);
        commands_reset(s);
        script_add(s, cmd, TAG_CMGR, 15000);
        begin_filled(s, ACT_MAINT);
        return 1;
    }
    if (s->sync_step == 3) {
        if (s->sync_mem == 1) {
            s->sync_mem = 2;
            s->sync_step = 1;
            commands_reset(s);
            script_add(s, "AT+CPMS=\"SM\",\"SM\",\"SM\"", TAG_NONE, 10000);
            begin_filled(s, ACT_SMS_SYNC);
            return 1;
        }
        s->sync_step = 0;
        s->sync_mem = 0;
        s->sync_unread = 0;
        emit(s, EV_REFRESH, "SMS sync finished", NULL, 0, 0, 0);
        /* Catch-up starts on the next idle poll, still before status. */
        if (s->catch_sms) {
            return 1;
        }
    }
    if (s->catch_sms && s->sync_step == 0 && s->inbox_n == 0 && s->del_n == 0) {
        return start_unread_catchup(s);
    }
    return 0;
}

static void maybe_status(session *s) {
    int64_t now;
    if (s->phase != PH_READY || !s->info.connected || s->pin_wait || s->info.paused || s->req_count > 0) {
        return;
    }
    if (s->io.mono_ms == NULL) {
        return;
    }
    now = s->io.mono_ms(s->io.ctx);
    if (now <= 0) {
        return;
    }
    if (s->info.gps_on && now >= s->next_gps) {
        s->next_gps = now + 2000;
        commands_reset(s);
        script_add(s, "AT+CGPSINFO", TAG_CGPS, 5000);
        begin_filled(s, ACT_STATUS);
        return;
    }
    if (now >= s->next_status) {
        s->next_status = now + 15000;
        commands_reset(s);
        script_add(s, "AT+CSQ", TAG_CSQ, 5000);
        script_add(s, "AT+COPS?", TAG_COPS, 5000);
        script_add(s, "AT+CEREG?", TAG_CEREG, 5000);
        script_add(s, "AT+CREG?", TAG_CREG, 5000);
        begin_filled(s, ACT_STATUS);
    }
}

static void maybe_backoff(session *s) {
    int64_t now;
    if (s->phase != PH_BACKOFF || s->io.mono_ms == NULL) {
        return;
    }
    now = s->io.mono_ms(s->io.ctx);
    if (now <= 0 || now < s->backoff_until) {
        return;
    }
    begin_connect(s);
}

static int pop_request(session *s, sim_request *req) {
    if (s->req_count <= 0) {
        return 0;
    }
    *req = s->reqs[s->req_head];
    memset(&s->reqs[s->req_head], 0, sizeof s->reqs[0]);
    s->req_head = (s->req_head + 1) % REQ_Q;
    s->req_count--;
    return 1;
}

static int take_end_call(session *s) {
    sim_request req;
    int kind;
    if (s->req_count <= 0) {
        return 0;
    }
    kind = s->reqs[s->req_head].kind;
    if (kind != REQ_HANGUP && kind != REQ_DECLINE) {
        return 0;
    }
    if (!pop_request(s, &req)) {
        return 0;
    }
    /* Drop the pending command only. The AT port stays open. */
    if (s->at != NULL) {
        at_reset(s->at);
    }
    start_one(s, &req);
    memset(&req, 0, sizeof req);
    return 1;
}

static void drive(session *s) {
    if (s->phase == PH_WAIT) {
        at_event ev;
        int rc;
        if (take_end_call(s)) {
            return;
        }
        if (s->at == NULL) {
            return;
        }
        rc = at_poll(s->at, &ev);
        if (rc > 0) {
            handle_at(s, &ev);
        }
        return;
    }
    if (s->info.paused && s->phase == PH_READY && s->at != NULL) {
        at_event ev;
        if (at_poll(s->at, &ev) > 0) {
            handle_at(s, &ev);
            return;
        }
    }
    if (s->phase == PH_READY || s->phase == PH_DOWN || s->phase == PH_BACKOFF) {
        sim_request req;
        if (pop_request(s, &req)) {
            start_one(s, &req);
            memset(&req, 0, sizeof req);
            return;
        }
    }
    if (s->phase == PH_BACKOFF) {
        maybe_backoff(s);
        return;
    }
    if (s->phase == PH_READY && s->info.connected && !s->info.paused && s->at != NULL) {
        at_event ev;
        if (at_poll(s->at, &ev) > 0) {
            handle_at(s, &ev);
        }
    }
    if (s->phase == PH_READY) {
        maybe_usb_audio(s);
        if (s->phase != PH_READY) {
            return;
        }
        if (pump_maint(s)) {
            return;
        }
        if (s->phase == PH_READY) {
            try_mms(s);
        }
        if (s->phase != PH_READY) {
            return;
        }
        maybe_status(s);
    }
}

session *session_new(const platform *io, const app_config *cfg, store *db) {
    session *s;
    if (io == NULL || cfg == NULL) {
        return NULL;
    }
    s = sim_alloc(sizeof *s);
    if (s == NULL) {
        return NULL;
    }
    s->io = *io;
    s->cfg = *cfg;
    s->db = db;
    s->fd = -1;
    s->gnss_fd = -1;
    s->pcm_fd = -1;
    s->lease.pid = -1;
    s->lease.fd = -1;
    s->stage_at = -1;
    s->mms_body_at = -1;
    s->modem_index = -1;
    s->info.rssi = -1;
    s->info.radio_online = 1;
    s->info.pin_left = -1;
    s->info.puk_left = -1;
    s->next_status = 15000;
    s->next_gps = 2000;
    caps_init(&s->info.caps);
    sms_assembly_init(&s->assembly);
    s->at = at_new(&s->io);
    if (s->at == NULL) {
        sim_free(s);
        return NULL;
    }
    if (pthread_mutex_init(&s->mu, NULL) != 0) {
        at_close(s->at);
        sim_free(s);
        return NULL;
    }
    return s;
}

void session_free(session *s) {
    if (s == NULL) {
        return;
    }
    close_quiet(s);
    commit_voicemail(s);
    at_close(s->at);
    sim_free(s->http);
    sim_free(s->sock_log);
    free_stage(s);
    free_mms_body(s);
    free_snap(s);
    pthread_mutex_destroy(&s->mu);
    sim_free(s);
}

void session_set_config(session *s, const app_config *cfg) {
    app_config next;
    if (s == NULL || cfg == NULL) {
        return;
    }
    next = *cfg;
    keep_learned(next.apn, sizeof next.apn, s->cfg.apn, s->keep_apn);
    keep_learned(next.mmsc, sizeof next.mmsc, s->cfg.mmsc, s->keep_mmsc);
    keep_learned(next.mms_proxy, sizeof next.mms_proxy, s->cfg.mms_proxy, s->keep_proxy);
    keep_learned(next.mailbox, sizeof next.mailbox, s->cfg.mailbox, s->keep_mailbox);
    if (next.apn[0] != '\0' && !sim_eq(next.apn, s->cfg.apn)) {
        s->keep_apn = 0;
    }
    if (next.mmsc[0] != '\0' && !sim_eq(next.mmsc, s->cfg.mmsc)) {
        s->keep_mmsc = 0;
    }
    if (next.mms_proxy[0] != '\0' && !sim_eq(next.mms_proxy, s->cfg.mms_proxy)) {
        s->keep_proxy = 0;
    }
    if (next.mailbox[0] != '\0' && !sim_eq(next.mailbox, s->cfg.mailbox)) {
        s->keep_mailbox = 0;
    }
    s->cfg = next;
    pthread_mutex_lock(&s->mu);
    mirror_service(s);
    pthread_mutex_unlock(&s->mu);
    sync_pcm_thread(s);
}

sim_status session_request(session *s, const sim_request *req) {
    if (s == NULL || req == NULL) {
        return SIM_ERR;
    }
    if (s->info.paused && req->kind != REQ_SOCKET_ESCAPE && req->kind != REQ_TICK && req->kind != REQ_QUIT) {
        emit(s, EV_ERROR, "The AT port is paused for a transparent socket", NULL, 0, 0, 0);
        return SIM_BUSY;
    }
    if (s->req_count >= REQ_Q) {
        return SIM_BUSY;
    }
    s->reqs[s->req_tail] = *req;
    s->req_tail = (s->req_tail + 1) % REQ_Q;
    s->req_count++;
    return SIM_OK;
}

int session_poll(session *s, session_event *ev) {
    if (s == NULL || ev == NULL) {
        return -1;
    }
    if (pop_event(s, ev)) {
        return 1;
    }
    drive(s);
    if (pop_event(s, ev)) {
        return 1;
    }
    return 0;
}

int session_wait(session *s, int timeout_ms) {
    int rc;
    if (s == NULL || s->io.wait_fd == NULL || s->fd < 0 || timeout_ms <= 0) {
        return 0;
    }
    rc = s->io.wait_fd(s->io.ctx, s->fd, timeout_ms);
    if (rc < 0) {
        return 0;
    }
    if (rc == 0) {
        return 1;
    }
    return rc;
}

unsigned session_rev(const session *s) {
    session *mut;
    unsigned rev;
    if (s == NULL) {
        return 0;
    }
    mut = (session *)s;
    pthread_mutex_lock(&mut->mu);
    rev = s->rev;
    pthread_mutex_unlock(&mut->mu);
    return rev;
}

const char *session_sms_cnmi(void) {
    return "AT+CNMI=2,1,0,1,0";
}

const char *session_payload(const session *s, size_t *len) {
    if (s == NULL) {
        return NULL;
    }
    if (s->http != NULL && s->http_len > 0) {
        if (len != NULL) {
            *len = s->http_len;
        }
        return s->http;
    }
    if (s->sock_log != NULL && s->sock_len > 0) {
        if (len != NULL) {
            *len = s->sock_len;
        }
        return s->sock_log;
    }
    if (len != NULL) {
        *len = strlen(s->info.last_tool);
    }
    return s->info.last_tool;
}

const char *session_socket_log(const session *s, size_t *len) {
    if (s == NULL || s->sock_log == NULL || s->sock_len == 0) {
        if (len != NULL) {
            *len = 0;
        }
        return "";
    }
    if (len != NULL) {
        *len = s->sock_len;
    }
    return s->sock_log;
}

int session_contacts(session *s, store_contact *out, int max) {
    if (s == NULL || s->db == NULL) {
        return -1;
    }
    return store_contacts(s->db, out, max);
}

int session_messages(session *s, const char *peer, store_message *out, int max) {
    if (s == NULL || s->db == NULL) {
        return -1;
    }
    return store_messages(s->db, peer, out, max);
}

int session_calls(session *s, store_call *out, int max) {
    if (s == NULL || s->db == NULL) {
        return -1;
    }
    return store_calls(s->db, out, max);
}

int session_search_results(session *s, store_message *out, int max) {
    if (s == NULL || s->db == NULL || !s->search_on) {
        return -1;
    }
    return store_search(s->db, s->search_pat, out, max);
}

void session_info_copy(const session *s, session_info *out) {
    session *mut;
    if (s == NULL || out == NULL) {
        return;
    }
    mut = (session *)s;
    pthread_mutex_lock(&mut->mu);
    *out = s->info;
    pthread_mutex_unlock(&mut->mu);
}

store *session_db(session *s) {
    if (s == NULL) {
        return NULL;
    }
    return s->db;
}
