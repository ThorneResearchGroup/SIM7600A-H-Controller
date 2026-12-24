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
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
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
#define VM_KEEP_BYTES 8000u
#define VM_GAP_SAMPLES 1600
#define VM_TONE_SAMPLES 8000
#define VM_SILENCE_SAMPLES (8000 * 5)
#define VM_SILENCE_PEAK 64
#define VM_GREETING "data/voicemail-greeting.wav"

enum { VM_OFF = 0, VM_RING = 1, VM_ANN = 2, VM_REC = 3, VM_LIVE = 4 };
enum { CF_NEED = 0, CF_QUERY = 1, CF_DISABLE = 2, CF_VERIFY = 3, CF_DONE = 4, CF_RESTORE = 5, CF_OFF = 6 };

struct vm_state {
    session *owner;
    int phase;
    int explicit_arm;
    int auto_arm;
    int tone_done;
    int failed;
    int closing;
    int stop;
    int force_pcm;
    int missing_note;
    size_t ann_pos;
    int64_t silence_samples;
    int64_t rec_start_ms;
    int64_t ring_deadline;
    uint8_t *greet;
    size_t greet_n;
    int greet_ok;
};

struct cf_state {
    int local_on;
    int stage;
    int busy;
    int still;
    int reg_mark;
    int enabled[4];
    char number[4][SIM_NUM_MAX];
};

static struct vm_state vm;
static struct cf_state cf;
static int vm_local_force = -1;
static int vm_ring_force = -1;
static int vm_reg_override = -1;

__attribute__((weak)) int voicemail_ring_seconds(const app_config *cfg) {
    (void)cfg;
    return 20;
}

__attribute__((weak)) int voicemail_local_on(const app_config *cfg) {
    (void)cfg;
    return 1;
}

void voicemail_test_hooks(int local, int ring, int reg) {
    vm_local_force = local;
    vm_ring_force = ring;
    vm_reg_override = reg;
}

void voicemail_forget_greeting(void) {
    sim_free(vm.greet);
    vm.greet = NULL;
    vm.greet_n = 0;
    vm.greet_ok = 0;
}

int voicemail_tone_sample(int index) {
    double wave = sin(2.0 * acos(-1.0) * 440.0 * (double)index / 8000.0);
    double scaled = 8000.0 * wave;
    return (int)llround(scaled);
}

static int local_enabled(const session *s) {
    int on = voicemail_local_on(&s->cfg);
    if (vm_local_force >= 0) {
        on = vm_local_force;
    }
    return on ? 1 : 0;
}

static int ring_wait_seconds(const session *s) {
    int sec = voicemail_ring_seconds(&s->cfg);
    if (vm_ring_force >= 0) {
        sec = vm_ring_force;
    }
    if (sec < 5 || sec > 45) {
        return 20;
    }
    return sec;
}

static int reg_now(const session *s) {
    if (vm_reg_override >= 0) {
        return vm_reg_override;
    }
    return s->info.registered;
}

static void vm_bind(session *s) {
    uint8_t *greet;
    size_t greet_n;
    int greet_ok;
    if (s == NULL || vm.owner == s) {
        return;
    }
    greet = vm.greet;
    greet_n = vm.greet_n;
    greet_ok = vm.greet_ok;
    memset(&vm, 0, sizeof vm);
    memset(&cf, 0, sizeof cf);
    vm.greet = greet;
    vm.greet_n = greet_n;
    vm.greet_ok = greet_ok;
    vm.owner = s;
}

