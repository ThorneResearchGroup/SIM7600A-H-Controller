#define _XOPEN_SOURCE 700
#include <cmocka.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/chime.h"
#include "sim7600/config.h"
#include "sim7600/log.h"
#include "sim7600/mms.h"
#include "sim7600/session.h"
#include "sim7600/pdu.h"
#include "sim7600/sms.h"
#include "sim7600/str.h"
#include "sim7600/text.h"
#include "sim7600/store.h"
#include "sim7600/wav.h"

#include "foundation_fake.h"

void test_config_and_log(void **state) {
    app_config cfg;
    app_config again;
    char text[4096];
    char big[600];
    fake_io io;
    platform p;
    char red[128];
    char line[128];
    (void)state;
    memset(&io, 0, sizeof io);
    p = make_platform(&io);
    config_init(NULL);
    config_init(&cfg);
    assert_int_equal(cfg.baud, 115200);
    assert_int_equal(config_set_paths(NULL, "/home/u", NULL, NULL), SIM_ERR);
    assert_int_equal(config_set_paths(&cfg, NULL, NULL, NULL), SIM_ERR);
    assert_int_equal(config_set_paths(&cfg, "", NULL, NULL), SIM_ERR);
    assert_int_equal(config_set_paths(&cfg, "/home/u", NULL, NULL), SIM_OK);
    assert_string_equal(cfg.db_path, "/home/u/.local/share/sim7600-messenger/messenger.sqlite3");
    assert_int_equal(config_set_paths(&cfg, "/home/u", "/cfg", "/data"), SIM_OK);
    assert_string_equal(cfg.config_path, "/cfg/sim7600-messenger/config");
    memset(big, 'h', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    assert_int_equal(config_set_paths(&cfg, big, NULL, NULL), SIM_TRUNCATED);
    assert_int_equal(config_parse(NULL, ""), SIM_ERR);
    assert_int_equal(config_parse(&cfg, NULL), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "\n# c\n baud = 9600 \nunknown=1\n"), SIM_OK);
    assert_int_equal(cfg.baud, 9600);
    assert_int_equal(config_parse(&cfg, "noequals\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "baud=12\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "baud=999999999999999999999\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "baud=abc\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "audio=nope\n"), SIM_ERR);
    cfg.baud = 9600;
    cfg.audio_pi = 1;
    cfg.volume = 2;
    cfg.apn_auth = 2;
    cfg.route = 2;
    cfg.quit_hangup = 1;
    cfg.mail_ssl = 2;
    sim_copy(cfg.apn, sizeof cfg.apn, "inet");
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    assert_int_equal(config_format(NULL, text, sizeof text), SIM_ERR);
    assert_int_equal(config_format(&cfg, NULL, 4), SIM_ERR);
    assert_int_equal(config_format(&cfg, text, 8), SIM_TRUNCATED);
    assert_int_equal(config_format(&cfg, text, sizeof text), SIM_OK);
    config_init(&again);
    assert_int_equal(config_parse(&again, text), SIM_OK);
    assert_int_equal(again.baud, 9600);
    assert_int_equal(again.audio_pi, 1);
    assert_int_equal(again.apn_auth, 2);
    assert_int_equal(again.route, 2);
    assert_int_equal(again.quit_hangup, 1);
    assert_int_equal(again.mail_ssl, 2);
    assert_int_equal(config_parse(&cfg, "audio=hat\napn_auth=none\napn_auth=pap\nroute=lan\nroute=lte\nquit=leave\nmail_ssl=none\nmail_ssl=ssl\n"), SIM_OK);
    assert_int_equal(config_parse(&cfg, "window_x=1\nwindow_y=-2\nwindow_w=300\nwindow_h=400\nchat_w=320\nchat_h=480\n"), SIM_OK);
    assert_int_equal(cfg.have_window, 1);
    assert_int_equal(config_parse(&cfg, "window_w=10\n"), SIM_ERR);
    io.read_rc = 1;
    assert_int_equal(config_load(&cfg, &p, "missing"), SIM_OK);
    io.read_rc = -1;
    assert_int_equal(config_load(&cfg, &p, "bad"), SIM_ERR);
    io.read_rc = 0;
    sim_copy(io.file, sizeof io.file, "baud=57600\n");
    io.file_len = strlen(io.file);
    assert_int_equal(config_load(&cfg, &p, "cfg"), SIM_OK);
    assert_int_equal(cfg.baud, 57600);
    assert_int_equal(config_load(NULL, &p, "cfg"), SIM_ERR);
    io.mkdir_fail = 1;
    assert_int_equal(config_save(&cfg, &p), SIM_ERR);
    io.mkdir_fail = 0;
    io.write_fail = 1;
    assert_int_equal(config_save(&cfg, &p), SIM_ERR);
    io.write_fail = 0;
    assert_int_equal(config_save(&cfg, &p), SIM_OK);
    assert_int_equal(io.mkdir_mode, 0700);
    assert_int_equal(io.write_mode, 0600);
    {
        app_config fit;
        char sixty3[64];
        char sixty4[65];
        char key_line[96];
        const char *names[] = {"port", "gnss_port", "pcm_port"};
        int ki;
        memset(sixty3, 'a', 63);
        sixty3[63] = '\0';
        memset(sixty4, 'b', 64);
        sixty4[64] = '\0';
        for (ki = 0; ki < 3; ki++) {
            char *field;
            config_init(&fit);
            sim_copy(fit.port, sizeof fit.port, "old-port");
            sim_copy(fit.gnss_port, sizeof fit.gnss_port, "old-gnss");
            sim_copy(fit.pcm_port, sizeof fit.pcm_port, "old-pcm");
            field = fit.port;
            if (ki == 1) {
                field = fit.gnss_port;
            }
            if (ki == 2) {
                field = fit.pcm_port;
            }
            assert_int_equal(snprintf(key_line, sizeof key_line, "%s=%s\n", names[ki], sixty3) > 0, 1);
            assert_int_equal(config_parse(&fit, key_line), SIM_OK);
            assert_string_equal(field, sixty3);
            assert_int_equal((int)strlen(field), 63);
            assert_int_equal(snprintf(key_line, sizeof key_line, "%s=%s\n", names[ki], sixty4) > 0, 1);
            assert_int_equal(config_parse(&fit, key_line), SIM_ERR);
            assert_string_equal(field, sixty3);
            if (ki != 0) {
                assert_string_equal(fit.port, "old-port");
            }
            if (ki != 1) {
                assert_string_equal(fit.gnss_port, "old-gnss");
            }
            if (ki != 2) {
                assert_string_equal(fit.pcm_port, "old-pcm");
            }
        }
        config_init(&fit);
        fit.baud = 115200;
        assert_int_equal(config_parse(&fit, "baud=9600\nvolume=9\n"), SIM_ERR);
        assert_int_equal(fit.baud, 115200);
        assert_int_equal(fit.volume, 4);
        assert_int_equal(config_parse(&fit, "baud=9600\nvolume=3\nport=/dev/ttyUSB2\ngnss_port=/dev/gnss\npcm_port=hw:1\n"),
                         SIM_OK);
        assert_int_equal(fit.baud, 9600);
        assert_int_equal(fit.volume, 3);
        assert_string_equal(fit.port, "/dev/ttyUSB2");
        assert_string_equal(fit.gnss_port, "/dev/gnss");
        assert_string_equal(fit.pcm_port, "hw:1");
    }
    log_redact(NULL, NULL, 0);
    log_redact(NULL, red, sizeof red);
    assert_string_equal(red, "");
    log_redact("password=secret tail", red, sizeof red);
    assert_string_equal(red, "password=***");
    log_redact("password=secret\nkept", red, sizeof red);
    assert_string_equal(red, "password=***\nkept");
    log_redact("PIN: 1234", red, sizeof red);
    assert_string_equal(red, "PIN: ***");
    log_redact("Authorization: Bearer abc", red, sizeof red);
    assert_string_equal(red, "Authorization: ***");
    log_redact("spin=1", red, sizeof red);
    assert_string_equal(red, "spin=1");
    log_redact("hello", red, 2);
    assert_string_equal(red, "h");
    assert_int_equal(log_should_rotate(SIM_LOG_LIMIT - 1), 0);
    assert_int_equal(log_should_rotate(SIM_LOG_LIMIT), 1);
    log_sms_line(NULL, 0, NULL, 0);
    log_sms_line("+1", 4, line, sizeof line);
    assert_string_equal(line, "SMS peer=+1 len=4");
    log_sms_line("+15551212", strlen("secret-body"), line, sizeof line);
    assert_non_null(strstr(line, "peer=+15551212"));
    assert_non_null(strstr(line, "len=11"));
    assert_null(strstr(line, "secret-body"));
    assert_int_equal(log_append(NULL, "p", "INFO", "m"), SIM_ERR);
    io.size = 10;
    assert_int_equal(log_append(&p, "/tmp/app.log", "INFO", "password=x"), SIM_OK);
    assert_non_null(strstr(io.appended, "password=***"));
    io.size = SIM_LOG_LIMIT;
    io.rename_fail = 1;
    assert_int_equal(log_append(&p, "/tmp/app.log", "INFO", "ok"), SIM_ERR);
    io.rename_fail = 0;
    io.write_fail = 1;
    assert_int_equal(log_append(&p, "/tmp/app.log", "INFO", "ok"), SIM_ERR);
    memset(big, 'a', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    assert_int_equal(log_append(&p, big, "INFO", "ok"), SIM_ERR);
}

