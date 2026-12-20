#include "sim7600/session.h"

#include <pthread.h>
#include <string.h>

#define OWN_N 4
#define FRAME_N 320

struct own {
    const session *key;
    int remote;
    void *conn;
    int vmute;
    int up_have;
    unsigned char up[FRAME_N];
};

static struct own g_own[OWN_N];
static void (*g_down)(session *s, const void *frame, size_t n);
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static struct own *find_own(const session *s) {
    int i;
    if (s == NULL) {
        return NULL;
    }
    for (i = 0; i < OWN_N; i++) {
        if (g_own[i].key == s) {
            return &g_own[i];
        }
    }
    return NULL;
}

static struct own *take_own(const session *s) {
    struct own *have;
    int i;
    if (s == NULL) {
        return NULL;
    }
    have = find_own(s);
    if (have != NULL) {
        return have;
    }
    for (i = 0; i < OWN_N; i++) {
        if (g_own[i].key == NULL) {
            g_own[i].key = s;
            return &g_own[i];
        }
    }
    return NULL;
}

void call_owner_claim(session *s, void *conn, int remote) {
    struct own *row;
    pthread_mutex_lock(&g_mu);
    row = take_own(s);
    if (row == NULL) {
        pthread_mutex_unlock(&g_mu);
        return;
    }
    row->remote = remote ? 1 : 0;
    row->conn = row->remote ? conn : NULL;
    row->vmute = 0;
    row->up_have = 0;
    pthread_mutex_unlock(&g_mu);
}

void call_owner_clear(session *s) {
    struct own *row;
    pthread_mutex_lock(&g_mu);
    row = find_own(s);
    if (row != NULL) {
        memset(row, 0, sizeof *row);
    }
    pthread_mutex_unlock(&g_mu);
}

int call_owner_is_remote(const session *s) {
    struct own *row;
    int remote;
    pthread_mutex_lock(&g_mu);
    row = find_own(s);
    remote = row != NULL && row->remote;
    pthread_mutex_unlock(&g_mu);
    return remote ? 1 : 0;
}

void *call_owner_conn(const session *s) {
    struct own *row;
    void *conn;
    pthread_mutex_lock(&g_mu);
    row = find_own(s);
    conn = row != NULL && row->remote ? row->conn : NULL;
    pthread_mutex_unlock(&g_mu);
    return conn;
}

int call_owner_allows(const session *s, void *conn, int from_remote, int any_remote, int kind, int call_state,
                      int answered) {
    int incoming;
    int owned;
    int mine;
    int allow;
    struct own *row;
    if (s == NULL) {
        return 0;
    }
    pthread_mutex_lock(&g_mu);
    incoming = call_state == 1 && !answered;
    row = find_own(s);
    owned = row != NULL && row->remote;
    mine = owned && row->conn == conn && conn != NULL;
    if (kind == REQ_ANSWER || kind == REQ_VOICEMAIL) {
        if (!from_remote && any_remote && incoming) {
            allow = 0;
        } else if (from_remote) {
            if (!incoming || owned) {
                allow = 0;
            } else {
                allow = 1;
            }
        } else {
            allow = 1;
        }
    } else if (kind == REQ_DECLINE || kind == REQ_HANGUP || kind == REQ_DTMF) {
        if (!from_remote && any_remote && incoming) {
            allow = 0;
        } else if (owned) {
            allow = mine ? 1 : 0;
        } else if (from_remote) {
            allow = 0;
        } else {
            allow = 1;
        }
    } else {
        allow = 1;
    }
    pthread_mutex_unlock(&g_mu);
    return allow;
}

int call_owner_begin_vmute(session *s) {
    struct own *row;
    int arm;
    pthread_mutex_lock(&g_mu);
    row = find_own(s);
    if (row == NULL || !row->remote || row->vmute) {
        arm = 0;
    } else {
        row->vmute = 1;
        arm = 1;
    }
    pthread_mutex_unlock(&g_mu);
    return arm;
}

int call_owner_end_vmute(session *s) {
    struct own *row;
    int stop;
    pthread_mutex_lock(&g_mu);
    row = find_own(s);
    if (row == NULL || !row->remote || !row->vmute) {
        stop = 0;
    } else {
        row->vmute = 0;
        stop = 1;
    }
    pthread_mutex_unlock(&g_mu);
    return stop;
}

void call_owner_set_down(void (*fn)(session *sess, const void *bytes, size_t len)) {
    pthread_mutex_lock(&g_mu);
    g_down = fn;
    pthread_mutex_unlock(&g_mu);
}

void call_owner_down(session *s, const void *frame, size_t n) {
    void (*fn)(session *, const void *, size_t);
    pthread_mutex_lock(&g_mu);
    fn = g_down;
    pthread_mutex_unlock(&g_mu);
    if (fn != NULL && s != NULL && frame != NULL && n == FRAME_N) {
        fn(s, frame, n);
    }
}

int call_owner_push_up(session *s, const void *frame, size_t n) {
    struct own *row;
    int ok;
    pthread_mutex_lock(&g_mu);
    row = find_own(s);
    if (row == NULL || !row->remote || frame == NULL || n != FRAME_N) {
        ok = 0;
    } else {
        memcpy(row->up, frame, FRAME_N);
        row->up_have = 1;
        ok = 1;
    }
    pthread_mutex_unlock(&g_mu);
    return ok;
}

int call_owner_take_up(session *s, void *dst, size_t n) {
    struct own *row;
    int ok;
    pthread_mutex_lock(&g_mu);
    row = find_own(s);
    if (row == NULL || !row->up_have || dst == NULL || n < FRAME_N) {
        ok = 0;
    } else {
        memcpy(dst, row->up, FRAME_N);
        row->up_have = 0;
        ok = 1;
    }
    pthread_mutex_unlock(&g_mu);
    return ok;
}
