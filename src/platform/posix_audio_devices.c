#define _GNU_SOURCE

#include "posix_internal.h"

typedef struct {
    int dead;
    int ready;
    int done;
    char (*ids)[128];
    char (*labels)[128];
    int max;
    int count;
} audio_enum;

static void audio_enum_add(audio_enum *list, const char *name, const char *description) {
    if (list->count >= list->max || name == NULL || description == NULL) {
        return;
    }
    if (strlen(name) >= 128 || strlen(description) >= 128) {
        return;
    }
    sim_copy(list->ids[list->count], 128, name);
    sim_copy(list->labels[list->count], 128, description);
    list->count++;
}

static void sink_info_cb(pa_context *context, const pa_sink_info *info, int eol, void *userdata) {
    audio_enum *list = userdata;
    (void)context;
    if (list == NULL || list->dead) {
        return;
    }
    if (eol || info == NULL) {
        list->done = 1;
        return;
    }
    audio_enum_add(list, info->name, info->description);
}

static void source_info_cb(pa_context *context, const pa_source_info *info, int eol, void *userdata) {
    audio_enum *list = userdata;
    (void)context;
    if (list == NULL || list->dead) {
        return;
    }
    if (eol || info == NULL) {
        list->done = 1;
        return;
    }
    if (audio_source_is_monitor(info->name)) {
        return;
    }
    audio_enum_add(list, info->name, info->description);
}

static void context_state_cb(pa_context *context, void *userdata) {
    audio_enum *list = userdata;
    pa_context_state_t state;
    if (list == NULL || list->dead || context == NULL) {
        return;
    }
    state = pa_context_get_state(context);
    if (state == PA_CONTEXT_READY) {
        list->ready = 1;
    } else if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED) {
        list->ready = -1;
    }
}

int pulse_wait(pa_mainloop *ml, int64_t deadline, const int *flag) {
    while (*flag == 0) {
        int64_t now = posix_mono(NULL);
        int remain_ms;
        if (now <= 0 || now >= deadline) {
            return -1;
        }
        remain_ms = (int)(deadline - now);
        if (remain_ms > AUDIO_ENUM_MS) {
            remain_ms = AUDIO_ENUM_MS;
        }
        if (pa_mainloop_prepare(ml, remain_ms * 1000) < 0) {
            return -1;
        }
        if (pa_mainloop_poll(ml) < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (pa_mainloop_dispatch(ml) < 0) {
            return -1;
        }
    }
    return 0;
}

void pulse_drop(pa_mainloop *ml, pa_context *context, pa_operation *op, int *dead) {
    if (dead != NULL) {
        *dead = 1;
    }
    if (op != NULL) {
        pa_operation_cancel(op);
        pa_operation_unref(op);
    }
    if (context != NULL) {
        pa_context_set_state_callback(context, NULL, NULL);
        pa_context_disconnect(context);
        pa_context_unref(context);
    }
    if (ml != NULL) {
        pa_mainloop_free(ml);
    }
}

static void pulse_enum_close(pa_mainloop *ml, pa_context *context, pa_operation *op, audio_enum *list) {
    pulse_drop(ml, context, op, list != NULL ? &list->dead : NULL);
}

int posix_audio_devices(void *ctx, int capture, char ids[][128], char labels[][128], int max, int *count) {
    pa_mainloop *ml;
    pa_context *context;
    pa_operation *op = NULL;
    audio_enum list;
    int64_t deadline;
    (void)ctx;
    if (count == NULL) {
        return -1;
    }
    *count = 0;
    if (ids == NULL || labels == NULL || max < 1) {
        return 0;
    }
    ids[0][0] = '\0';
    sim_copy(labels[0], 128, "System default");
    *count = 1;
    if (max == 1) {
        return 0;
    }
    memset(&list, 0, sizeof list);
    list.ids = ids;
    list.labels = labels;
    list.max = max;
    list.count = 1;
    ml = pa_mainloop_new();
    if (ml == NULL) {
        return 0;
    }
    context = pa_context_new(pa_mainloop_get_api(ml), "sim7600-messenger");
    if (context == NULL) {
        pa_mainloop_free(ml);
        return 0;
    }
    pa_context_set_state_callback(context, context_state_cb, &list);
    if (pa_context_connect(context, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        pulse_enum_close(ml, context, NULL, &list);
        return 0;
    }
    deadline = posix_mono(NULL);
    if (deadline <= 0) {
        pulse_enum_close(ml, context, NULL, &list);
        return 0;
    }
    deadline += AUDIO_ENUM_MS;
    if (pulse_wait(ml, deadline, &list.ready) != 0 || list.ready != 1) {
        pulse_enum_close(ml, context, NULL, &list);
        return 0;
    }
    list.done = 0;
    if (capture) {
        op = pa_context_get_source_info_list(context, source_info_cb, &list);
    } else {
        op = pa_context_get_sink_info_list(context, sink_info_cb, &list);
    }
    if (op != NULL && pulse_wait(ml, deadline, &list.done) != 0) {
        list.done = 1;
    }
    *count = list.count;
    pulse_enum_close(ml, context, op, &list);
    return 0;
}

static int helper_args(int argc, char **argv, const char **play, const char **cap) {
    int i;
    int saw_play = 0;
    int saw_cap = 0;
    *play = "default";
    *cap = "default";
    if (argc <= 1) {
        return 0;
    }
    if (argv == NULL) {
        return -1;
    }
    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (arg == NULL) {
            return -1;
        }
        if (sim_eq(arg, "--audio-helper")) {
            continue;
        }
        if (sim_eq(arg, "--playback")) {
            if (i + 1 >= argc || argv[i + 1] == NULL || argv[i + 1][0] == '\0') {
                return -1;
            }
            *play = argv[++i];
            saw_play = 1;
            continue;
        }
        if (sim_eq(arg, "--capture")) {
            if (i + 1 >= argc || argv[i + 1] == NULL || argv[i + 1][0] == '\0') {
                return -1;
            }
            *cap = argv[++i];
            saw_cap = 1;
            continue;
        }
        if (arg[0] == '-') {
            return -1;
        }
        if (!saw_play) {
            *play = arg;
            saw_play = 1;
            continue;
        }
        if (!saw_cap) {
            *cap = arg;
            saw_cap = 1;
            continue;
        }
        return -1;
    }
    return 0;
}

__attribute__((weak)) int audio_helper_fail_state;

int audio_helper_main(int argc, char **argv) {
    const char *play;
    const char *cap;
    posix_state *st;
    char buf[64];
    if (helper_args(argc, argv, &play, &cap) != 0) {
        return 2;
    }
    st = posix_state_new();
    if (st == NULL || audio_helper_fail_state) {
        posix_state_free(st);
        audio_helper_fail_state = 0;
        return 1;
    }
    /* Seat playback and capture only. The AT port stays with the daemon. */
    (void)posix_pcm_open(st, play, cap, 8000);
    while (read(STDIN_FILENO, buf, sizeof buf) > 0) {
    }
    posix_pcm_close(st);
    posix_state_free(st);
    return 0;
}
