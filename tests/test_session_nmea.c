#define _XOPEN_SOURCE 700

#include <cmocka.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/at.h"
#include "sim7600/modem.h"
#include "sim7600/pdu.h"
#include "sim7600/session.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include "session_fake.h"
#include "../src/core/session_internal.h"

void data_note_addr(const char *ip);
const char *data_modem_addr(void);

static int refuse_gnss(void *ctx, session *sess, int fd) {
    fake_io *fake = ctx;
    (void)sess;
    (void)fd;
    fake->gnss_starts++;
    return -1;
}

static int proc_has_listener(unsigned port, const char *addr_hex) {
    FILE *fp;
    char line[256];
    char needle[64];
    int saw = 0;
    snprintf(needle, sizeof needle, "%s:%04x", addr_hex, port);
    fp = fopen("/proc/net/tcp", "r");
    if (fp == NULL) {
        return 0;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        char *lower = line;
        for (; *lower != '\0'; lower++) {
            if (*lower >= 'A' && *lower <= 'Z') {
                *lower = (char)(*lower - 'A' + 'a');
            }
        }
        if (strstr(line, needle) != NULL) {
            saw = 1;
            break;
        }
    }
    fclose(fp);
    return saw;
}

void session_nmea_ingest(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    session_event ev;
    session_info info;
    sim_request req;
    uint8_t frame[320];
    int i;
    const char *gga = "$GPGGA,092750.000,5321.6802,N,00630.3372,W,1,08,1.03,61.7,M,55.2,M,,*46";
    (void)state;
    sim_alloc_reset();
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    config_init(&cfg);
    modem = session_new(&io, &cfg, NULL);
    assert_non_null(modem);
    assert_int_equal(session_contacts(modem, NULL, 1), -1);
    session_on_nmea(modem, gga);
    assert_int_equal(session_poll(modem, &ev), 1);
    assert_int_equal(ev.kind, EV_GPS);
    session_info_copy(modem, &info);
    assert_int_equal(info.gps.valid, 1);
    session_on_nmea(modem, "not-a-sentence");
    assert_int_equal(session_poll(modem, &ev), 0);
    session_on_pcm(modem, frame, 10);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.start_gnss = fake_start_gnss;
    io.stop_gnss = fake_stop_gnss;
    io.start_pcm = fake_start_pcm;
    io.stop_pcm = fake_stop_pcm;
    io.pcm_open = fake_pcm_open;
    io.pcm_write = fake_pcm_write;
    io.pcm_read = fake_pcm_read_dev;
    io.pcm_close = fake_pcm_close;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.gnss_port, sizeof cfg.gnss_port, "/dev/ttyUSB3");
    sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
    cfg.audio_pi = 1;
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_non_null(strstr(fake.sent, "AT+CLVL=4"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    assert_int_equal(fake.gnss_starts, 0);
    assert_int_equal(fake.read_gnss, 0);
    assert_int_equal(fake.read_pcm, 0);

    memset(&req, 0, sizeof req);
    req.kind = REQ_GPS_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.gps_on = 0;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.gps_on) {
            break;
        }
    }
    assert_int_equal(info.gps_on, 1);
    assert_int_equal(fake.gnss_starts, 1);
    for (i = 0; i < 8; i++) {
        session_poll(modem, &ev);
    }
    assert_int_equal(fake.read_gnss, 0);
    assert_int_equal(fake.read_pcm, 0);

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
    {
        const char *off = strstr(fake.sent, "AT+CPCMREG=0\n");
        const char *ata = strstr(fake.sent, "ATA\n");
        assert_non_null(off);
        assert_non_null(ata);
        assert_true(off < ata);
        assert_null(strstr(fake.sent, "AT+CPCMREG=1"));
    }
    assert_int_equal(fake.pcm_starts, 0);
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 40; i++) {
        const char *reg = strstr(fake.sent, "AT+CPCMREG=1\n");
        session_poll(modem, &ev);
        if (reg != NULL && fake.pcm_starts == 1) {
            break;
        }
    }
    {
        const char *reg = strstr(fake.sent, "AT+CPCMREG=1\n");
        assert_non_null(reg);
        assert_null(strstr(fake.sent, "AT+CPCMFRM"));
        assert_null(strstr(fake.sent, "AT+CPCMBANDWIDTH"));
        assert_int_equal(fake.pcm_rate, 8000);
    }
    assert_int_equal(fake.pcm_starts, 1);