static uint32_t rd_le16(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t rd_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int load_greeting(void) {
    FILE *fp;
    unsigned char hdr[44];
    uint32_t rate;
    uint32_t bytes;
    uint8_t *buf;
    if (vm.greet_ok && vm.greet != NULL) {
        return 0;
    }
    vm.greet_ok = 0;
    sim_free(vm.greet);
    vm.greet = NULL;
    vm.greet_n = 0;
    fp = fopen(VM_GREETING, "rb");
    if (fp == NULL) {
        return -1;
    }
    if (fread(hdr, 1, sizeof hdr, fp) != sizeof hdr || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        fclose(fp);
        return -1;
    }
    rate = rd_le32(hdr + 24);
    bytes = rd_le32(hdr + 40);
    if (rd_le16(hdr + 20) != 1 || rd_le16(hdr + 22) != 1 || rd_le16(hdr + 34) != 16 || rate != 8000u) {
        fclose(fp);
        return -1;
    }
    if (bytes == 0 || bytes >= 240000u || (bytes % 2u) != 0) {
        fclose(fp);
        return -1;
    }
    buf = sim_alloc(bytes);
    if (buf == NULL || fread(buf, 1, bytes, fp) != bytes) {
        sim_free(buf);
        fclose(fp);
        return -1;
    }
    fclose(fp);
    vm.greet = buf;
    vm.greet_n = bytes;
    vm.greet_ok = 1;
    return 0;
}

static int pcm_ready(session *s) {
    const char *path;
    int fd = -1;
    path = s->pcm_path[0] != '\0' ? s->pcm_path : s->cfg.pcm_port;
    if (path[0] == '\0' || s->io.serial_open == NULL) {
        return 0;
    }
    if (s->io.serial_open(s->io.ctx, path, s->cfg.baud, &fd) != 0 || fd < 0) {
        return 0;
    }
    if (s->io.serial_close != NULL) {
        s->io.serial_close(s->io.ctx, fd);
    }
    return 1;
}

static int pcm_route_on(const session *s) {
    return s->cfg.audio_pi || (vm.owner == s && vm.force_pcm);
}

static void vm_create_file(session *s) {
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
    s->vm = wav_create(path, 8000);
    if (s->vm == NULL) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        return;
    }
    sim_copy(s->vm_path, sizeof s->vm_path, path);
    s->vm_on = 1;
}

static void vm_discard_file(session *s) {
    wav_file *file = s->vm;
    char path[SIM_PATH_MAX];
    sim_copy(path, sizeof path, s->vm_path);
    s->vm = NULL;
    s->vm_bytes = 0;
    s->vm_on = 0;
    s->vm_path[0] = '\0';
    if (file != NULL) {
        (void)wav_finish(file);
    }
    if (path[0] != '\0') {
        (void)remove(path);
    }
}

static int cf_enabled_saved(void) {
    int reason;
    for (reason = 1; reason <= 3; reason++) {
        if (cf.enabled[reason] && cf.number[reason][0] != '\0') {
            return 1;
        }
    }
    return 0;
}

static int cf_parse_on(const char *text, int reason, int save) {
    int enabled = 0;
    char number[SIM_NUM_MAX];
    const char *p = text;
    number[0] = '\0';
    if (p == NULL) {
        p = "";
    }
    while (*p != '\0') {
        if (strncmp(p, "on", 2) == 0 && (p[2] == '\0' || p[2] == '\n' || p[2] == ' ')) {
            enabled = 1;
            if (p[2] == ' ' && number[0] == '\0') {
                const char *end = strchr(p + 3, '\n');
                size_t n = end != NULL ? (size_t)(end - (p + 3)) : strlen(p + 3);
                if (n >= sizeof number) {
                    n = sizeof number - 1;
                }
                memcpy(number, p + 3, n);
                number[n] = '\0';
            }
        }
        p = strchr(p, '\n');
        if (p == NULL) {
            break;
        }
        p++;
    }
    if (save && reason >= 1 && reason <= 3) {
        cf.enabled[reason] = enabled;
        if (enabled && number[0] != '\0') {
            sim_copy(cf.number[reason], sizeof cf.number[reason], number);
        } else {
            cf.number[reason][0] = '\0';
            cf.enabled[reason] = enabled && number[0] != '\0';
        }
    }
    return enabled;
}

static int cf_start(session *s, int mode) {
    int reason;
    int n = 0;
    commands_reset(s);
    s->call_ok_active = 0;
    s->call_refresh = 0;
    s->call_result_pending[0] = '\0';
    s->svc_note = 1;
    s->svc_kind = 1;
    s->svc_code = 0;
    s->svc_text[0] = '\0';
    for (reason = 1; reason <= 3; reason++) {
        char cmd[96];
        sim_status st;
        if (mode == 0 && !cf.enabled[reason]) {
            continue;
        }
        if (mode == 3 && (!cf.enabled[reason] || cf.number[reason][0] == '\0')) {
            continue;
        }
        if (mode == 3) {
            st = ccfc_command(reason, 3, cf.number[reason], cmd, sizeof cmd);
        } else {
            st = ccfc_command(reason, mode, NULL, cmd, sizeof cmd);
        }
        if (st != SIM_OK || script_add(s, cmd, TAG_NONE, 15000) != 0) {
            continue;
        }
        n++;
    }
    if (n == 0) {
        s->svc_note = 0;
        s->svc_kind = 0;
        return 0;
    }
    cf.busy = 1;
    begin_filled(s, ACT_USER);
    return 1;
}

