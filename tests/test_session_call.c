#define _XOPEN_SOURCE 700

#include <cmocka.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/pdu.h"
#include "sim7600/session.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include "session_fake.h"

#pragma message "pcm reg gate"
#pragma message "pcm rate match"
#pragma message "call stays 8 khz"
#pragma message "call audio stays up"
#pragma message "pcm reg only"
#pragma message "hangup sends chup"
#pragma message "module resets once"

static int count_text(const char *hay, const char *needle) {
    int n = 0;
    const char *p = hay;
    size_t len;
    if (hay == NULL || needle == NULL || needle[0] == '\0') {
        return 0;
    }
    len = strlen(needle);
    while ((p = strstr(p, needle)) != NULL) {
        n++;
        p += len;
    }
    return n;
}

static void exercise_pcm_reg_gate(void) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    int i;
    int saw_reg;
    const char *reg;

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.start_pcm = fake_start_pcm;
    io.stop_pcm = fake_stop_pcm;
    io.pcm_open = fake_pcm_open;
    io.pcm_write = fake_pcm_write;
    io.pcm_read = fake_pcm_read_dev;
    io.pcm_close = fake_pcm_close;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
    cfg.audio_pi = 1;
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_state = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    assert_int_equal(info.call_state, 2);
    assert_int_equal(fake.pcm_starts, 0);

    clear_sent(&fake);
    session_set_config(modem, &cfg);
    assert_int_equal(fake.pcm_starts, 0);
    memset(&req, 0, sizeof req);
    req.kind = REQ_AUDIO;
    req.n1 = 1;
    sim_copy(req.text, sizeof req.text, "playback.test");
    sim_copy(req.extra, sizeof req.extra, "capture.test");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        if (strstr(fake.sent, "AT+CLVL=") != NULL) {
            break;
        }
    }
    assert_non_null(strstr(fake.sent, "AT+CLVL="));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    assert_int_equal(fake.pcm_starts, 0);
    assert_int_equal(fake.pcm_stops, 0);

    clear_sent(&fake);
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_AUDIO;
    req.n1 = 1;
    sim_copy(req.text, sizeof req.text, "playback.late");
    sim_copy(req.extra, sizeof req.extra, "capture.late");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    saw_reg = 0;
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
        if (!saw_reg) {
            assert_int_equal(fake.pcm_starts, 0);
            if (strstr(fake.sent, "AT+CPCMREG=1\n") != NULL) {
                session_set_config(modem, &cfg);
                assert_int_equal(fake.pcm_starts, 0);
                saw_reg = 1;
            }
        } else if (fake.pcm_starts == 1) {
            break;
        }
    }
    assert_int_equal(saw_reg, 1);
    assert_int_equal(fake.pcm_starts, 1);
    reg = strstr(fake.sent, "AT+CPCMREG=1\n");
    assert_non_null(reg);
    assert_null(strstr(fake.sent, "AT+CPCMFRM"));
    assert_null(strstr(fake.sent, "AT+CPCMBANDWIDTH"));
    assert_int_equal(count_text(fake.sent, "AT+CPCMREG=1\n"), 1);
    assert_int_equal(fake.pcm_stops, 0);

    clear_sent(&fake);
    session_set_config(modem, &cfg);
    assert_int_equal(fake.pcm_starts, 1);
    assert_int_equal(fake.pcm_stops, 0);
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    memset(&req, 0, sizeof req);
    req.kind = REQ_AUDIO;
    req.n1 = 1;
    sim_copy(req.text, sizeof req.text, "playback.after");
    sim_copy(req.extra, sizeof req.extra, "capture.after");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        if (strstr(fake.sent, "AT+CLVL=") != NULL) {
            break;
        }
    }
    assert_non_null(strstr(fake.sent, "AT+CLVL="));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    assert_int_equal(fake.pcm_starts, 1);
    assert_int_equal(fake.pcm_stops, 0);

    clear_sent(&fake);
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 20; i++) {
        session_poll(modem, &ev);
    }
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    assert_int_equal(fake.pcm_starts, 1);
    assert_int_equal(fake.pcm_stops, 0);
    printf("pcm reg gate\n");
    session_free(modem);
}