#pragma message "pcm frame clock"
    printf("pcm frame clock\n");
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.call_state, 2);
    {
        const char *ata = strstr(fake.sent, "ATA\n");
        assert_non_null(ata);
        assert_null(strstr(ata, "AT+CPCMREG=0"));
    }
    assert_int_equal(fake.pcm_stops, 0);
    for (i = 0; i < 8; i++) {
        session_poll(modem, &ev);
    }
    assert_int_equal(fake.read_gnss, 0);
    assert_int_equal(fake.read_pcm, 0);

    memset(frame, 0x22, sizeof frame);
    session_on_pcm(modem, frame, 16);
    assert_int_equal(fake.pcm_to_dev, 0);
    assert_int_equal(fake.pcm_to_modem, 0);
    assert_int_equal(session_pcm_uplink(modem, NULL), 320);
    assert_int_equal(fake.pcm_to_dev, 0);
    assert_int_equal(fake.pcm_from_dev, 320);
    assert_int_equal(fake.pcm_to_modem, 320);
    assert_int_equal(fake.pcm_last_n, 320);
    assert_int_equal(fake.pcm_last[0], 0x11);
    assert_int_equal(fake.pcm_last[319], 0x11);
    session_on_pcm(modem, frame, 320);
    assert_int_equal(fake.pcm_to_dev, 320);
    assert_int_equal(fake.pcm_from_dev, 320);
    assert_int_equal(fake.pcm_to_modem, 320);
    assert_int_equal(fake.read_pcm, 0);
    fake.pcm_short = 11;
    fake.pcm_zero_left = 1;
    fake.pcm_from_dev = 0;
    fake.pcm_to_modem = 0;
    fake.pcm_last_n = 0;
    fake.pcm_acc_n = 0;
    assert_int_equal(session_pcm_uplink(modem, NULL), 320);
    assert_int_equal(fake.pcm_to_modem, 320);
    assert_int_equal(fake.pcm_from_dev, 320);
    assert_int_equal(fake.pcm_last_n, 320);
    assert_int_equal(fake.pcm_last[0], 0x11);
    assert_int_equal(fake.pcm_last[160], 0x11);
    assert_int_equal(fake.pcm_last[319], 0x11);
    fake.pcm_short = 0;
    fake.pcm_zero_left = 3;
    assert_int_equal(session_pcm_uplink(modem, NULL), 0);
    assert_true(fake.pcm_zero_left >= 1);
    fake.pcm_zero_left = 0;
    {
        uint8_t rest[640];
        uint8_t got[320];
        uint8_t chunk[400];
        size_t len = 0;
        size_t used = 9;
        memset(chunk, 0x5a, sizeof chunk);
        memset(rest, 0xee, sizeof rest);
        assert_int_equal(pcm_collect(rest, &len, sizeof rest, chunk, 100, &used, got, 320), 0);
        assert_int_equal(len, 100);
        assert_int_equal(used, 100);
        assert_int_equal(rest[0], 0x5a);
        assert_int_equal(rest[99], 0x5a);
        used = 9;
        assert_int_equal(pcm_collect(rest, &len, sizeof rest, chunk, 0, &used, got, 320), 0);
        assert_int_equal(len, 100);
        assert_int_equal(used, 0);
        assert_int_equal(rest[0], 0x5a);
        assert_int_equal(rest[99], 0x5a);
        assert_int_equal(pcm_collect(rest, &len, sizeof rest, chunk, 300, &used, got, 320), 1);
        assert_int_equal(len, 80);
        assert_int_equal(got[0], 0x5a);
        assert_int_equal(got[319], 0x5a);
        assert_int_equal(rest[0], 0x5a);
        assert_int_equal(rest[79], 0x5a);
        used = 9;
        assert_int_equal(pcm_collect(rest, &len, sizeof rest, NULL, 0, &used, got, 320), 0);
        assert_int_equal(len, 80);
        assert_int_equal(used, 0);
    }

    fake.pcm_mic_set = 1;
    fake.pcm_mic_sample = 20000;
    assert_int_equal(session_pcm_uplink(modem, NULL), 320);
    assert_int_equal(le_sample_at(fake.pcm_last), 20000);
    memset(frame, 0, sizeof frame);
    assert_int_equal(session_on_pcm(modem, frame, 320), 320);
    assert_int_equal(fake.pcm_played_n, 320);
    assert_int_equal(le_sample_at(fake.pcm_played), 0);
    fill_le_frame(frame, sizeof frame, 30000);
    assert_int_equal(session_on_pcm(modem, frame, 320), 320);
    assert_int_equal(le_sample_at(fake.pcm_played), 30000);
    fill_le_frame(frame, sizeof frame, -30000);
    fake.pcm_mic_sample = -20000;
    assert_int_equal(session_pcm_uplink(modem, NULL), 320);
    assert_int_equal(le_sample_at(fake.pcm_last), -20000);
    assert_int_equal(session_on_pcm(modem, frame, 320), 320);
    assert_int_equal(le_sample_at(fake.pcm_played), -30000);
    fake.pcm_mic_set = 0;