static void cf_advance_done(session *s) {
    cf.busy = 0;
    s->svc_note = 0;
    s->svc_kind = 0;
    s->svc_text[0] = '\0';
    if (cf.stage == CF_QUERY) {
        cf.stage = CF_DISABLE;
    } else if (cf.stage == CF_DISABLE) {
        cf.stage = CF_VERIFY;
        cf.still = 0;
    } else if (cf.stage == CF_VERIFY) {
        if (cf.still) {
            emit(s, EV_ERROR, "Conditional forwarding is still on", NULL, 0, 0, 0);
        }
        cf.stage = CF_DONE;
    } else if (cf.stage == CF_RESTORE) {
        cf.stage = CF_OFF;
    }
}

static void vm_note_ok(session *s, const char *cmd) {
    int reg_cmd;
    if (s == NULL || cmd == NULL) {
        return;
    }
    vm_bind(s);
    reg_cmd = sim_eq(cmd, "AT+CREG?") || sim_eq(cmd, "AT+CEREG?");
    if (reg_cmd && local_enabled(s)) {
        int reg = reg_now(s);
        if (reg == 0) {
            cf.reg_mark = 0;
        } else if (cf.stage == CF_DONE && reg != cf.reg_mark) {
            cf.reg_mark = reg;
            cf.stage = CF_NEED;
        }
    }
    if (!cf.busy || strncmp(cmd, "AT+CCFC=", 8) != 0) {
        return;
    }
    {
        int reason = atoi(cmd + 8);
        int save = cf.stage == CF_QUERY;
        int enabled = cf_parse_on(s->svc_text, reason, save);
        if (cf.stage == CF_VERIFY && enabled) {
            cf.still = 1;
        }
        s->svc_text[0] = '\0';
    }
    if (s->script_i + 1 >= s->script_n) {
        cf_advance_done(s);
    }
}

static void vm_hangup(session *s) {
    char cmd[16];
    vm.stop = 0;
    (void)hangup_command(cmd, sizeof cmd);
    sim_copy(s->call_result_pending, sizeof s->call_result_pending, "ended");
    s->call_ok_active = 0;
    commands_reset(s);
    script_add(s, cmd, TAG_NONE, 15000);
    script_pcm_reg(s, 0, 15000);
    s->usb_reg = 0;
    s->voice_reg_on = 0;
    s->voice_reg_out = script_has_pcm(s, 0);
    begin_filled(s, ACT_CALL);
}

static int vm_try_answer(session *s) {
    char cmd[8];
    int64_t now;
    if (vm.owner != s || vm.phase != VM_RING || s->info.call_state != 1 || s->info.call_answered) {
        return 0;
    }
    if (s->info.call_waiting[0] != '\0') {
        return 0;
    }
    if (s->io.mono_ms == NULL) {
        return 0;
    }
    now = s->io.mono_ms(s->io.ctx);
    if (now < vm.ring_deadline) {
        return 0;
    }
    if (load_greeting() != 0 || !pcm_ready(s)) {
        if (!vm.missing_note) {
            emit(s, EV_ERROR, "Voicemail recorder unavailable", NULL, 0, 0, 0);
            vm.missing_note = 1;
        }
        return 0;
    }
    vm.auto_arm = 1;
    vm.force_pcm = 1;
    vm.missing_note = 0;
    answer_command(cmd, sizeof cmd);
    s->call_ok_active = 1;
    s->call_result_pending[0] = '\0';
    commands_reset(s);
    script_add(s, cmd, TAG_NONE, 30000);
    begin_filled(s, ACT_CALL);
    return 1;
}