static void exercise_call_control(int computer) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    uint8_t frame[320];
    const char *clip;
    const char *ccwa;
    const char *chld;
    const char *clcc;
    int i;
    int saw_call;
    int saw_notify;
    int saw_ring;
    int saw_normal;
    int dev_before;
    int from_before;
    int modem_before;
    char vm_root[64];
    vm_root[0] = '\0';
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    if (computer) {
        io.start_pcm = fake_start_pcm;
        io.stop_pcm = fake_stop_pcm;
        io.pcm_open = fake_pcm_open;
        io.pcm_write = fake_pcm_write;
        io.pcm_read = fake_pcm_read_dev;
        io.pcm_close = fake_pcm_close;
    }
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    if (computer) {
        sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
        cfg.audio_pi = 1;
        io.mkdirs = fake_mkdirs;
        sim_copy(vm_root, sizeof vm_root, "/tmp/sim7600-vm-XXXXXX");
        assert_non_null(mkdtemp(vm_root));
        sim_copy(cfg.data_dir, sizeof cfg.data_dir, vm_root);
    }
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    clip = strstr(fake.sent, "AT+CLIP=1\n");
    ccwa = strstr(fake.sent, "AT+CCWA=1\n");
    assert_non_null(clip);
    assert_non_null(ccwa);
    assert_true(clip < ccwa);

    memset(&req, 0, sizeof req);
    req.kind = REQ_MUTE;
    req.n1 = 1;
    expect_now(modem, &req, "The call is not up yet");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SPEAKER_MUTE;
    req.n1 = 1;
    expect_now(modem, &req, "The call is not up yet");
    memset(&req, 0, sizeof req);
    req.kind = REQ_HOLD;
    req.n1 = 2;
    expect_now(modem, &req, "The call is not up yet");

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_state = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);
    assert_non_null(strstr(fake.sent, "ATA\n"));
    assert_null(strstr(fake.sent, "AT+CHLD="));
    if (computer) {
        clear_sent(&fake);
        queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            if (strstr(fake.sent, "AT+CPCMREG=1\n") != NULL && fake.pcm_starts == 1) {
                break;
            }
        }
        assert_int_equal(fake.pcm_starts, 1);
        assert_non_null(strstr(fake.sent, "AT+CPCMREG=1\n"));
        assert_null(strstr(fake.sent, "AT+CPCMFRM"));
        assert_null(strstr(fake.sent, "AT+CPCMBANDWIDTH"));
        memset(frame, 0x22, sizeof frame);
        fake.pcm_to_dev = 0;
        fake.pcm_from_dev = 0;
        fake.pcm_to_modem = 0;
        fake.pcm_last_n = 0;
        session_on_pcm(modem, frame, 320);
        assert_int_equal(fake.pcm_played[0], 0x22);
        assert_int_equal(fake.pcm_played[319], 0x22);
        assert_int_equal(fake.pcm_to_dev, 320);
        assert_int_equal(fake.pcm_from_dev, 0);
        assert_int_equal(fake.pcm_to_modem, 0);
        assert_int_equal(session_pcm_uplink(modem, NULL), 320);
        assert_int_equal(fake.pcm_from_dev, 320);
        assert_int_equal(fake.pcm_last_n, 320);
        assert_int_equal(fake.pcm_last[0], 0x11);
        {
            extern atomic_int session_pcm_uplink_stop;
            int left;
            fake.pcm_zero_left = 40;
            left = fake.pcm_zero_left;
            atomic_store(&session_pcm_uplink_stop, 1);
            assert_int_equal(session_pcm_uplink(modem, NULL), 0);
            assert_true(fake.pcm_zero_left >= left - 1);
            atomic_store(&session_pcm_uplink_stop, 0);
            fake.pcm_zero_left = 30;
            assert_true(session_pcm_uplink(modem, NULL) < 320);
            assert_true(fake.pcm_zero_left > 0);
            fake.pcm_zero_left = 0;
        }
    } else {
        assert_null(strstr(fake.sent, "AT+CPCMREG"));
        assert_int_equal(fake.pcm_starts, 0);
    }

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_MUTE;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_muted = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_muted) {
            break;
        }
    }
    assert_int_equal(info.call_muted, 1);
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);
    assert_non_null(strstr(fake.sent, "AT+CMUT=1\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    assert_null(strstr(fake.sent, "AT+CHLD="));
    if (computer) {
        from_before = fake.pcm_from_dev;
        dev_before = fake.pcm_to_dev;
        modem_before = fake.pcm_to_modem;
        memset(frame, 0x22, sizeof frame);
        session_on_pcm(modem, frame, 320);
        assert_int_equal(fake.pcm_from_dev, from_before);
        assert_int_equal(fake.pcm_to_dev, dev_before + 320);
        assert_int_equal(fake.pcm_to_modem, modem_before);
        assert_int_equal(session_pcm_uplink(modem, NULL), 320);
        assert_int_equal(fake.pcm_from_dev, from_before);
        assert_int_equal(fake.pcm_last_n, 320);
        assert_int_equal(fake.pcm_last[0], 0);
        assert_int_equal(fake.pcm_last[319], 0);
        memset(frame, 0x22, sizeof frame);
        session_on_pcm(modem, frame, 320);
        assert_int_equal(fake.pcm_played[0], 0x22);
        assert_int_equal(fake.pcm_played[319], 0x22);
        assert_int_equal(fake.pcm_stops, 0);
    }

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SPEAKER_MUTE;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_speaker_muted = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_speaker_muted) {
            break;
        }
    }
    assert_int_equal(info.call_speaker_muted, 1);
    assert_int_equal(info.call_muted, 1);
    assert_non_null(strstr(fake.sent, "AT+VMUTE=1\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    if (computer) {
        dev_before = fake.pcm_to_dev;
        memset(frame, 0x22, sizeof frame);
        session_on_pcm(modem, frame, 320);
        assert_int_equal(fake.pcm_to_dev, dev_before);
        assert_int_equal(fake.pcm_last[0], 0);
        assert_int_equal(fake.pcm_last[319], 0);
        assert_int_equal(fake.pcm_stops, 0);
    }

    clear_sent(&fake);
    sim_copy(fake.clcc, sizeof fake.clcc, "\r\n+CLCC: 1,0,1,0,0,\"+15550099\",145\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_HOLD;
    req.n1 = 2;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_held = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_held) {
            break;
        }
    }
    assert_int_equal(info.call_held, 1);
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);
    chld = strstr(fake.sent, "AT+CHLD=2\n");
    clcc = strstr(fake.sent, "AT+CLCC\n");
    assert_non_null(chld);
    assert_non_null(clcc);
    assert_true(chld < clcc);
    assert_null(strstr(fake.sent, "AT+CHUP"));

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DTMF;
    sim_copy(req.text, sizeof req.text, "5");
    expect_now(modem, &req, "The call is on hold");
    assert_null(strstr(fake.sent, "AT+VTS"));
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.call_held, 1);

    saw_call = 0;
    saw_notify = 0;
    saw_ring = 0;
    queue_text(&fake, "\r\n+CCWA: \"+15551212\",145,1\r\n");
    for (i = 0; i < 30; i++) {
        if (session_poll(modem, &ev) == 1) {
            if (ev.kind == EV_CALL && ev.n1 == 1) {
                saw_ring = 1;
            }
            if (ev.kind == EV_CALL && ev.n1 == 2) {
                saw_call = 1;
            }
            if (ev.kind == EV_NOTIFY && ev.extra[0] == '\0') {
                saw_notify = 1;
            }
        }
        session_info_copy(modem, &info);
        if (info.call_waiting[0] != '\0' && saw_call && saw_notify) {
            break;
        }
    }
    assert_int_equal(saw_ring, 0);
    assert_int_equal(saw_call, 1);
    assert_int_equal(saw_notify, 1);
    assert_string_equal(info.call_waiting, "+15551212");
    assert_int_equal(info.call_state, 2);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HOLD;
    req.n1 = 0;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        if (strstr(fake.sent, "AT+CHLD=0\n") != NULL && strstr(fake.sent, "AT+CLCC\n") != NULL) {
            session_info_copy(modem, &info);
            if (info.call_state == 2 && info.call_waiting[0] == '\0') {
                break;
            }
        }
    }
    assert_non_null(strstr(fake.sent, "AT+CHLD=0\n"));
    assert_non_null(strstr(fake.sent, "AT+CLCC\n"));
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.call_waiting[0], 0);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HOLD;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "AT+CHLD=3\n") != NULL && strstr(fake.sent, "AT+CLCC\n") != NULL && info.call_state == 2) {
            break;
        }
    }
    chld = strstr(fake.sent, "AT+CHLD=3\n");
    clcc = strstr(fake.sent, "AT+CLCC\n");
    assert_non_null(chld);
    assert_non_null(clcc);
    assert_true(chld < clcc);
    assert_null(strstr(fake.sent, "AT+CHUP"));
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.connected, 1);

    saw_normal = 0;
    clear_sent(&fake);
    queue_text(&fake, "\r\nNO CARRIER\r\n");
    info.call_state = 2;
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strstr(ev.text, "Normal") != NULL) {
            saw_normal = 1;
        }
        session_info_copy(modem, &info);
        if (saw_normal && info.call_state == 0) {
            break;
        }
    }
    assert_int_equal(saw_normal, 1);
    assert_int_equal(info.call_state, 0);
    assert_int_equal(info.connected, 1);
    assert_null(strstr(info.error, "Normal"));
    assert_non_null(strstr(fake.sent, "AT+CEER\n"));
    assert_int_equal(info.call_muted, 0);
    assert_int_equal(info.call_speaker_muted, 0);
    assert_int_equal(info.call_held, 0);
    if (computer) {
        uint8_t modem_frame[320];
        uint8_t disk[368];
        char path[SIM_PATH_MAX];
        int fd;
        int starts;
        ssize_t got;
        queue_text(&fake, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
        info.call_state = 2;
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            session_info_copy(modem, &info);
            if (info.call_state == 1) {
                break;
            }
        }
        assert_int_equal(info.call_state, 1);
        clear_sent(&fake);
        starts = fake.pcm_starts;
        memset(&req, 0, sizeof req);
        req.kind = REQ_VOICEMAIL;
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            session_info_copy(modem, &info);
            if (info.call_state == 2) {
                break;
            }
        }
        assert_int_equal(info.call_state, 2);
        queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            if (fake.pcm_starts > starts) {
                break;
            }
        }
        assert_true(fake.pcm_starts > starts);
        fake.pcm_mic_set = 1;
        fake.pcm_mic_sample = 20000;
        assert_int_equal(session_pcm_uplink(modem, NULL), 320);
        fill_le_frame(modem_frame, sizeof modem_frame, 1000);
        assert_int_equal(session_on_pcm(modem, modem_frame, 320), 320);
        assert_int_equal(le_sample_at(fake.pcm_played), 1000);
        assert_int_equal(le_sample_at(fake.pcm_last), 20000);
        clear_sent(&fake);
        memset(&req, 0, sizeof req);
        req.kind = REQ_HANGUP;
        assert_int_equal(session_request(modem, &req), SIM_OK);
        for (i = 0; i < 40; i++) {
            session_poll(modem, &ev);
            session_info_copy(modem, &info);
            if (info.call_state == 0) {
                break;
            }
        }
        assert_int_equal(info.call_state, 0);
        snprintf(path, sizeof path, "%s/voicemail/0-1.wav", vm_root);
        fd = open(path, O_RDONLY);
        assert_true(fd >= 0);
        got = read(fd, disk, sizeof disk);
        close(fd);
        assert_int_equal((int)got, 44 + 320);
        assert_memory_equal(disk + 44, modem_frame, 320);
        assert_int_equal((int)(disk[24] | (disk[25] << 8) | (disk[26] << 16) | (disk[27] << 24)), 8000);
        assert_int_equal((int)(disk[28] | (disk[29] << 8) | (disk[30] << 16) | (disk[31] << 24)), 16000);
        assert_int_equal((int)(disk[22] | (disk[23] << 8)), 1);
        assert_int_equal((int)(disk[34] | (disk[35] << 8)), 16);
        remove(path);
        snprintf(path, sizeof path, "%s/voicemail", vm_root);
        rmdir(path);
        rmdir(vm_root);
        fake.pcm_mic_set = 0;
    }
    session_free(modem);
}

