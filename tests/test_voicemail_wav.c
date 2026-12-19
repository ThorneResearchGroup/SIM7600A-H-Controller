#define _XOPEN_SOURCE 700
#include <cmocka.h>
#include <sqlite3.h>
#include <stdint.h>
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

static size_t wav_writer_returns_one(const void *data, size_t n, void *ctx) {
    (void)data;
    (void)n;
    (void)ctx;
    return 1;
}

void test_voicemail_wav(void **state) {
    char dir[] = "/tmp/sim7600-vmwav-XXXXXX";
    char dbpath[512];
    char wavpath[512];
    char shortpath[512];
    unsigned char frame[320];
    unsigned char four[4];
    unsigned char eight[8];
    unsigned char hdr[44];
    unsigned char shdr[44];
    unsigned rate;
    unsigned data_bytes;
    unsigned short_bytes;
    FILE *fp;
    wav_file *wav;
    wav_file *short_wav;
    store *db;
    store_message messages[2];
    (void)state;
    memset(frame, 0x11, sizeof frame);
    assert_non_null(mkdtemp(dir));
    snprintf(wavpath, sizeof wavpath, "%s/one.wav", dir);
    wav = wav_create(wavpath, 8000);
    assert_non_null(wav);
    assert_int_equal(wav_write(wav, frame, sizeof frame), SIM_OK);
    assert_int_equal(wav_write(wav, frame, (size_t)UINT32_MAX), SIM_ERR);
    assert_int_equal(wav_finish(wav), SIM_OK);
    fp = fopen(wavpath, "rb");
    assert_non_null(fp);
    assert_int_equal(fread(hdr, 1, sizeof hdr, fp), sizeof hdr);
    fclose(fp);
    {
        struct stat st;
        assert_int_equal(stat(wavpath, &st), 0);
        assert_int_equal(st.st_mode & 0777, 0600);
    }
    rate = (unsigned)hdr[24] | ((unsigned)hdr[25] << 8) | ((unsigned)hdr[26] << 16) | ((unsigned)hdr[27] << 24);
    data_bytes = (unsigned)hdr[40] | ((unsigned)hdr[41] << 8) | ((unsigned)hdr[42] << 16) | ((unsigned)hdr[43] << 24);
    assert_int_equal(rate, 8000);
    assert_int_equal((unsigned)hdr[28] | ((unsigned)hdr[29] << 8) | ((unsigned)hdr[30] << 16) | ((unsigned)hdr[31] << 24),
                     16000);
    assert_int_equal(data_bytes, 320);
    memset(four, 0x22, sizeof four);
    memset(eight, 0x33, sizeof eight);
    snprintf(shortpath, sizeof shortpath, "%s/short.wav", dir);
    short_wav = wav_create(shortpath, 8000);
    assert_non_null(short_wav);
    assert_int_equal(wav_write(short_wav, four, sizeof four), SIM_OK);
    wav_set_writer(short_wav, wav_writer_returns_one, NULL);
    assert_int_equal(wav_write(short_wav, eight, sizeof eight), SIM_ERR);
    assert_int_equal(wav_finish(short_wav), SIM_OK);
    fp = fopen(shortpath, "rb");
    assert_non_null(fp);
    assert_int_equal(fread(shdr, 1, sizeof shdr, fp), sizeof shdr);
    fclose(fp);
    short_bytes = (unsigned)shdr[40] | ((unsigned)shdr[41] << 8) | ((unsigned)shdr[42] << 16) |
                  ((unsigned)shdr[43] << 24);
    assert_int_equal(short_bytes, 4);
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
    remove(shortpath);
    remove(dbpath);
    rmdir(dir);
}

