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

void bump_rev(session *s) {
    pthread_mutex_lock(&s->mu);
    s->rev++;
    pthread_mutex_unlock(&s->mu);
}

static int drop_oldest_refresh(session *s) {
    int i;
    for (i = 0; i < s->ev_count; i++) {
        int idx = (s->ev_head + i) % EV_Q;
        int j;
        if (s->evs[idx].kind != EV_REFRESH) {
            continue;
        }
        for (j = i; j < s->ev_count - 1; j++) {
            int to = (s->ev_head + j) % EV_Q;
            int from = (s->ev_head + j + 1) % EV_Q;
            s->evs[to] = s->evs[from];
        }
        s->ev_count--;
        s->ev_tail = (s->ev_head + s->ev_count) % EV_Q;
        return 1;
    }
    return 0;
}

void emit_in(session *s, int kind, const char *text, const char *extra, int code, int n1, int64_t id) {
    session_event *ev;
    s->rev++;
    if (s->ev_count >= EV_Q && !(kind == EV_NOTIFY && drop_oldest_refresh(s))) {
        s->ev_dropped++;
        return;
    }
    ev = &s->evs[s->ev_tail];
    memset(ev, 0, sizeof *ev);
    ev->kind = kind;
    if (text != NULL) {
        sim_copy(ev->text, sizeof ev->text, text);
    }
    if (extra != NULL) {
        sim_copy(ev->extra, sizeof ev->extra, extra);
    }
    ev->code = code;
    ev->n1 = n1;
    ev->id = id;
    s->ev_tail = (s->ev_tail + 1) % EV_Q;
    s->ev_count++;
}

void emit(session *s, int kind, const char *text, const char *extra, int code, int n1, int64_t id) {
    pthread_mutex_lock(&s->mu);
    emit_in(s, kind, text, extra, code, n1, id);
    pthread_mutex_unlock(&s->mu);
}

int pop_event(session *s, session_event *ev) {
    int ok;
    pthread_mutex_lock(&s->mu);
    if (s->ev_count <= 0) {
        pthread_mutex_unlock(&s->mu);
        return 0;
    }
    *ev = s->evs[s->ev_head];
    s->ev_head = (s->ev_head + 1) % EV_Q;
    s->ev_count--;
    ok = 1;
    pthread_mutex_unlock(&s->mu);
    return ok;
}

void iso_now(session *s, char *buf, size_t n) {
    if (s->io.iso_utc != NULL) {
        s->io.iso_utc(s->io.ctx, buf, n);
        return;
    }
    sim_copy(buf, n, "");
}

void log_msg(session *s, const char *msg) {
    if (s->cfg.log_path[0] == '\0' || s->io.append_file == NULL) {
        return;
    }
    log_append(&s->io, s->cfg.log_path, "info", msg);
}

void tool_clear(session *s) {
    s->info.last_tool[0] = '\0';
}

void tool_line(session *s, const char *text) {
    size_t used;
    size_t add;
    if (text == NULL || text[0] == '\0') {
        return;
    }
    used = strlen(s->info.last_tool);
    add = strlen(text);
    if (used + add + 2 >= sizeof s->info.last_tool) {
        return;
    }
    if (used > 0) {
        s->info.last_tool[used++] = '\n';
    }
    memcpy(s->info.last_tool + used, text, add + 1);
}

void remember_unsupported(session *s, const char *cmd) {
    size_t used = strlen(s->info.unsupported);
    size_t add;
    if (cmd == NULL) {
        return;
    }
    add = strlen(cmd);
    if (used == 0) {
        sim_copy(s->info.unsupported, sizeof s->info.unsupported, cmd);
        return;
    }
    if (used + add + 2 >= sizeof s->info.unsupported) {
        return;
    }
    s->info.unsupported[used++] = ' ';
    memcpy(s->info.unsupported + used, cmd, add + 1);
}

static int tag_of(const char *cmd) {
    if (sim_has(cmd, "HTTPREAD")) {
        return TAG_HTTPREAD;
    }
    if (sim_has(cmd, "CGPADDR") || sim_has(cmd, "IPADDR")) {
        return TAG_CGPADDR;
    }
    if (sim_has(cmd, "CGPSINFO")) {
        return TAG_CGPS;
    }
    if (sim_has(cmd, "CUSD")) {
        return TAG_CUSD;
    }
    if (sim_has(cmd, "CPBR")) {
        return TAG_CPBR;
    }
    if (sim_has(cmd, "CMGR")) {
        return TAG_CMGR;
    }
    if (sim_has(cmd, "CMGL")) {
        return TAG_CMGL;
    }
    if (sim_has(cmd, "CMGS")) {
        return TAG_CMGS;
    }
    if (sim_has(cmd, "CPIN")) {
        return TAG_CPIN;
    }
    if (sim_has(cmd, "CNUM")) {
        return TAG_CNUM;
    }
    if (sim_has(cmd, "=?")) {
        return TAG_PROBE;
    }
    return TAG_NONE;
}