void session_forward_setup(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    int i;
    int saw = 0;
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    clear_sent(&fake);
    sim_copy(fake.inject, sizeof fake.inject, "\r\n+CCFC: 1,1,\"+15551212\"\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_FORWARD;
    req.n1 = 0;
    req.n2 = 3;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.connected = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "AT+CCFC=0,3,\"+15551212\",145\n") != NULL && info.connected) {
            saw = 1;
            break;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(info.connected, 1);

    clear_sent(&fake);
    fake.ccfc_error = 1;
    memset(&req, 0, sizeof req);
    req.kind = REQ_FORWARD;
    req.n1 = 0;
    req.n2 = 3;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    saw = 0;
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
            saw = 1;
        }
        session_info_copy(modem, &info);
        if (saw) {
            break;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(info.connected, 1);
    assert_non_null(strstr(fake.sent, "AT+CCFC=0,3,\"+15551212\",145\n"));
    session_free(modem);
}

void session_radio(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    int i;
    int saw = 0;
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_non_null(strstr(fake.sent, "AT+CTZU=1\n"));
    assert_null(strstr(fake.sent, "AT+CFUN"));
    assert_null(strstr(fake.sent, "AT+CNMP"));

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_AIRPLANE;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "AT+CFUN=4\n") != NULL && info.radio_online == 0 && info.connected) {
            saw = 1;
            break;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.radio_online, 0);

    clear_sent(&fake);
    fake.radio_error = 1;
    memset(&req, 0, sizeof req);
    req.kind = REQ_AIRPLANE;
    req.n1 = 0;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    saw = 0;
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
            saw = 1;
        }
        session_info_copy(modem, &info);
        if (saw && strstr(fake.sent, "AT+CFUN=1\n") != NULL) {
            break;
        }
    }
    assert_int_equal(saw, 1);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.radio_online, 0);
    assert_non_null(strstr(fake.sent, "AT+CFUN=1\n"));

    fake.radio_error = 0;
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_IDENTITY;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.imei[0] = '\0';
    info.iccid[0] = '\0';
    info.clock[0] = '\0';
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.imei[0] != '\0' && info.iccid[0] != '\0' && info.clock[0] != '\0') {
            break;
        }
    }
    assert_string_equal(info.imei, "356789012345678");
    assert_string_equal(info.iccid, "89014103211118510720");
    assert_string_equal(info.clock, "24/12/05,12:00:00-20");
    assert_int_equal(info.connected, 1);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANDSET;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.cell[0] = '\0';
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "AT+CFUN?\n") != NULL && strstr(fake.sent, "AT+CNMP?\n") != NULL &&
            strstr(fake.sent, "AT+CPSI?\n") != NULL && info.cell[0] != '\0' && info.network_mode == 38 &&
            info.radio_online == 1) {
            break;
        }
    }
    assert_non_null(strstr(fake.sent, "AT+CFUN?\n"));
    assert_non_null(strstr(fake.sent, "AT+CNMP?\n"));
    assert_non_null(strstr(fake.sent, "AT+CPSI?\n"));
    assert_string_equal(info.cell, "LTE,Online,310-260");
    assert_int_equal(info.network_mode, 38);
    assert_int_equal(info.radio_online, 1);
    assert_int_equal(info.connected, 1);
    session_free(modem);
}

