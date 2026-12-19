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

void alerts_play(int kind);
int notify_action_request(const char *action, int is_call, int call_alive, sim_request *out);
int alert_write_default(const void *samples, size_t bytes);

static void read_all(const char *path, unsigned char *buf, size_t cap, size_t *out) {
    FILE *fp = fopen(path, "rb");
    size_t n;
    assert_non_null(fp);
    n = fread(buf, 1, cap, fp);
    fclose(fp);
    *out = n;
}

void test_chime_and_audio_default(void **state) {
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
    assert_string_equal(session_sms_cnmi(), "AT+CNMI=2,1,0,1,0");
    {
        sim_request req;
        sim_request saved;
        unsigned char ring[4096];
        unsigned char msg[4096];
        unsigned char node_bytes[4096];
        char dir[] = "/tmp/sim7600-alert-XXXXXX";
        char sink[512];
        char node[512];
        char cfg_path[512];
        char huge[700];
        char line[640];
        FILE *fp;
        size_t ring_n = 0;
        size_t msg_n = 0;
        size_t node_n = 0;
        int16_t one = 1;
        assert_non_null(mkdtemp(dir));
        snprintf(sink, sizeof sink, "%s/sink.pcm", dir);
        snprintf(node, sizeof node, "%s/node.pcm", dir);
        snprintf(cfg_path, sizeof cfg_path, "%s/config", dir);
        unsetenv("SIM7600_ALERT_SINK");
        unsetenv("SIM7600_PCM_NODE");
        unsetenv("SIM7600_CONFIG");
        alerts_play(0);
        alerts_play(3);
        alerts_play(1);
        assert_int_equal(setenv("SIM7600_ALERT_SINK", "", 1), 0);
        alerts_play(2);
        assert_int_equal(alert_write_default(NULL, 4), -1);
        assert_int_equal(alert_write_default(&one, 0), -1);
        assert_int_equal(setenv("SIM7600_ALERT_SINK", "/dev/full", 1), 0);
        alerts_play(1);
        assert_int_equal(setenv("SIM7600_ALERT_SINK", dir, 1), 0);
        alerts_play(2);
        assert_int_equal(setenv("SIM7600_ALERT_SINK", sink, 1), 0);
        alerts_play(1);
        read_all(sink, ring, sizeof ring, &ring_n);
        alerts_play(2);
        read_all(sink, msg, sizeof msg, &msg_n);
        assert_int_equal((int)ring_n, 2560);
        assert_int_equal((int)msg_n, 320);
        assert_memory_not_equal(ring, msg, msg_n);
        assert_false(contains_bytes(ring, ring_n, "Alice", 5));
        assert_false(contains_bytes(msg, msg_n, "+15551212", 9));
        assert_false(contains_bytes(ring, ring_n, "AT+CRXVOL", 10));
        assert_false(contains_bytes(ring, ring_n, "AT+CPCMFRM", 11));
        fp = fopen(node, "wb");
        assert_non_null(fp);
        assert_int_equal(fclose(fp), 0);
        assert_int_equal(setenv("SIM7600_PCM_NODE", node, 1), 0);
        alerts_play(2);
        read_all(node, node_bytes, sizeof node_bytes, &node_n);
        assert_int_equal((int)node_n, 320);
        assert_memory_equal(node_bytes, msg, 320);
        assert_false(contains_bytes(node_bytes, node_n, "AT+CPCMBANDWIDTH", 17));
        assert_false(contains_bytes(node_bytes, node_n, "AT+CRESET", 9));
        assert_int_equal(setenv("SIM7600_PCM_NODE", "/no/such/sim7600-pcm-node", 1), 0);
        alerts_play(1);
        memset(huge, 'p', sizeof huge - 1);
        huge[sizeof huge - 1] = '\0';
        assert_int_equal(setenv("SIM7600_PCM_NODE", huge, 1), 0);
        alerts_play(1);
        unsetenv("SIM7600_PCM_NODE");
        assert_int_equal(setenv("SIM7600_CONFIG", "", 1), 0);
        alerts_play(2);
        assert_int_equal(setenv("SIM7600_CONFIG", "/no/such/sim7600-config", 1), 0);
        alerts_play(2);
        fp = fopen(cfg_path, "wb");
        assert_non_null(fp);
        assert_int_equal(fclose(fp), 0);
        assert_int_equal(setenv("SIM7600_CONFIG", cfg_path, 1), 0);
        alerts_play(2);
        fp = fopen(cfg_path, "wb");
        assert_non_null(fp);
        assert_true(fputs("pcm_port=\n", fp) >= 0);
        assert_int_equal(fclose(fp), 0);
        alerts_play(2);
        fp = fopen(cfg_path, "wb");
        assert_non_null(fp);
        assert_true(fputs("pcm_port=\r\n", fp) >= 0);
        assert_int_equal(fclose(fp), 0);
        alerts_play(2);
        fp = fopen(cfg_path, "wb");
        assert_non_null(fp);
        assert_true(fputs("volume=4\n", fp) >= 0);
        assert_int_equal(fclose(fp), 0);
        alerts_play(1);
        fp = fopen(cfg_path, "wb");
        assert_non_null(fp);
        assert_true(fputs("volume=4", fp) >= 0);
        assert_int_equal(fclose(fp), 0);
        alerts_play(1);
        memset(line, 'n', sizeof line - 1);
        line[sizeof line - 1] = '\0';
        memcpy(line, "pcm_port=", 9);
        fp = fopen(cfg_path, "wb");
        assert_non_null(fp);
        assert_true(fputs(line, fp) >= 0);
        assert_int_equal(fclose(fp), 0);
        alerts_play(1);
        fp = fopen(cfg_path, "wb");
        assert_non_null(fp);
        fprintf(fp, "volume=4\npcm_port=%s\r\n", node);
        assert_int_equal(fclose(fp), 0);
        alerts_play(1);
        read_all(node, node_bytes, sizeof node_bytes, &node_n);
        assert_true(node_n >= 2560);
        fp = fopen(cfg_path, "wb");
        assert_non_null(fp);
        memset(line, 'x', sizeof line);
        assert_int_equal(fwrite(line, 1, sizeof line, fp), sizeof line);
        assert_int_equal(fwrite(line, 1, sizeof line, fp), sizeof line);
        assert_int_equal(fclose(fp), 0);
        alerts_play(2);
        unsetenv("SIM7600_ALERT_SINK");
        unsetenv("SIM7600_PCM_NODE");
        unsetenv("SIM7600_CONFIG");
        unlink(sink);
        unlink(node);
        unlink(cfg_path);
        rmdir(dir);
        memset(&req, 0x5a, sizeof req);
        saved = req;
        assert_int_equal(notify_action_request(NULL, 1, 1, &req), 0);
        assert_int_equal(notify_action_request("answer", 1, 1, NULL), 0);
        assert_memory_equal(&req, &saved, sizeof req);
        assert_int_equal(notify_action_request("answer", 1, 0, &req), 0);
        assert_memory_equal(&req, &saved, sizeof req);
        assert_int_equal(notify_action_request("decline", 0, 1, &req), 0);
        assert_memory_equal(&req, &saved, sizeof req);
        assert_int_equal(notify_action_request("Open", 1, 1, &req), 0);
        assert_memory_equal(&req, &saved, sizeof req);
        assert_int_equal(notify_action_request("answer", 1, 1, &req), 1);
        assert_int_equal(req.kind, REQ_ANSWER);
        memset(&req, 0x5a, sizeof req);
        assert_int_equal(notify_action_request("decline", 1, 1, &req), 1);
        assert_int_equal(req.kind, REQ_DECLINE);
        memset(&req, 0, sizeof req);
        assert_int_equal(notify_action_request("reply", 0, 0, &req), 1);
        assert_int_equal(req.kind, REQ_SEND_SMS);
    }
    printf("chime 880\n");
}

