#define _GNU_SOURCE

#include "posix_internal.h"

typedef struct {
    int dead;
    int ready;
    int server_done;
    int sources_done;
    int failed;
    char default_source[CAP_NAME_MAX];
    char **names;
    int count;
    int cap;
} cap_probe;

static void cap_probe_free(cap_probe *q) {
    int i;
    if (q == NULL) {
        return;
    }
    for (i = 0; i < q->count; i++) {
        free(q->names[i]);
    }
    free((void *)q->names);
    q->names = NULL;
    q->count = 0;
    q->cap = 0;
}

static int cap_probe_add(cap_probe *q, const char *name) {
    char *copy;
    char **grown;
    size_t n;
    int ncap;
    if (q == NULL || name == NULL) {
        return 0;
    }
    n = strlen(name);
    if (q->count == q->cap) {
        ncap = q->cap == 0 ? 8 : q->cap * 2;
        if (ncap < q->cap) {
            return -1;
        }
        grown = realloc((void *)q->names, (size_t)ncap * sizeof *grown);
        if (grown == NULL) {
            return -1;
        }
        q->names = grown;
        q->cap = ncap;
    }
    copy = malloc(n + 1);
    if (copy == NULL) {
        return -1;
    }
    sim_copy(copy, n + 1, name);
    q->names[q->count] = copy;
    q->count++;
    return 0;
}

static void cap_state_cb(pa_context *context, void *userdata) {
    cap_probe *q = userdata;
    pa_context_state_t state;
    if (q == NULL || q->dead || context == NULL) {
        return;
    }
    state = pa_context_get_state(context);
    if (state == PA_CONTEXT_READY) {
        q->ready = 1;
    } else if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED) {
        q->ready = -1;
    }
}

static void cap_server_cb(pa_context *context, const pa_server_info *info, void *userdata) {
    cap_probe *q = userdata;
    (void)context;
    if (q == NULL || q->dead) {
        return;
    }
    if (info != NULL && info->default_source_name != NULL &&
        strlen(info->default_source_name) + 1 <= sizeof q->default_source) {
        sim_copy(q->default_source, sizeof q->default_source, info->default_source_name);
    }
    q->server_done = 1;
}

static void cap_source_cb(pa_context *context, const pa_source_info *info, int eol, void *userdata) {
    cap_probe *q = userdata;
    (void)context;
    if (q == NULL || q->dead) {
        return;
    }
    if (eol || info == NULL) {
        q->sources_done = 1;
        return;
    }
    if (cap_probe_add(q, info->name) != 0) {
        q->failed = 1;
    }
}

int probe_capture_name(const char *configured, char *chosen, size_t chosen_n) {
    cap_probe q;
    pa_mainloop *ml = NULL;
    pa_context *context = NULL;
    pa_operation *op = NULL;
    int64_t deadline;
    int list_ok = 0;
    int picked;

    memset(&q, 0, sizeof q);
    ml = pa_mainloop_new();
    if (ml == NULL) {
        return -2;
    }
    context = pa_context_new(pa_mainloop_get_api(ml), "sim7600-messenger");
    if (context == NULL) {
        pa_mainloop_free(ml);
        return -2;
    }
    pa_context_set_state_callback(context, cap_state_cb, &q);
    if (pa_context_connect(context, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        pulse_drop(ml, context, NULL, &q.dead);
        return -2;
    }
    deadline = posix_mono(NULL);
    if (deadline > 0) {
        deadline += AUDIO_ENUM_MS;
        if (pulse_wait(ml, deadline, &q.ready) == 0 && q.ready == 1) {
            op = pa_context_get_server_info(context, cap_server_cb, &q);
            if (op != NULL) {
                if (pulse_wait(ml, deadline, &q.server_done) != 0) {
                    pa_operation_cancel(op);
                }
                pa_operation_unref(op);
                op = NULL;
            }
            op = pa_context_get_source_info_list(context, cap_source_cb, &q);
            if (op != NULL && pulse_wait(ml, deadline, &q.sources_done) == 0 && q.sources_done && !q.failed) {
                list_ok = 1;
            }
        }
    }
    pulse_drop(ml, context, op, &q.dead);
    if (!list_ok) {
        cap_probe_free(&q);
        return -2;
    }
    picked = audio_capture_source(configured, q.default_source, (const char *const *)q.names, q.count, chosen, chosen_n);
    cap_probe_free(&q);
    if (picked != 0 || chosen[0] == '\0') {
        return -1;
    }
    return 0;
}

int open_resolved_capture(snd_pcm_t **alsa, pa_simple **pa, const char *configured, const char *stream);

int open_resolved_capture(snd_pcm_t **alsa, pa_simple **pa, const char *configured, const char *stream) {
    char chosen[CAP_NAME_MAX];
    int probed = probe_capture_name(configured, chosen, sizeof chosen);
    if (probed == -2) {
        return open_alsa_stream(alsa, "default", SND_PCM_STREAM_CAPTURE, 1);
    }
    if (probed != 0) {
        return -1;
    }
    return open_pa_stream(pa, chosen, PA_STREAM_RECORD, stream, NULL);
}