static void hangup_settled(session *modem, fake_io *fake) {
    sim_request req;
    session_event ev;
    session_info info;
    int i;
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_state = 2;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);
    assert_int_equal(info.connected, 1);
    (void)fake;
}

static void exercise_pcm_rate(void) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    char vm_root[] = "/tmp/sim7600-rate-XXXXXX";
    uint8_t modem_frame[640];
    uint8_t disk[704];
    const char *reg;
    int i;
    int errors;
    int starts;
    char path[SIM_PATH_MAX];
    int fd;
    ssize_t got;
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.start_pcm = fake_start_pcm;
    io.stop_pcm = fake_stop_pcm;
    io.pcm_open = fake_pcm_open;
    io.pcm_write = fake_pcm_write;
    io.pcm_read = fake_pcm_read_dev;
    io.pcm_close = fake_pcm_close;
    io.mkdirs = fake_mkdirs;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
    cfg.audio_pi = 1;
    assert_non_null(mkdtemp(vm_root));
    sim_copy(cfg.data_dir, sizeof cfg.data_dir, vm_root);
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);

    queue_text(&fake, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    info.call_state = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 1) {
            break;
        }
    }
    assert_int_equal(info.call_state, 1);
    clear_sent(&fake);
    starts = fake.pcm_starts;
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOICEMAIL;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    assert_int_equal(info.call_state, 2);
    clear_sent(&fake);
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    errors = 0;
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
            errors++;
        }
        if (strstr(fake.sent, "AT+CPCMREG=1\n") != NULL && fake.pcm_starts > starts) {
            break;
        }
    }
    assert_int_equal(errors, 0);
    assert_int_equal(info.connected, 1);
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.call_state, 2);
    reg = strstr(fake.sent, "AT+CPCMREG=1\n");
    assert_non_null(reg);
    assert_null(strstr(fake.sent, "AT+CPCMFRM"));
    assert_null(strstr(fake.sent, "AT+CPCMBANDWIDTH"));
    assert_null(strstr(fake.sent, "AT+CRXVOL"));
    assert_null(strstr(fake.sent, "AT+CLVL"));
    assert_int_equal(fake.pcm_rate, 8000);
    fake.pcm_mic_set = 1;
    fake.pcm_mic_sample = 20000;
    fake.pcm_from_dev = 0;
    fake.pcm_to_modem = 0;
    fake.pcm_to_dev = 0;
    fake.pcm_last_n = 0;
    fake.pcm_write_max = 0;
    fake.pcm_acc_n = 0;
    assert_int_equal(session_pcm_uplink(modem, NULL), 320);
    assert_int_equal(fake.pcm_from_dev, 320);
    assert_int_equal(fake.pcm_to_modem, 320);
    assert_int_equal(fake.pcm_write_max, 320);
    assert_int_equal(fake.pcm_last_n, 320);
    assert_int_equal(le_sample_at(fake.pcm_last), 20000);
    fill_le_frame(modem_frame, 320, 1000);
    assert_int_equal(session_on_pcm(modem, modem_frame, 320), 320);
    assert_int_equal(fake.pcm_to_dev, 320);
    assert_int_equal(fake.pcm_played_n, 320);
    assert_int_equal(le_sample_at(fake.pcm_played), 1000);
    assert_memory_equal(fake.pcm_played, modem_frame, 320);
    clear_sent(&fake);
    hangup_settled(modem, &fake);
    assert_null(strstr(fake.sent, "AT+CPCMFRM"));
    reg = strstr(fake.sent, "AT+CHUP\n");
    assert_non_null(reg);
    assert_non_null(strstr(reg, "AT+CPCMREG=0\n"));
    snprintf(path, sizeof path, "%s/voicemail/0-1.wav", vm_root);
    fd = open(path, O_RDONLY);
    assert_true(fd >= 0);
    got = read(fd, disk, sizeof disk);
    close(fd);
    assert_int_equal((int)got, 44 + 320);
    assert_int_equal((int)(disk[22] | (disk[23] << 8)), 1);
    assert_int_equal((int)(disk[24] | (disk[25] << 8) | (disk[26] << 16) | (disk[27] << 24)), 8000);
    assert_int_equal((int)(disk[28] | (disk[29] << 8) | (disk[30] << 16) | (disk[31] << 24)), 16000);
    assert_int_equal((int)(disk[34] | (disk[35] << 8)), 16);
    assert_memory_equal(disk + 44, modem_frame, 320);
    remove(path);

    session_free(modem);
    snprintf(path, sizeof path, "%s/voicemail", vm_root);
    rmdir(path);
    rmdir(vm_root);
}

