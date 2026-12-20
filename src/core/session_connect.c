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

sim_status load_stage(session *s, const char *path) {
    int64_t sz = 0;
    size_t got = 0;
    int at = s->stage_at;
    free_stage(s);
    s->stage_at = at;
    if (path == NULL || path[0] == '\0') {
        return SIM_OK;
    }
    if (s->io.file_size == NULL || s->io.read_file == NULL) {
        return SIM_ERR;
    }
    if (s->io.file_size(s->io.ctx, path, &sz) != 0) {
        return SIM_ERR;
    }
    if (sz < 0 || sz > SIM_STAGE_MAX) {
        return SIM_TRUNCATED;
    }
    s->stage = sim_alloc((size_t)sz + 1);
    if (s->stage == NULL) {
        return SIM_ERR;
    }
    if (s->io.read_file(s->io.ctx, path, (char *)s->stage, (size_t)sz + 1, &got) != 0) {
        free_stage(s);
        return SIM_ERR;
    }
    s->stage_len = got;
    return SIM_OK;
}

static int need_link(session *s) {
    if (s->info.connected && !s->pin_wait) {
        return 1;
    }
    emit(s, EV_ERROR, s->pin_wait ? "SIM PIN required" : "Modem is not connected", NULL, 0, 0, 0);
    return 0;
}

static int need_internal_data(session *s) {
    if (s->info.data_internal) {
        return 1;
    }
    emit(s, EV_ERROR, "Start the modem data stack first", NULL, 0, 0, 0);
    return 0;
}

static int cap_on(session *s, int on, const char *command) {
    if (on) {
        return 1;
    }
    emit(s, EV_ERROR, "This modem does not support that tool", command, 0, 0, 0);
    return 0;
}

static void scan_bus(session *s, port_scan *scan) {
    memset(scan, 0, sizeof *scan);
    if (s->io.list_dir == NULL) {
        return;
    }
    if (ports_scan(&s->io, "/sys/bus/usb/devices", scan) != SIM_OK) {
        memset(scan, 0, sizeof *scan);
    }
}

static int probe_opens;
static int (*probe_open_fn)(void *ctx, const char *path, int baud, int *fd);

static int probe_count_open(void *ctx, const char *path, int baud, int *fd) {
    int rc;
    if (probe_open_fn == NULL) {
        return -1;
    }
    rc = probe_open_fn(ctx, path, baud, fd);
    if (rc == 0 && fd != NULL && *fd >= 0) {
        probe_opens++;
    }
    return rc;
}

static sim_status classify_count(session *s, const port_scan *scan, port_choice *choice, int *opened) {
    int (*saved)(void *, const char *, int, int *);
    sim_status st;
    saved = s->io.serial_open;
    probe_open_fn = saved;
    probe_opens = 0;
    if (saved != NULL) {
        s->io.serial_open = probe_count_open;
    }
    st = ports_classify(&s->io, scan->nodes, scan->n, s->cfg.baud, choice);
    s->io.serial_open = saved;
    if (opened != NULL) {
        *opened = probe_opens;
    }
    return st;
}

static void wait_for_modem(session *s, port_scan *scan) {
    int64_t start = 0;
    if (s->io.mono_ms != NULL) {
        start = s->io.mono_ms(s->io.ctx);
    }
    for (;;) {
        int64_t now;
        scan_bus(s, scan);
        if (scan->usb[0] != '\0') {
            return;
        }
        if (s->io.mono_ms == NULL) {
            return;
        }
        now = s->io.mono_ms(s->io.ctx);
        if (now < start || now - start >= 20000) {
            return;
        }
    }
}

static int apply_choice(session *s, const port_scan *scan, int *silent, int *probed) {
    port_choice choice;
    int opened = 0;
    memset(&choice, 0, sizeof choice);
    if (silent != NULL) {
        *silent = 0;
    }
    if (probed != NULL) {
        *probed = 0;
    }
    if (s->cfg.port[0] == '\0') {
        sim_status st;
        if (scan->n <= 0) {
            return -1;
        }
        st = classify_count(s, scan, &choice, &opened);
        if (st == SIM_DENIED) {
            (void)ports_grant(&s->io, scan->nodes, scan->n);
            st = classify_count(s, scan, &choice, &opened);
        }
        if (st != SIM_OK || choice.at[0] == '\0') {
            if (silent != NULL && st == SIM_OK && choice.at[0] == '\0' && opened > 0) {
                *silent = 1;
            }
            return -1;
        }
        if (probed != NULL) {
            *probed = 1;
        }
        sim_copy(choice.netdev, sizeof choice.netdev, scan->netdev);
        if (choice.usb[0] == '\0') {
            sim_copy(choice.usb, sizeof choice.usb, scan->usb);
        }
    } else {
        sim_copy(choice.at, sizeof choice.at, s->cfg.port);
        sim_copy(choice.usb, sizeof choice.usb, scan->usb);
        sim_copy(choice.netdev, sizeof choice.netdev, scan->netdev);
    }
    if (s->cfg.gnss_port[0] != '\0') {
        sim_copy(choice.gnss, sizeof choice.gnss, s->cfg.gnss_port);
    }
    if (s->cfg.pcm_port[0] != '\0') {
        sim_copy(choice.pcm, sizeof choice.pcm, s->cfg.pcm_port);
    }
    if (choice.at[0] == '\0') {
        return -1;
    }
    sim_copy(s->at_path, sizeof s->at_path, choice.at);
    sim_copy(s->gnss_path, sizeof s->gnss_path, choice.gnss);
    sim_copy(s->pcm_path, sizeof s->pcm_path, choice.pcm);
    sim_copy(s->netdev, sizeof s->netdev, choice.netdev);
    return 0;
}