static void cf_poll(session *s) {
    int on = local_enabled(s);
    if (cf.busy && s->phase == PH_READY) {
        cf_advance_done(s);
    }
    if (on != cf.local_on) {
        cf.local_on = on;
        if (!on) {
            if (vm.phase == VM_RING) {
                vm.phase = VM_OFF;
            }
            cf.stage = CF_RESTORE;
        } else {
            cf.stage = CF_NEED;
        }
    }
    if (s->info.call_state != 0 || cf.busy) {
        return;
    }
    if (!on && cf.stage != CF_RESTORE) {
        return;
    }
    if (cf.stage == CF_DONE || cf.stage == CF_OFF) {
        return;
    }
    if (cf.stage == CF_NEED || cf.stage == CF_QUERY) {
        cf.stage = CF_QUERY;
        if (!cf_start(s, 2)) {
            cf.stage = CF_DISABLE;
        } else {
            return;
        }
    }
    if (cf.stage == CF_DISABLE) {
        if (!cf_start(s, 0)) {
            cf.stage = CF_VERIFY;
            cf.still = 0;
        } else {
            return;
        }
    }
    if (cf.stage == CF_VERIFY) {
        cf.still = 0;
        if (!cf_start(s, 2)) {
            cf.stage = CF_DONE;
        }
        return;
    }
    if (cf.stage == CF_RESTORE) {
        if (!cf_enabled_saved() || !cf_start(s, 3)) {
            cf.stage = CF_OFF;
        }
    }
}

static void vm_poll(session *s) {
    if (s->phase != PH_READY || !s->info.connected || s->pin_wait || s->info.paused || s->req_count > 0) {
        return;
    }
    if (s->at != NULL && at_busy(s->at)) {
        return;
    }
    vm_bind(s);
    if (vm.stop && vm.owner == s && s->info.call_state == 2) {
        vm_hangup(s);
        return;
    }
    if (vm_try_answer(s)) {
        return;
    }
    cf_poll(s);
}

static void vm_fill_announcement(session *s, uint8_t *dst, int frame_n) {
    int i;
    size_t greet_samples = vm.greet_n / 2u;
    size_t gap_end = greet_samples + (size_t)VM_GAP_SAMPLES;
    size_t tone_end = gap_end + (size_t)VM_TONE_SAMPLES;
    memset(dst, 0, (size_t)frame_n);
    if (vm.phase != VM_ANN) {
        return;
    }
    for (i = 0; i + 1 < frame_n; i += 2) {
        int sample = 0;
        size_t idx = vm.ann_pos;
        if (idx < greet_samples && vm.greet != NULL) {
            sample = (int)vm.greet[idx * 2u] | ((int)vm.greet[idx * 2u + 1u] << 8);
            if (sample & 0x8000) {
                sample -= 65536;
            }
        } else if (idx >= gap_end && idx < tone_end) {
            sample = voicemail_tone_sample((int)(idx - gap_end));
        }
        dst[i] = (uint8_t)(sample & 0xff);
        dst[i + 1] = (uint8_t)((sample >> 8) & 0xff);
        vm.ann_pos++;
    }
    if (vm.ann_pos >= tone_end) {
        vm.phase = VM_REC;
        vm.tone_done = 1;
        vm.silence_samples = 0;
        vm.rec_start_ms = 0;
        if (s->io.mono_ms != NULL) {
            vm.rec_start_ms = s->io.mono_ms(s->io.ctx);
        }
    }
}

static void vm_release_freed(void) {
    if (!vm.closing) {
        vm.owner = NULL;
    }
}

static void take_vm_call(session *s) {
    int keep = vm.tone_done && s->vm_bytes >= VM_KEEP_BYTES;
    if (!keep) {
        vm_discard_file(s);
    } else {
        vm.closing = 1;
        commit_voicemail(s);
        vm.closing = 0;
    }
    vm.phase = VM_LIVE;
    vm.tone_done = 0;
    vm.stop = 0;
    vm.auto_arm = 0;
    vm.explicit_arm = 0;
}