static void exercise_hangup_while_pending(void) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    fake.withhold_ok = 1;
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANDSET;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(session_poll(modem, &ev), 0);
    assert_non_null(strstr(fake.sent, "AT+CFUN?\n"));
    assert_null(strstr(fake.sent, "AT+CNMP?"));
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(session_poll(modem, &ev), 0);
    assert_null(strstr(fake.sent, "AT+CLVL"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    fake.withhold_ok = 1;
    fake.now = 0;
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANDSET;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(session_poll(modem, &ev), 0);
    assert_non_null(strstr(fake.sent, "AT+CFUN?\n"));
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_null(strstr(fake.sent, "AT+CHUP"));
    session_poll(modem, &ev);
    assert_non_null(strstr(fake.sent, "AT+CHUP\n"));
    assert_int_equal((int)fake.now, 0);
    session_free(modem);
}

static void exercise_hangup_sends_chup(void) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    sim_request req;
    session_event ev;
    session_info info;
    const char *chup;
    const char *reg;
    const char *atd;
    int i;
    int closes;
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.start_pcm = fake_start_pcm;
    io.stop_pcm = fake_stop_pcm;
    io.pcm_open = fake_pcm_open;
    io.pcm_write = fake_pcm_write;
    io.pcm_read = fake_pcm_read_dev;
    io.pcm_close = fake_pcm_close;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
    cfg.audio_pi = 1;
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_state = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "ATD+15551212;\n") != NULL && info.call_state == 3) {
            break;
        }
    }
    assert_int_equal(info.call_state, 3);
    reg = strstr(fake.sent, "AT+CPCMREG=0\n");
    atd = strstr(fake.sent, "ATD+15551212;\n");
    assert_non_null(reg);
    assert_non_null(atd);
    assert_true(reg < atd);

    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        if (strstr(fake.sent, "AT+CPCMREG=1\n") != NULL && fake.pcm_starts == 1) {
            break;
        }
    }
    assert_int_equal(fake.pcm_starts, 1);
    assert_int_equal(fake.pcm_fd_set, 1);

    clear_sent(&fake);
    closes = fake.pcm_closes;
    fake.pcm_reg_error = 1;
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_state = 2;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0 && strstr(fake.sent, "AT+CHUP\n") != NULL) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);
    assert_true(fake.pcm_closes > closes);
    chup = strstr(fake.sent, "AT+CHUP\n");
    assert_non_null(chup);
    assert_true(fake.pcm_close_at <= (int)(chup - fake.sent));
    reg = strstr(chup, "AT+CPCMREG=0\n");
    assert_non_null(reg);
    assert_int_equal(count_text(fake.sent, "AT+CHUP\n"), 1);
    assert_null(strstr(fake.sent, "AT+CPCMFRM"));
    assert_null(strstr(fake.sent, "AT+CPCMBANDWIDTH"));
    assert_null(strstr(fake.sent, "AT+CRXVOL"));
    assert_null(strstr(fake.sent, "AT+CLVL"));
    for (i = 0; i < 20; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
    }
    assert_int_equal(info.call_state, 0);
    assert_int_equal(count_text(fake.sent, "AT+CHUP\n"), 1);
    session_free(modem);
}

