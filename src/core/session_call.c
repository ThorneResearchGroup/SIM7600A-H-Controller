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

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

atomic_int session_pcm_uplink_stop;

static void start_pcm_thread(session *s);

int refs_have(const char *refs, int mr) {
    const char *p = refs;
    if (refs == NULL) {
        return 0;
    }
    while (*p != '\0') {
        char *end = NULL;
        long value = strtol(p, &end, 10);
        if (end == p) {
            return 0;
        }
        if (value == mr) {
            return 1;
        }
        if (*end == ',') {
            p = end + 1;
            continue;
        }
        return 0;
    }
    return 0;
}

#define VM_MAX_BYTES 960000u

void commit_voicemail(session *s) {
    wav_file *file;
    size_t bytes;
    char path[SIM_PATH_MAX];
    char when[40];
    const char *peer;
    int on;
    file = s->vm;
    bytes = s->vm_bytes;
    on = s->vm_on;
    sim_copy(path, sizeof path, s->vm_path);
    s->vm = NULL;
    s->vm_bytes = 0;
    s->vm_on = 0;
    s->vm_path[0] = '\0';
    if (!on && file == NULL) {
        return;
    }
    if (file != NULL) {
        wav_set_rate(file, s->pcm_hz == 16000 ? 16000 : 8000);
        (void)wav_finish(file);
    }
    if (bytes == 0) {
        if (path[0] != '\0') {
            (void)remove(path);
        }
        emit(s, EV_ERROR, "Voicemail was empty", NULL, 0, 0, 0);
        return;
    }
    peer = s->info.call_peer[0] != '\0' ? s->info.call_peer : "unknown";
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    if (s->db == NULL || store_add_voicemail(s->db, peer, path, when, NULL) != SIM_OK) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
}