void commit_voicemail(session *s) {
    wav_file *file;
    size_t bytes;
    char path[SIM_PATH_MAX];
    char when[40];
    const char *peer;
    int on;
    int keep;
    vm_bind(s);
    if (!vm.closing && vm.owner == s && (vm.phase == VM_ANN || vm.phase == VM_REC)) {
        vm.failed = 1;
        if (s->db != NULL && s->info.call_id > 0) {
            iso_now(s, when, sizeof when);
            store_finish_call(s->db, s->info.call_id, "failed", when);
        }
    }
    file = s->vm;
    bytes = s->vm_bytes;
    on = s->vm_on;
    sim_copy(path, sizeof path, s->vm_path);
    s->vm = NULL;
    s->vm_bytes = 0;
    s->vm_on = 0;
    s->vm_path[0] = '\0';
    if (!on && file == NULL) {
        vm_release_freed();
        return;
    }
    if (file != NULL) {
        wav_set_rate(file, 8000);
        (void)wav_finish(file);
    }
    keep = vm.tone_done && bytes >= VM_KEEP_BYTES;
    if (!keep) {
        if (path[0] != '\0') {
            (void)remove(path);
        }
        if (bytes == 0 && !vm.failed) {
            emit(s, EV_ERROR, "Voicemail was empty", NULL, 0, 0, 0);
        }
        vm_release_freed();
        return;
    }
    peer = s->info.call_peer[0] != '\0' ? s->info.call_peer : "unknown";
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    if (s->db == NULL || store_add_voicemail(s->db, peer, path, when, NULL) != SIM_OK) {
        emit(s, EV_ERROR, "Could not save voicemail", NULL, 0, 0, 0);
        vm_release_freed();
        return;
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
    vm_release_freed();
}

void arm_voicemail(session *s) {
    vm_bind(s);
    vm.explicit_arm = 1;
    vm.phase = VM_ANN;
    vm.ann_pos = 0;
    vm.tone_done = 0;
    vm.failed = 0;
    vm.stop = 0;
    vm.silence_samples = 0;
    (void)load_greeting();
    vm_create_file(s);
}

void close_pcm_port(session *s) {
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
    const char *use = result;
    vm_bind(s);
    if (vm.owner == s && s->info.call_answered && (vm.phase == VM_ANN || vm.phase == VM_REC)) {
        if (vm.failed) {
            use = "failed";
        } else if (result != NULL && sim_eq(result, "declined")) {
            use = "declined";
        } else if (!vm.tone_done || s->vm_bytes < VM_KEEP_BYTES) {
            use = "missed";
        } else {
            use = "voicemail";
        }
    }
    vm.closing = 1;
    sim_copy(why, sizeof why, use != NULL && use[0] != '\0' ? use : "ended");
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
    vm.closing = 0;
    vm.phase = VM_OFF;
    vm.explicit_arm = 0;
    vm.auto_arm = 0;
    vm.force_pcm = 0;
    vm.stop = 0;
    vm.tone_done = 0;
    vm.ann_pos = 0;
    vm.missing_note = 0;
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
    call_owner_clear(s);
    emit(s, EV_CALL, s->info.call_peer, why, 0, 0, 0);
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
}

static void open_pcm(session *s) {
    int fd = -1;
    if (!pcm_route_on(s) || s->pcm_path[0] == '\0' || s->pcm_fd >= 0) {
        return;
    }
    if (s->io.serial_open == NULL || s->io.serial_open(s->io.ctx, s->pcm_path, s->cfg.baud, &fd) != 0 || fd < 0) {
        emit(s, EV_ERROR, "PCM node is missing; leaving the headset jack", NULL, 0, 0, 0);
        return;
    }
    s->pcm_fd = fd;
    if (call_owner_conn(s) == NULL && s->io.pcm_open != NULL &&
        s->io.pcm_open(s->io.ctx, audio_device_name(s->cfg.playback), audio_device_name(s->cfg.capture), 8000) == 0) {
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
    int starting;
    vm_bind(s);
    starting = vm.explicit_arm || vm.auto_arm;
    s->info.call_state = 2;
    s->info.call_answered = 1;
    if (starting) {
        vm.explicit_arm = 0;
        vm.auto_arm = 0;
        vm.phase = VM_ANN;
        vm.ann_pos = 0;
        vm.tone_done = 0;
        vm.failed = 0;
        vm.stop = 0;
        vm.silence_samples = 0;
        if (s->vm == NULL) {
            vm_create_file(s);
        }
    } else if (vm.phase == VM_ANN || vm.phase == VM_REC) {
        take_vm_call(s);
    } else if (vm.phase == VM_RING) {
        vm.phase = VM_OFF;
        vm.missing_note = 0;
    }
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
    vm_bind(s);
    if (local_enabled(s) && s->io.mono_ms != NULL && s->info.call_waiting[0] == '\0') {
        vm.phase = VM_RING;
        vm.missing_note = 0;
        vm.ring_deadline = s->io.mono_ms(s->io.ctx) + (int64_t)ring_wait_seconds(s) * 1000;
    }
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
        if (!pcm_route_on(s)) {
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
    /* OK on AT+CHUP ends the call. Leave the script so AT+CPCMREG=0 can follow.
     * call_ok_active stays clear so script_finished does not open the call again. */
    if (sim_eq(cmd, "AT+CHUP")) {
        s->call_ok_active = 0;
        if (s->info.call_state != 0 || s->call_result_pending[0] != '\0') {
            finish_call(s, s->call_result_pending[0] != '\0' ? s->call_result_pending : "ended");
        }
        return;
    }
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
    vm_note_ok(s, cmd);
}

static int pcm_frame_bytes(const session *s) {
    (void)s;
    return 320;
}

int pcm_setup_error_advances(session *s) {
    const char *cmd;
    if (s == NULL || s->act != ACT_CALL || s->script_i < 0 || s->script_i >= s->script_n) {
        return 0;
    }
    cmd = s->script[s->script_i].cmd;
    /* A failed AT+CPCMREG=0 continues. Do not end the call or send AT+CHUP from here. */
    if (sim_eq(cmd, pcm_reg_command(0))) {
        s->voice_reg_out = 0;
        s->pcm_reg_ok = 0;
        return 1;
    }
    return 0;
}

void script_pcm_reg(session *s, int on, int timeout_ms) {
    if (!on && vm.owner == s && !vm.explicit_arm && s->call_ok_active && s->call_result_pending[0] == '\0' &&
        (vm.phase == VM_ANN || vm.phase == VM_REC)) {
        return;
    }
    if (!pcm_route_on(s)) {
        return;
    }
    if (s->pcm_path[0] == '\0' && s->cfg.pcm_port[0] == '\0') {
        return;
    }
    if (on) {
        if (call_owner_begin_vmute(s)) {
            script_add(s, "AT+VMUTE=1", TAG_NONE, timeout_ms);
        }
    } else if (call_owner_end_vmute(s)) {
        script_add(s, "AT+VMUTE=0", TAG_NONE, timeout_ms);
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
    if (s->pcm_running || s->io.start_pcm == NULL || s->info.call_state != 2 || !pcm_route_on(s) || s->pcm_fd < 0) {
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
    if (s->info.call_state != 2 || !pcm_route_on(s)) {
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
        vm_poll(s);
        return;
    }
    if (s->usb_reg != 1 && s->usb_reg != 2) {
        vm_poll(s);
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
    vm_bind(s);
    if (vm.owner == s && vm.phase == VM_REC && s->vm_on && s->vm != NULL && s->vm_bytes + n <= VM_MAX_BYTES) {
        if (wav_write(s->vm, frame, n) == SIM_OK) {
            s->vm_bytes += n;
        } else {
            vm.failed = 1;
            vm.stop = 1;
        }
    }
    if (vm.owner == s && vm.phase == VM_REC) {
        int peak = pcm_sample_peak(frame, n);
        int64_t now = 0;
        if (peak <= VM_SILENCE_PEAK) {
            vm.silence_samples += (int64_t)(n / 2u);
        } else {
            vm.silence_samples = 0;
        }
        if (vm.silence_samples >= VM_SILENCE_SAMPLES || s->vm_bytes >= VM_MAX_BYTES) {
            vm.stop = 1;
        }
        if (s->io.mono_ms != NULL) {
            now = s->io.mono_ms(s->io.ctx);
        }
        if (vm.rec_start_ms > 0 && now >= vm.rec_start_ms + 60000) {
            vm.stop = 1;
        }
    }
    if (call_owner_conn(s) != NULL) {
        call_owner_down(s, frame, n);
        return 0;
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
    vm_bind(s);
    if (vm.owner == s && (vm.phase == VM_ANN || vm.phase == VM_REC)) {
        vm_fill_announcement(s, cap, frame_n);
    } else if (call_owner_conn(s) != NULL) {
        if (!call_owner_take_up(s, cap, (size_t)frame_n)) {
            memset(cap, 0, (size_t)frame_n);
        }
    } else if (!s->info.call_muted && s->io.pcm_read != NULL) {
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