static int save_write(void *ctx, const char *path, const void *data, size_t n, int mode) {
    FILE *file;
    (void)ctx;
    (void)mode;
    if (path == NULL) {
        return -1;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        return -1;
    }
    if (n > 0 && fwrite(data, 1, n, file) != n) {
        fclose(file);
        return -1;
    }
    if (fclose(file) != 0) {
        return -1;
    }
    return 0;
}

static void read_saved(const char *path, app_config *cfg) {
    FILE *file;
    char text[8192];
    size_t got;
    file = fopen(path, "rb");
    assert_non_null(file);
    got = fread(text, 1, sizeof text - 1, file);
    fclose(file);
    text[got] = '\0';
    config_init(cfg);
    assert_int_equal(config_parse(cfg, text), SIM_OK);
}

static void reach_ready(session *modem) {
    session_event ev;
    int i;
    int ready = 0;
    char err[160];
    err[0] = '\0';
    for (i = 0; i < 500 && !ready; i++) {
        if (session_poll(modem, &ev) != 1) {
            continue;
        }
        if (ev.kind == EV_READY) {
            ready = 1;
        }
        if (ev.kind == EV_ERROR || ev.kind == EV_DISCONNECTED) {
            sim_copy(err, sizeof err, ev.text);
        }
    }
    assert_string_equal(err, "");
    assert_int_equal(ready, 1);
}