void arm_voicemail(session *s) {
    char dir[SIM_PATH_MAX];
    char path[SIM_PATH_MAX];
    int64_t stamp = 0;
    int n;
    if (s->vm != NULL) {
        (void)wav_finish(s->vm);
        s->vm = NULL;
    }
    s->vm_bytes = 0;
    s->vm_on = 0;
    s->vm_path[0] = '\0';
    if (s->cfg.data_dir[0] == '\0') {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    n = snprintf(dir, sizeof dir, "%s/voicemail", s->cfg.data_dir);
    if (n < 0 || (size_t)n >= sizeof dir) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    if (s->io.mkdirs != NULL && s->io.mkdirs(s->io.ctx, dir, 0700) != 0) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    if (s->io.mono_ms != NULL) {
        stamp = s->io.mono_ms(s->io.ctx);
    }
    s->vm_seq++;
    n = snprintf(path, sizeof path, "%s/%lld-%d.wav", dir, (long long)stamp, s->vm_seq);
    if (n < 0 || (size_t)n >= sizeof path) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    s->vm = wav_create(path, s->pcm_hz == 16000 ? 16000 : 8000);
    if (s->vm == NULL) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    sim_copy(s->vm_path, sizeof s->vm_path, path);
    s->vm_on = 1;
}

static void close_pcm_port(session *s) {
    stop_pcm_thread(s);
    if (s->pcm_fd >= 0 && s->io.serial_close != NULL) {
        s->io.serial_close(s->io.ctx, s->pcm_fd);
    }
    s->pcm_fd = -1;
    if (s->pcm_on && s->io.pcm_close != NULL) {
        s->io.pcm_close(s->io.ctx);
    }
    s->pcm_on = 0;
}

void finish_call(session *s, const char *result) {
    char when[40];
    char why[16];
    sim_copy(why, sizeof why, result != NULL && result[0] != '\0' ? result : "ended");
    if (s->info.call_id <= 0 && s->db != NULL) {
        int64_t id = 0;
        iso_now(s, when, sizeof when);
        if (store_add_call(s->db, s->info.call_peer, s->info.call_state == 3 ? "out" : "in", "ringing", when, &id) ==
            SIM_OK) {
            s->info.call_id = id;
        }
    }
    iso_now(s, when, sizeof when);
    if (s->db != NULL && s->info.call_id > 0) {
        store_finish_call(s->db, s->info.call_id, why, when);
    }
    close_pcm_port(s);
    commit_voicemail(s);
    s->pcm_reg_ok = 0;
    s->usb_arm = 0;
    s->usb_hold = 1;
    s->info.call_state = 0;
    s->info.call_answered = 0;
    s->info.call_id = 0;
    s->info.call_muted = 0;
    s->info.call_speaker_muted = 0;
    s->info.call_held = 0;
    s->info.call_waiting[0] = '\0';
    s->call_notified = 0;
    s->ceer_arm = 0;
    s->call_refresh = 0;
    s->clcc_saw_held = 0;
    s->clcc_saw_wait = 0;
    s->clcc_wait_num[0] = '\0';
    s->call_result_pending[0] = '\0';
    emit(s, EV_CALL, s->info.call_peer, why, 0, 0, 0);
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
}

static void open_pcm(session *s) {
    int fd = -1;
    if (!s->cfg.audio_pi || s->pcm_path[0] == '\0' || s->pcm_fd >= 0) {
        return;
    }
    if (s->io.serial_open == NULL || s->io.serial_open(s->io.ctx, s->pcm_path, s->cfg.baud, &fd) != 0 || fd < 0) {
        emit(s, EV_ERROR, "PCM node is missing; leaving the headset jack", NULL, 0, 0, 0);
        return;
    }
    s->pcm_fd = fd;
    if (s->io.pcm_open != NULL &&
        s->io.pcm_open(s->io.ctx, audio_device_name(s->cfg.playback), audio_device_name(s->cfg.capture),
                       s->pcm_hz == 16000 ? 16000 : 8000) == 0) {
        s->pcm_on = 1;
    }
}

static void start_call_pcm(session *s) {
    if (!s->pcm_reg_ok || s->usb_hold || s->info.call_state != 2) {
        return;
    }
    open_pcm(s);
    start_pcm_thread(s);
}

void call_active(session *s) {
    s->info.call_state = 2;
    s->info.call_answered = 1;
    start_call_pcm(s);
    emit(s, EV_CALL, s->info.call_peer, NULL, 0, 2, s->info.call_id);
}

void on_ring(session *s) {
    if (s->info.call_state != 0) {
        return;
    }
    s->info.call_state = 1;
    s->info.call_answered = 0;
    s->info.call_id = 0;
    s->info.call_peer[0] = '\0';
    s->call_notified = 0;
    emit(s, EV_CALL, "", NULL, 0, 1, 0);
}

void on_clip(session *s, const char *line) {
    char number[SIM_NUM_MAX];
    char who[SIM_NAME_MAX];
    if (call_clip(line, number, sizeof number) != SIM_OK) {
        return;
    }
    sim_copy(s->info.call_peer, sizeof s->info.call_peer, number);
    if (s->info.call_state == 0) {
        s->info.call_state = 1;
        s->info.call_answered = 0;
    }
    if (s->info.call_id == 0 && s->db != NULL && s->info.call_state != 0) {
        char when[40];
        int64_t id = 0;
        const char *dir = s->info.call_state == 3 ? "out" : "in";
        iso_now(s, when, sizeof when);
        if (store_add_call(s->db, number, dir, "ringing", when, &id) == SIM_OK) {
            s->info.call_id = id;
        }
    }
    emit(s, EV_CALL, number, NULL, 0, s->info.call_state, s->info.call_id);
    if (!s->call_notified && notify_should(s->call_focused)) {
        contact_label(s, number, who, sizeof who);
        emit(s, EV_NOTIFY, who, "", 0, 0, 0);
        s->call_notified = 1;
    }
}

static void begin_ceer(session *s, const char *stored) {
    const char *why = stored != NULL && stored[0] != '\0' ? stored : "ended";
    sim_copy(s->call_result_pending, sizeof s->call_result_pending, why);
    s->call_ok_active = 0;
    if (s->ceer_arm || !s->info.connected || s->fd < 0) {
        finish_call(s, why);
        if (s->phase == PH_WAIT) {
            go_ready(s);
        }
        return;
    }
    commands_reset(s);
    if (script_add(s, "AT+CEER", TAG_CEER, 5000) != 0) {
        finish_call(s, why);
        go_ready(s);
        return;
    }
    s->ceer_arm = 1;
    s->act = ACT_CALL;
    s->script_i = 0;
    if (send_step(s) != SIM_OK && s->info.call_state != 0) {
        finish_call(s, why);
        if (s->phase == PH_WAIT) {
            go_ready(s);
        }
    }
}

void apply_unsolicited_call(session *s, const char *result) {
    const char *stored = result;
    /* Decline and hangup store the result before CHUP. Do not replace it. */
    if (s->call_result_pending[0] != '\0') {
        stored = s->call_result_pending;
    } else if (sim_eq(result, "ended") && (s->info.call_answered || s->info.call_state == 2)) {
        stored = "answered";
    } else if (sim_eq(result, "ended") && s->info.call_state == 1 && !s->info.call_answered) {
        stored = "missed";
    }
    begin_ceer(s, stored);
}

int script_has_pcm(const session *s, int on) {
    int i;
    const char *cmd = pcm_reg_command(on);
    for (i = s->script_i; i < s->script_n; i++) {
        if (i < 0) {
            continue;
        }
        if (sim_eq(s->script[i].cmd, cmd)) {
            return 1;
        }
    }
    return 0;
}

static void on_voice_line(session *s, int kind) {
    if (kind == 1) {
        if (!s->cfg.audio_pi) {
            return;
        }
        if (s->pcm_path[0] == '\0' && s->cfg.pcm_port[0] == '\0') {
            return;
        }
        s->usb_arm = 1;
        s->usb_hold = 0;
        /* An open PCM fd is not registration. usb_hold is cleared above; a
         * duplicate AT+CPCMREG=1 is dropped only after this command succeeded. */
        if (s->pcm_reg_ok) {
            return;
        }
        if (s->voice_reg_out && s->voice_reg_on) {
            return;
        }
        if (s->usb_reg == 1) {
            return;
        }
        s->usb_reg = 1;
        return;
    }
    close_pcm_port(s);
    s->usb_hold = 1;
    s->pcm_reg_ok = 0;
    if (s->usb_arm || s->voice_reg_out || s->usb_reg == 1) {
        if (!script_has_pcm(s, 0)) {
            s->usb_reg = 2;
        }
    }
    s->usb_arm = 0;
}

int take_voice(session *s, const char *line) {
    int kind = call_voice(line);
    if (kind == 0) {
        return 0;
    }
    if (kind == 1 && s->info.call_state == 3) {
        call_active(s);
    }
    on_voice_line(s, kind);
    return 1;
}

static void on_ccwa(session *s, const char *line) {
    char number[SIM_NUM_MAX];
    char who[SIM_NAME_MAX];
    if (s->info.call_state != 2) {
        return;
    }
    if (call_waiting_line(line, number, sizeof number) != SIM_OK) {
        return;
    }
    sim_copy(s->info.call_waiting, sizeof s->info.call_waiting, number);
    emit(s, EV_CALL, s->info.call_peer, NULL, 0, 2, s->info.call_id);
    contact_label(s, number, who, sizeof who);
    emit(s, EV_NOTIFY, who, "", 0, 0, 0);
}

static void on_clcc(session *s, const char *line) {
    int stat = -1;
    char number[SIM_NUM_MAX];
    number[0] = '\0';
    if (call_list_line(line, &stat, number, sizeof number) != SIM_OK) {
        return;
    }
    if (stat == 0) {
        if (number[0] != '\0') {
            sim_copy(s->info.call_peer, sizeof s->info.call_peer, number);
        }
        return;
    }
    if (stat == 1) {
        s->clcc_saw_held = 1;
        s->info.call_held = 1;
        return;
    }
    if (stat == 5) {
        s->clcc_saw_wait = 1;
        if (number[0] != '\0') {
            sim_copy(s->clcc_wait_num, sizeof s->clcc_wait_num, number);
            sim_copy(s->info.call_waiting, sizeof s->info.call_waiting, number);
        }
    }
}

static void on_ceer_line(session *s, const char *line) {
    char text[160];
    if (call_error_line(line, text, sizeof text) != SIM_OK || text[0] == '\0') {
        return;
    }
    emit(s, EV_ERROR, text, NULL, 0, 0, 0);
}

int take_call_line(session *s, const char *line) {
    if (sim_has(line, "+CCWA:")) {
        char number[SIM_NUM_MAX];
        if (call_waiting_line(line, number, sizeof number) != SIM_OK) {
            return 0;
        }
        on_ccwa(s, line);
        return 1;
    }
    if (sim_has(line, "+CLCC:")) {
        on_clcc(s, line);
        return 1;
    }
    if (sim_has(line, "+CEER:")) {
        on_ceer_line(s, line);
        return 1;
    }
    return 0;
}

void note_pcm_reg_ok(session *s) {
    const char *cmd;
    if (s->script_i < 0 || s->script_i >= s->script_n) {
        return;
    }
    cmd = s->script[s->script_i].cmd;
    if (sim_eq(cmd, pcm_reg_command(0))) {
        s->voice_reg_out = 0;
        s->pcm_reg_ok = 0;
        return;
    }
    if (!sim_eq(cmd, pcm_reg_command(1))) {
        return;
    }
    s->voice_reg_out = 0;
    if (s->usb_hold) {
        s->pcm_reg_ok = 0;
        return;
    }
    s->pcm_reg_ok = 1;
    start_call_pcm(s);
}

void note_call_ok(session *s) {
    const char *cmd;
    if (s->script_i < 0 || s->script_i >= s->script_n) {
        return;
    }
    cmd = s->script[s->script_i].cmd;
    if (strncmp(cmd, "ATD", 3) == 0) {
        s->call_ok_active = 0;
        return;
    }
    if (strncmp(cmd, "AT+CMUT=", 8) == 0 && (cmd[8] == '0' || cmd[8] == '1') && cmd[9] == '\0') {
        s->info.call_muted = cmd[8] == '1';
        s->call_refresh = 1;
        return;
    }
    if (strncmp(cmd, "AT+VMUTE=", 9) == 0 && (cmd[9] == '0' || cmd[9] == '1') && cmd[10] == '\0') {
        s->info.call_speaker_muted = cmd[9] == '1';
        s->call_refresh = 1;
        return;
    }
    if (sim_eq(cmd, "AT+CLCC")) {
        s->info.call_held = s->clcc_saw_held ? 1 : 0;
        if (!s->clcc_saw_wait) {
            s->info.call_waiting[0] = '\0';
        } else if (s->clcc_wait_num[0] != '\0') {
            sim_copy(s->info.call_waiting, sizeof s->info.call_waiting, s->clcc_wait_num);
        }
        s->call_refresh = 1;
    }
}

static int pcm_frame_bytes(const session *s) {
    return s != NULL && s->pcm_hz == 16000 ? 640 : 320;
}

static void set_pcm_hz(session *s, int hz) {
    int rate = hz == 16000 ? 16000 : 8000;
    s->pcm_hz = rate;
    if (s->vm != NULL) {
        wav_set_rate(s->vm, rate);
    }
}

static void drop_script_at(session *s, int index) {
    int j;
    if (index < 0 || index >= s->script_n) {
        return;
    }
    for (j = index; j + 1 < s->script_n; j++) {
        s->script[j] = s->script[j + 1];
    }
    s->script_n--;
    memset(&s->script[s->script_n], 0, sizeof s->script[0]);
}

/* +CPCMFRM: 1 is already 16 kHz. Bandwidth 0 keeps that rate; CPCMFRM=0 cannot. */
static void follow_16khz_script(session *s) {
    int i;
    for (i = s->script_i + 1; i < s->script_n;) {
        if (sim_eq(s->script[i].cmd, "AT+CPCMBANDWIDTH=1,1")) {
            sim_copy(s->script[i].cmd, sizeof s->script[i].cmd, "AT+CPCMBANDWIDTH=0,0");
            i++;
            continue;
        }
        if (sim_eq(s->script[i].cmd, pcm_frm_command())) {
            drop_script_at(s, i);
            continue;
        }
        i++;
    }
}

static int pcm_frm_line_value(const char *line) {
    const char *p;
    char *end = NULL;
    long value;
    if (line == NULL) {
        return -1;
    }
    p = strstr(line, "+CPCMFRM:");
    if (p == NULL) {
        return -1;
    }
    p += 9;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    errno = 0;
    value = strtol(p, &end, 10);
    if (end == p || errno != 0) {
        return -1;
    }
    if (value != 0 && value != 1) {
        return -1;
    }
    return (int)value;
}

int note_pcm_frm_line(session *s, const char *line) {
    int value;
    const char *cmd;
    if (s == NULL || s->script_i < 0 || s->script_i >= s->script_n) {
        return 0;
    }
    cmd = s->script[s->script_i].cmd;
    if (!sim_eq(cmd, "AT+CPCMFRM?")) {
        return 0;
    }
    value = pcm_frm_line_value(line);
    if (value < 0) {
        return 0;
    }
    /* Stay at 8000 until AT+CPCMBANDWIDTH=0,0 returns OK. */
    set_pcm_hz(s, 8000);
    if (value == 1) {
        s->pcm_saw_16 = 1;
        follow_16khz_script(s);
        return 1;
    }
    s->pcm_saw_16 = 0;
    return 1;
}

void note_pcm_query_ok(session *s) {
    const char *cmd;
    if (s == NULL || s->script_i < 0 || s->script_i >= s->script_n) {
        return;
    }
    cmd = s->script[s->script_i].cmd;
    if (sim_eq(cmd, "AT+CPCMBANDWIDTH=0,0")) {
        if (s->pcm_saw_16) {
            set_pcm_hz(s, 16000);
        }
        return;
    }
    if (!sim_eq(cmd, "AT+CPCMFRM?")) {
        return;
    }
    /* A 16 kHz answer waits for the bandwidth OK. Anything else stays at 8000. */
    if (!s->pcm_saw_16) {
        set_pcm_hz(s, 8000);
    }
}

int pcm_setup_error_advances(session *s) {
    const char *cmd;
    if (s == NULL || s->act != ACT_CALL || s->script_i < 0 || s->script_i >= s->script_n) {
        return 0;
    }
    cmd = s->script[s->script_i].cmd;
    if (sim_eq(cmd, "AT+CPCMFRM?")) {
        s->pcm_saw_16 = 0;
        set_pcm_hz(s, 8000);
        return 1;
    }
    if (sim_eq(cmd, "AT+CPCMBANDWIDTH=0,0")) {
        s->pcm_saw_16 = 0;
        set_pcm_hz(s, 8000);
        return 1;
    }
    if (sim_eq(cmd, "AT+CPCMBANDWIDTH=1,1") || sim_eq(cmd, pcm_frm_command())) {
        return 1;
    }
    return 0;
}

void script_pcm_reg(session *s, int on, int timeout_ms) {
    if (!s->cfg.audio_pi) {
        return;
    }
    if (s->pcm_path[0] == '\0' && s->cfg.pcm_port[0] == '\0') {
        return;
    }
    if (on) {
        s->pcm_saw_16 = 0;
        set_pcm_hz(s, 8000);
        script_add(s, "AT+CPCMFRM?", TAG_NONE, timeout_ms);
        script_add(s, "AT+CPCMBANDWIDTH=1,1", TAG_NONE, timeout_ms);
        script_add(s, pcm_frm_command(), TAG_NONE, timeout_ms);
    }
    script_add(s, pcm_reg_command(on), TAG_NONE, timeout_ms);
}

void open_gnss(session *s) {
    int fd = -1;
    if (s->gnss_fd >= 0 || s->gnss_path[0] == '\0' || s->io.serial_open == NULL) {
        return;
    }
    if (s->io.serial_open(s->io.ctx, s->gnss_path, s->cfg.baud, &fd) != 0 || fd < 0) {
        return;
    }
    s->gnss_fd = fd;
}

static void start_gnss_thread(session *s) {
    if (s->gnss_running || s->io.start_gnss == NULL || s->gnss_fd < 0) {
        return;
    }
    if (s->io.start_gnss(s->io.ctx, s, s->gnss_fd) == 0) {
        s->gnss_running = 1;
    }
}

void stop_gnss_thread(session *s) {
    if (!s->gnss_running) {
        return;
    }
    if (s->io.stop_gnss != NULL) {
        s->io.stop_gnss(s->io.ctx);
    }
    s->gnss_running = 0;
}

void sync_gnss_thread(session *s) {
    if (!s->info.gps_on) {
        stop_gnss_thread(s);
        return;
    }
    open_gnss(s);
    start_gnss_thread(s);
}

static void start_pcm_thread(session *s) {
    if (s->pcm_running || s->io.start_pcm == NULL || s->info.call_state != 2 || !s->cfg.audio_pi || s->pcm_fd < 0) {
        return;
    }
    atomic_store(&session_pcm_uplink_stop, 0);
    if (s->io.start_pcm(s->io.ctx, s, s->pcm_fd) == 0) {
        s->pcm_running = 1;
    }
}

void stop_pcm_thread(session *s) {
    if (!s->pcm_running) {
        return;
    }
    atomic_store(&session_pcm_uplink_stop, 1);
    if (s->io.stop_pcm != NULL) {
        s->io.stop_pcm(s->io.ctx);
    }
    s->pcm_running = 0;
    atomic_store(&session_pcm_uplink_stop, 0);
}

void sync_pcm_thread(session *s) {
    if (s->info.call_state != 2 || !s->cfg.audio_pi) {
        stop_pcm_thread(s);
        return;
    }
    /* Settings and audio-route updates must not open PCM before AT+CPCMREG=1. */
    if (!s->pcm_reg_ok || s->usb_hold) {
        return;
    }
    open_pcm(s);
    start_pcm_thread(s);
}

void maybe_usb_audio(session *s) {
    int turn_on;
    if (s->phase != PH_READY || !s->info.connected || s->pin_wait || s->info.paused) {
        return;
    }
    if (s->req_count > 0) {
        return;
    }
    if (s->usb_reg == 1 && (s->usb_hold || s->pcm_reg_ok)) {
        s->usb_reg = 0;
        return;
    }
    if (s->usb_reg != 1 && s->usb_reg != 2) {
        return;
    }
    turn_on = s->usb_reg == 1;
    s->usb_reg = 0;
    commands_reset(s);
    script_pcm_reg(s, turn_on, turn_on ? 30000 : 15000);
    if (s->script_n <= 0) {
        return;
    }
    s->call_ok_active = 0;
    s->call_result_pending[0] = '\0';
    s->voice_reg_on = turn_on;
    s->voice_reg_out = 1;
    begin_filled(s, ACT_CALL);
}

void session_on_nmea(session *s, const char *sentence) {
    gps_fix fix;
    if (s == NULL || sentence == NULL) {
        return;
    }
    if (nmea_parse(sentence, &fix) != SIM_OK || !fix.valid) {
        return;
    }
    pthread_mutex_lock(&s->mu);
    s->info.gps = fix;
    emit_in(s, EV_GPS, NULL, NULL, 0, 1, 0);
    pthread_mutex_unlock(&s->mu);
}

void session_on_fix(session *s, const gps_fix *fix) {
    if (s == NULL || fix == NULL || fix->valid != 1) {
        return;
    }
    pthread_mutex_lock(&s->mu);
    s->info.gps = *fix;
    emit_in(s, EV_GPS, NULL, NULL, 0, 1, 0);
    pthread_mutex_unlock(&s->mu);
}

int session_on_pcm(session *s, const void *frame, size_t n) {
    int played = 0;
    int frame_n;
    if (s == NULL || frame == NULL || s->pcm_fd < 0) {
        return 0;
    }
    frame_n = pcm_frame_bytes(s);
    if ((int)n != frame_n) {
        return 0;
    }
    if (s->vm_on && s->vm != NULL && s->vm_bytes + n <= VM_MAX_BYTES) {
        if (wav_write(s->vm, frame, n) == SIM_OK) {
            s->vm_bytes += n;
        }
    }
    if (!s->info.call_speaker_muted && s->io.pcm_write != NULL) {
        int wrote = s->io.pcm_write(s->io.ctx, frame, n);
        if (wrote > 0) {
            played = wrote;
        }
    }
    return played;
}

int session_pcm_uplink(session *s, int *peak) {
    uint8_t cap[640];
    size_t off = 0;
    int frame_n;
    int got;
    if (peak != NULL) {
        *peak = 0;
    }
    if (s == NULL || s->pcm_fd < 0 || s->io.serial_write == NULL) {
        return 0;
    }
    frame_n = pcm_frame_bytes(s);
    memset(cap, 0, (size_t)frame_n);
    if (!s->info.call_muted && s->io.pcm_read != NULL) {
        got = s->io.pcm_read(s->io.ctx, cap, (size_t)frame_n);
        if (got != frame_n) {
            memset(cap, 0, (size_t)frame_n);
        }
    }
    /* Each modem write is at most 320 bytes. A short write is retried. One empty write is retried; the next empty write returns. */
    {
        int zeros = 0;
        while (off < (size_t)frame_n) {
            size_t ask = (size_t)frame_n - off;
            int wrote;
            if (ask > 320u) {
                ask = 320u;
            }
            wrote = s->io.serial_write(s->io.ctx, s->pcm_fd, cap + off, ask);
            if (wrote < 0 || (size_t)wrote > ask) {
                if (peak != NULL) {
                    *peak = pcm_sample_peak(cap, off);
                }
                return (int)off;
            }
            if (wrote == 0) {
                if (atomic_load(&session_pcm_uplink_stop) || zeros >= 1) {
                    if (peak != NULL) {
                        *peak = pcm_sample_peak(cap, off);
                    }
                    return (int)off;
                }
                zeros++;
                continue;
            }
            off += (size_t)wrote;
        }
    }
    if (peak != NULL) {
        *peak = pcm_sample_peak(cap, off);
    }
    return (int)off;
}
