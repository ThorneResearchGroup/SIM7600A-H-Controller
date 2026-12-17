#define _GNU_SOURCE

#include "posix_internal.h"

enum { HEADSET_WAIT_MS = 3000 };

typedef struct {
    int dead;
    int ready;
    int info_done;
    int set_done;
    int failed;
    int success;
    char *active;
    char **names;
    int count;
    int cap;
} card_probe;

static void card_probe_clear(card_probe *q) {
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
    free(q->active);
    q->active = NULL;
    q->failed = 0;
}

static int card_probe_add(card_probe *q, const char *name) {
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

static void card_state_cb(pa_context *context, void *userdata) {
    card_probe *q = userdata;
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

static void card_info_cb(pa_context *context, const pa_card_info *info, int eol, void *userdata) {
    card_probe *q = userdata;
    const char *active = NULL;
    uint32_t i;
    (void)context;
    if (q == NULL || q->dead) {
        return;
    }
    if (info != NULL) {
        if (info->active_profile2 != NULL) {
            active = info->active_profile2->name;
        } else if (info->active_profile != NULL) {
            active = info->active_profile->name;
        }
        if (active != NULL) {
            size_t n = strlen(active);
            char *copy = malloc(n + 1);
            free(q->active);
            q->active = NULL;
            if (copy == NULL) {
                q->failed = 1;
            } else {
                sim_copy(copy, n + 1, active);
                q->active = copy;
            }
        }
        if (info->profiles2 != NULL) {
            for (i = 0; info->profiles2[i] != NULL; i++) {
                if (info->profiles2[i]->name != NULL && card_probe_add(q, info->profiles2[i]->name) != 0) {
                    q->failed = 1;
                }
            }
        } else if (info->profiles != NULL) {
            for (i = 0; i < info->n_profiles; i++) {
                if (info->profiles[i].name != NULL && card_probe_add(q, info->profiles[i].name) != 0) {
                    q->failed = 1;
                }
            }
        }
    }
    if (eol || info == NULL) {
        q->info_done = 1;
    }
}

static void card_success_cb(pa_context *context, int success, void *userdata) {
    card_probe *q = userdata;
    (void)context;
    if (q == NULL || q->dead) {
        return;
    }
    q->success = success ? 1 : -1;
    q->set_done = 1;
}

static int card_connect(pa_mainloop **ml_out, pa_context **ctx_out, card_probe *q, int64_t deadline) {
    pa_mainloop *ml;
    pa_context *context;
    ml = pa_mainloop_new();
    if (ml == NULL) {
        return -1;
    }
    context = pa_context_new(pa_mainloop_get_api(ml), "sim7600-messenger");
    if (context == NULL) {
        pa_mainloop_free(ml);
        return -1;
    }
    pa_context_set_state_callback(context, card_state_cb, q);
    if (pa_context_connect(context, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        pulse_drop(ml, context, NULL, &q->dead);
        return -1;
    }
    if (pulse_wait(ml, deadline, &q->ready) != 0 || q->ready != 1) {
        pulse_drop(ml, context, NULL, &q->dead);
        return -1;
    }
    *ml_out = ml;
    *ctx_out = context;
    return 0;
}

static int card_read(pa_mainloop *ml, pa_context *context, card_probe *q, const char *card, int64_t deadline) {
    pa_operation *op;
    int wait_rc;
    card_probe_clear(q);
    q->info_done = 0;
    op = pa_context_get_card_info_by_name(context, card, card_info_cb, q);
    if (op == NULL) {
        return -1;
    }
    wait_rc = pulse_wait(ml, deadline, &q->info_done);
    if (wait_rc != 0) {
        pa_operation_cancel(op);
    }
    pa_operation_unref(op);
    if (wait_rc != 0 || q->failed || !q->info_done) {
        return -1;
    }
    return 0;
}

static void release_op(pa_operation *op, int done) {
    if (op == NULL) {
        return;
    }
    if (!done) {
        pa_operation_cancel(op);
    }
    pa_operation_unref(op);
}

static void clear_headset_restore(posix_state *st) {
    st->hs_restore = 0;
    st->hs_card[0] = '\0';
    st->hs_prev[0] = '\0';
}

static int card_set_profile(pa_mainloop *ml, pa_context *context, card_probe *q, const char *card, const char *profile,
                            int64_t deadline) {
    pa_operation *op;
    int wait_rc;
    q->set_done = 0;
    q->success = 0;
    op = pa_context_set_card_profile_by_name(context, card, profile, card_success_cb, q);
    if (op == NULL) {
        return -1;
    }
    wait_rc = pulse_wait(ml, deadline, &q->set_done);
    release_op(op, wait_rc == 0 && q->set_done);
    if (wait_rc != 0 || q->success != 1) {
        return -1;
    }
    return 0;
}

static void restore_headset_profile(posix_state *st) {
    card_probe q;
    pa_mainloop *ml = NULL;
    pa_context *context = NULL;
    int64_t now;
    if (st == NULL || !st->hs_restore) {
        return;
    }
    if (st->hs_card[0] == '\0' || st->hs_prev[0] == '\0') {
        clear_headset_restore(st);
        return;
    }
    memset(&q, 0, sizeof q);
    now = posix_mono(NULL);
    if (now <= 0 || card_connect(&ml, &context, &q, now + HEADSET_WAIT_MS) != 0) {
        return;
    }
    if (card_set_profile(ml, context, &q, st->hs_card, st->hs_prev, now + HEADSET_WAIT_MS) == 0) {
        clear_headset_restore(st);
    }
    pulse_drop(ml, context, NULL, &q.dead);
    card_probe_clear(&q);
}

static void mark_headset_restore(posix_state *st, const char *card, const char *prev) {
    sim_copy(st->hs_card, sizeof st->hs_card, card);
    sim_copy(st->hs_prev, sizeof st->hs_prev, prev);
    st->hs_restore = 1;
}

static int headset_finish(pa_mainloop *ml, pa_context *context, card_probe *q, posix_state *st, int rc) {
    pulse_drop(ml, context, NULL, q != NULL ? &q->dead : NULL);
    card_probe_clear(q);
    if (rc < 0 && st != NULL && st->hs_restore) {
        restore_headset_profile(st);
    }
    return rc;
}

static int profile_is_active(const card_probe *q, const char *profile) {
    return q->active != NULL && sim_eq(q->active, profile);
}

/* BlueZ changes the card profile before the sink and source leave the music clock. */
static int finish_handsfree(pa_mainloop *ml, pa_context *context, card_probe *q, posix_state *st) {
    return headset_finish(ml, context, q, st, 1);
}

/* Card name follows audio_headset_route; the guess list is replaced by the card's profiles. */
int prepare_headset(posix_state *st, const char *capture, char *playback, size_t playback_n) {
    const char *guess_profiles[] = {"headset-head-unit"};
    char card[1024];
    char chosen[128];
    char guess_profile[128];
    char guess_play[1024];
    char prev_buf[1024];
    card_probe q;
    pa_mainloop *ml = NULL;
    pa_context *context = NULL;
    pa_operation *set_op = NULL;
    int64_t now;
    int64_t deadline;
    int have_prev = 0;
    int route;

    if (audio_headset_route(capture, guess_profiles, 1, card, sizeof card, guess_profile, sizeof guess_profile,
                            guess_play, sizeof guess_play) != 0) {
        return 0;
    }
    memset(&q, 0, sizeof q);
    now = posix_mono(NULL);
    if (now <= 0 || card_connect(&ml, &context, &q, now + AUDIO_ENUM_MS) != 0) {
        return 0;
    }
    now = posix_mono(NULL);
    if (now <= 0 || card_read(ml, context, &q, card, now + AUDIO_ENUM_MS) != 0) {
        return headset_finish(ml, context, &q, st, 0);
    }
    route = audio_headset_route(capture, (const char *const *)q.names, q.count, card, sizeof card, chosen,
                                sizeof chosen, playback, playback_n);
    if (route != 0) {
        return headset_finish(ml, context, &q, st, 0);
    }
    if (profile_is_active(&q, chosen)) {
        return finish_handsfree(ml, context, &q, st);
    }
    if (q.active != NULL && q.active[0] != '\0' && strlen(q.active) + 1 <= sizeof prev_buf &&
        strlen(card) + 1 <= sizeof st->hs_card) {
        sim_copy(prev_buf, sizeof prev_buf, q.active);
        have_prev = 1;
    }
    if (!have_prev) {
        return headset_finish(ml, context, &q, st, 0);
    }
    q.set_done = 0;
    q.success = 0;
    set_op = pa_context_set_card_profile_by_name(context, card, chosen, card_success_cb, &q);
    if (set_op == NULL) {
        return headset_finish(ml, context, &q, st, 0);
    }
    now = posix_mono(NULL);
    if (now <= 0) {
        release_op(set_op, 0);
        return headset_finish(ml, context, &q, st, 0);
    }
    deadline = now + HEADSET_WAIT_MS;
    while (posix_mono(NULL) < deadline) {
        int64_t slice = posix_mono(NULL);
        if (slice <= 0 || slice >= deadline) {
            break;
        }
        if (card_read(ml, context, &q, card, deadline) == 0 && profile_is_active(&q, chosen)) {
            mark_headset_restore(st, card, prev_buf);
            release_op(set_op, 1);
            return finish_handsfree(ml, context, &q, st);
        }
        if (q.success == 1 && !st->hs_restore) {
            mark_headset_restore(st, card, prev_buf);
        }
        if (q.set_done && q.success != 1) {
            release_op(set_op, 1);
            return headset_finish(ml, context, &q, st, 0);
        }
        usleep(20000);
    }
    if (q.success == 1 && !st->hs_restore) {
        mark_headset_restore(st, card, prev_buf);
    }
    release_op(set_op, q.set_done);
    return headset_finish(ml, context, &q, st, 0);
}

void restore_then_shutdown(posix_state *st) {
    restore_headset_profile(st);
    pcm_shutdown(st);
    if (st != NULL && st->hs_restore) {
        restore_headset_profile(st);
    }
}

int capture_is_direct(const char *device) {
    const char *name = audio_device_name(device);
    if (sim_eq(name, "default") || audio_source_is_monitor(name)) {
        return 0;
    }
    return 1;
}
