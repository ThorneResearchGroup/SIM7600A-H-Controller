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
    assert_string_equal(session_sms_cnmi(), "AT+CNMI=2,2,0,0,0");
    printf("chime 880\n");
}