int current_tag(const session *s) {
    if (s->script_i < 0 || s->script_i >= s->script_n) {
        return TAG_NONE;
    }
    return s->script[s->script_i].tag;
}

void free_stage(session *s) {
    sim_free(s->stage);
    s->stage = NULL;
    s->stage_len = 0;
    s->stage_at = -1;
}

void free_snap(session *s) {
    sim_free(s->snap);
    s->snap = NULL;
    s->snap_n = 0;
}

void commands_reset(session *s) {
    if (s->pin_wait && !s->has_saved && s->script_i < s->script_n) {
        memcpy(s->saved, s->script, sizeof s->saved);
        s->saved_n = s->script_n;
        s->saved_i = s->script_i;
        s->has_saved = 1;
    }
    s->script_n = 0;
    s->script_i = 0;
    s->payload_len = 0;
    s->payload_sent = 0;
    s->stage_at = -1;
}

int script_add(session *s, const char *cmd, int tag, int timeout_ms) {
    script_step *step;
    if (cmd == NULL || cmd[0] == '\0' || s->script_n >= SCRIPT_MAX) {
        return -1;
    }
    if (strlen(cmd) >= SIM_CMD_LEN) {
        return -1;
    }
    step = &s->script[s->script_n];
    memset(step, 0, sizeof *step);
    sim_copy(step->cmd, sizeof step->cmd, cmd);
    step->tag = tag;
    step->timeout_ms = timeout_ms;
    s->script_n++;
    return 0;
}

int script_add_auto(session *s, const char *cmd, int timeout_ms) {
    return script_add(s, cmd, tag_of(cmd), timeout_ms);
}

void go_ready(session *s) {
    s->phase = PH_READY;
    s->act = ACT_NONE;
    s->script_n = 0;
    s->script_i = 0;
    s->payload_len = 0;
    s->payload_sent = 0;
    s->call_ok_active = 0;
    s->call_refresh = 0;
    s->voice_reg_out = 0;
    s->svc_note = 0;
    s->svc_kind = 0;
    s->svc_code = 0;
    s->svc_text[0] = '\0';
    {
        int i;
        for (i = 0; i < SCRIPT_MAX; i++) {
            if (sim_has(s->script[i].cmd, "CLCK")) {
                memset(s->script[i].cmd, 0, sizeof s->script[i].cmd);
            }
        }
    }
}

void close_quiet(session *s) {
    stop_gnss_thread(s);
    stop_pcm_thread(s);
    if (s->fd >= 0 && s->io.serial_close != NULL) {
        s->io.serial_close(s->io.ctx, s->fd);
    }
    s->fd = -1;
    if (s->gnss_fd >= 0 && s->io.serial_close != NULL) {
        s->io.serial_close(s->io.ctx, s->gnss_fd);
    }
    s->gnss_fd = -1;
    if (s->pcm_fd >= 0 && s->io.serial_close != NULL) {
        s->io.serial_close(s->io.ctx, s->pcm_fd);
    }
    s->pcm_fd = -1;
    if (s->pcm_on && s->io.pcm_close != NULL) {
        s->io.pcm_close(s->io.ctx);
    }
    s->pcm_on = 0;
    if (s->at != NULL) {
        at_set_transparent(s->at, 0);
        at_bind(s->at, -1);
    }
    mm_release(&s->io, &s->lease);
    s->info.paused = 0;
    s->want_transparent = 0;
    s->usb_arm = 0;
    s->usb_reg = 0;
    s->usb_hold = 0;
    s->pcm_reg_ok = 0;
    s->voice_reg_out = 0;
    s->voice_reg_on = 0;
}

static const int k_backoff[] = {1000, 2000, 4000, 8000, 15000};

static void arm_backoff(session *s) {
    int step = s->backoff_step;
    int64_t now = 0;
    if (step > 4) {
        step = 4;
    }
    if (step < 0) {
        step = 0;
    }
    if (s->io.mono_ms != NULL) {
        now = s->io.mono_ms(s->io.ctx);
    }
    s->backoff_until = now + k_backoff[step];
    if (s->backoff_step < 4) {
        s->backoff_step++;
    }
    s->phase = PH_BACKOFF;
    s->act = ACT_NONE;
    s->script_n = 0;
    s->script_i = 0;
}

void sms_clear_slot(session *s);

