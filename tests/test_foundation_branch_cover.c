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

void fill_n(char *dst, size_t n, char c) {
    memset(dst, c, n);
    dst[n] = '\0';
}

void foundation_branch_cover(void **state) {
    char buf[640];
    char small[8];
    char line[128];
    char refs[160];
    char status[32];
    uint8_t raw[32];
    uint8_t sept[32];
    uint8_t packed[32];
    uint8_t u16[16];
    size_t n = 0;
    size_t packed_n = 0;
    uint32_t cp = 0;
    size_t adv = 0;
    cmd_list list;
    int i;
    app_config cfg;
    fake_io io;
    platform p;
    platform broken;
    char text[8192];
    char home[600];
    char xdg[600];
    sms_plan comp;
    pdu_message msg;
    sms_assembly box;
    int indexes[16];
    int nindex = 0;
    int mrs[8];
    char hexes[10][400];
    int count = 0;
    char long_ascii[1600];
    char long_ucs[2400];
    uint8_t ud[180];
    char pdu_hex[900];
    (void)state;

    assert_null(sim_alloc(0));
    sim_alloc_fail_from(1);
    {
        void *held = sim_alloc(4);
        assert_non_null(held);
        assert_null(sim_alloc(4));
        sim_free(held);
    }
    sim_alloc_reset();

    cmd_list_init(&list);
    fill_n(buf, 384, 'A');
    assert_int_equal(cmd_add(&list, buf), SIM_ERR);
    fill_n(buf, 383, 'B');
    for (i = 0; i < SIM_CMDS; i++) {
        assert_int_equal(cmd_add(&list, buf), SIM_OK);
    }
    assert_int_equal(cmd_add(&list, "AT"), SIM_ERR);
    assert_int_equal(sim_eq("a", "b"), 0);
    assert_int_equal(sim_has("abc", "z"), 0);

    assert_int_equal(at_quote("a", NULL, 8), SIM_ERR);
    assert_int_equal(at_quote("a\\b", small, sizeof small), SIM_OK);
    assert_string_equal(small, "\"a\\\\b\"");
    assert_int_equal(at_quote("\x7f", buf, sizeof buf), SIM_DENIED);
    assert_int_equal(at_quote("\"", buf, 3), SIM_TRUNCATED);
    assert_int_equal(at_quote("ab", buf, 4), SIM_TRUNCATED);
    assert_int_equal(at_number("1234", NULL, 8), SIM_ERR);
    assert_int_equal(at_number("1234", buf, 1), SIM_ERR);
    assert_int_equal(at_number("+1234", buf, 2), SIM_ERR);
    assert_int_equal(at_number("123456", buf, 4), SIM_DENIED);
    assert_int_equal(at_number("12/4", buf, sizeof buf), SIM_DENIED);
    assert_int_equal(at_number("12:4", buf, sizeof buf), SIM_DENIED);
    assert_int_equal(number_normalize("1.555.1212", buf, sizeof buf), SIM_OK);
    assert_string_equal(buf, "15551212");
    fill_n(buf, 40, '1');
    assert_int_equal(number_normalize(buf, small, sizeof small), SIM_DENIED);
    assert_int_equal(ussd_text("+100#", NULL, 8), SIM_ERR);
    assert_int_equal(ussd_text("+100#", buf, 1), SIM_ERR);
    assert_int_equal(ussd_text("+100#", buf, sizeof buf), SIM_OK);
    assert_int_equal(ussd_text("12:3", buf, sizeof buf), SIM_DENIED);
    assert_int_equal(hex_encode(raw, 1, NULL, 8), SIM_ERR);
    raw[0] = 0x0a;
    assert_int_equal(hex_encode(raw, 1, buf, 2), SIM_ERR);
    assert_int_equal(hex_decode(NULL, raw, sizeof raw, &n), SIM_ERR);
    assert_int_equal(hex_decode("AA", NULL, 4, &n), SIM_ERR);
    assert_int_equal(hex_decode("G1", raw, sizeof raw, &n), SIM_DENIED);
    assert_int_equal(hex_decode("0g", raw, sizeof raw, &n), SIM_DENIED);
    assert_int_equal(hex_decode(":/", raw, sizeof raw, &n), SIM_DENIED);
    assert_int_equal(hex_decode("aa", raw, sizeof raw, &n), SIM_OK);
    assert_int_equal(utf8_next("A", 1, NULL, &adv), -1);
    assert_int_equal(utf8_next("A", 1, &cp, NULL), -1);
    assert_int_equal(utf8_next("A", 0, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xe0\x80\x80", 3, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xf0\x80\x80\x80", 4, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xed\xa0\x80", 3, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xf4\x90\x80\x80", 4, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xf8\x80\x80\x80\x80", 5, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xee\x80\x80", 3, &cp, &adv), 0);
    assert_int_equal(cp, 0xe000);
    assert_int_equal(utf16be_from_utf8("A", u16, sizeof u16, NULL), SIM_ERR);
    assert_int_equal(utf16be_from_utf8("", NULL, 4, &n), SIM_ERR);
    assert_int_equal(utf16be_from_utf8("", NULL, 0, &n), SIM_OK);
    assert_int_equal(utf8_from_utf16be(NULL, 2, buf, sizeof buf), SIM_ERR);
    assert_int_equal(utf8_from_utf16be(NULL, 0, buf, sizeof buf), SIM_OK);
    assert_int_equal(utf8_from_utf16be(u16, 0, NULL, 4), SIM_ERR);
    u16[0] = 0x00;
    u16[1] = 0xe9;
    assert_int_equal(utf8_from_utf16be(u16, 2, buf, 1), SIM_TRUNCATED);
    u16[0] = 0xee;
    u16[1] = 0x00;
    assert_int_equal(utf8_from_utf16be(u16, 2, buf, sizeof buf), SIM_OK);
    u16[0] = 0xd8;
    u16[1] = 0x00;
    u16[2] = 0xe0;
    u16[3] = 0x00;
    assert_int_equal(utf8_from_utf16be(u16, 4, buf, sizeof buf), SIM_DENIED);
    search_like("a", NULL, 4);
    search_like("a", buf, 0);
    search_like("a", buf, 1);
    assert_string_equal(buf, "");
    search_like("abcd", buf, 2);
    assert_string_equal(buf, "%");
    assert_int_equal(contact_visible("Ada", NULL, "nope"), 0);

    assert_int_equal(gsm7_from_utf8("A", sept, 4, NULL), SIM_ERR);
    assert_int_equal(gsm7_from_utf8("A", NULL, 4, &n), SIM_ERR);
    assert_int_equal(gsm7_from_utf8("", NULL, 0, &n), SIM_OK);
    assert_int_equal(gsm7_from_utf8("€", sept, 1, &n), SIM_TRUNCATED);
    assert_int_equal(gsm7_to_utf8(sept, 1, NULL, 4), SIM_ERR);
    assert_int_equal(gsm7_to_utf8(sept, 1, buf, 0), SIM_ERR);
    assert_int_equal(gsm7_to_utf8(NULL, 1, buf, 4), SIM_ERR);
    assert_int_equal(gsm7_to_utf8(NULL, 0, buf, 4), SIM_OK);
    sept[0] = 0x41;
    assert_int_equal(gsm7_to_utf8(sept, 1, buf, 1), SIM_TRUNCATED);
    sept[0] = 0xff;
    assert_int_equal(gsm7_to_utf8(sept, 1, buf, sizeof buf), SIM_OK);
    assert_int_equal(gsm7_from_utf8("€", sept, sizeof sept, &n), SIM_OK);
    assert_int_equal(gsm7_to_utf8(sept, n, buf, 2), SIM_TRUNCATED);
    assert_int_equal(gsm7_pack(NULL, 1, packed, sizeof packed, &packed_n), SIM_ERR);
    assert_int_equal(gsm7_pack(sept, 1, packed, sizeof packed, NULL), SIM_ERR);
    assert_int_equal(gsm7_pack(sept, 0, NULL, 0, &packed_n), SIM_OK);
    assert_int_equal(gsm7_pack(NULL, 0, packed, 1, &packed_n), SIM_OK);
    assert_int_equal(gsm7_pack(sept, 1, NULL, 1, &packed_n), SIM_ERR);
    sept[0] = 0x41;
    sept[1] = 0x42;
    assert_int_equal(gsm7_pack(sept, 2, packed, 0, &packed_n), SIM_TRUNCATED);
    assert_int_equal(gsm7_pack(sept, 8, packed, sizeof packed, &packed_n), SIM_OK);
    assert_int_equal(packed_n, 7);
    assert_int_equal(gsm7_unpack(NULL, 1, 1, sept, sizeof sept), SIM_ERR);
    assert_int_equal(gsm7_unpack(packed, 1, 1, NULL, 4), SIM_ERR);
    assert_int_equal(gsm7_unpack(packed, 1, 2, sept, 1), SIM_ERR);
    assert_int_equal(gsm7_unpack(NULL, 0, 0, NULL, 0), SIM_OK);
    assert_int_equal(gsm7_unpack(packed, packed_n, 8, sept, sizeof sept), SIM_OK);

    memset(&io, 0, sizeof io);
    p = make_platform(&io);
    log_redact("password=secret", small, 0);
    log_redact("password=secret", small, 4);
    assert_string_equal(small, "pas");
    log_redact("password= secret", buf, sizeof buf);
    assert_string_equal(buf, "password= ***");
    log_redact("password= secret", buf, 10);
    log_redact("passwordX tail", buf, sizeof buf);
    assert_non_null(strstr(buf, "passwordX"));
    log_redact("5pin=99", buf, sizeof buf);
    assert_string_equal(buf, "5pin=99");
    log_redact("{pin=99", buf, sizeof buf);
    assert_string_equal(buf, "{pin=***");
    log_redact(" pin=99", buf, sizeof buf);
    assert_non_null(strstr(buf, "pin=***"));
    log_redact("puk=1", buf, sizeof buf);
    assert_string_equal(buf, "puk=***");
    log_sms_line(NULL, 3, line, sizeof line);
    assert_string_equal(line, "SMS peer= len=3");
    log_sms_line("+1", 1, line, 0);
    assert_string_equal(line, "SMS peer= len=3");
    broken = p;
    broken.append_file = NULL;
    assert_int_equal(log_append(&broken, "p", "INFO", "m"), SIM_ERR);
    broken = p;
    broken.file_size = NULL;
    assert_int_equal(log_append(&broken, "p", "INFO", "m"), SIM_ERR);
    broken = p;
    broken.rename_path = NULL;
    assert_int_equal(log_append(&broken, "p", "INFO", "m"), SIM_ERR);
    assert_int_equal(log_append(&p, NULL, "INFO", "m"), SIM_ERR);
    assert_int_equal(log_append(&p, "p", NULL, "m"), SIM_ERR);
    assert_int_equal(log_append(&p, "p", "INFO", NULL), SIM_ERR);
    io.size_rc = -1;
    assert_int_equal(log_append(&p, "/tmp/app.log", "INFO", "ok"), SIM_OK);
    io.size_rc = 0;

    config_init(&cfg);
    fill_n(home, 499, 'h');
    assert_int_equal(config_set_paths(&cfg, home, "/cfg", NULL), SIM_TRUNCATED);
    fill_n(xdg, 494, 'c');
    assert_int_equal(config_set_paths(&cfg, "/home", xdg, "/data"), SIM_TRUNCATED);
    fill_n(xdg, 490, 'c');
    assert_int_equal(config_set_paths(&cfg, "/home", xdg, "/data"), SIM_TRUNCATED);
    fill_n(xdg, 480, 'd');
    assert_int_equal(config_set_paths(&cfg, "/home", "/cfg", xdg), SIM_TRUNCATED);
    fill_n(xdg, 494, 'd');
    assert_int_equal(config_set_paths(&cfg, "/home", "/cfg", xdg), SIM_TRUNCATED);
    assert_int_equal(config_set_paths(&cfg, "/home", "", ""), SIM_OK);
    assert_int_equal(config_parse(&cfg,
        "\tbaud\t=\t9600\r\n"
        "\rvolume\r=\r3\t\n"
        "gnss_port=/dev/gnss\n"
        "pcm_port=hw:1\n"
        "audio=pi\n"
        "apn=inet\n"
        "apn_user=u\n"
        "apn_password=p\n"
        "route=address\n"
        "quit=hangup\n"
        "mail_ssl=starttls\n"
        "ftp_host=h\n"
        "ftp_user=fu\n"
        "ftp_password=fp\n"
        "ftp_port=21\n"
        "mail_smtp=smtp\n"
        "mail_smtp_port=465\n"
        "mail_user=mu\n"
        "mail_password=mp\n"
        "mail_from=from@ex\n"
        "mail_pop=pop\n"
        "mail_pop_port=995\n"
        "tls_ca=/ca\n"
        "tls_cert=/cert\n"
        "tls_key=/key\n"
        "baud=9600"), SIM_OK);
    assert_int_equal(cfg.baud, 9600);
    assert_int_equal(cfg.volume, 3);
    {
        app_config again;
        config_init(&again);
    assert_int_equal(config_parse(&again, "playback=bluez_output.test\ncapture=alsa_input.test\n"), SIM_OK);
    assert_string_equal(again.playback, "bluez_output.test");
    assert_string_equal(again.capture, "alsa_input.test");
    assert_int_equal(config_format(&again, text, sizeof text), SIM_OK);
    {
        app_config round;
        config_init(&round);
        assert_int_equal(config_parse(&round, text), SIM_OK);
        assert_string_equal(round.playback, "bluez_output.test");
        assert_string_equal(round.capture, "alsa_input.test");
    }
    assert_string_equal(audio_device_name(again.playback), "bluez_output.test");
    assert_string_equal(audio_device_name(""), "default");
    printf("desktop playback %s\n", audio_device_name(again.playback));
    {
        const char *sources[] = {
            "bluez_output.AA:BB:CC:DD:EE:FF.monitor",
            "alsa_output.hdmi.monitor",
            "bluez_input.AA:BB:CC:DD:EE:FF",
        };
        const char *monitors[] = {"bluez_output.AA:BB:CC:DD:EE:FF.monitor", "alsa_output.hdmi.monitor"};
        char chosen[128];
        assert_int_equal(audio_capture_source("", "bluez_output.AA:BB:CC:DD:EE:FF.monitor", sources, 3, chosen,
                                               sizeof chosen),
                         0);
        printf("capture source %s\n", chosen);
        assert_int_equal(audio_capture_source("default", "bluez_output.AA:BB:CC:DD:EE:FF.monitor", sources, 3, chosen,
                                               sizeof chosen),
                         0);
        assert_string_equal(chosen, "bluez_input.AA:BB:CC:DD:EE:FF");
        assert_int_equal(audio_capture_source("bluez_output.AA:BB:CC:DD:EE:FF.monitor",
                                               "bluez_output.AA:BB:CC:DD:EE:FF.monitor", sources, 3, chosen,
                                               sizeof chosen),
                         0);
        assert_string_equal(chosen, "bluez_input.AA:BB:CC:DD:EE:FF");
        assert_int_equal(audio_capture_source("alsa_input.usb-mic", "bluez_output.AA:BB:CC:DD:EE:FF.monitor", sources,
                                               3, chosen, sizeof chosen),
                         0);
        assert_string_equal(chosen, "alsa_input.usb-mic");
        assert_int_equal(audio_capture_source("alsa_output.hdmi.monitor", "alsa_input.usb-mic", sources, 3, chosen,
                                               sizeof chosen),
                         0);
        assert_string_equal(chosen, "alsa_input.usb-mic");
        assert_int_equal(audio_capture_source("", "alsa_input.usb-mic", sources, 3, chosen, sizeof chosen), 0);
        assert_string_equal(chosen, "alsa_input.usb-mic");
        assert_int_equal(audio_capture_source("", "alsa_output.hdmi.monitor", monitors, 2, chosen, sizeof chosen), -1);
        assert_string_equal(chosen, "");
        {
            const char *profiles[] = {"a2dp-sink", "headset-head-unit-cvsd", "headset-head-unit"};
            const char *cvsd_only[] = {"headset-head-unit-cvsd"};
            const char *msbc_only[] = {"headset-head-unit"};
            char card[128];
            char route_profile[128];
            char route_play[128];
            assert_int_equal(audio_headset_route("bluez_input.AA:BB:CC:DD:EE:FF", profiles, 3, card, sizeof card,
                                                 route_profile, sizeof route_profile, route_play, sizeof route_play),
                             0);
            assert_string_equal(card, "bluez_card.AA_BB_CC_DD_EE_FF");
            assert_string_equal(route_profile, "headset-head-unit-cvsd");
            assert_string_equal(route_play, "bluez_output.AA:BB:CC:DD:EE:FF");
            printf("headset route %s %s %s\n", card, route_profile, route_play);
            assert_int_equal(audio_headset_route("bluez_input.AA:BB:CC:DD:EE:FF", cvsd_only, 1, card, sizeof card,
                                                 route_profile, sizeof route_profile, route_play, sizeof route_play),
                             0);
            assert_string_equal(route_profile, "headset-head-unit-cvsd");
            assert_int_equal(audio_headset_route("bluez_input.AA:BB:CC:DD:EE:FF", msbc_only, 1, card, sizeof card,
                                                 route_profile, sizeof route_profile, route_play, sizeof route_play),
                             0);
            assert_string_equal(route_profile, "headset-head-unit");
            assert_int_equal(audio_handsfree_ready("headset-head-unit-cvsd", 8000, 1), 1);
            assert_int_equal(audio_handsfree_ready("headset-head-unit-cvsd", 48000, 2), 0);
            assert_int_equal(audio_handsfree_ready("headset-head-unit-cvsd", 16000, 1), 0);
            assert_int_equal(audio_handsfree_ready("headset-head-unit", 16000, 1), 1);
            assert_int_equal(audio_headset_route("alsa_input.usb-mic", profiles, 3, card, sizeof card, route_profile,
                                                 sizeof route_profile, route_play, sizeof route_play),
                             -1);
            assert_string_equal(card, "");
            assert_string_equal(route_profile, "");
            assert_string_equal(route_play, "");
        }
    }
    }
    assert_int_equal(config_parse(&cfg, "baud=\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "baud=9600x\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "baud=299\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "baud=4000001\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "volume=-1\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "volume=6\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "window_x=-10001\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "window_w=199\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "window_w=4001\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "ftp_port=0\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "ftp_port=65536\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "route=nope\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "quit=nope\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "mail_ssl=nope\n"), SIM_ERR);
    assert_int_equal(config_parse(&cfg, "apn_auth=3\n"), SIM_ERR);
    fill_n(buf, 511, '#');
    assert_int_equal(config_parse(&cfg, buf), SIM_OK);
    fill_n(buf, 511, '#');
    buf[511] = 'x';
    buf[512] = '\0';
    assert_int_equal(config_parse(&cfg, buf), SIM_TRUNCATED);
    cfg.audio_pi = 0;
    cfg.apn_auth = 0;
    cfg.route = 0;
    cfg.quit_hangup = 0;
    cfg.mail_ssl = 0;
    assert_int_equal(config_format(&cfg, text, sizeof text), SIM_OK);
    assert_non_null(strstr(text, "audio=hat"));
    assert_non_null(strstr(text, "apn_auth=none"));
    assert_non_null(strstr(text, "route=lan"));
    assert_non_null(strstr(text, "mail_ssl=none"));
    for (i = 1; i < 8192; i++) {
        if (config_format(&cfg, text, (size_t)i) == SIM_OK) {
            break;
        }
    }
    assert_true(i < 8192);
    assert_int_equal(config_format(&cfg, text, 0), SIM_ERR);
    memset(cfg.tls_ca, 'A', sizeof cfg.tls_ca);
    memset(cfg.tls_cert, 'B', 80);
    cfg.tls_cert[80] = '\0';
    assert_int_equal(config_format(&cfg, text, sizeof text), SIM_TRUNCATED);
    broken = p;
    broken.read_file = NULL;
    assert_int_equal(config_load(&cfg, NULL, "p"), SIM_ERR);
    assert_int_equal(config_load(&cfg, &broken, "p"), SIM_ERR);
    assert_int_equal(config_load(&cfg, &p, NULL), SIM_ERR);
    io.force_got = 8192;
    sim_copy(io.file, sizeof io.file, "baud=9600\n");
    io.file_len = strlen(io.file);
    config_init(&cfg);
    assert_int_equal(config_load(&cfg, &p, "p"), SIM_OK);
    io.force_got = 0;
    broken = p;
    broken.mkdirs = NULL;
    assert_int_equal(config_save(NULL, &p), SIM_ERR);
    assert_int_equal(config_save(&cfg, NULL), SIM_ERR);
    assert_int_equal(config_save(&cfg, &broken), SIM_ERR);
    broken = p;
    broken.write_file = NULL;
    assert_int_equal(config_save(&cfg, &broken), SIM_ERR);
    memset(cfg.tls_ca, 'A', sizeof cfg.tls_ca);
    memset(cfg.tls_cert, 'B', 80);
    cfg.tls_cert[80] = '\0';
    assert_int_equal(config_save(&cfg, &p), SIM_ERR);

    assert_int_equal(sms_compose("A", NULL), SIM_ERR);
    fill_n(long_ascii, 306, 'a');
    assert_int_equal(sms_compose(long_ascii, &comp), SIM_OK);
    assert_int_equal(comp.used_in_last, 153);
    assert_int_equal(sms_compose("\xff", &comp), SIM_DENIED);
    memset(long_ucs, 0, sizeof long_ucs);
    for (i = 0; i < 671; i++) {
        memcpy(long_ucs + (size_t)i * 3, "你", 3);
    }
    assert_int_equal(sms_compose(long_ucs, &comp), SIM_OK);
    assert_int_equal(comp.too_long, 1);
    assert_int_equal(pdu_build_submits("+15551212", long_ucs, 0, hexes, &count), SIM_DENIED);
    long_ucs[71 * 3] = '\0';
    assert_int_equal(sms_compose(long_ucs, &comp), SIM_OK);
    assert_true(comp.parts >= 2);
    assert_int_equal(pdu_build_submits(NULL, "hi", 0, hexes, &count), SIM_ERR);
    assert_int_equal(pdu_build_submits("+15551212", NULL, 0, hexes, &count), SIM_ERR);
    assert_int_equal(pdu_build_submits("+15551212", "hi", 0, NULL, &count), SIM_ERR);
    assert_int_equal(pdu_build_submits("+15551212", "hi", 0, hexes, NULL), SIM_ERR);
    assert_int_equal(pdu_build_submits("+15551212", "\xff", 0, hexes, &count), SIM_DENIED);
    assert_int_equal(pdu_build_submits("+15551212", long_ascii, 0, hexes, &count), SIM_OK);
    fill_n(long_ascii, 161, 'a');
    assert_int_equal(pdu_build_submits("5551212", long_ascii, 0, hexes, &count), SIM_OK);
    assert_int_equal(count, 2);
    assert_int_equal(pdu_decode(hexes[0], &msg), SIM_OK);
    assert_int_equal(pdu_decode(hexes[1], &msg), SIM_OK);
    assert_int_equal(pdu_build_submits("+15551212", "你", 1, hexes, &count), SIM_OK);
    assert_int_equal(pdu_decode(hexes[0], &msg), SIM_OK);
    assert_string_equal(msg.text, "你");
    assert_int_equal(pdu_build_submits("+15551212", long_ucs, 1, hexes, &count), SIM_OK);
    assert_true(count >= 2);
    assert_int_equal(pdu_decode(hexes[0], &msg), SIM_OK);
    assert_int_equal(msg.has_concat, 1);

    {
        uint8_t frame[64];
        size_t fn;
        char lower[900];
        size_t li;
        frame[0] = 0x00;
        frame[1] = 0x00;
        frame[2] = 0x04;
        frame[3] = 0x91;
        frame[4] = 0x21;
        frame[5] = 0x43;
        frame[6] = 0x00;
        frame[7] = 0x00;
        memset(frame + 8, 0, 7);
        frame[15] = 0x05;
        assert_int_equal(gsm7_from_utf8("hello", sept, sizeof sept, &n), SIM_OK);
        assert_int_equal(gsm7_pack(sept, n, packed, sizeof packed, &packed_n), SIM_OK);
        memcpy(frame + 16, packed, packed_n);
        fn = 16 + packed_n;
        assert_int_equal(hex_encode(frame, fn, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_string_equal(msg.text, "hello");
        for (li = 0; pdu_hex[li] != '\0'; li++) {
            char c = pdu_hex[li];
            if (c >= 'A' && c <= 'F') {
                lower[li] = (char)(c - 'A' + 'a');
            } else {
                lower[li] = c;
            }
        }
        lower[li] = '\0';
        assert_int_equal(pdu_decode(lower, &msg), SIM_OK);
        frame[7] = 0x10;
        assert_int_equal(hex_encode(frame, fn, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.cls, 0);
        frame[7] = 0x08;
        frame[15] = 10;
        frame[16] = 0x00;
        frame[17] = 'h';
        frame[18] = 0x00;
        frame[19] = 'i';
        frame[20] = 0x00;
        frame[21] = 'i';
        frame[22] = 0x00;
        frame[23] = 'i';
        frame[24] = 0x00;
        frame[25] = 'i';
        assert_int_equal(hex_encode(frame, 26, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.alphabet, 16);
        frame[7] = 0x0c;
        assert_int_equal(hex_encode(frame, 26, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_DENIED);
        frame[7] = 0x80;
        assert_int_equal(hex_encode(frame, 26, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_DENIED);
        frame[7] = 0x40;
        frame[15] = 0x05;
        memcpy(frame + 16, packed, packed_n);
        assert_int_equal(hex_encode(frame, 16 + packed_n, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        frame[7] = 0xf0;
        assert_int_equal(hex_encode(frame, 16 + packed_n, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.cls >= 0, 1);
        frame[7] = 0xf4;
        frame[15] = 0x02;
        frame[16] = 0xab;
        frame[17] = 0xcd;
        assert_int_equal(hex_encode(frame, 18, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.alphabet, 8);
        assert_string_equal(msg.text, "ABCD");
        memset(frame, 0, sizeof frame);
        frame[1] = 0x02;
        frame[2] = 0x07;
        frame[3] = 0x04;
        frame[4] = 0x81;
        frame[5] = 0x21;
        frame[6] = 0x43;
        frame[21] = 0x00;
        assert_int_equal(hex_encode(frame, 22, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.kind, 1);
        assert_int_equal(msg.status_ok, 1);
        frame[21] = 0x10;
        assert_int_equal(hex_encode(frame, 22, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.status_ok, 0);
        assert_int_equal(hex_encode(frame, 12, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
        frame[1] = 0x03;
        assert_int_equal(hex_encode(frame, 2, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_int_equal(msg.kind, 2);
        frame[1] = 0x01;
        assert_int_equal(hex_encode(frame, 2, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
        assert_int_equal(pdu_decode("", &msg), SIM_DENIED);
    assert_int_equal(pdu_decode("00", NULL), SIM_ERR);
    assert_int_equal(pdu_decode("0", &msg), SIM_DENIED);
    assert_int_equal(pdu_decode("0/", &msg), SIM_DENIED);
        assert_int_equal(pdu_decode("00", &msg), SIM_TRUNCATED);
        fill_n(pdu_hex, 802, '0');
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_DENIED);
        assert_int_equal(pdu_decode("0G", &msg), SIM_DENIED);
        frame[0] = 0x20;
        assert_int_equal(hex_encode(frame, 4, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
        frame[0] = 0x00;
        frame[1] = 0x00;
        frame[2] = 0x10;
        frame[3] = 0x81;
        assert_int_equal(hex_encode(frame, 4, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
        frame[2] = 0x03;
        frame[3] = 0x81;
        frame[4] = 0x21;
        frame[5] = 0xf3;
        frame[6] = 0x00;
        frame[7] = 0x00;
        memset(frame + 8, 0, 7);
        frame[15] = 0x00;
        assert_int_equal(hex_encode(frame, 16, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        assert_string_equal(msg.number, "123");
        frame[4] = 0x21;
        frame[5] = 0x0a;
        assert_int_equal(hex_encode(frame, 16, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        frame[4] = 0xa1;
        frame[5] = 0xf3;
        assert_int_equal(hex_encode(frame, 16, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
        frame[2] = 0x04;
        frame[4] = 0x2a;
        frame[5] = 0x43;
        assert_int_equal(hex_encode(frame, 16, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        frame[1] = 0x40;
        frame[2] = 0x04;
        frame[3] = 0x91;
        frame[4] = 0x21;
        frame[5] = 0x43;
        frame[6] = 0x00;
        frame[7] = 0x04;
        memset(frame + 8, 0, 7);
        frame[15] = 0x01;
        frame[16] = 0x05;
        assert_int_equal(hex_encode(frame, 17, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        frame[15] = 0x03;
        frame[16] = 0x02;
        frame[17] = 0x00;
        frame[18] = 0x05;
        assert_int_equal(hex_encode(frame, 19, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        frame[15] = 0x05;
        frame[16] = 0x04;
        frame[17] = 0x00;
        frame[18] = 0x02;
        frame[19] = 0x11;
        frame[20] = 0x22;
        assert_int_equal(hex_encode(frame, 21, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        frame[17] = 0x08;
        frame[18] = 0x02;
        assert_int_equal(hex_encode(frame, 21, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        frame[15] = 0x00;
        assert_int_equal(hex_encode(frame, 16, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_OK);
        frame[7] = 0x00;
        frame[15] = 0xa0;
        assert_int_equal(gsm7_pack(sept, 1, packed, sizeof packed, &packed_n), SIM_OK);
        memcpy(frame + 16, packed, packed_n);
        assert_int_equal(hex_encode(frame, 16 + packed_n, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
        frame[7] = 0x08;
        frame[15] = 0x04;
        frame[16] = 0x05;
        assert_int_equal(hex_encode(frame, 17, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
        frame[7] = 0x04;
        frame[15] = 0x04;
        assert_int_equal(hex_encode(frame, 17, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
        frame[1] = 0x00;
        frame[15] = 0x00;
        assert_int_equal(hex_encode(frame, 15, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
        frame[1] = 0x01;
        frame[2] = 0x09;
        assert_int_equal(hex_encode(frame, 3, pdu_hex, sizeof pdu_hex), SIM_OK);
        assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    }
    (void)ud;

    sms_assembly_init(&box);
    memset(&msg, 0, sizeof msg);
    assert_int_equal(sms_assemble(&box, NULL, 1, buf, sizeof buf, indexes, &nindex), SMS_DROP);
    assert_int_equal(sms_assemble(&box, &msg, 1, NULL, 4, indexes, &nindex), SMS_DROP);
    assert_int_equal(sms_assemble(&box, &msg, 1, buf, 0, indexes, &nindex), SMS_DROP);
    assert_int_equal(sms_assemble(&box, &msg, 1, buf, sizeof buf, NULL, &nindex), SMS_DROP);
    assert_int_equal(sms_assemble(&box, &msg, 1, buf, sizeof buf, indexes, NULL), SMS_DROP);
    msg.has_concat = 1;
    msg.total = 0;
    msg.seq = 1;
    assert_int_equal(sms_assemble(&box, &msg, 1, buf, sizeof buf, indexes, &nindex), SMS_DROP);
    msg.total = 2;
    msg.seq = 0;
    assert_int_equal(sms_assemble(&box, &msg, 1, buf, sizeof buf, indexes, &nindex), SMS_DROP);
    msg.seq = 3;
    assert_int_equal(sms_assemble(&box, &msg, 1, buf, sizeof buf, indexes, &nindex), SMS_DROP);
    msg.seq = 1;
    msg.ref = 3;
    sim_copy(msg.number, sizeof msg.number, "+100");
    sim_copy(msg.text, sizeof msg.text, "aa");
    assert_int_equal(sms_assemble(&box, &msg, 1, buf, sizeof buf, indexes, &nindex), SMS_NEED);
    msg.ref = 4;
    assert_int_equal(sms_assemble(&box, &msg, 2, buf, sizeof buf, indexes, &nindex), SMS_NEED);
    sim_copy(msg.number, sizeof msg.number, "+200");
    msg.ref = 3;
    assert_int_equal(sms_assemble(&box, &msg, 3, buf, sizeof buf, indexes, &nindex), SMS_NEED);
    sim_copy(msg.number, sizeof msg.number, "+100");
    msg.seq = 2;
    sim_copy(msg.text, sizeof msg.text, "bb");
    assert_int_equal(sms_assemble(&box, &msg, 4, buf, 3, indexes, &nindex), SMS_DROP);
    assert_int_equal(sms_parse_mr(NULL), -1);
    assert_int_equal(sms_parse_mr("+CMGS: -1"), -1);
    assert_int_equal(sms_parse_mr("+CMGS: 0"), 0);
    assert_int_equal(sms_parse_mr("+CMGS: 255"), 255);
    assert_int_equal(sms_parse_cmti(NULL), -1);
    assert_int_equal(sms_parse_cmti("+CMTI: \"SM\""), -1);
    assert_int_equal(sms_parse_cmti("+CMTI: \"SM\",x"), -1);
    assert_int_equal(sms_parse_cmti("+CMTI: \"SM\",-1"), -1);
    assert_int_equal(sms_parse_cmgl_index("nope"), -1);
    assert_int_equal(sms_parse_cmgl_index("+CMGL: -3"), -1);
    assert_int_equal(sms_parse_cmgl_index("+CMGL: 0"), 0);
    assert_int_equal(sms_refs_set(NULL, 4, mrs, 0), SIM_ERR);
    assert_int_equal(sms_refs_set(refs, 0, mrs, 0), SIM_ERR);
    assert_int_equal(sms_refs_set(refs, sizeof refs, NULL, 1), SIM_ERR);
    assert_int_equal(sms_refs_set(refs, sizeof refs, NULL, 0), SIM_OK);
    assert_int_equal(sms_refs_set(refs, sizeof refs, mrs, -1), SIM_ERR);
    mrs[0] = 1;
    mrs[1] = 2;
    assert_int_equal(sms_refs_set(refs, 1, mrs, 1), SIM_TRUNCATED);
    assert_int_equal(sms_refs_set(refs, 3, mrs, 2), SIM_TRUNCATED);
    assert_int_equal(sms_refs_apply(NULL, 8, 1, 1, status, sizeof status), SIM_ERR);
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 1, 1, NULL, 16), SIM_ERR);
    assert_int_equal(sms_refs_apply(refs, 0, 1, 1, status, sizeof status), SIM_ERR);
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 1, 1, status, 9), SIM_ERR);
    sim_copy(refs, sizeof refs, "");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 1, 1, status, sizeof status), SIM_OK);
    sim_copy(refs, sizeof refs, "1,,2");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 1, 1, status, sizeof status), SIM_OK);
    assert_string_equal(refs, "2");
    sim_copy(refs, sizeof refs, "1,2,3");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 2, 1, status, sizeof status), SIM_OK);
    assert_string_equal(refs, "1,3");
    fill_n(refs, 63, '1');
    refs[63] = ',';
    refs[64] = '2';
    refs[65] = '\0';
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 9, 1, status, sizeof status), SIM_TRUNCATED);
    fill_n(refs, 64, '1');
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 9, 1, status, sizeof status), SIM_TRUNCATED);

    memset(raw, 0, sizeof raw);
    raw[2] = 0x04;
    raw[3] = 0x91;
    raw[4] = 0x21;
    raw[5] = 0x43;
    raw[15] = 161;
    assert_int_equal(hex_encode(raw, 16, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    raw[15] = 10;
    raw[16] = 0x00;
    assert_int_equal(hex_encode(raw, 17, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    raw[1] = 0x40;
    raw[7] = 0x08;
    raw[15] = 2;
    raw[16] = 0x05;
    raw[17] = 0x00;
    raw[18] = 0x03;
    raw[19] = 0x01;
    raw[20] = 0x02;
    raw[21] = 0x01;
    assert_int_equal(hex_encode(raw, 22, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    raw[1] = 0x00;
    raw[15] = 10;
    assert_int_equal(hex_encode(raw, 18, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    raw[1] = 0x40;
    raw[7] = 0x04;
    raw[15] = 2;
    assert_int_equal(hex_encode(raw, 22, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    raw[1] = 0x00;
    raw[15] = 8;
    assert_int_equal(hex_encode(raw, 18, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    memset(raw, 0, sizeof raw);
    raw[2] = 16;
    raw[3] = 0x91;
    assert_int_equal(hex_encode(raw, 12, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    memset(raw, 0, sizeof raw);
    raw[1] = 0x40;
    raw[2] = 0x04;
    raw[3] = 0x91;
    raw[4] = 0x21;
    raw[5] = 0x43;
    raw[15] = 1;
    raw[16] = 0x00;
    assert_int_equal(hex_encode(raw, 17, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);

    memset(ud, 0, sizeof ud);
    assert_int_equal(hex_encode(ud, 4, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    assert_int_equal(hex_encode(ud, 8, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
    ud[1] = 0x02;
    ud[2] = 0x01;
    ud[3] = 0x10;
    assert_int_equal(hex_encode(ud, 6, pdu_hex, sizeof pdu_hex), SIM_OK);
    assert_int_equal(pdu_decode(pdu_hex, &msg), SIM_TRUNCATED);
}