static void inhibit_from_usb(session *s, const char *usb) {
    char bus[SIM_PATH_MAX];
    char canon[SIM_PATH_MAX];
    char resolved[PATH_MAX];
    size_t len;
    sim_fmt(bus, sizeof bus, "/sys/bus/usb/devices/%s", usb);
    if (s->io.canon_path != NULL) {
        memset(canon, 0, sizeof canon);
        if (s->io.canon_path(s->io.ctx, bus, canon, sizeof canon) == 0 && canon[0] != '\0') {
            sim_copy(s->inhibit, sizeof s->inhibit, canon);
            return;
        }
        sim_copy(s->inhibit, sizeof s->inhibit, bus);
        return;
    }
    resolved[0] = '\0';
    if (realpath(bus, resolved) != NULL) {
        len = strlen(resolved);
        if (len > 0 && len < sizeof s->inhibit) {
            sim_copy(s->inhibit, sizeof s->inhibit, resolved);
            return;
        }
    }
    sim_copy(s->inhibit, sizeof s->inhibit, bus);
}

static void build_init(session *s) {
    cmd_list audio;
    char note[160];
    char level_cmd[32];
    commands_reset(s);
    s->info.unsupported[0] = '\0';
    caps_init(&s->info.caps);
    script_add(s, "AT", TAG_NONE, 5000);
    script_add(s, "ATE0", TAG_NONE, 5000);
    script_add(s, "AT+CMEE=2", TAG_NONE, 5000);
    script_add(s, "AT+CTZU=1", TAG_NONE, 5000);
    script_add(s, "AT+CMGF=0", TAG_NONE, 5000);
    script_add(s, session_sms_cnmi(), TAG_NONE, 5000);
    script_add(s, "AT+CLIP=1", TAG_NONE, 5000);
    script_add(s, "AT+CCWA=1", TAG_NONE, 5000);
    script_add(s, "AT+CRC=1", TAG_NONE, 5000);
    script_add(s, "AT+CPIN?", TAG_CPIN, 5000);
    script_add(s, "AT+CIMI", TAG_CIMI, 5000);
    script_add(s, "AT+CSVM?", TAG_CSVM, 5000);
    note[0] = '\0';
    if (audio_plan(s->cfg.audio_pi, s->cfg.pcm_port[0] != '\0' || s->pcm_path[0] != '\0', s->cfg.volume, &audio, note,
                   sizeof note) == SIM_OK) {
        int i;
        for (i = 0; i < audio.n; i++) {
            script_add(s, audio.cmd[i], TAG_NONE, 5000);
        }
        if (note[0] != '\0') {
            emit(s, EV_ERROR, note, NULL, 0, 0, 0);
        }
    } else {
        sim_fmt(level_cmd, sizeof level_cmd, "AT+CLVL=%d", s->cfg.volume);
        script_add(s, "AT+CSDVC=1", TAG_NONE, 5000);
        script_add(s, level_cmd, TAG_NONE, 5000);
    }
    script_add(s, "AT+CGPS=?", TAG_PROBE, 5000);
    script_add(s, "AT+HTTPINIT=?", TAG_PROBE, 5000);
    script_add(s, "AT$QCRMCALL=?", TAG_PROBE, 5000);
    script_add(s, "AT+CFTPSSTART=?", TAG_PROBE, 5000);
    script_add(s, "AT+SMTPSRV=?", TAG_PROBE, 5000);
    script_add(s, "AT+CIPMUX?", TAG_PROBE, 5000);
    script_add(s, "AT+NETOPEN=?", TAG_PROBE, 5000);
    script_add(s, "AT+CGACT=?", TAG_PROBE, 5000);
    script_add(s, "AT+CIPOPEN=?", TAG_PROBE, 5000);
    script_add(s, "AT+CNUM", TAG_CNUM, 5000);
}

static int silent_reset_used;
static int64_t usb_cycle_at;

static void remember_hub(session *s, const port_scan *scan) {
    char port[SIM_PATH_MAX];
    if (scan->usb[0] == '\0') {
        return;
    }
    if (ports_modem_hub_port(&s->io, "/sys/bus/usb/devices", scan->usb, port, sizeof port) != SIM_OK) {
        return;
    }
    (void)usb_port_remember(&s->io, s->cfg.data_dir, port);
}

static int cycle_usb(session *s, port_scan *scan, int *silent, int *probed) {
    char port[SIM_PATH_MAX];
    char line[SIM_PATH_MAX + 16];
    int64_t now = 0;
    if (s->io.mono_ms != NULL) {
        now = s->io.mono_ms(s->io.ctx);
    }
    if (usb_recover(&s->io, s->cfg.data_dir, scan->usb, now, &usb_cycle_at, port, sizeof port) != SIM_OK) {
        drop_link(s, "No AT port found");
        return -1;
    }
    sim_fmt(line, sizeof line, "usb cycle %s", port);
    log_msg(s, line);
    wait_for_modem(s, scan);
    if (scan->usb[0] != '\0') {
        inhibit_from_usb(s, scan->usb);
        (void)mm_claim(&s->io, s->inhibit, &s->lease);
    }
    if (apply_choice(s, scan, silent, probed) != 0) {
        drop_link(s, "No AT port found");
        return -1;
    }
    return 0;
}

