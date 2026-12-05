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

typedef struct {
    int read_rc;
    char file[8192];
    size_t file_len;
    int write_mode;
    int mkdir_mode;
    int write_fail;
    int mkdir_fail;
    int rename_fail;
    int64_t size;
    int size_rc;
    int appends;
    char appended[2048];
    size_t force_got;
} fake_io;

static int64_t fake_mono(void *ctx) {
    (void)ctx;
    return 0;
}

static void fake_iso(void *ctx, char *buf, size_t n) {
    (void)ctx;
    sim_copy(buf, n, "2026-01-01T00:00:00Z");
}

static int fake_read(void *ctx, const char *path, char *buf, size_t n, size_t *out) {
    fake_io *io = ctx;
    (void)path;
    if (io->read_rc != 0) {
        return io->read_rc;
    }
    if (io->force_got > 0) {
        size_t m = io->file_len;
        if (m >= n) {
            m = n > 0 ? n - 1 : 0;
        }
        if (m > 0) {
            memcpy(buf, io->file, m);
        }
        *out = io->force_got;
        return 0;
    }
    if (io->file_len >= n) {
        return -1;
    }
    memcpy(buf, io->file, io->file_len);
    *out = io->file_len;
    return 0;
}

static int fake_write(void *ctx, const char *path, const void *data, size_t n, int mode) {
    fake_io *io = ctx;
    (void)path;
    if (io->write_fail) {
        return -1;
    }
    io->write_mode = mode;
    if (n >= sizeof io->file) {
        return -1;
    }
    memcpy(io->file, data, n);
    io->file_len = n;
    io->file[n] = '\0';
    return 0;
}

static int fake_append(void *ctx, const char *path, const void *data, size_t n, int mode) {
    fake_io *io = ctx;
    (void)path;
    (void)mode;
    if (io->write_fail) {
        return -1;
    }
    if (io->appends + n >= sizeof io->appended) {
        return -1;
    }
    memcpy(io->appended + io->appends, data, n);
    io->appends += (int)n;
    return 0;
}

static int fake_mkdir(void *ctx, const char *path, int mode) {
    fake_io *io = ctx;
    (void)path;
    if (io->mkdir_fail) {
        return -1;
    }
    io->mkdir_mode = mode;
    return 0;
}

static int fake_rename(void *ctx, const char *from, const char *to) {
    fake_io *io = ctx;
    (void)from;
    (void)to;
    return io->rename_fail ? -1 : 0;
}

static int fake_size(void *ctx, const char *path, int64_t *out) {
    fake_io *io = ctx;
    (void)path;
    if (io->size_rc != 0) {
        return io->size_rc;
    }
    *out = io->size;
    return 0;
}

static int unused_serial(void *ctx, const char *path, int baud, int *fd) {
    (void)ctx;
    (void)path;
    (void)baud;
    (void)fd;
    return -1;
}

static void unused_close(void *ctx, int fd) {
    (void)ctx;
    (void)fd;
}

static int unused_sw(void *ctx, int fd, const void *data, size_t n) {
    (void)ctx;
    (void)fd;
    (void)data;
    (void)n;
    return -1;
}

static int unused_sr(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    (void)ctx;
    (void)fd;
    (void)data;
    (void)n;
    (void)timeout_ms;
    return -1;
}

static int unused_list(void *ctx, const char *path, char names[][64], int max, int *count) {
    (void)ctx;
    (void)path;
    (void)names;
    (void)max;
    (void)count;
    return -1;
}

static int unused_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    (void)ctx;
    (void)argv;
    (void)pid;
    (void)out_fd;
    return -1;
}

static int unused_readfd(void *ctx, int fd, char *buf, size_t n) {
    (void)ctx;
    (void)fd;
    (void)buf;
    (void)n;
    return -1;
}

static int unused_sig(void *ctx, int pid, int sig) {
    (void)ctx;
    (void)pid;
    (void)sig;
    return -1;
}

static int unused_wait(void *ctx, int pid, int timeout_ms, int *status) {
    (void)ctx;
    (void)pid;
    (void)timeout_ms;
    (void)status;
    return -1;
}

static int unused_pcm(void *ctx, const char *playback, const char *capture) {
    (void)ctx;
    (void)playback;
    (void)capture;
    return -1;
}

static int unused_pcm_io(void *ctx, const void *data, size_t n) {
    (void)ctx;
    (void)data;
    (void)n;
    return -1;
}

static int unused_pcm_in(void *ctx, void *data, size_t n) {
    (void)ctx;
    (void)data;
    (void)n;
    return -1;
}

static void unused_pcm_close(void *ctx) {
    (void)ctx;
}

static platform make_platform(fake_io *io) {
    platform p;
    memset(&p, 0, sizeof p);
    p.ctx = io;
    p.mono_ms = fake_mono;
    p.iso_utc = fake_iso;
    p.serial_open = unused_serial;
    p.serial_close = unused_close;
    p.serial_write = unused_sw;
    p.serial_read = unused_sr;
    p.read_file = fake_read;
    p.write_file = fake_write;
    p.append_file = fake_append;
    p.mkdirs = fake_mkdir;
    p.rename_path = fake_rename;
    p.file_size = fake_size;
    p.list_dir = unused_list;
    p.spawn = unused_spawn;
    p.read_fd = unused_readfd;
    p.signal_pid = unused_sig;
    p.wait_pid = unused_wait;
    p.pcm_open = unused_pcm;
    p.pcm_write = unused_pcm_io;
    p.pcm_read = unused_pcm_in;
    p.pcm_close = unused_pcm_close;
    return p;
}

static void test_strings(void **state) {
    char buf[32];
    cmd_list list;
    (void)state;
    sim_copy(NULL, 4, "a");
    sim_copy(buf, 0, "a");
    sim_copy(buf, sizeof buf, NULL);
    assert_string_equal(buf, "");
    sim_copy(buf, 4, "abcd");
    assert_string_equal(buf, "abc");
    sim_fmt(NULL, 4, "%s", "a");
    sim_fmt(buf, 0, "%s", "a");
    sim_fmt(buf, sizeof buf, NULL);
    sim_fmt(buf, sizeof buf, "n=%d", 3);
    assert_string_equal(buf, "n=3");
    sim_fmt(buf, 2, "abcd");
    assert_int_equal(sim_eq(NULL, "a"), 0);
    assert_int_equal(sim_eq("a", NULL), 0);
    assert_int_equal(sim_eq("a", "a"), 1);
    assert_int_equal(sim_has(NULL, "a"), 0);
    assert_int_equal(sim_has("abc", NULL), 0);
    assert_int_equal(sim_has("abc", "b"), 1);
    sim_lower(NULL);
    sim_copy(buf, sizeof buf, "AbC");
    sim_lower(buf);
    assert_string_equal(buf, "abc");
    cmd_list_init(NULL);
    cmd_list_init(&list);
    assert_int_equal(cmd_add(NULL, "AT"), SIM_ERR);
    assert_int_equal(cmd_add(&list, NULL), SIM_ERR);
    assert_int_equal(cmd_add(&list, ""), SIM_ERR);
    assert_int_equal(cmd_add(&list, "AT"), SIM_OK);
}