static void exercise_module_reset(void) {
    fake_io fake;
    platform io;
    app_config cfg;
    app_config saved;
    session *modem;
    sim_request req;
    char dir[] = "/tmp/sim7600-pcm-ready-XXXXXX";
    char text[4096];
    const char *reset;
    const char *at;

    config_init(&cfg);
    assert_int_equal(cfg.pcm_ready, 0);
    assert_int_equal(config_parse(&cfg, "baud=115200\nport=/dev/ttyUSB2\n"), SIM_OK);
    assert_int_equal(cfg.pcm_ready, 0);
    assert_int_equal(config_format(&cfg, text, sizeof text), SIM_OK);
    assert_non_null(strstr(text, "pcm_ready=0\n"));
    assert_int_equal(config_parse(&cfg, "pcm_ready=1\n"), SIM_OK);
    assert_int_equal(cfg.pcm_ready, 1);
    assert_int_equal(config_parse(&cfg, "pcm_ready=2\n"), SIM_ERR);
    assert_int_equal(cfg.pcm_ready, 1);

    assert_non_null(mkdtemp(dir));
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.mkdirs = fake_mkdirs;
    io.write_file = save_write;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
    sim_copy(cfg.config_dir, sizeof cfg.config_dir, dir);
    sim_fmt(cfg.config_path, sizeof cfg.config_path, "%s/config", dir);
    cfg.audio_pi = 1;
    cfg.pcm_ready = 0;
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_int_equal(count_text(fake.sent, "AT+CRESET\n"), 1);
    reset = strstr(fake.sent, "AT+CRESET\n");
    at = strstr(fake.sent, "AT\n");
    assert_non_null(reset);
    assert_non_null(at);
    assert_true(reset < at);
    assert_null(strstr(fake.sent, "AT+CPCMFRM"));
    assert_null(strstr(fake.sent, "AT+CPCMBANDWIDTH"));
    assert_null(strstr(fake.sent, "AT+CRXVOL"));
    read_saved(cfg.config_path, &saved);
    assert_int_equal(saved.pcm_ready, 1);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_RETRY;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    reach_ready(modem);
    assert_int_equal(count_text(fake.sent, "AT+CRESET\n"), 0);
    assert_non_null(strstr(fake.sent, "ATE0\n"));
    read_saved(cfg.config_path, &saved);
    assert_int_equal(saved.pcm_ready, 1);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.mkdirs = fake_mkdirs;
    io.write_file = save_write;
    cfg.pcm_ready = 1;
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_int_equal(count_text(fake.sent, "AT+CRESET\n"), 0);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.mkdirs = fake_mkdirs;
    io.write_file = save_write;
    fake.next_error = 1;
    cfg.pcm_ready = 0;
    remove(cfg.config_path);
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_int_equal(count_text(fake.sent, "AT+CRESET\n"), 1);
    assert_non_null(strstr(fake.sent, "ATE0\n"));
    read_saved(cfg.config_path, &saved);
    assert_int_equal(saved.pcm_ready, 1);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.mkdirs = fake_mkdirs;
    io.write_file = save_write;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
    sim_copy(cfg.config_dir, sizeof cfg.config_dir, dir);
    sim_fmt(cfg.config_path, sizeof cfg.config_path, "%s/jack-config", dir);
    cfg.audio_pi = 0;
    cfg.pcm_ready = 0;
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_null(strstr(fake.sent, "AT+CRESET"));
    assert_non_null(strstr(fake.sent, "AT+CSDVC=1\n"));
    assert_null(fopen(cfg.config_path, "rb"));
    session_free(modem);
    remove(cfg.config_path);
    sim_fmt(text, sizeof text, "%s/config", dir);
    remove(text);
    rmdir(dir);
    printf("module resets once\n");
}

void session_call_control(void **state) {
    (void)state;
    sim_alloc_reset();
    exercise_pcm_reg_gate();
    exercise_call_control(1);
    exercise_call_control(0);
    exercise_pcm_rate();
    exercise_hangup_while_pending();
    exercise_hangup_sends_chup();
    exercise_module_reset();
}
