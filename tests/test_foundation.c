#define _XOPEN_SOURCE 700
#include <cmocka.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/config.h"
#include "sim7600/log.h"
#include "sim7600/pdu.h"
#include "sim7600/sms.h"
#include "sim7600/str.h"
#include "sim7600/text.h"
#include "sim7600/store.h"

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

static int unused_pcm(void *ctx, const char *device) {
    (void)ctx;
    (void)device;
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

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_strings),
        cmocka_unit_test(test_text),
        cmocka_unit_test(test_config_and_log),
        cmocka_unit_test(test_pdu_and_sms),
        cmocka_unit_test(test_store),
        cmocka_unit_test(foundation_plan_gaps),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
