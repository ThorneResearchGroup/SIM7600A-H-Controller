#include "sim7600/pdu.h"
#include "sim7600/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int client_audio(platform *io);

static int fail(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    return 1;
}

int main(void) {
    platform io;
    uint8_t sept[8];
    size_t n = 0;

    if (client_audio(NULL) == 0) {
        return fail("null platform");
    }
    if (client_audio(&io) != 0 || io.ctx == NULL || io.chime == NULL || io.pcm_open == NULL) {
        return fail("client audio");
    }
    if (io.chime(NULL, "default") != -1 || io.pcm_open(NULL, NULL, NULL, 8000) != -1 ||
        io.pcm_open(io.ctx, NULL, NULL, 16000) != -1) {
        io.pcm_close(io.ctx);
        free(io.ctx);
        return fail("audio guards");
    }
    if (gsm7_from_utf8("hello", sept, sizeof sept, &n) != SIM_OK || n != 5 || memcmp(sept, "hello", 5) != 0) {
        io.pcm_close(io.ctx);
        free(io.ctx);
        return fail("gsm7");
    }
    io.pcm_close(io.ctx);
    free(io.ctx);
    printf("client target links gtk\n");
    return 0;
}
