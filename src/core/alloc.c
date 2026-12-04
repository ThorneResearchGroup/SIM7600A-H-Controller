#include "sim7600/alloc.h"

#include <stdlib.h>

static int g_fail_after = -1;
static int g_allocs;

void sim_alloc_reset(void) {
    g_fail_after = -1;
    g_allocs = 0;
}

void sim_alloc_fail_from(int index) {
    g_fail_after = index;
    g_allocs = 0;
}

void *sim_alloc(size_t bytes) {
    void *ptr;
    if (bytes == 0) {
        return NULL;
    }
    if (g_fail_after >= 0 && g_allocs >= g_fail_after) {
        g_allocs++;
        return NULL;
    }
    g_allocs++;
    ptr = calloc(1, bytes);
    return ptr;
}

void sim_free(void *ptr) {
    free(ptr);
}