#pragma message "pcm sidetone"
    printf("pcm sidetone\n");

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0 && fake.pcm_stops > 0) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);
    {
        const char *chup = strstr(fake.sent, "AT+CHUP\n");
        const char *reg = chup != NULL ? strstr(chup, "AT+CPCMREG=0\n") : NULL;
        assert_non_null(chup);
        assert_non_null(reg);
        assert_null(strstr(fake.sent, "AT+CPCMFRM"));
    }
    assert_int_equal(fake.pcm_starts, 1);
    assert_int_equal(fake.pcm_stops, 1);
    assert_int_equal(fake.read_gnss, 0);
    assert_int_equal(fake.read_pcm, 0);

    clear_sent(&fake);
    fake.pcm_reg_error = 0;
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int errors = 0;
        int starts = fake.pcm_starts;
        info.call_state = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
                errors++;
            }
            session_info_copy(modem, &info);
            if (info.call_state == 2) {
                break;
            }
        }
        assert_int_equal(info.call_state, 2);
        assert_int_equal(info.connected, 1);
        assert_int_equal(errors, 0);
        {
            const char *off = strstr(fake.sent, "AT+CPCMREG=0\n");
            const char *ata = strstr(fake.sent, "ATA\n");
            assert_non_null(off);
            assert_non_null(ata);
            assert_true(off < ata);
            assert_null(strstr(ata, "AT+CPCMREG=1"));
        }
        fake.pcm_reg_error = 1;
        queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
                errors++;
            }
            session_info_copy(modem, &info);
        }
        assert_int_equal(errors, 1);
        assert_int_equal(info.connected, 1);
        assert_int_equal(info.call_state, 2);
        assert_int_equal(fake.pcm_starts, starts);
    }
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int errors = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "ERROR") == 0) {
                errors++;
            }
            session_info_copy(modem, &info);
            if (info.call_state == 0) {
                break;
            }
        }
        assert_int_equal(info.call_state, 0);
        assert_int_equal(info.connected, 1);
        assert_int_equal(errors, 0);
        {
            const char *chup = strstr(fake.sent, "AT+CHUP\n");
            const char *reg = chup != NULL ? strstr(chup, "AT+CPCMREG=0\n") : NULL;
            assert_non_null(chup);
            assert_non_null(reg);
        }
    }
    fake.pcm_reg_error = 0;
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int errors = 0;
        int starts = fake.pcm_starts;
        info.call_state = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
                errors++;
            }
            session_info_copy(modem, &info);
            if (info.call_state == 2) {
                break;
            }
        }
        assert_int_equal(info.call_state, 2);
        assert_int_equal(errors, 0);
        queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
        for (i = 0; i < 40; i++) {
            const char *reg = strstr(fake.sent, "AT+CPCMREG=1\n");
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR) {
                errors++;
            }
            session_info_copy(modem, &info);
            if (reg != NULL && fake.pcm_starts > starts) {
                break;
            }
        }
        assert_int_equal(errors, 0);
        assert_int_equal(info.connected, 1);
        assert_int_equal(info.call_state, 2);
        assert_true(fake.pcm_starts > starts);
        {
            const char *reg = strstr(fake.sent, "AT+CPCMREG=1\n");
            assert_non_null(reg);
            assert_null(strstr(fake.sent, "AT+CPCMFRM"));
            assert_null(strstr(fake.sent, "AT+CPCMBANDWIDTH"));
        }
    }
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
    assert_non_null(strstr(fake.sent, "AT+CPCMREG=0\n"));
    assert_null(strstr(fake.sent, "AT+CPCMFRM"));
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.call_state = 0;
    info.call_answered = 1;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "ATD+15551212;\n") != NULL && info.call_state == 3) {
            break;
        }
    }
    assert_int_equal(info.call_state, 3);
    assert_int_equal(info.call_answered, 0);
    {
        const char *reg = strstr(fake.sent, "AT+CPCMREG=0\n");
        const char *atd = strstr(fake.sent, "ATD+15551212;\n");
        assert_non_null(reg);
        assert_non_null(atd);
        assert_true(reg < atd);
        assert_null(strstr(fake.sent, "AT+CPCMREG=1"));
    }
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15559999");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int saw = 0;
        for (i = 0; i < 20; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR &&
                strcmp(ev.text, "A call is already in progress") == 0) {
                saw = 1;
            }
        }
        assert_int_equal(saw, 1);
    }
    assert_null(strstr(fake.sent, "ATD+15559999;"));
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 3);
    assert_int_equal(info.call_answered, 0);
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2 && strstr(fake.sent, "AT+CPCMREG=1\n") != NULL) {
            break;
        }
    }
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.call_answered, 1);
    assert_non_null(strstr(fake.sent, "AT+CPCMREG=1\n"));
    printf("call stays dialing\n");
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
    session_free(modem);
    assert_int_equal(fake.gnss_stops, 1);

    {
        store *db;
        store_message hit;
        char dir[] = "/tmp/sim7600-nmea-search-XXXXXX";
        char db_path[256];
        int n;

        assert_non_null(mkdtemp(dir));
        snprintf(db_path, sizeof db_path, "%s/messenger.sqlite3", dir);
        db = store_open(db_path);
        assert_non_null(db);
        modem = session_new(&io, &cfg, db);
        assert_non_null(modem);
        memset(&hit, 0, sizeof hit);
        assert_int_equal(session_search_results(modem, &hit, 1), -1);
        session_free(modem);
        store_close(db);

        modem = session_new(&io, &cfg, NULL);
        assert_non_null(modem);
        memset(&req, 0, sizeof req);
        req.kind = REQ_TICK;
        for (n = 0; n < 8; n++) {
            assert_int_equal(session_request(modem, &req), SIM_OK);
        }
        assert_int_equal(session_request(modem, &req), SIM_BUSY);
        session_free(modem);
    }

    data_note_addr(NULL);
    {
        sock_request sk;
        app_config net;
        uint8_t raw[32];
        size_t got = 0;
        const unsigned port = 39471;
        memset(&sk, 0, sizeof sk);
        sk.link = 0;
        sk.port = (int)port;
        sk.listen = 1;
        assert_int_equal(tcp_exchange(SOCK_OP_LISTEN, &sk, NULL, 0, NULL, 0, NULL), SIM_ERR);
        data_note_addr("0.0.0.0");
        assert_int_equal(tcp_exchange(SOCK_OP_LISTEN, &sk, NULL, 0, NULL, 0, NULL), SIM_ERR);
        data_note_addr("127.0.0.1");
        sk.transparent = 1;
        assert_int_equal(tcp_exchange(SOCK_OP_LISTEN, &sk, NULL, 0, NULL, 0, NULL), SIM_DENIED);
        assert_int_equal(proc_has_listener(port, "0100007f"), 0);
        sk.transparent = 0;
        assert_int_equal(tcp_exchange(SOCK_OP_LISTEN, &sk, NULL, 0, NULL, 0, NULL), SIM_OK);
        assert_int_equal(proc_has_listener(port, "0100007f"), 1);
        assert_int_equal(proc_has_listener(port, "00000000"), 0);
        assert_int_equal(tcp_exchange(SOCK_OP_CLOSE, &sk, NULL, 0, NULL, 0, NULL), SIM_OK);
        assert_int_equal(proc_has_listener(port, "0100007f"), 0);
        config_init(&net);
        sim_copy(net.ftp_host, sizeof net.ftp_host, "127.0.0.1");
        net.ftp_port = 1;
        data_note_addr(NULL);
        assert_int_equal(ftp_fetch(&net, FTP_LIST, 1, NULL, NULL, raw, sizeof raw, &got), SIM_ERR);
        data_note_addr("0.0.0.0");
        assert_int_equal(ftp_fetch(&net, FTP_LIST, 1, NULL, NULL, raw, sizeof raw, &got), SIM_ERR);
        data_note_addr("127.0.0.1");
        assert_int_equal(ftp_fetch(&net, FTP_LIST, 1, NULL, NULL, raw, sizeof raw, &got), SIM_ERR);
        {
            char path[] = "/tmp/sim7600-ftp-put-XXXXXX";
            int fd = mkstemp(path);
            assert_true(fd >= 0);
            assert_int_equal(write(fd, "x", 1), 1);
            close(fd);
            data_note_addr("");
            assert_int_equal(ftp_fetch(&net, FTP_PUT, 1, "up.bin", path, NULL, 0, &got), SIM_ERR);
            data_note_addr("0.0.0.0");
            assert_int_equal(ftp_fetch(&net, FTP_PUT, 1, "up.bin", path, NULL, 0, &got), SIM_ERR);
            unlink(path);
        }
        data_note_addr(NULL);
        data_note_addr("");
        data_note_addr("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
        assert_string_equal(data_modem_addr(), "");
    }

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.start_gnss = refuse_gnss;
    io.stop_gnss = fake_stop_gnss;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.gnss_port, sizeof cfg.gnss_port, "/dev/ttyUSB3");
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_non_null(modem);
    memset(&req, 0, sizeof req);
    req.kind = REQ_GPS_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int saw = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "gpsd is not available") == 0) {
                saw = 1;
            }
        }
        assert_int_equal(saw, 1);
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.gps_on, 0);
    assert_int_equal(info.connected, 1);
    assert_int_equal(fake.gnss_starts, 1);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.apn, sizeof cfg.apn, "internet");
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_non_null(modem);
    sim_copy(fake.inject, sizeof fake.inject, "\r\n+CGPADDR: 1,\"10.9.8.7\"\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.data_internal = 0;
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.data_internal) {
            break;
        }
    }
    assert_int_equal(info.data_internal, 1);
    assert_string_equal(info.data_ip, "10.9.8.7");
    assert_string_equal(data_modem_addr(), "10.9.8.7");
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_DOWN;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int saw = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) == 1 && strcmp(ev.text, "Data link is down") == 0) {
                saw = 1;
            }
        }
        assert_int_equal(saw, 1);
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    assert_int_equal(info.data_up, 0);
    assert_string_equal(data_modem_addr(), "");
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    modem = boot_modem(&fake, &io, &cfg, NULL, NULL);
    assert_non_null(modem);
    modem->want_transparent = 1;
    info.paused = 0;
    for (i = 0; i < 10; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.paused) {
            break;
        }
    }
    assert_int_equal(info.paused, 1);
    assert_int_equal(info.connected, 1);
    assert_int_equal(at_command(modem->at, "AT+CSQ", 1000), SIM_BUSY);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15550001");
    assert_int_equal(session_request(modem, &req), SIM_BUSY);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_SMS;
    sim_copy(req.extra, sizeof req.extra, "+15550001");
    sim_copy(req.text, sizeof req.text, "hi");
    assert_int_equal(session_request(modem, &req), SIM_BUSY);
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOICEMAIL;
    assert_int_equal(session_request(modem, &req), SIM_BUSY);
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_ESCAPE;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    info.paused = 1;
    for (i = 0; i < 20; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (!info.paused) {
            break;
        }
    }
    assert_int_equal(info.paused, 0);
    assert_int_equal(info.connected, 1);
    assert_int_equal(modem->want_transparent, 0);
    {
        at_event raw;
        memset(&raw, 0, sizeof raw);
        raw.kind = AT_ERROR;
        sim_copy(raw.text, sizeof raw.text, "ERROR");
        modem->act = ACT_MMS;
        modem->mms_step = 3;
        modem->mms_bring = 1;
        modem->mms_stored = 1;
        modem->mms_post = 0;
        data_note_addr("10.1.1.1");
        handle_at(modem, &raw);
        assert_string_equal(data_modem_addr(), "");
        session_info_copy(modem, &info);
        assert_int_equal(info.connected, 1);
        modem->act = ACT_MMS;
        modem->mms_step = 3;
        modem->mms_bring = 1;
        data_note_addr("10.2.2.2");
        script_finished(modem);
        assert_string_equal(data_modem_addr(), "");
        session_info_copy(modem, &info);
        assert_int_equal(info.connected, 1);
    }
    session_free(modem);
}