void drop_link(session *s, const char *msg) {
    const char *text = (msg != NULL && msg[0] != '\0') ? msg : "Modem disconnected";
    close_quiet(s);
    s->info.connected = 0;
    s->info.data_up = 0;
    s->info.data_internal = 0;
    s->info.gps_on = 0;
    s->pin_wait = 0;
    s->has_saved = 0;
    s->sync_step = 0;
    s->expect_pdu = 0;
    s->inbox_n = 0;
    s->del_n = 0;
    if (s->mms_post && s->db != NULL && s->mms_id > 0) {
        store_update_message(s->db, s->mms_id, "failed", "");
    }
    s->mms_on = 0;
    s->mms_fetch = 0;
    s->mms_post = 0;
    s->mms_q_n = 0;
    s->mms_stored = 0;
    sms_clear_slot(s);
    sms_assembly_clear(&s->assembly);
    free_stage(s);
    free_mms_body(s);
    free_snap(s);
    sim_copy(s->info.error, sizeof s->info.error, text);
    arm_backoff(s);
    emit(s, EV_DISCONNECTED, text, NULL, 0, 0, 0);
}

void fail_action(session *s, const char *msg) {
    int init = s->act == ACT_INIT || !s->info.connected;
    free_stage(s);
    free_snap(s);
    s->sync_step = 0;
    if (s->act == ACT_SMS_SEND) {
        s->sms_failed = 1;
        finish_sms(s);
        return;
    }
    if (s->act == ACT_MMS) {
        if (s->mms_post) {
            mms_mark_failed(s, msg != NULL ? msg : "Modem command failed");
        } else if (!s->mms_stored) {
            mms_store_fallback(s, msg != NULL ? msg : "Modem command failed");
        }
        s->mms_on = 0;
        s->mms_fetch = 0;
        s->mms_post = 0;
        go_ready(s);
        return;
    }
    if (init && s->act == ACT_INIT) {
        drop_link(s, msg);
        return;
    }
    if (!s->info.connected && s->phase != PH_READY) {
        drop_link(s, msg);
        return;
    }
    emit(s, EV_ERROR, msg != NULL ? msg : "Modem command failed", NULL, 0, 0, 0);
    go_ready(s);
}

sim_status write_raw(session *s, const void *data, size_t n) {
    const char *bytes = data;
    size_t off = 0;
    if (s->io.serial_write == NULL || s->fd < 0) {
        return SIM_ERR;
    }
    while (off < n) {
        int wrote = s->io.serial_write(s->io.ctx, s->fd, bytes + off, n - off);
        if (wrote < 0 || (size_t)wrote > n - off || wrote == 0) {
            return SIM_ERR;
        }
        off += (size_t)wrote;
    }
    return SIM_OK;
}

sim_status send_step(session *s) {
    script_step *step;
    sim_status st;
    if (s->script_i >= s->script_n) {
        script_finished(s);
        return SIM_OK;
    }
    step = &s->script[s->script_i];
    s->phase = PH_WAIT;
    s->payload_sent = 0;
    st = at_command(s->at, step->cmd, step->timeout_ms);
    if (st != SIM_OK) {
        fail_action(s, "AT command was rejected");
        return st;
    }
    return SIM_OK;
}

void advance(session *s) {
    s->script_i++;
    send_step(s);
}

void restore_saved(session *s) {
    if (!s->has_saved) {
        return;
    }
    memcpy(s->script, s->saved, sizeof s->script);
    s->script_n = s->saved_n;
    s->script_i = s->saved_i;
    s->has_saved = 0;
}

int queue_push(int *q, int *n, int max, int value) {
    if (value < 0 || *n >= max) {
        return -1;
    }
    q[*n] = value;
    (*n)++;
    return 0;
}

int queue_pop(int *q, int *n) {
    int value;
    int i;
    if (*n <= 0) {
        return -1;
    }
    value = q[0];
    for (i = 1; i < *n; i++) {
        q[i - 1] = q[i];
    }
    (*n)--;
    return value;
}

int begin_filled(session *s, int act) {
    s->act = act;
    s->script_i = 0;
    if (s->script_n <= 0) {
        emit(s, EV_ERROR, "Nothing to send", NULL, 0, 0, 0);
        go_ready(s);
        return -1;
    }
    return send_step(s) == SIM_OK ? 0 : -1;
}

void adopt_list(session *s, const cmd_list *list, int timeout_ms) {
    int i;
    for (i = 0; i < list->n; i++) {
        int tag = tag_of(list->cmd[i]);
        if (list->prompt == i) {
            tag = TAG_PROMPT;
        }
        if (script_add(s, list->cmd[i], tag, timeout_ms) != 0) {
            break;
        }
    }
    if (list->payload_len > 0 && list->payload_len <= (int)sizeof s->payload) {
        memcpy(s->payload, list->payload, (size_t)list->payload_len);
        s->payload_len = list->payload_len;
    }
}

int idle_at(session *s) {
    if (s->phase != PH_READY || (s->at != NULL && at_busy(s->at))) {
        emit(s, EV_ERROR, "Modem is busy", NULL, 0, 0, 0);
        return 0;
    }
    return 1;
}