void begin_connect(session *s) {
    int fd = -1;
    int silent = 0;
    int probed = 0;
    int recovered = 0;
    port_scan scan;
    close_quiet(s);
    s->info.connected = 0;
    s->info.data_up = 0;
    s->info.data_internal = 0;
    s->pin_wait = 0;
    s->has_saved = 0;
    s->imsi[0] = '\0';
    s->saw_operator = 0;
    s->netopen_probe = 0;
    s->cgact_probe = 0;
    s->internal_kind = 0;
    s->status_queued = 0;
    s->cip_links_pending = 0;
    sms_assembly_clear(&s->assembly);
    s->sync_step = 0;
    s->sync_mem = 0;
    s->sync_unread = 0;
    s->catch_sms = 0;
    s->inbox_n = 0;
    s->del_n = 0;
    if (s->cfg.baud <= 0) {
        s->cfg.baud = 115200;
    }
    scan_bus(s, &scan);
    if (scan.usb[0] != '\0') {
        inhibit_from_usb(s, scan.usb);
        (void)mm_claim(&s->io, s->inhibit, &s->lease);
    }
    if (apply_choice(s, &scan, &silent, &probed) != 0) {
        if (silent && s->lease.held && !silent_reset_used) {
            silent_reset_used = 1;
            recovered = 1;
            mm_release(&s->io, &s->lease);
            (void)mm_reset(&s->io);
            wait_for_modem(s, &scan);
            if (scan.usb[0] == '\0') {
                if (cycle_usb(s, &scan, &silent, &probed) != 0) {
                    return;
                }
            } else {
                inhibit_from_usb(s, scan.usb);
                (void)mm_claim(&s->io, s->inhibit, &s->lease);
                silent = 0;
                probed = 0;
                if (apply_choice(s, &scan, &silent, &probed) != 0) {
                    if (cycle_usb(s, &scan, &silent, &probed) != 0) {
                        return;
                    }
                }
            }
        } else if (cycle_usb(s, &scan, &silent, &probed) != 0) {
            return;
        }
    }
    remember_hub(s, &scan);
    if (probed && !recovered) {
        silent_reset_used = 0;
    }
    if (scan.usb[0] == '\0') {
        sim_copy(s->inhibit, sizeof s->inhibit, s->at_path);
        (void)mm_claim(&s->io, s->inhibit, &s->lease);
    }
    if (s->io.serial_open == NULL || s->io.serial_open(s->io.ctx, s->at_path, s->cfg.baud, &fd) != 0 || fd < 0) {
        drop_link(s, "Could not open the AT port");
        return;
    }
    s->fd = fd;
    at_reset(s->at);
    at_bind(s->at, fd);
    /* Save before the command is queued so a dropped port cannot reset again. */
    if (s->cfg.audio_pi && s->cfg.pcm_ready == 0) {
        s->cfg.pcm_ready = 1;
        (void)config_save(&s->cfg, &s->io);
        commands_reset(s);
        s->act = ACT_INIT;
        s->script_i = 0;
        if (script_add(s, "AT+CRESET", TAG_NONE, 20000) != 0) {
            build_init(s);
            s->act = ACT_INIT;
            s->script_i = 0;
            send_step(s);
            return;
        }
        send_step(s);
        return;
    }
    build_init(s);
    s->act = ACT_INIT;
    s->script_i = 0;
    send_step(s);
}

void finish_creset(session *s) {
    port_scan scan;
    /* pcm_ready stays 1 after OK, ERROR, or a vanished port. */
    memset(&scan, 0, sizeof scan);
    if (s->io.list_dir != NULL) {
        wait_for_modem(s, &scan);
    }
    begin_connect(s);
}

int norm_or_error(session *s, const char *in, char *out, size_t n) {
    if (number_normalize(in, out, n) != SIM_OK) {
        emit(s, EV_ERROR, "That number is not valid", NULL, 0, 0, 0);
        return -1;
    }
    return 0;
}

static void radio_fail(session *s) {
    s->radio_set = 0;
    s->net_set = 0;
    emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
}

static void start_handset(session *s, const sim_request *req) {
    char cmd[SIM_CMD_LEN];
    if (!idle_at(s)) {
        return;
    }
    s->radio_set = 0;
    s->net_set = 0;
    cmd[0] = '\0';
    if (req->kind == REQ_AIRPLANE) {
        int online = req->n1 ? 0 : 1;
        if (cfun_command(online, cmd, sizeof cmd) != SIM_OK) {
            radio_fail(s);
            return;
        }
        s->radio_set = 1;
        s->radio_set_online = online;
        commands_reset(s);
        if (script_add(s, cmd, TAG_CFUN, 15000) != 0) {
            radio_fail(s);
            return;
        }
        memset(cmd, 0, sizeof cmd);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_NETWORK) {
        if (cnmp_command(req->n1, cmd, sizeof cmd) != SIM_OK) {
            radio_fail(s);
            return;
        }
        s->net_set = 1;
        s->net_set_mode = req->n1;
        commands_reset(s);
        if (script_add(s, cmd, TAG_CNMP, 15000) != 0) {
            radio_fail(s);
            return;
        }
        memset(cmd, 0, sizeof cmd);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_OPERATOR) {
        if (cops_command(req->text[0] == '\0' ? NULL : req->text, cmd, sizeof cmd) != SIM_OK) {
            radio_fail(s);
            return;
        }
        commands_reset(s);
        if (script_add(s, cmd, TAG_NONE, 15000) != 0) {
            radio_fail(s);
            return;
        }
        memset(cmd, 0, sizeof cmd);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_HANDSET) {
        commands_reset(s);
        if (script_add(s, "AT+CFUN?", TAG_CFUN, 15000) != 0 || script_add(s, "AT+CNMP?", TAG_CNMP, 15000) != 0 ||
            script_add(s, "AT+CPSI?", TAG_CPSI, 15000) != 0) {
            radio_fail(s);
            return;
        }
        begin_filled(s, ACT_USER);
        return;
    }
    commands_reset(s);
    if (script_add(s, "AT+CGSN", TAG_CGSN, 5000) != 0 || script_add(s, "AT+CICCID", TAG_CICCID, 5000) != 0 ||
        script_add(s, "AT+CCLK?", TAG_CCLK, 5000) != 0) {
        radio_fail(s);
        return;
    }
    begin_filled(s, ACT_USER);
}

static void tool_bytes(session *s, const void *data, size_t n) {
    char line[1000];
    if (data == NULL || n == 0) {
        return;
    }
    if (n >= sizeof line) {
        n = sizeof line - 1;
    }
    memcpy(line, data, n);
    line[n] = '\0';
    tool_line(s, line);
}

static void finish_http(session *s) {
    if (s->http_store_fail) {
        return;
    }
    if (s->http_overflow) {
        emit(s, EV_HTTP, "Response is larger than 1 MiB. Choose a file. It is not shown here.", NULL, 0, (int)s->http_len,
             0);
        return;
    }
    emit(s, EV_HTTP, "HTTP response", NULL, 0, (int)s->http_len, 0);
}