static void test_text(void **state) {
    char out[64];
    uint8_t raw[8];
    size_t n = 0;
    uint32_t cp = 0;
    size_t adv = 0;
    char utf[16];
    uint8_t u16[8];
    (void)state;
    assert_int_equal(at_quote(NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(at_quote("a", out, 2), SIM_ERR);
    assert_int_equal(at_quote("a\nb", out, sizeof out), SIM_DENIED);
    assert_int_equal(at_quote("a\"b", out, sizeof out), SIM_OK);
    assert_string_equal(out, "\"a\\\"b\"");
    assert_int_equal(at_quote("abcd", out, 4), SIM_TRUNCATED);
    assert_int_equal(at_number(NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(at_number("+123", out, sizeof out), SIM_DENIED);
    assert_int_equal(at_number("1234567890123456", out, sizeof out), SIM_DENIED);
    assert_int_equal(at_number("+15551212", out, sizeof out), SIM_OK);
    assert_int_equal(at_number("12a4", out, sizeof out), SIM_DENIED);
    assert_int_equal(number_normalize(NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(number_normalize("+1 (555) 121-2", out, sizeof out), SIM_OK);
    assert_string_equal(out, "+15551212");
    assert_int_equal(number_normalize("12", out, sizeof out), SIM_DENIED);
    assert_int_equal(ussd_text(NULL, out, sizeof out), SIM_ERR);
    assert_int_equal(ussd_text("", out, sizeof out), SIM_ERR);
    assert_int_equal(ussd_text("*#12#", out, sizeof out), SIM_OK);
    assert_int_equal(ussd_text("hi", out, sizeof out), SIM_DENIED);
    assert_int_equal(ussd_text("*100#", out, 3), SIM_TRUNCATED);
    assert_int_equal(hex_encode(NULL, 1, out, sizeof out), SIM_ERR);
    assert_int_equal(hex_encode(NULL, 0, out, sizeof out), SIM_OK);
    raw[0] = 0x1a;
    raw[1] = 0x0f;
    assert_int_equal(hex_encode(raw, 2, out, sizeof out), SIM_OK);
    assert_string_equal(out, "1A0F");
    assert_int_equal(hex_decode(NULL, raw, sizeof raw, NULL), SIM_ERR);
    assert_int_equal(hex_decode("1A0", raw, sizeof raw, &n), SIM_DENIED);
    assert_int_equal(hex_decode("1A0G", raw, sizeof raw, &n), SIM_DENIED);
    assert_int_equal(hex_decode("1A0F", raw, 1, &n), SIM_TRUNCATED);
    assert_int_equal(hex_decode("", raw, sizeof raw, &n), SIM_OK);
    assert_int_equal(hex_decode("1a0F", raw, sizeof raw, &n), SIM_OK);
    assert_int_equal(n, 2);
    assert_int_equal(utf8_next(NULL, 1, &cp, &adv), -1);
    assert_int_equal(utf8_next("A", 1, &cp, &adv), 0);
    assert_int_equal(cp, 'A');
    assert_int_equal(utf8_next("\xc3\xa9", 2, &cp, &adv), 0);
    assert_int_equal(utf8_next("\xe4\xbd\xa0", 3, &cp, &adv), 0);
    assert_int_equal(utf8_next("\xf0\x9f\x98\x80", 4, &cp, &adv), 0);
    assert_int_equal(utf8_next("\x80", 1, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xc3", 1, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xc3\x00", 2, &cp, &adv), -1);
    assert_int_equal(utf8_next("\xc0\x80", 2, &cp, &adv), -1);
    assert_int_equal(utf8_encode(0x41, NULL, 4), -1);
    assert_int_equal(utf8_encode(0x41, utf, 0), -1);
    assert_int_equal(utf8_encode(0x41, utf, 1), 1);
    assert_int_equal(utf8_encode(0xe9, utf, 1), -1);
    assert_int_equal(utf8_encode(0xe9, utf, 2), 2);
    assert_int_equal(utf8_encode(0x4f60, utf, 2), -1);
    assert_int_equal(utf8_encode(0x4f60, utf, 3), 3);
    assert_int_equal(utf8_encode(0xd800, utf, 4), -1);
    assert_int_equal(utf8_encode(0x1f600, utf, 3), -1);
    assert_int_equal(utf8_encode(0x1f600, utf, 4), 4);
    assert_int_equal(utf8_encode(0x110000, utf, 4), -1);
    assert_int_equal(utf16be_from_utf8(NULL, u16, sizeof u16, &n), SIM_ERR);
    assert_int_equal(utf16be_from_utf8("A", u16, 1, &n), SIM_TRUNCATED);
    assert_int_equal(utf16be_from_utf8("A", u16, sizeof u16, &n), SIM_OK);
    assert_int_equal(utf16be_from_utf8("\xf0\x9f\x98\x80", u16, 2, &n), SIM_TRUNCATED);
    assert_int_equal(utf16be_from_utf8("\xf0\x9f\x98\x80", u16, sizeof u16, &n), SIM_OK);
    assert_int_equal(n, 2);
    assert_int_equal(utf16be_from_utf8("\xff", u16, sizeof u16, &n), SIM_DENIED);
    assert_int_equal(utf8_from_utf16be(NULL, 1, utf, sizeof utf), SIM_ERR);
    assert_int_equal(utf8_from_utf16be(u16, 1, utf, sizeof utf), SIM_DENIED);
    u16[0] = 0x00;
    u16[1] = 0x41;
    assert_int_equal(utf8_from_utf16be(u16, 2, utf, 1), SIM_TRUNCATED);
    assert_int_equal(utf8_from_utf16be(u16, 2, utf, sizeof utf), SIM_OK);
    u16[0] = 0xdc;
    u16[1] = 0x00;
    assert_int_equal(utf8_from_utf16be(u16, 2, utf, sizeof utf), SIM_DENIED);
    u16[0] = 0xd8;
    u16[1] = 0x3d;
    u16[2] = 0x00;
    u16[3] = 0x41;
    assert_int_equal(utf8_from_utf16be(u16, 4, utf, sizeof utf), SIM_DENIED);
    u16[2] = 0xde;
    u16[3] = 0x00;
    assert_int_equal(utf8_from_utf16be(u16, 2, utf, sizeof utf), SIM_DENIED);
    assert_int_equal(utf8_from_utf16be(u16, 4, utf, sizeof utf), SIM_OK);
    assert_int_equal(utf8_from_utf16be(u16, 0, utf, 0), SIM_TRUNCATED);
    assert_int_equal(utf8_from_utf16be(u16, 0, utf, 1), SIM_OK);
    search_like(NULL, NULL, 0);
    search_like(NULL, out, sizeof out);
    search_like("a%b_c\\d", out, sizeof out);
    assert_string_equal(out, "%a\\%b\\_c\\\\d%");
    search_like("hello", out, 3);
    assert_int_equal(contact_visible("Ada", "+1", ""), 1);
    assert_int_equal(contact_visible("Ada", "+1", NULL), 1);
    assert_int_equal(contact_visible("Ada", "+1555", "ada"), 1);
    assert_int_equal(contact_visible(NULL, "+1555", "555"), 1);
    assert_int_equal(contact_visible("Ada", "+1555", "zzz"), 0);
}

static void test_config_and_log(void **state) {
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
    log_redact(NULL, NULL, 0);
    log_redact(NULL, red, sizeof red);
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
    assert_int_equal(log_should_rotate(SIM_LOG_LIMIT - 1), 0);
    assert_int_equal(log_should_rotate(SIM_LOG_LIMIT), 1);
    log_sms_line(NULL, 0, NULL, 0);
    log_sms_line("+1", 4, line, sizeof line);
    assert_string_equal(line, "SMS peer=+1 len=4");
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

static void test_pdu_and_sms(void **state) {
    uint8_t sept[32];
    uint8_t packed[32];
    size_t n = 0;
    size_t packed_n = 0;
    char text[64];
    sms_plan comp;
    char hex[10][400];
    int count = 0;
    pdu_message msg;
    sms_assembly box;
    int indexes[10];
    int nindex = 0;
    char refs[64];
    char status[16];
    int mrs[2];
    char long_text[200];
    (void)state;
    assert_int_equal(gsm7_from_utf8(NULL, sept, sizeof sept, &n), SIM_ERR);
    assert_int_equal(gsm7_from_utf8("hello", sept, sizeof sept, &n), SIM_OK);
    assert_int_equal(n, 5);
    assert_int_equal(gsm7_pack(sept, n, packed, sizeof packed, &packed_n), SIM_OK);
    assert_int_equal(packed_n, 5);
    assert_int_equal(packed[0], 0xE8);
    assert_int_equal(gsm7_to_utf8(sept, n, text, sizeof text), SIM_OK);
    assert_string_equal(text, "hello");
    assert_int_equal(gsm7_can("hello"), 1);
    assert_int_equal(gsm7_can("你"), 0);
    assert_int_equal(gsm7_can(NULL), 0);
    assert_int_equal(gsm7_from_utf8("€", sept, sizeof sept, &n), SIM_OK);
    assert_int_equal(n, 2);
    assert_int_equal(sept[0], 0x1B);
    assert_int_equal(gsm7_to_utf8(sept, 2, text, sizeof text), SIM_OK);
    assert_string_equal(text, "€");
    sept[0] = 0x1B;
    assert_int_equal(gsm7_to_utf8(sept, 1, text, sizeof text), SIM_OK);
    sept[0] = 0x1B;
    sept[1] = 0x01;
    assert_int_equal(gsm7_to_utf8(sept, 2, text, sizeof text), SIM_OK);
    assert_int_equal(gsm7_from_utf8("\xff", sept, sizeof sept, &n), SIM_DENIED);
    assert_int_equal(gsm7_from_utf8("hello", sept, 2, &n), SIM_TRUNCATED);
    assert_int_equal(gsm7_pack(sept, 1, packed, 0, &packed_n), SIM_TRUNCATED);
    assert_int_equal(gsm7_unpack(packed, 0, 1, sept, sizeof sept), SIM_TRUNCATED);
    assert_int_equal(sms_compose(NULL, &comp), SIM_ERR);
    assert_int_equal(sms_compose("", &comp), SIM_OK);
    assert_int_equal(comp.parts, 0);
    assert_int_equal(sms_compose("hello", &comp), SIM_OK);
    assert_int_equal(comp.alphabet, 7);
    assert_int_equal(comp.parts, 1);
    assert_int_equal(comp.left_in_last, 155);
    memset(long_text, 'a', 161);
    long_text[161] = '\0';
    assert_int_equal(sms_compose(long_text, &comp), SIM_OK);
    assert_int_equal(comp.parts, 2);
    assert_int_equal(sms_compose("你", &comp), SIM_OK);
    assert_int_equal(comp.alphabet, 16);
    assert_int_equal(comp.parts, 1);
    assert_int_equal(pdu_build_submits("+15551212", "hello", 1, hex, &count), SIM_OK);
    assert_int_equal(count, 1);
    assert_int_equal(pdu_decode(hex[0], &msg), SIM_OK);
    assert_string_equal(msg.text, "hello");
    assert_string_equal(msg.number, "+15551212");
    assert_int_equal(pdu_build_submits("12", "hello", 0, hex, &count), SIM_DENIED);
    assert_int_equal(pdu_build_submits("+15551212", "", 0, hex, &count), SIM_ERR);
    assert_int_equal(pdu_decode("zz", &msg), SIM_DENIED);
    assert_int_equal(pdu_decode(NULL, &msg), SIM_ERR);
    sms_assembly_init(NULL);
    sms_assembly_init(&box);
    msg.has_concat = 0;
    sim_copy(msg.text, sizeof msg.text, "one");
    assert_int_equal(sms_assemble(&box, &msg, 4, text, sizeof text, indexes, &nindex), SMS_DONE);
    assert_int_equal(indexes[0], 4);
    msg.has_concat = 1;
    msg.total = 2;
    msg.seq = 1;
    msg.ref = 7;
    sim_copy(msg.number, sizeof msg.number, "+15551212");
    sim_copy(msg.text, sizeof msg.text, "aa");
    assert_int_equal(sms_assemble(&box, &msg, 1, text, sizeof text, indexes, &nindex), SMS_NEED);
    msg.seq = 1;
    assert_int_equal(sms_assemble(&box, &msg, 1, text, sizeof text, indexes, &nindex), SMS_NEED);
    msg.seq = 2;
    sim_copy(msg.text, sizeof msg.text, "bb");
    assert_int_equal(sms_assemble(&box, &msg, 2, text, sizeof text, indexes, &nindex), SMS_DONE);
    assert_string_equal(text, "aabb");
    msg.total = 11;
    assert_int_equal(sms_assemble(&box, &msg, 3, text, sizeof text, indexes, &nindex), SMS_DROP);
    sms_assembly_clear(&box);
    assert_int_equal(sms_parse_mr("+CMGS: 12"), 12);
    assert_int_equal(sms_parse_mr("OK"), -1);
    assert_int_equal(sms_parse_mr("+CMGS: 999"), -1);
    assert_int_equal(sms_parse_cmti("+CMTI: \"SM\",3"), 3);
    assert_int_equal(sms_parse_cmti("RING"), -1);
    assert_int_equal(sms_parse_cmgl_index("+CMGL: 8,0,,20"), 8);
    assert_int_equal(sms_parse_cmgl_index(NULL), -1);
    mrs[0] = 1;
    mrs[1] = 2;
    assert_int_equal(sms_refs_set(refs, sizeof refs, mrs, 2), SIM_OK);
    assert_string_equal(refs, "1,2");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 1, 1, status, sizeof status), SIM_OK);
    assert_string_equal(status, "sent");
    assert_string_equal(refs, "2");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 2, 1, status, sizeof status), SIM_OK);
    assert_string_equal(status, "delivered");
    sim_copy(refs, sizeof refs, "4");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 4, 0, status, sizeof status), SIM_OK);
    assert_string_equal(status, "failed");
    sim_copy(refs, sizeof refs, "9");
    assert_int_equal(sms_refs_apply(refs, sizeof refs, 3, 1, status, sizeof status), SIM_OK);
    assert_string_equal(status, "sent");
    assert_int_equal(sms_assemble(NULL, &msg, 1, text, sizeof text, indexes, &nindex), SMS_DROP);
}

static void foundation_plan_gaps(void **state) {
    pdu_message msg;
    app_config cfg;
    sms_assembly box;
    char text[64];
    int indexes[10];
    int nindex = 0;
    int i;
    const char *eight =
        "004008915155212100040000000000000008050003AB0201DEAD";
    const char *wide =
        "00400891515521210004000000000000000906080412340302AABB";
    (void)state;
    assert_int_equal(pdu_decode(eight, &msg), SIM_OK);
    assert_int_equal(msg.alphabet, 8);
    assert_int_equal(msg.has_concat, 1);
    assert_string_equal(msg.text, "DEAD");
    assert_null(strstr(msg.text, "050003AB0201"));
    assert_int_equal(pdu_decode(wide, &msg), SIM_OK);
    assert_int_equal(msg.has_concat, 1);
    assert_int_equal(msg.ref, 0x1234);
    assert_int_equal(msg.total, 3);
    assert_int_equal(msg.seq, 2);
    assert_string_equal(msg.text, "AABB");
    assert_null(strstr(msg.text, "06080412340302"));
    config_init(&cfg);
    assert_int_equal(config_parse(&cfg, "apn_auth=0\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 0);
    assert_int_equal(config_parse(&cfg, "apn_auth=1\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 1);
    assert_int_equal(config_parse(&cfg, "apn_auth=2\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 2);
    assert_int_equal(config_parse(&cfg, "apn_auth=none\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 0);
    assert_int_equal(config_parse(&cfg, "apn_auth=pap\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 1);
    assert_int_equal(config_parse(&cfg, "apn_auth=chap\n"), SIM_OK);
    assert_int_equal(cfg.apn_auth, 2);
    sms_assembly_init(&box);
    memset(&msg, 0, sizeof msg);
    msg.has_concat = 1;
    msg.total = 2;
    msg.seq = 1;
    sim_copy(msg.number, sizeof msg.number, "+15551212");
    sim_copy(msg.text, sizeof msg.text, "aa");
    for (i = 0; i < 16; i++) {
        msg.ref = i;
        assert_int_equal(sms_assemble(&box, &msg, i, text, sizeof text, indexes, &nindex), SMS_NEED);
    }
    msg.ref = 16;
    assert_int_equal(sms_assemble(&box, &msg, 16, text, sizeof text, indexes, &nindex), SMS_DROP);
    msg.ref = 0;
    msg.total = 3;
    assert_int_equal(sms_assemble(&box, &msg, 20, text, sizeof text, indexes, &nindex), SMS_DROP);
    msg.total = 2;
    msg.seq = 2;
    sim_copy(msg.text, sizeof msg.text, "bb");
    assert_int_equal(sms_assemble(&box, &msg, 21, text, sizeof text, indexes, &nindex), SMS_NEED);
}

static void test_store(void **state) {
    char dir[] = "/tmp/sim7600-store-XXXXXX";
    char path[512];
    store *db;
    store_message messages[4];
    store_contact contacts[4];
    store_call calls[4];
    int64_t id = 0;
    int64_t call_id = 0;
    char *made;
    (void)state;
    made = mkdtemp(dir);
    assert_non_null(made);
    snprintf(path, sizeof path, "%s/messenger.sqlite3", dir);
    assert_null(store_open(NULL));
    assert_null(store_open(""));
    sim_alloc_fail_from(0);
    db = store_open(path);
    assert_null(db);
    sim_alloc_reset();
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "+15551212", "in", "hello", "2026-01-01T00:00:00Z", "received", 1, "", &id), SIM_OK);
    assert_true(id > 0);
    assert_int_equal(store_add_message(db, "+15551212", "out", "yo", "2026-01-01T00:00:01Z", "sent", 1, "7", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 4), 2);
    assert_string_equal(messages[0].body, "hello");
    assert_int_equal(store_messages_tail(db, "+15551212", messages, 1), 1);
    assert_string_equal(messages[0].body, "yo");
    assert_int_equal(store_messages_tail(NULL, NULL, messages, 1), -1);
    assert_true(store_messages_tail(db, NULL, messages, 4) >= 1);
    assert_int_equal(store_save_contact(db, "+15551212", "Ada", "2026-01-01T00:00:02Z"), SIM_OK);
    assert_int_equal(store_set_unread(db, "+15551212", 2), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].name, "Ada");
    assert_int_equal(contacts[0].unread, 2);
    assert_string_equal(contacts[0].preview, "yo");
    assert_int_equal(store_search(db, "%yo%", messages, 4), 1);
    assert_int_equal(store_update_message(db, id, "delivered", ""), SIM_OK);
    assert_int_equal(store_add_call(db, "+15551212", "out", "dialing", "2026-01-01T00:00:03Z", &call_id), SIM_OK);
    assert_int_equal(store_finish_call(db, call_id, "answered", "2026-01-01T00:00:10Z"), SIM_OK);
    assert_int_equal(store_calls(db, calls, 4), 1);
    assert_string_equal(calls[0].result, "answered");
    assert_int_equal(store_add_call(db, NULL, "in", "missed", "2026-01-01T00:00:11Z", NULL), SIM_OK);
    assert_int_equal(store_delete_messages(db, "+15551212"), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 4), 0);
    assert_int_equal(store_add_message(db, "", "in", "x", "t", "s", 1, NULL, NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "sideways", "x", "2026-01-01T00:00:00Z", "s", 1, NULL, NULL), SIM_ERR);
    assert_int_equal(store_set_query_only(db, 1), SIM_OK);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_set_query_only(db, 0), SIM_OK);
    assert_int_equal(store_probe_sql(db, "SELECT 1"), SIM_OK);
    assert_int_equal(store_probe_sql(db, "NOT SQL"), SIM_ERR);
    assert_int_equal(store_messages(NULL, NULL, messages, 1), -1);
    assert_int_equal(store_messages(db, NULL, messages, 4) >= 0, 1);
    store_close(NULL);
    store_close(db);
    assert_int_equal(chmod(path, 0444), 0);
    remove(path);
    snprintf(path, sizeof path, "%s/fresh.sqlite3", dir);
    {
        FILE *f = fopen(path, "w");
        assert_non_null(f);
        fclose(f);
    }
    assert_int_equal(chmod(path, 0444), 0);
    assert_null(store_open(path));
    assert_int_equal(chmod(path, 0644), 0);
    remove(path);
    rmdir(dir);
}

static void fill_n(char *dst, size_t n, char c) {
    memset(dst, c, n);
    dst[n] = '\0';
}

static void foundation_branch_cover(void **state) {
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
    search_like("abcd", buf, 2);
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
    log_redact("password= secret", buf, sizeof buf);
    log_redact("password= secret", buf, 10);
    log_redact("passwordX tail", buf, sizeof buf);
    assert_non_null(strstr(buf, "passwordX"));
    log_redact("5pin=99", buf, sizeof buf);
    log_redact("{pin=99", buf, sizeof buf);
    log_redact(" pin=99", buf, sizeof buf);
    assert_non_null(strstr(buf, "pin=***"));
    log_redact("puk=1", buf, sizeof buf);
    log_sms_line(NULL, 3, line, sizeof line);
    assert_string_equal(line, "SMS peer= len=3");
    log_sms_line("+1", 1, line, 0);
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

static int exec_sql(const char *path, const char *sql) {
    sqlite3 *raw = NULL;
    char *err = NULL;
    int rc;
    if (sqlite3_open(path, &raw) != SQLITE_OK) {
        sqlite3_close(raw);
        return -1;
    }
    rc = sqlite3_exec(raw, sql, NULL, NULL, &err);
    sqlite3_free(err);
    sqlite3_close(raw);
    return rc == SQLITE_OK ? 0 : -1;
}

static void foundation_store_edges(void **state) {
    char dir[] = "/tmp/sim7600-edge-XXXXXX";
    char path[512];
    char peer[32];
    char body[SIM_BODY_MAX + 2];
    char stamp[48];
    store *db;
    store_message messages[4];
    store_contact contacts[2];
    store_call calls[2];
    int64_t id = 0;
    int64_t call_id = 0;
    (void)state;
    assert_non_null(mkdtemp(dir));

    fill_n(path, 481, 'a');
    memcpy(path, "/tmp/", 5);
    assert_null(store_open(path));
    assert_null(store_open(dir));

    snprintf(path, sizeof path, "%s/mig.sqlite3", dir);
    assert_int_equal(exec_sql(path, "PRAGMA user_version=2; CREATE TABLE messages(id INTEGER);"), 0);
    db = store_open(path);
    assert_non_null(db);
    store_close(db);
    remove(path);
    snprintf(path, sizeof path, "%s/mig.sqlite3.bak", dir);
    remove(path);

    snprintf(path, sizeof path, "%s/old.sqlite3", dir);
    assert_int_equal(exec_sql(path, "CREATE TABLE messages(id INTEGER); PRAGMA user_version=0;"), 0);
    db = store_open(path);
    assert_non_null(db);
    store_close(db);
    remove(path);
    snprintf(path, sizeof path, "%s/old.sqlite3.bak", dir);
    remove(path);

    snprintf(path, sizeof path, "%s/ro.sqlite3", dir);
    assert_int_equal(exec_sql(path, "PRAGMA user_version=2;"), 0);
    assert_int_equal(chmod(dir, 0555), 0);
    assert_null(store_open(path));
    assert_int_equal(chmod(dir, 0755), 0);
    remove(path);

    snprintf(path, sizeof path, "%s/contacts.sqlite3", dir);
    assert_int_equal(exec_sql(path,
        "PRAGMA user_version=1;"
        "CREATE TABLE contacts(number TEXT PRIMARY KEY, name TEXT NOT NULL, updated TEXT NOT NULL, unread INTEGER NOT NULL DEFAULT 0);"), 0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_messages(db, NULL, messages, 2), -1);
    assert_int_equal(store_messages_tail(db, "+15551212", messages, 2), -1);
    store_close(db);
    remove(path);

    snprintf(path, sizeof path, "%s/garbage.sqlite3", dir);
    {
        FILE *gf = fopen(path, "wb");
        assert_non_null(gf);
        assert_int_equal(fwrite("not-a-sqlite-database", 1, 21, gf), 21);
        fclose(gf);
    }
    db = store_open(path);
    if (db != NULL) {
        store_close(db);
    }
    remove(path);
    snprintf(path, sizeof path, "%s/garbage.sqlite3.bak", dir);
    remove(path);

    snprintf(path, sizeof path, "%s/empty.sqlite3", dir);
    assert_int_equal(exec_sql(path, "PRAGMA user_version=1;"), 0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_messages(db, "+15551212", messages, 2), -1);
    assert_int_equal(store_messages_tail(db, NULL, messages, 2), -1);
    assert_int_equal(store_search(db, "%", messages, 2), -1);
    assert_int_equal(store_contacts(db, contacts, 2), -1);
    assert_int_equal(store_calls(db, calls, 2), -1);
    assert_int_equal(store_update_message(db, 1, "sent", ""), SIM_ERR);
    assert_int_equal(store_delete_messages(db, "+15551212"), SIM_ERR);
    assert_int_equal(store_save_contact(db, "+15551212", "Ada", "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_set_unread(db, "+15551212", 1), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "in", "missed", "2026-01-01T00:00:00Z", NULL), SIM_ERR);
    assert_int_equal(store_finish_call(db, 1, "done", "2026-01-01T00:00:01Z"), SIM_ERR);
    store_close(db);
    remove(path);

    snprintf(path, sizeof path, "%s/trig.sqlite3", dir);
    assert_int_equal(exec_sql(path,
        "PRAGMA user_version=1;"
        "CREATE TABLE contacts(number TEXT PRIMARY KEY, name TEXT NOT NULL, updated TEXT NOT NULL, unread INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE messages(id INTEGER PRIMARY KEY, peer TEXT NOT NULL, direction TEXT NOT NULL, body TEXT NOT NULL,"
        " created TEXT NOT NULL, status TEXT NOT NULL, segment_count INTEGER NOT NULL, delivery_refs TEXT NOT NULL);"
        "CREATE TRIGGER abort_msg BEFORE INSERT ON messages BEGIN SELECT RAISE(ABORT, 'no'); END;"), 0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", &id), SIM_ERR);
    store_close(db);
    remove(path);

    snprintf(path, sizeof path, "%s/ok.sqlite3", dir);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(NULL, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, NULL, "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", NULL, "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", NULL, "received", 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", NULL, 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 0, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", "received", 11, "", NULL), SIM_ERR);
    fill_n(peer, 24, '1');
    assert_int_equal(store_add_message(db, peer, "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    fill_n(body, SIM_BODY_MAX, 'b');
    assert_int_equal(store_add_message(db, "+15551212", "in", body, "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_ERR);
    fill_n(stamp, 40, 't');
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", stamp, "received", 1, "", NULL), SIM_ERR);
    fill_n(stamp, 16, 's');
    assert_int_equal(store_add_message(db, "+15551212", "in", "x", "2026-01-01T00:00:00Z", stamp, 1, "", NULL), SIM_ERR);
    assert_int_equal(store_add_message(db, "12", "in", "x", "2026-01-01T00:00:00Z", "received", 1, NULL, &id), SIM_OK);
    assert_int_equal(store_add_message(db, "+15551212", "out", "y", "2026-01-01T00:00:01Z", "sent", 1, "1", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 1), 1);
    assert_int_equal(store_messages(db, NULL, messages, 1), 1);
    assert_int_equal(store_messages(NULL, "+1", messages, 1), -1);
    assert_int_equal(store_messages(db, "+1", NULL, 1), -1);
    assert_int_equal(store_messages(db, "+1", messages, 0), -1);
    assert_int_equal(store_messages_tail(db, "+15551212", messages, 0), -1);
    assert_int_equal(store_search(NULL, "%", messages, 1), -1);
    assert_int_equal(store_search(db, NULL, messages, 1), -1);
    assert_int_equal(store_search(db, "%", NULL, 1), -1);
    assert_int_equal(store_search(db, "%", messages, 0), -1);
    assert_int_equal(store_update_message(db, 0, "sent", ""), SIM_ERR);
    assert_int_equal(store_update_message(db, id, "", ""), SIM_ERR);
    assert_int_equal(store_update_message(db, id, NULL, ""), SIM_ERR);
    assert_int_equal(store_update_message(db, id, "sent", NULL), SIM_ERR);
    assert_int_equal(store_delete_messages(db, NULL), SIM_ERR);
    assert_int_equal(store_delete_messages(db, ""), SIM_ERR);
    assert_int_equal(store_save_contact(db, NULL, "A", "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_save_contact(db, "+15551212", "", "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_save_contact(db, "+15551212", "Ada", ""), SIM_ERR);
    fill_n(body, SIM_NAME_MAX, 'n');
    assert_int_equal(store_save_contact(db, "+15551212", body, "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_set_unread(NULL, "+15551212", 1), SIM_ERR);
    assert_int_equal(store_set_unread(db, "", 1), SIM_ERR);
    assert_int_equal(store_set_unread(db, "+15551212", -1), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "", "missed", "2026-01-01T00:00:00Z", NULL), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "in", "", "2026-01-01T00:00:00Z", NULL), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "in", "missed", "", NULL), SIM_ERR);
    assert_int_equal(store_add_call(db, "+15550000", "in", "missed", "2026-01-01T00:00:02Z", &call_id), SIM_OK);
    assert_int_equal(store_add_call(db, "+15550001", "out", "dialing", "2026-01-01T00:00:03Z", NULL), SIM_OK);
    assert_int_equal(store_finish_call(db, 0, "done", "2026-01-01T00:00:04Z"), SIM_ERR);
    assert_int_equal(store_finish_call(db, call_id, "", "2026-01-01T00:00:04Z"), SIM_ERR);
    assert_int_equal(store_finish_call(db, call_id, "done", ""), SIM_ERR);
    assert_int_equal(store_calls(NULL, calls, 1), -1);
    assert_int_equal(store_calls(db, NULL, 1), -1);
    assert_int_equal(store_calls(db, calls, 0), -1);
    assert_int_equal(store_calls(db, calls, 1), 1);
    assert_int_equal(store_save_contact(db, "+15550002", "Bea", "2026-01-01T00:00:05Z"), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 1), 1);
    assert_int_equal(store_search(db, "%", messages, 1), 1);
    assert_int_equal(store_messages_tail(db, NULL, NULL, 1), -1);
    assert_int_equal(store_contacts(NULL, contacts, 1), -1);
    assert_int_equal(store_contacts(db, NULL, 1), -1);
    assert_int_equal(store_contacts(db, contacts, 0), -1);
    assert_int_equal(store_set_query_only(NULL, 1), SIM_ERR);
    assert_int_equal(store_probe_sql(NULL, "SELECT 1"), SIM_ERR);
    assert_int_equal(store_probe_sql(db, NULL), SIM_ERR);
    assert_int_equal(store_set_query_only(db, 1), SIM_OK);
    assert_int_equal(store_update_message(db, id, "sent", ""), SIM_ERR);
    assert_int_equal(store_delete_messages(db, "+15551212"), SIM_ERR);
    assert_int_equal(store_save_contact(db, "+15551212", "Ada", "2026-01-01T00:00:00Z"), SIM_ERR);
    assert_int_equal(store_set_unread(db, "+15551212", 1), SIM_ERR);
    assert_int_equal(store_add_call(db, "+1", "in", "missed", "2026-01-01T00:00:00Z", NULL), SIM_ERR);
    assert_int_equal(store_finish_call(db, call_id, "done", "2026-01-01T00:00:09Z"), SIM_ERR);
    assert_int_equal(store_set_query_only(db, 0), SIM_OK);
    store_close(db);
    remove(path);
    rmdir(dir);
}

static void test_same_number(void **state) {
    char dir[] = "/tmp/sim7600-same-XXXXXX";
    char path[512];
    store *db;
    store_message messages[4];
    store_contact contacts[4];
    (void)state;
    assert_int_equal(numbers_same(NULL, "4164537757"), 0);
    assert_int_equal(numbers_same("+14164537757", NULL), 0);
    assert_int_equal(numbers_same("12", "12"), 1);
    assert_int_equal(numbers_same("+14164537757", "4164537757"), 1);
    assert_int_equal(numbers_same("4164537757", "+14164537757"), 1);
    assert_int_equal(numbers_same("+15551212", "15551212"), 1);
    assert_int_equal(numbers_same("+447911123456", "7911123456"), 0);
    assert_int_equal(numbers_same("+17911123456", "7911123456"), 0);
    assert_non_null(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/one.sqlite3", dir);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "4164537757", "out", "on my way", "2026-04-01T00:00:00Z", "sent", 1, "", NULL),
                     SIM_OK);
    assert_int_equal(
        store_add_message(db, "+14164537757", "in", "here", "2026-04-01T00:00:01Z", "received", 1, "", NULL), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 2);
    assert_string_equal(messages[0].direction, "out");
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].direction, "in");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(store_messages(db, "+14164537757", messages, 4), 2);
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(store_messages_tail(db, "+14164537757", messages, 2), 2);
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(store_save_contact(db, "+14164537757", "Sam", "2026-04-01T00:00:02Z"), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_string_equal(contacts[0].name, "Sam");
    assert_int_equal(store_set_unread(db, "+14164537757", 4), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_int_equal(contacts[0].unread, 4);
    assert_int_equal(store_set_unread(db, "+14164537757", 0), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_int_equal(contacts[0].unread, 0);
    assert_string_equal(contacts[0].name, "Sam");
    assert_int_equal(store_delete_messages(db, "+14164537757"), SIM_OK);
    assert_int_equal(store_messages(db, "+14164537757", messages, 4), 0);
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 0);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    store_close(db);

    snprintf(path, sizeof path, "%s/both.sqlite3", dir);
    assert_int_equal(exec_sql(path,
                              "PRAGMA user_version=1;"
                              "CREATE TABLE contacts(number TEXT PRIMARY KEY, name TEXT NOT NULL, updated TEXT NOT NULL, "
                              "unread INTEGER NOT NULL DEFAULT 0);"
                              "CREATE TABLE messages(id INTEGER PRIMARY KEY, peer TEXT NOT NULL, direction TEXT NOT NULL, "
                              "body TEXT NOT NULL, created TEXT NOT NULL, status TEXT NOT NULL, segment_count INTEGER "
                              "NOT NULL, delivery_refs TEXT NOT NULL);"
                              "INSERT INTO contacts(number,name,updated,unread) VALUES"
                              "('4164537757','4164537757','2026-04-02T00:00:00Z',1),"
                              "('+14164537757','Sam','2026-04-02T00:00:05Z',4);"
                              "INSERT INTO messages(id,peer,direction,body,created,status,segment_count,delivery_refs) VALUES"
                              "(1,'4164537757','out','on my way','2026-04-02T00:00:00Z','sent',1,''),"
                              "(2,'+14164537757','in','here','2026-04-02T00:00:01Z','received',1,'');"),
                     0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_string_equal(contacts[0].name, "Sam");
    assert_int_equal(contacts[0].unread, 5);
    assert_string_equal(contacts[0].preview, "here");
    assert_string_equal(contacts[0].updated, "2026-04-02T00:00:05Z");
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 2);
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(store_messages(db, "+14164537757", messages, 4), 2);
    assert_string_equal(messages[0].body, "on my way");
    assert_string_equal(messages[1].body, "here");
    assert_int_equal(
        store_add_message(db, "+14164537757", "in", "again", "2026-04-02T00:00:06Z", "received", 1, "", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 3);
    assert_string_equal(messages[2].peer, "+14164537757");
    assert_string_equal(messages[2].body, "again");
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_int_equal(store_save_contact(db, "+14164537757", "Pat", "2026-04-02T00:00:07Z"), SIM_OK);
    assert_int_equal(store_set_unread(db, "+14164537757", 0), SIM_OK);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    assert_string_equal(contacts[0].name, "Pat");
    assert_int_equal(contacts[0].unread, 0);
    assert_string_equal(contacts[0].number, "4164537757");
    assert_int_equal(store_delete_messages(db, "+14164537757"), SIM_OK);
    assert_int_equal(store_messages(db, "+14164537757", messages, 4), 0);
    assert_int_equal(store_messages(db, "4164537757", messages, 4), 0);
    assert_int_equal(store_contacts(db, contacts, 4), 1);
    store_close(db);
    remove(path);
    snprintf(path, sizeof path, "%s/one.sqlite3", dir);
    remove(path);
    rmdir(dir);
    printf("same-number +14164537757 4164537757\n");
}

static void test_voicemail_wav(void **state) {
    char dir[] = "/tmp/sim7600-vmwav-XXXXXX";
    char dbpath[512];
    char wavpath[512];
    unsigned char frame[320];
    unsigned char hdr[44];
    unsigned rate;
    unsigned data_bytes;
    FILE *fp;
    wav_file *wav;
    store *db;
    store_message messages[2];
    (void)state;
    memset(frame, 0x11, sizeof frame);
    assert_non_null(mkdtemp(dir));
    snprintf(wavpath, sizeof wavpath, "%s/one.wav", dir);
    wav = wav_create(wavpath);
    assert_non_null(wav);
    assert_int_equal(wav_write(wav, frame, sizeof frame), SIM_OK);
    assert_int_equal(wav_finish(wav), SIM_OK);
    fp = fopen(wavpath, "rb");
    assert_non_null(fp);
    assert_int_equal(fread(hdr, 1, sizeof hdr, fp), sizeof hdr);
    fclose(fp);
    rate = (unsigned)hdr[24] | ((unsigned)hdr[25] << 8) | ((unsigned)hdr[26] << 16) | ((unsigned)hdr[27] << 24);
    data_bytes = (unsigned)hdr[40] | ((unsigned)hdr[41] << 8) | ((unsigned)hdr[42] << 16) | ((unsigned)hdr[43] << 24);
    assert_int_equal(rate, 8000);
    assert_int_equal(data_bytes, 320);
    snprintf(dbpath, sizeof dbpath, "%s/db.sqlite3", dir);
    db = store_open(dbpath);
    assert_non_null(db);
    assert_int_equal(store_add_voicemail(db, "+15551212", wavpath, "2026-01-01T00:00:00Z", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 2), 1);
    assert_string_equal(messages[0].body, "Voicemail");
    assert_string_equal(messages[0].audio, wavpath);
    store_close(db);
    printf("voicemail wav 8000\n");
    remove(wavpath);
    remove(dbpath);
    rmdir(dir);
}

static void test_chime_and_audio_default(void **state) {
    app_config cfg;
    fake_io io;
    platform p;
    int16_t samples[1600];
    size_t n;
    size_t i;
    int any = 0;
    (void)state;
    memset(&io, 0, sizeof io);
    p = make_platform(&io);
    config_init(&cfg);
    assert_int_equal(cfg.audio_pi, 0);
    assert_int_equal(cfg.audio_chosen, 0);
    sim_copy(io.file, sizeof io.file, "audio=hat\nplayback=\ncapture=\n");
    io.file_len = strlen(io.file);
    assert_int_equal(config_load(&cfg, &p, "old"), SIM_OK);
    assert_int_equal(cfg.audio_pi, 1);
    assert_int_equal(config_parse(&cfg, "audio=hat\nplayback=\ncapture=\n"), SIM_OK);
    assert_int_equal(cfg.audio_pi, 0);
    config_init(&cfg);
    sim_copy(io.file, sizeof io.file, "audio=hat\naudio_chosen=1\nplayback=\ncapture=\n");
    io.file_len = strlen(io.file);
    assert_int_equal(config_load(&cfg, &p, "kept"), SIM_OK);
    assert_int_equal(cfg.audio_pi, 0);
    assert_int_equal(cfg.audio_chosen, 1);
    assert_int_equal(config_parse(&cfg, "audio_chosen=2\n"), SIM_ERR);
    assert_int_equal(chime_hz(), 880);
    memset(samples, 0, sizeof samples);
    n = chime_pcm(samples, sizeof samples / sizeof samples[0]);
    assert_int_equal((int)n, 1280);
    for (i = 0; i < n; i++) {
        if (samples[i] != 0) {
            any = 1;
            break;
        }
    }
    assert_int_equal(any, 1);
    assert_int_equal(chime_pcm(NULL, 1600), 0);
    assert_string_equal(session_sms_cnmi(), "AT+CNMI=2,2,0,0,0");
    printf("chime 880\n");
}

static const uint8_t mms_ud[] = {
    0x06, 0x05, 0x04, 0x0B, 0x84, 0x23, 0xF0, 0x01, 0x06, 0x20, 'a',  'p',  'p',  'l',  'i',  'c',  'a',  't',  'i',  'o',
    'n',  '/',  'v',  'n',  'd',  '.',  'w',  'a',  'p',  '.',  'm',  'm',  's',  '-',  'm',  'e',  's',  's',  'a',  'g',
    'e',  0x00, 0x8C, 0x82, 0x98, '1',  0x00, 0x8D, 0x90, 0x89, 0x15, 0x80, '+',  '1',  '5',  '5',  '5',  '1',  '2',  '1',
    '2',  '/',  'T',  'Y',  'P',  'E',  '=',  'P',  'L',  'M',  'N',  0x00, 0x8A, 0x80, 0x8E, 0x01, 0x64, 0x83, 'h',  't',
    't',  'p',  ':',  '/',  '/',  'm',  'm',  's',  'c',  '.',  'e',  'x',  'a',  'm',  'p',  'l',  'e',  '/',  'a',  '.',
    'b',  'i',  'n',  0x00};

static const uint8_t mms_retrieve_body[] = {
    0x8C, 0x84, 0x98, '1',  0x00, 0x8D, 0x90, 0x96, 'h',  'e',  'l',  'l',  'o',  0x00, 0x84, 0xA3, 0x02, 0x01, 0x05, 0x83,
    'h',  'e',  'l',  'l',  'o',  0x01, 0x2B, 0x9D, 0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0x80, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x21, 0xF9, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x01, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3B};

static const uint8_t mms_html_body[] = {0x8C, 0x84, 0x8D, 0x90, 0x84, 0xA3, 0x01, 0x01, 0x04, 0x82, 'x', 'x', 'x', 'x'};

static int pragma_user_version(const char *path) {
    sqlite3 *raw = NULL;
    sqlite3_stmt *st = NULL;
    int version = -1;
    if (sqlite3_open(path, &raw) != SQLITE_OK) {
        sqlite3_close(raw);
        return -1;
    }
    if (sqlite3_prepare_v2(raw, "PRAGMA user_version", -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
        version = sqlite3_column_int(st, 0);
    }
    sqlite3_finalize(st);
    sqlite3_close(raw);
    return version;
}

static void test_mms_picture(void **state) {
    uint8_t pdu[160];
    size_t n = 0;
    char hex[400];
    char rawhex[900];
    char url[128];
    char from[64];
    char dir[] = "/tmp/sim7600-mms-found-XXXXXX";
    char path[512];
    char bak[520];
    pdu_message msg;
    mms_picture pic;
    store *db;
    store_message messages[2];
    store_contact contacts[2];
    const char *eight = "004008915155212100040000000000000008050003AB0201DEAD";
    (void)state;
    assert_int_equal(sizeof mms_ud, 104);
    assert_int_equal(sizeof mms_retrieve_body, 71);
    assert_int_equal(mms_notification(mms_ud, sizeof mms_ud, url, sizeof url, from, sizeof from), SIM_OK);
    assert_string_equal(url, "http://mmsc.example/a.bin");
    assert_string_equal(from, "+15551212");
    assert_int_equal(mms_is_notification(mms_ud, sizeof mms_ud, 2948), 1);
    pdu[n++] = 0x00;
    pdu[n++] = 0x44;
    pdu[n++] = 0x08;
    pdu[n++] = 0x91;
    pdu[n++] = 0x51;
    pdu[n++] = 0x55;
    pdu[n++] = 0x21;
    pdu[n++] = 0x21;
    pdu[n++] = 0x00;
    pdu[n++] = 0x04;
    memset(pdu + n, 0, 7);
    n += 7;
    pdu[n++] = (uint8_t)sizeof mms_ud;
    memcpy(pdu + n, mms_ud, sizeof mms_ud);
    n += sizeof mms_ud;
    assert_int_equal(hex_encode(pdu, n, hex, sizeof hex), SIM_OK);
    assert_int_equal(pdu_decode(hex, &msg), SIM_OK);
    assert_int_equal(msg.alphabet, 8);
    assert_int_equal(msg.dest_port, 2948);
    assert_int_equal(msg.orig_port, 9200);
    assert_string_equal(msg.number, "+15551212");
    assert_int_equal(msg.ud_raw_len, (int)(sizeof mms_ud - 7));
    assert_memory_equal(msg.ud_raw, mms_ud + 7, (size_t)msg.ud_raw_len);
    assert_int_equal(hex_encode(msg.ud_raw, (size_t)msg.ud_raw_len, rawhex, sizeof rawhex), SIM_OK);
    assert_string_equal(msg.text, rawhex);
    assert_int_equal(mms_notification(msg.ud_raw, (size_t)msg.ud_raw_len, url, sizeof url, from, sizeof from), SIM_OK);
    assert_string_equal(url, "http://mmsc.example/a.bin");
    assert_string_equal(from, "+15551212");
    assert_int_equal(pdu_decode(eight, &msg), SIM_OK);
    assert_string_equal(msg.text, "DEAD");
    assert_int_equal(msg.ud_raw_len, 2);
    assert_int_equal(msg.ud_raw[0], 0xDE);
    assert_int_equal(msg.ud_raw[1], 0xAD);
    assert_int_equal(msg.dest_port, 0);
    memset(&pic, 0, sizeof pic);
    assert_int_equal(mms_retrieve(mms_retrieve_body, sizeof mms_retrieve_body, &pic), SIM_OK);
    assert_string_equal(pic.text, "hello");
    assert_int_equal(pic.image_kind, MMS_IMG_GIF);
    assert_int_equal((int)pic.image_len, 43);
    assert_non_null(pic.image);
    assert_memory_equal(pic.image, "GIF89a", 6);
    memset(&pic, 0, sizeof pic);
    assert_int_equal(mms_retrieve(mms_html_body, sizeof mms_html_body, &pic), SIM_OK);
    assert_string_equal(pic.text, "text/html");
    assert_int_equal((int)pic.image_len, 0);
    assert_non_null(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/fresh.sqlite3", dir);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_mms(db, "+15551212", "hello", "/tmp/pic.gif", "2026-01-01T00:00:00Z", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 2), 1);
    assert_string_equal(messages[0].body, "hello");
    assert_string_equal(messages[0].image, "/tmp/pic.gif");
    assert_string_equal(messages[0].direction, "in");
    assert_string_equal(messages[0].status, "received");
    assert_int_equal(messages[0].segments, 1);
    assert_string_equal(messages[0].refs, "");
    assert_int_equal(store_contacts(db, contacts, 2), 1);
    assert_string_equal(contacts[0].preview, "hello");
    store_close(db);
    assert_int_equal(pragma_user_version(path), 3);
    remove(path);
    snprintf(path, sizeof path, "%s/audio.sqlite3", dir);
    assert_int_equal(exec_sql(path,
                              "PRAGMA user_version=2;"
                              "CREATE TABLE messages(id INTEGER PRIMARY KEY, peer TEXT NOT NULL, direction TEXT NOT NULL, "
                              "body TEXT NOT NULL, created TEXT NOT NULL, status TEXT NOT NULL, segment_count INTEGER "
                              "NOT NULL, delivery_refs TEXT NOT NULL, audio TEXT NOT NULL DEFAULT '');"
                              "INSERT INTO messages(peer,direction,body,created,status,segment_count,delivery_refs,audio) "
                              "VALUES('+15551212','in','old','2026-01-01T00:00:00Z','received',1,'','');"),
                     0);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_messages(db, "+15551212", messages, 2), 1);
    assert_string_equal(messages[0].body, "old");
    assert_string_equal(messages[0].image, "");
    assert_string_equal(messages[0].audio, "");
    store_close(db);
    assert_int_equal(pragma_user_version(path), 3);
    snprintf(bak, sizeof bak, "%s.bak", path);
    assert_int_equal(access(bak, F_OK), -1);
    remove(path);
    snprintf(path, sizeof path, "%s/idonly.sqlite3", dir);
    assert_int_equal(exec_sql(path, "PRAGMA user_version=2; CREATE TABLE messages(id INTEGER);"), 0);
    db = store_open(path);
    assert_non_null(db);
    store_close(db);
    snprintf(bak, sizeof bak, "%s.bak", path);
    assert_int_equal(access(bak, F_OK), 0);
    remove(path);
    remove(bak);
    rmdir(dir);
    printf("mms picture hello\n");
}

static int contains_bytes(const uint8_t *hay, size_t n, const void *needle, size_t m) {
    size_t i;
    if (m == 0 || m > n) {
        return 0;
    }
    for (i = 0; i + m <= n; i++) {
        if (memcmp(hay + i, needle, m) == 0) {
            return 1;
        }
    }
    return 0;
}

static void test_mms_send(void **state) {
    static const uint8_t gif[] = {'G', 'I', 'F', '8', '9', 'a'};
    static const uint8_t okconf[] = {0x8C, 0x81, 0x98, 0x31, 0x00, 0x8D, 0x90, 0x92, 0x80};
    uint8_t bad[9];
    uint8_t pdu[1024];
    size_t n = 0;
    app_config cfg;
    app_config again;
    char text[4096];
    store *db;
    store_message messages[4];
    char dir[] = "/tmp/sim7600-mms-send-XXXXXX";
    char path[512];
    int64_t id = 0;
    (void)state;
    assert_int_equal(mms_build_send("+15551212", "", NULL, 0, MMS_IMG_NONE, pdu, sizeof pdu, &n), SIM_ERR);
    assert_int_equal(mms_build_send("+15551212", "hello", gif, sizeof gif, MMS_IMG_GIF, pdu, sizeof pdu, &n), SIM_OK);
    assert_true(n >= 2);
    assert_int_equal(pdu[0], 0x8C);
    assert_int_equal(pdu[1], 0x80);
    assert_true(contains_bytes(pdu, n, "+15551212/TYPE=PLMN", strlen("+15551212/TYPE=PLMN")));
    assert_true(contains_bytes(pdu, n, "hello", 5));
    assert_true(contains_bytes(pdu, n, "GIF89a", 6));
    assert_int_equal(mms_send_status(okconf, sizeof okconf), SIM_OK);
    memcpy(bad, okconf, sizeof okconf);
    bad[8] = 0x81;
    assert_int_equal(mms_send_status(bad, sizeof bad), SIM_ERR);
    assert_int_equal(mms_send_status(NULL, 0), SIM_ERR);
    config_init(&cfg);
    assert_string_equal(cfg.mmsc, "");
    assert_string_equal(cfg.mms_proxy, "");
    assert_int_equal(config_parse(&cfg, "baud=115200\n"), SIM_OK);
    assert_string_equal(cfg.mmsc, "");
    assert_string_equal(cfg.mms_proxy, "");
    sim_copy(cfg.mmsc, sizeof cfg.mmsc, "http://mmsc.example");
    sim_copy(cfg.mms_proxy, sizeof cfg.mms_proxy, "10.0.0.1:8080");
    assert_int_equal(config_format(&cfg, text, sizeof text), SIM_OK);
    config_init(&again);
    assert_int_equal(config_parse(&again, text), SIM_OK);
    assert_string_equal(again.mmsc, "http://mmsc.example");
    assert_string_equal(again.mms_proxy, "10.0.0.1:8080");
    assert_non_null(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/out.sqlite3", dir);
    db = store_open(path);
    assert_non_null(db);
    assert_int_equal(store_add_outgoing_mms(db, "+15551212", "hello", "/tmp/pic.gif", "2026-01-01T00:00:00Z", &id),
                     SIM_OK);
    assert_true(id > 0);
    assert_int_equal(store_messages(db, "+15551212", messages, 4), 1);
    assert_string_equal(messages[0].body, "hello");
    assert_string_equal(messages[0].image, "/tmp/pic.gif");
    assert_string_equal(messages[0].direction, "out");
    assert_string_equal(messages[0].status, "sending");
    assert_int_equal(store_add_outgoing_mms(db, "+15551212", "", "/tmp/pic.gif", "2026-01-01T00:00:01Z", NULL), SIM_OK);
    assert_int_equal(store_messages(db, "+15551212", messages, 4), 2);
    assert_string_equal(messages[1].body, "Picture");
    assert_string_equal(messages[1].direction, "out");
    assert_string_equal(messages[1].status, "sending");
    store_close(db);
    remove(path);
    rmdir(dir);
    printf("mms send hello\n");
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_strings),
        cmocka_unit_test(test_text),
        cmocka_unit_test(test_config_and_log),
        cmocka_unit_test(test_pdu_and_sms),
        cmocka_unit_test(test_store),
        cmocka_unit_test(foundation_plan_gaps),
        cmocka_unit_test(foundation_branch_cover),
        cmocka_unit_test(foundation_store_edges),
        cmocka_unit_test(test_same_number),
        cmocka_unit_test(test_voicemail_wav),
        cmocka_unit_test(test_chime_and_audio_default),
        cmocka_unit_test(test_mms_picture),
        cmocka_unit_test(test_mms_send),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