void start_one(session *s, const sim_request *req) {
    char cmd[SIM_CMD_LEN];
    char number[SIM_NUM_MAX];
    cmd_list list;
    if (req->kind == REQ_START) {
        if (!s->info.connected) {
            begin_connect(s);
        }
        return;
    }
    if (req->kind == REQ_RETRY) {
        s->backoff_step = 0;
        s->backoff_until = 0;
        begin_connect(s);
        return;
    }
    if (req->kind == REQ_TICK) {
        return;
    }
    if (req->kind == REQ_QUIT) {
        if (s->info.paused && s->at != NULL) {
            at_set_transparent(s->at, 0);
            s->info.paused = 0;
        }
        if (!s->info.connected) {
            s->phase = PH_DOWN;
            emit(s, EV_QUIT, NULL, NULL, 0, 0, 0);
            return;
        }
        commands_reset(s);
        if (s->info.gps_on) {
            script_add(s, "AT+CGPS=0", TAG_NONE, 5000);
        }
        if (s->cfg.quit_hangup && s->info.data_up) {
            cmd_list down;
            int kind = 0;
            if (s->info.data_internal) {
                kind = s->internal_kind == 2 ? 2 : 1;
            }
            if (data_down_plan(kind, &down) == SIM_OK && down.n > 0) {
                script_add(s, down.cmd[0], TAG_NONE, 15000);
            }
        }
        if (s->script_n == 0) {
            close_quiet(s);
            s->info.connected = 0;
            s->phase = PH_DOWN;
            emit(s, EV_QUIT, NULL, NULL, 0, 0, 0);
            return;
        }
        begin_filled(s, ACT_QUIT);
        return;
    }
    if (req->kind == REQ_SEARCH) {
        if (req->text[0] == '\0') {
            s->search_on = 0;
            s->search_pat[0] = '\0';
        } else {
            search_like(req->text, s->search_pat, sizeof s->search_pat);
            s->search_on = 1;
        }
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
        return;
    }
    if (req->kind == REQ_DELETE_MESSAGES) {
        if (s->db != NULL && norm_or_error(s, req->text, number, sizeof number) == 0) {
            store_delete_messages(s->db, number);
            emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
        }
        return;
    }
    if (req->kind == REQ_SAVE_CONTACT) {
        char when[40];
        if (s->db == NULL || norm_or_error(s, req->text, number, sizeof number) != 0) {
            return;
        }
        iso_now(s, when, sizeof when);
        store_save_contact(s->db, number, req->name, when);
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
        return;
    }
    if (req->kind == REQ_SEEN) {
        if (req->text[0] == '\0') {
            s->focus_peer[0] = '\0';
        } else if (norm_or_error(s, req->text, number, sizeof number) == 0) {
            sim_copy(s->focus_peer, sizeof s->focus_peer, number);
            if (s->db != NULL) {
                store_set_unread(s->db, number, 0);
            }
        }
        s->call_focused = req->n1 ? 1 : 0;
        emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
        return;
    }
    if (s->pin_wait && req->kind != REQ_PIN && req->kind != REQ_PUK) {
        emit(s, s->info.puk_left >= 0 ? EV_PUK : EV_PIN, "SIM PIN required", NULL, 0, s->info.pin_left, 0);
        return;
    }
    if (!s->info.connected && req->kind != REQ_PIN && req->kind != REQ_PUK) {
        emit(s, EV_ERROR, "Modem is not connected", NULL, 0, 0, 0);
        return;
    }
    if (req->kind == REQ_PIN || req->kind == REQ_PUK) {
        sim_status st;
        if (req->kind == REQ_PIN) {
            st = pin_command(req->text, cmd, sizeof cmd);
        } else {
            st = puk_command(req->text, req->extra, cmd, sizeof cmd);
        }
        if (st != SIM_OK) {
            emit(s, EV_ERROR, "PIN or PUK was rejected", NULL, 0, 0, 0);
            return;
        }
        commands_reset(s);
        script_add(s, cmd, TAG_CPIN, 15000);
        begin_filled(s, req->kind == REQ_PIN ? ACT_PIN : ACT_PUK);
        return;
    }
    if (!need_link(s)) {
        return;
    }
    if (req->kind == REQ_SEND_SMS) {
        char when[40];
        char line[128];
        int count = 0;
        if (norm_or_error(s, req->extra, number, sizeof number) != 0) {
            return;
        }
        if (pdu_build_submits(number, req->text, 1, s->sms_hex, &count) != SIM_OK || count <= 0) {
            emit(s, EV_ERROR, "That message cannot be sent", NULL, 0, 0, 0);
            return;
        }
        iso_now(s, when, sizeof when);
        s->sms_id = 0;
        s->sms_parts = count;
        sim_copy(s->sms_peer, sizeof s->sms_peer, number);
        if (s->db == NULL ||
            store_add_message(s->db, number, "out", req->text, when, "sending", count, "", &s->sms_id) != SIM_OK) {
            emit(s, EV_ERROR, "Could not store the outgoing SMS", NULL, 0, 0, 0);
            return;
        }
        log_sms_line(number, strlen(req->text), line, sizeof line);
        log_msg(s, line);
        send_first_cmgs(s);
        return;
    }
    if (req->kind == REQ_SEND_MMS) {
        send_outgoing_mms(s, req);
        return;
    }
    if (req->kind == REQ_SYNC_SMS) {
        s->sync_mem = 1;
        s->sync_step = 1;
        s->sync_unread = 0;
        s->inbox_n = 0;
        commands_reset(s);
        script_add(s, "AT+CPMS=\"ME\",\"ME\",\"ME\"", TAG_NONE, 10000);
        begin_filled(s, ACT_SMS_SYNC);
        return;
    }
    if (req->kind == REQ_DIAL) {
        char when[40];
        int64_t id = 0;
        if (s->info.call_state != 0) {
            emit(s, EV_ERROR, "A call is already in progress", NULL, 0, 0, 0);
            return;
        }
        if (norm_or_error(s, req->text, number, sizeof number) != 0) {
            return;
        }
        if (dial_command(number, cmd, sizeof cmd) != SIM_OK) {
            emit(s, EV_ERROR, "That number is not valid", NULL, 0, 0, 0);
            return;
        }
        sim_copy(s->info.call_peer, sizeof s->info.call_peer, number);
        s->info.call_state = 3;
        s->info.call_answered = 0;
        iso_now(s, when, sizeof when);
        if (s->db != NULL && store_add_call(s->db, number, "out", "dialing", when, &id) == SIM_OK) {
            s->info.call_id = id;
        }
        /* ATD OK only means the modem accepted the dial. BEGIN marks it answered. */
        s->call_ok_active = 0;
        s->call_result_pending[0] = '\0';
        commands_reset(s);
        script_pcm_reg(s, 0, 15000);
        script_add(s, cmd, TAG_NONE, 120000);
        emit(s, EV_CALL, number, NULL, 0, 3, s->info.call_id);
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_ANSWER || req->kind == REQ_VOICEMAIL) {
        if (req->kind == REQ_VOICEMAIL) {
            if (s->info.call_state != 1) {
                emit(s, EV_ERROR, "There is no ringing call", NULL, 0, 0, 0);
                return;
            }
            if (!s->cfg.audio_pi || s->pcm_path[0] == '\0') {
                emit(s, EV_ERROR, "Voicemail needs the PCM port", NULL, 0, 0, 0);
                return;
            }
            arm_voicemail(s);
        }
        answer_command(cmd, sizeof cmd);
        s->call_ok_active = 1;
        s->call_result_pending[0] = '\0';
        commands_reset(s);
        script_pcm_reg(s, 0, 15000);
        script_add(s, cmd, TAG_NONE, 30000);
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_HANGUP || req->kind == REQ_DECLINE) {
        const char *result = "ended";
        hangup_command(cmd, sizeof cmd);
        if (req->kind == REQ_DECLINE || (s->info.call_state == 1 && !s->info.call_answered)) {
            result = "declined";
        } else if (s->info.call_answered || s->info.call_state == 2) {
            result = "answered";
        }
        sim_copy(s->call_result_pending, sizeof s->call_result_pending, result);
        s->call_ok_active = 0;
        close_pcm_port(s);
        commands_reset(s);
        script_pcm_reg(s, 0, 15000);
        script_add(s, cmd, TAG_NONE, 15000);
        script_pcm_reg(s, 0, 15000);
        s->usb_reg = 0;
        s->voice_reg_on = 0;
        s->voice_reg_out = script_has_pcm(s, 0);
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_DTMF) {
        if (s->info.call_state != 2) {
            emit(s, EV_ERROR, "The call is not up yet", NULL, 0, 0, 0);
            return;
        }
        if (s->info.call_held) {
            emit(s, EV_ERROR, "The call is on hold", NULL, 0, 0, 0);
            return;
        }
        if (dtmf_command(req->text, cmd, sizeof cmd) != SIM_OK) {
            emit(s, EV_ERROR, "That key is not a tone", NULL, 0, 0, 0);
            return;
        }
        s->call_ok_active = 0;
        s->call_result_pending[0] = '\0';
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 15000);
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_MUTE || req->kind == REQ_SPEAKER_MUTE || req->kind == REQ_HOLD) {
        sim_status built;
        if (s->info.call_state != 2) {
            emit(s, EV_ERROR, "The call is not up yet", NULL, 0, 0, 0);
            return;
        }
        if (req->kind == REQ_MUTE) {
            built = mute_command(req->n1, cmd, sizeof cmd);
        } else if (req->kind == REQ_SPEAKER_MUTE) {
            built = speaker_mute_command(req->n1, cmd, sizeof cmd);
        } else {
            built = hold_command(req->n1, cmd, sizeof cmd);
        }
        if (built != SIM_OK) {
            emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
            return;
        }
        s->call_ok_active = 0;
        s->call_result_pending[0] = '\0';
        s->call_refresh = 0;
        s->clcc_saw_held = 0;
        s->clcc_saw_wait = 0;
        s->clcc_wait_num[0] = '\0';
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 15000);
        if (req->kind == REQ_HOLD) {
            script_add(s, "AT+CLCC", TAG_NONE, 15000);
        }
        begin_filled(s, ACT_CALL);
        return;
    }
    if (req->kind == REQ_IMPORT_PB) {
        s->snap = sim_alloc(sizeof(store_contact) * 256);
        s->snap_n = 0;
        if (s->snap != NULL && s->db != NULL) {
            int n = store_contacts(s->db, s->snap, 256);
            s->snap_n = n > 0 ? n : 0;
        }
        commands_reset(s);
        script_add(s, "AT+CPBS=\"SM\"", TAG_NONE, 5000);
        script_add(s, "AT+CPBR=1,250", TAG_CPBR, 30000);
        script_add(s, "AT+CPBS=\"ME\"", TAG_NONE, 5000);
        script_add(s, "AT+CPBR=1,250", TAG_CPBR, 30000);
        begin_filled(s, ACT_PB);
        return;
    }
    if (req->kind == REQ_WRITE_PB || req->kind == REQ_DELETE_PB) {
        const char *memory = req->n2 == 1 ? "ME" : "SM";
        int truncated = 0;
        if (pb_select_command(memory, cmd, sizeof cmd) != SIM_OK) {
            emit(s, EV_ERROR, "Choose SIM or ME memory", NULL, 0, 0, 0);
            return;
        }
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 5000);
        if (req->kind == REQ_DELETE_PB) {
            if (pb_delete_command(req->n1, cmd, sizeof cmd) != SIM_OK) {
                emit(s, EV_ERROR, "Phonebook index is missing", NULL, 0, 0, 0);
                return;
            }
        } else {
            if (norm_or_error(s, req->text, number, sizeof number) != 0) {
                return;
            }
            if (pb_write_command(req->n1, number, req->name, &truncated, cmd, sizeof cmd) != SIM_OK) {
                emit(s, EV_ERROR, "Could not write that contact", NULL, 0, 0, 0);
                return;
            }
            if (truncated) {
                emit(s, EV_ERROR, "Name was truncated to 14 characters", NULL, 0, 0, 0);
            }
        }
        script_add_auto(s, cmd, 10000);
        begin_filled(s, ACT_PB);
        return;
    }
    if (req->kind == REQ_DATA_UP) {
        int want_internal = req->n1 ? 1 : 0;
        int stack = 0;
        cmd_list down;
        if (want_internal) {
            if (s->internal_kind != 1 && s->internal_kind != 2) {
                emit(s, EV_ERROR, "This modem does not support that tool", NULL, 0, 0, 0);
                return;
            }
            stack = s->internal_kind;
        } else if (!cap_on(s, s->info.caps.data, "AT$QCRMCALL=?")) {
            return;
        }
        if (data_up_plan(&s->cfg, want_internal ? stack : 0, &list) != SIM_OK) {
            emit(s, EV_ERROR, "Could not build the data commands", NULL, 0, 0, 0);
            return;
        }
        s->data_goal = 1;
        s->data_internal_goal = want_internal;
        commands_reset(s);
        if (s->info.data_up && ((want_internal && !s->info.data_internal) || (!want_internal && s->info.data_internal))) {
            int down_kind = s->info.data_internal ? (s->internal_kind == 2 ? 2 : 1) : 0;
            if (data_down_plan(down_kind, &down) == SIM_OK) {
                adopt_list(s, &down, 30000);
            }
        }
        adopt_list(s, &list, 60000);
        begin_filled(s, ACT_DATA);
        return;
    }
    if (req->kind == REQ_DATA_DOWN) {
        int kind = 0;
        if (s->info.data_internal) {
            kind = s->internal_kind == 2 ? 2 : 1;
        }
        if (data_down_plan(kind, &list) != SIM_OK) {
            emit(s, EV_ERROR, "Could not build the data commands", NULL, 0, 0, 0);
            return;
        }
        s->data_goal = 0;
        commands_reset(s);
        adopt_list(s, &list, 30000);
        begin_filled(s, ACT_DATA);
        return;
    }
    if (req->kind == REQ_GPS_START || req->kind == REQ_GPS_STOP) {
        if (!cap_on(s, s->info.caps.gps, "AT+CGPS=?")) {
            return;
        }
        gps_power_command(req->kind == REQ_GPS_START, cmd, sizeof cmd);
        s->gps_goal = req->kind == REQ_GPS_START;
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 10000);
        begin_filled(s, ACT_GPS);
        return;
    }
    if (req->kind == REQ_USSD || req->kind == REQ_USSD_CANCEL) {
        sim_status st;
        if (req->kind == REQ_USSD) {
            st = ussd_command(req->text, cmd, sizeof cmd);
        } else {
            st = ussd_cancel_command(cmd, sizeof cmd);
        }
        if (st != SIM_OK) {
            emit(s, EV_ERROR, "USSD text was rejected", NULL, 0, 0, 0);
            return;
        }
        tool_clear(s);
        commands_reset(s);
        script_add(s, cmd, TAG_CUSD, 30000);
        begin_filled(s, ACT_USSD);
        return;
    }
    if (req->kind == REQ_HTTP) {
        sim_status st;
        uint8_t *buf;
        size_t cap = (size_t)SIM_HTTP_SHOW + 1;
        size_t got = 0;
        if (!need_internal_data(s)) {
            return;
        }
        if (!cap_on(s, s->info.caps.http, "AT+HTTPINIT=?")) {
            return;
        }
        buf = sim_alloc(cap);
        if (buf == NULL) {
            emit(s, EV_ERROR, "HTTP response could not be stored", NULL, 0, 0, 0);
            return;
        }
        st = http_fetch(req->name, req->extra, req->text, buf, cap, &got);
        if (st == SIM_TRUNCATED) {
            sim_free(buf);
            emit(s, EV_ERROR, "HTTP body is too long", NULL, 0, 0, 0);
            return;
        }
        if (st != SIM_OK) {
            sim_free(buf);
            emit(s, EV_ERROR, "HTTP request was rejected", NULL, 0, 0, 0);
            return;
        }
        http_reset(s);
        tool_clear(s);
        if (got > 0) {
            http_append_bytes(s, buf, got);
        }
        sim_free(buf);
        finish_http(s);
        return;
    }
    if (req->kind == REQ_HTTP_CONSOLE) {
        if (!need_internal_data(s)) {
            return;
        }
        if (!http_allowed(req->text)) {
            emit(s, EV_ERROR, "That AT command is not in the HTTP allowlist", NULL, 0, 0, 0);
            return;
        }
        commands_reset(s);
        if (req->text[0] == 'A') {
            script_add_auto(s, req->text, 30000);
        } else {
            sim_fmt(cmd, sizeof cmd, "AT+%s", req->text[0] == '+' ? req->text + 1 : req->text);
            script_add_auto(s, cmd, 30000);
        }
        begin_filled(s, ACT_HTTP);
        return;
    }
    if (req->kind == REQ_FTP) {
        sim_status st;
        uint8_t *buf;
        size_t got = 0;
        const size_t cap = 65536;
        if (!need_internal_data(s)) {
            return;
        }
        if (!cap_on(s, s->info.caps.ftp, "AT+CFTPSSTART=?")) {
            return;
        }
        if (req->n1 == FTP_PUT && req->path[0] != '\0') {
            int64_t sz = 0;
            if (s->io.file_size == NULL || s->io.file_size(s->io.ctx, req->path, &sz) != 0 || sz < 0) {
                emit(s, EV_ERROR, "Could not read the local file", NULL, 0, 0, 0);
                return;
            }
        }
        buf = sim_alloc(cap);
        if (buf == NULL) {
            emit(s, EV_ERROR, "FTP transfer failed", NULL, 0, 0, 0);
            return;
        }
        st = ftp_fetch(&s->cfg, req->n1, req->n2, req->extra, req->path, buf, cap, &got);
        if (st == SIM_ERR && s->cfg.ftp_host[0] == '\0') {
            sim_free(buf);
            emit(s, EV_ERROR, "FTP settings are incomplete", NULL, 0, 0, 0);
            return;
        }
        if (st != SIM_OK) {
            sim_free(buf);
            emit(s, EV_ERROR, st == SIM_DENIED ? "FTP request was rejected" : "FTP transfer failed", NULL, 0, 0, 0);
            return;
        }
        tool_clear(s);
        if (req->n2) {
            tool_line(s, ftp_active_note());
            s->listen_note = 1;
        }
        tool_bytes(s, buf, got);
        sim_free(buf);
        emit(s, EV_FTP, s->info.last_tool, s->listen_note ? ftp_active_note() : NULL, 0, 0, 0);
        s->listen_note = 0;
        return;
    }
    if (req->kind == REQ_MAIL_SEND || req->kind == REQ_MAIL_LIST || req->kind == REQ_MAIL_READ ||
        req->kind == REQ_MAIL_DELETE) {
        sim_status st;
        int op;
        uint8_t *buf;
        size_t got = 0;
        const size_t cap = 65536;
        if (!need_internal_data(s)) {
            return;
        }
        if (!cap_on(s, s->info.caps.mail, "AT+SMTPSRV=?")) {
            return;
        }
        if (req->kind == REQ_MAIL_SEND && req->path[0] != '\0') {
            int64_t sz = 0;
            if (s->io.file_size == NULL || s->io.file_size(s->io.ctx, req->path, &sz) != 0 || sz < 0) {
                emit(s, EV_ERROR, "Could not read the attachment", NULL, 0, 0, 0);
                return;
            }
            if (sz > SIM_STAGE_MAX) {
                emit(s, EV_ERROR, "File is larger than the 5 MiB staging cap", NULL, 0, 0, 0);
                return;
            }
        }
        if (req->kind == REQ_MAIL_SEND) {
            op = MAIL_OP_SEND;
            if (s->cfg.mail_smtp[0] == '\0' || s->cfg.mail_from[0] == '\0') {
                emit(s, EV_ERROR, "Mail settings are incomplete", NULL, 0, 0, 0);
                return;
            }
        } else if (req->kind == REQ_MAIL_LIST) {
            op = MAIL_OP_LIST;
            if (s->cfg.mail_pop[0] == '\0') {
                emit(s, EV_ERROR, "Mail settings are incomplete", NULL, 0, 0, 0);
                return;
            }
        } else if (req->kind == REQ_MAIL_READ) {
            op = MAIL_OP_READ;
            if (s->cfg.mail_pop[0] == '\0') {
                emit(s, EV_ERROR, "Mail settings are incomplete", NULL, 0, 0, 0);
                return;
            }
        } else {
            op = MAIL_OP_DELETE;
            if (s->cfg.mail_pop[0] == '\0') {
                emit(s, EV_ERROR, "Mail settings are incomplete", NULL, 0, 0, 0);
                return;
            }
        }
        buf = sim_alloc(cap);
        if (buf == NULL) {
            emit(s, EV_ERROR, "Mail transfer failed", NULL, 0, 0, 0);
            return;
        }
        st = mail_deliver(&s->cfg, op, req->extra, req->name, req->text, req->path[0] == '\0' ? NULL : req->path, req->n1,
                          buf, cap, &got);
        if (st == SIM_TRUNCATED) {
            sim_free(buf);
            emit(s, EV_ERROR, "Message body is too long", NULL, 0, 0, 0);
            return;
        }
        if (st != SIM_OK) {
            sim_free(buf);
            emit(s, EV_ERROR, "Mail transfer failed", NULL, 0, 0, 0);
            return;
        }
        tool_clear(s);
        tool_bytes(s, buf, got);
        sim_free(buf);
        emit(s, EV_MAIL, s->info.last_tool, NULL, 0, 0, 0);
        return;
    }
    if (req->kind == REQ_SOCKET_ESCAPE) {
        if (s->at != NULL) {
            at_write(s->at, "+++", 3);
            at_set_transparent(s->at, 0);
        }
        s->info.paused = 0;
        s->want_transparent = 0;
        emit(s, EV_PAUSED, "AT port resumed", NULL, 0, 0, 0);
        go_ready(s);
        return;
    }
    if (req->kind == REQ_SOCKET_OPEN || req->kind == REQ_SOCKET_LISTEN || req->kind == REQ_SOCKET_SEND ||
        req->kind == REQ_SOCKET_CLOSE) {
        sock_request sk;
        sim_status st;
        uint8_t raw[SIM_BODY_MAX];
        uint8_t got_buf[1024];
        const void *send_data = NULL;
        size_t send_len = 0;
        size_t got = 0;
        int op;
        if (!need_internal_data(s)) {
            return;
        }
        memset(&sk, 0, sizeof sk);
        sk.link = req->n1;
        if (req->kind == REQ_SOCKET_SEND) {
            if (req->n2) {
                if (hex_decode(req->text, raw, sizeof raw, &send_len) != SIM_OK) {
                    emit(s, EV_ERROR, "Hex payload must be even and hexadecimal", NULL, 0, 0, 0);
                    return;
                }
            } else {
                send_len = strlen(req->text);
                if (send_len == 0 || send_len > sizeof raw) {
                    emit(s, EV_ERROR, "Socket payload was rejected", NULL, 0, 0, 0);
                    return;
                }
                memcpy(raw, req->text, send_len);
            }
            send_data = raw;
            op = SOCK_OP_SEND;
        } else if (req->kind == REQ_SOCKET_CLOSE) {
            op = SOCK_OP_CLOSE;
        } else {
            sk.port = req->n2;
            sk.udp = (req->n3 & SOCKF_UDP) ? 1 : 0;
            sk.listen = (req->kind == REQ_SOCKET_LISTEN || (req->n3 & SOCKF_LISTEN)) ? 1 : 0;
            sk.tls = (req->n3 & SOCKF_TLS) ? 1 : 0;
            sk.verify = (req->n3 & SOCKF_VERIFY_OFF) ? 0 : 1;
            sk.transparent = (req->n3 & SOCKF_TRANSPARENT) ? 1 : 0;
            sim_copy(sk.host, sizeof sk.host, req->extra);
            if (req->path[0] != '\0') {
                sim_copy(sk.ca, sizeof sk.ca, req->path);
            } else {
                sim_copy(sk.ca, sizeof sk.ca, s->cfg.tls_ca);
            }
            sim_copy(sk.cert, sizeof sk.cert, s->cfg.tls_cert);
            sim_copy(sk.key, sizeof sk.key, s->cfg.tls_key);
            op = req->kind == REQ_SOCKET_LISTEN ? SOCK_OP_LISTEN : SOCK_OP_OPEN;
            if (req->kind == REQ_SOCKET_OPEN && sk.transparent) {
                s->want_transparent = 1;
            }
            if (sk.transparent) {
                emit(s, EV_ERROR, "Transparent mode is not available on this computer", NULL, 0, 0, 0);
                return;
            }
        }
        st = tcp_exchange(op, &sk, send_data, send_len, got_buf, sizeof got_buf, &got);
        if (st != SIM_OK) {
            const char *msg = "Socket settings were rejected";
            if (op == SOCK_OP_SEND) {
                msg = "Socket send was rejected";
            } else if (op == SOCK_OP_CLOSE) {
                msg = "Socket close was rejected";
            }
            emit(s, EV_ERROR, msg, NULL, 0, 0, 0);
            return;
        }
        tool_clear(s);
        if (sk.listen) {
            tool_line(s, sock_cgnat_note());
            s->listen_note = 1;
        }
        if (sk.tls && !sk.verify) {
            tool_line(s, "TLS certificate checks are off for this connection");
        }
        if (got > 0) {
            transcript_add(s, (const char *)got_buf, got);
        }
        emit(s, EV_SOCKET, s->listen_note ? sock_cgnat_note() : s->info.last_tool, NULL, 0, (int)got, 0);
        s->listen_note = 0;
        return;
    }
    if (req->kind == REQ_AUDIO) {
        char note[160];
        s->cfg.audio_pi = req->n1 ? 1 : 0;
        if (req->text[0] != '\0') {
            if (sim_eq(req->text, "-")) {
                s->cfg.playback[0] = '\0';
            } else {
                sim_copy(s->cfg.playback, sizeof s->cfg.playback, req->text);
            }
        }
        if (req->extra[0] != '\0') {
            if (sim_eq(req->extra, "-")) {
                s->cfg.capture[0] = '\0';
            } else {
                sim_copy(s->cfg.capture, sizeof s->cfg.capture, req->extra);
            }
        }
        sync_pcm_thread(s);
        note[0] = '\0';
        if (audio_plan(s->cfg.audio_pi, s->pcm_path[0] != '\0', s->cfg.volume, &list, note, sizeof note) != SIM_OK) {
            emit(s, EV_ERROR, "Volume must be from 0 to 5", NULL, 0, 0, 0);
            return;
        }
        if (note[0] != '\0') {
            emit(s, EV_ERROR, note, NULL, 0, 0, 0);
        }
        commands_reset(s);
        adopt_list(s, &list, 5000);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_VOLUME) {
        if (req->n1 < 0 || req->n1 > 5) {
            emit(s, EV_ERROR, "Volume must be from 0 to 5", NULL, 0, 0, 0);
            return;
        }
        s->cfg.volume = req->n1;
        sim_fmt(cmd, sizeof cmd, "AT+CLVL=%d", req->n1);
        commands_reset(s);
        script_add(s, cmd, TAG_NONE, 5000);
        begin_filled(s, ACT_USER);
        return;
    }
    if (req->kind == REQ_AIRPLANE || req->kind == REQ_NETWORK || req->kind == REQ_OPERATOR ||
        req->kind == REQ_HANDSET || req->kind == REQ_IDENTITY) {
        start_handset(s, req);
        return;
    }
    if (req->kind == REQ_FORWARD || req->kind == REQ_BARRING || req->kind == REQ_CALLER_ID ||
        req->kind == REQ_CALL_WAITING) {
        sim_status st = SIM_DENIED;
        if (s->phase != PH_READY || (s->at != NULL && at_busy(s->at))) {
            emit(s, EV_ERROR, "Modem is busy", NULL, 0, 0, 0);
            return;
        }
        s->svc_note = 0;
        s->svc_kind = 0;
        s->svc_code = 0;
        s->svc_text[0] = '\0';
        if (req->kind == REQ_FORWARD) {
            if (req->n2 == 3) {
                if (norm_or_error(s, req->text, number, sizeof number) != 0) {
                    return;
                }
                st = ccfc_command(req->n1, 3, number, cmd, sizeof cmd);
            } else {
                st = ccfc_command(req->n1, req->n2, NULL, cmd, sizeof cmd);
            }
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "That number is not valid", NULL, 0, 0, 0);
                return;
            }
            if (req->n2 == 2) {
                s->svc_note = 1;
                s->svc_kind = 1;
                s->svc_code = req->n1;
            }
        } else if (req->kind == REQ_BARRING) {
            const char *fac = NULL;
            if (req->n1 == 0) {
                fac = "AO";
            } else if (req->n1 == 1) {
                fac = "AI";
            } else if (req->n1 == 2) {
                fac = "OI";
            }
            st = fac == NULL ? SIM_DENIED : clck_command(fac, req->n2, req->text, cmd, sizeof cmd);
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "That password is not valid", NULL, 0, 0, 0);
                return;
            }
        } else if (req->kind == REQ_CALLER_ID) {
            st = clir_command(req->n1, cmd, sizeof cmd);
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
                return;
            }
        } else {
            st = ccwa_service_command(req->n1, cmd, sizeof cmd);
            if (st != SIM_OK) {
                emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
                return;
            }
        }
        commands_reset(s);
        if (script_add(s, cmd, TAG_NONE, 15000) != 0) {
            s->svc_note = 0;
            emit(s, EV_ERROR, "That value is not valid", NULL, 0, 0, 0);
            return;
        }
        memset(cmd, 0, sizeof cmd);
        begin_filled(s, ACT_USER);
        return;
    }
    emit(s, EV_ERROR, "Unsupported request", NULL, 0, 0, 0);
}
