#define _GNU_SOURCE

#include "app_internal.h"

#include "sim7600/cli.h"

static void on_decline(GtkButton *button, gpointer user);
static void on_hangup(GtkButton *button, gpointer user);
static void on_answer_waiting(GtkButton *button, gpointer user);
static void on_decline_waiting(GtkButton *button, gpointer user);
static void on_mute(GtkButton *button, gpointer user);
static void on_hold(GtkButton *button, gpointer user);
static void on_speaker(GtkButton *button, gpointer user);
static void on_voicemail(GtkButton *button, gpointer user);
static void on_answer(GtkButton *button, gpointer user);
static void on_join(GtkButton *button, gpointer user);
static void on_swap(GtkButton *button, gpointer user);
static void on_deflect(GtkButton *button, gpointer user);
static void on_add_call(GtkButton *button, gpointer user);
static void on_take_call(GtkButton *button, gpointer user);
static void on_panel_route(GtkCheckButton *button, gpointer user);
static void on_pin_cancel(GtkButton *button, gpointer user);
static void on_pin_ok(GtkButton *button, gpointer user);

void *call_panel_widget(void *ui);

static void on_call_focus(GtkEventControllerFocus *controller, gpointer user) {
    (void)controller;
    mark_seen(user, "", 1);
}

static void on_call_leave(GtkEventControllerFocus *controller, gpointer user) {
    (void)controller;
    mark_seen(user, "", 0);
}

static int tone_from_key(guint keyval, char *out) {
    if (keyval >= GDK_KEY_0 && keyval <= GDK_KEY_9) {
        *out = (char)('0' + (int)(keyval - GDK_KEY_0));
        return 1;
    }
    if (keyval >= GDK_KEY_KP_0 && keyval <= GDK_KEY_KP_9) {
        *out = (char)('0' + (int)(keyval - GDK_KEY_KP_0));
        return 1;
    }
    if (keyval == GDK_KEY_asterisk || keyval == GDK_KEY_KP_Multiply) {
        *out = '*';
        return 1;
    }
    if (keyval == GDK_KEY_numbersign) {
        *out = '#';
        return 1;
    }
    return 0;
}

static void note_tone(Ui *ui, char key) {
    size_t n = strlen(ui->call_tones);
    if (n >= 32) {
        return;
    }
    ui->call_tones[n] = key;
    ui->call_tones[n + 1] = '\0';
    if (ui->call_tones_label != NULL) {
        gtk_label_set_text(GTK_LABEL(ui->call_tones_label), ui->call_tones);
    }
}

static void send_dtmf(Ui *ui, const char *tone) {
    sim_request req;
    if (ui == NULL || ui->shown_call_state != 2 || ui->shown_call_held || tone == NULL || tone[0] == '\0' ||
        tone[1] != '\0') {
        return;
    }
    req = req_kind(REQ_DTMF);
    sim_copy(req.text, sizeof req.text, tone);
    push_req(ui, &req);
    note_tone(ui, tone[0]);
}

static void on_dtmf_key(GtkButton *button, gpointer user) {
    const char *tone = g_object_get_data(G_OBJECT(button), "tone");
    send_dtmf(user, tone);
}

static gboolean on_call_key(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state,
                            gpointer user) {
    Ui *ui = user;
    char key = 0;
    char text[2];
    (void)controller;
    (void)keycode;
    (void)state;
    if (ui->shown_call_state != 2 || ui->shown_call_held || !tone_from_key(keyval, &key)) {
        return FALSE;
    }
    text[0] = key;
    text[1] = '\0';
    send_dtmf(ui, text);
    return TRUE;
}

void present_call(Ui *ui) {
    GtkWidget *panel;
    GtkEventController *focus;
    GtkEventController *keys;
    if (ui->call_window != NULL) {
        gtk_widget_set_visible(ui->call_window, TRUE);
        gtk_window_present(GTK_WINDOW(ui->call_window));
        return;
    }
    panel = call_panel_widget(ui);
    if (panel == NULL || gtk_widget_get_parent(panel) != NULL) {
        return;
    }
    ui->call_window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(ui->call_window), "Call");
    gtk_window_set_transient_for(GTK_WINDOW(ui->call_window), GTK_WINDOW(ui->main_window));
    gtk_window_set_default_size(GTK_WINDOW(ui->call_window), 320, 640);
    gtk_window_set_child(GTK_WINDOW(ui->call_window), panel);
    focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "enter", G_CALLBACK(on_call_focus), ui);
    g_signal_connect(focus, "leave", G_CALLBACK(on_call_leave), ui);
    gtk_widget_add_controller(ui->call_window, focus);
    keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(keys), GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_call_key), ui);
    gtk_widget_add_controller(ui->call_window, keys);
    g_signal_connect(ui->call_window, "close-request", G_CALLBACK(hide_on_close), NULL);
    gtk_window_present(GTK_WINDOW(ui->call_window));
}

static void on_answer(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_ANSWER);
}

static void on_voicemail(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_VOICEMAIL);
}

static void on_decline(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_DECLINE);
}

static void on_hangup(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_HANGUP);
}

static int call_flag(Ui *ui, int which) {
    int value = 0;
    g_mutex_lock(&ui->model_mu);
    if (which == 0) {
        value = ui->info.call_muted;
    } else if (which == 1) {
        value = ui->info.call_speaker_muted;
    } else {
        value = ui->info.call_held;
    }
    g_mutex_unlock(&ui->model_mu);
    return value;
}

static void on_mute(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_MUTE, call_flag(user, 0) ? 0 : 1);
}

static void on_speaker(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_SPEAKER_MUTE, call_flag(user, 1) ? 0 : 1);
}

static void on_hold(GtkButton *button, gpointer user) {
    Ui *ui = user;
    char waiting[SIM_NUM_MAX];
    int chld;
    (void)button;
    g_mutex_lock(&ui->model_mu);
    sim_copy(waiting, sizeof waiting, ui->info.call_waiting);
    g_mutex_unlock(&ui->model_mu);
    chld = call_hold_chld(waiting);
    if (chld < 0) {
        return;
    }
    send_n1(ui, REQ_HOLD, chld);
}

static void on_join(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_HOLD, 3);
}

static void on_answer_waiting(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_HOLD, 2);
}

static void on_decline_waiting(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_HOLD, 0);
}

static void on_swap(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_HOLD, 2);
}

/* AT+CHLD=4. Deflect is not AT+CTFR. */
static void on_deflect(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_HOLD, 4);
}

static void on_add_call(GtkButton *button, gpointer user) {
    Ui *ui = user;
    GtkWidget *entry = g_object_get_data(G_OBJECT(button), "entry");
    sim_request req;
    const char *number;
    if (entry == NULL) {
        return;
    }
    number = editable_text(entry);
    if (number[0] == '\0') {
        return;
    }
    req = req_kind(REQ_DIAL);
    sim_copy(req.text, sizeof req.text, number);
    push_req(ui, &req);
}

/* Take call during a recording is an ordinary answer. */
static void on_take_call(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_ANSWER);
}

static void on_panel_route(GtkCheckButton *button, gpointer user) {
    Ui *ui = user;
    int use_pi;
    sim_request req;
    char play[128];
    char cap[128];
    if (ui->audio_filling || !gtk_check_button_get_active(button)) {
        return;
    }
    use_pi = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "route-pi"));
    play[0] = '\0';
    cap[0] = '\0';
    if (ui->cfg != NULL) {
        g_mutex_lock(&ui->req_mu);
        ui->cfg->audio_pi = use_pi;
        ui->cfg->audio_chosen = 1;
        sim_copy(play, sizeof play, ui->cfg->playback);
        sim_copy(cap, sizeof cap, ui->cfg->capture);
        g_mutex_unlock(&ui->req_mu);
    }
    req = req_kind(REQ_AUDIO);
    req.n1 = use_pi;
    sim_copy(req.text, sizeof req.text, play[0] == '\0' ? "-" : play);
    sim_copy(req.extra, sizeof req.extra, cap[0] == '\0' ? "-" : cap);
    push_req(ui, &req);
}

static GtkWidget *build_call_panel(Ui *ui) {
    GtkWidget *box;
    GtkWidget *row;
    GtkWidget *take;
    GtkWidget *swap;
    GtkWidget *add;
    GtkWidget *deflect;
    GtkWidget *add_entry;
    GtkWidget *hat;
    GtkWidget *computer;
    static const char *pad[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"};
    int i;
    int use_pi = 0;
    if (ui->call_answer != NULL) {
        GtkWidget *existing = g_object_get_data(G_OBJECT(ui->call_answer), "call-panel");
        if (existing != NULL) {
            return existing;
        }
    }
    if (ui->cfg != NULL) {
        g_mutex_lock(&ui->req_mu);
        use_pi = ui->cfg->audio_pi ? 1 : 0;
        g_mutex_unlock(&ui->req_mu);
    }
    box = vbox_new();
    gtk_widget_set_name(box, "call-panel");
    ui->call_label = gtk_label_new("No call");
    gtk_label_set_wrap(GTK_LABEL(ui->call_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->call_label), 0);
    ui->call_pad = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(ui->call_pad), 6);
    gtk_grid_set_column_spacing(GTK_GRID(ui->call_pad), 6);
    gtk_grid_set_row_homogeneous(GTK_GRID(ui->call_pad), TRUE);
    gtk_grid_set_column_homogeneous(GTK_GRID(ui->call_pad), TRUE);
    for (i = 0; i < 12; i++) {
        ui->call_keys[i] = gtk_button_new_with_label(pad[i]);
        g_object_set_data(G_OBJECT(ui->call_keys[i]), "tone", (gpointer)pad[i]);
        g_signal_connect(ui->call_keys[i], "clicked", G_CALLBACK(on_dtmf_key), ui);
        gtk_grid_attach(GTK_GRID(ui->call_pad), ui->call_keys[i], i % 3, i / 3, 1, 1);
    }
    ui->call_tones_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(ui->call_tones_label), 0);
    gtk_label_set_wrap(GTK_LABEL(ui->call_tones_label), TRUE);
    ui->call_answer = gtk_button_new_with_label("Answer");
    ui->call_voicemail = gtk_button_new_with_label("Voicemail");
    ui->call_decline = gtk_button_new_with_label("Decline");
    ui->call_hangup = gtk_button_new_with_label("Hang up");
    ui->call_mute = gtk_button_new_with_label("Mute");
    ui->call_speaker = gtk_button_new_with_label("Speaker mute");
    ui->call_hold = gtk_button_new_with_label("Hold");
    ui->call_join = gtk_button_new_with_label("Join");
    ui->call_answer_waiting = gtk_button_new_with_label("Answer waiting");
    ui->call_decline_waiting = gtk_button_new_with_label("Decline waiting");
    swap = gtk_button_new_with_label("Swap");
    deflect = gtk_button_new_with_label("Deflect");
    add = gtk_button_new_with_label("Add a call");
    add_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(add_entry), "Number");
    g_object_set_data(G_OBJECT(add), "entry", add_entry);
    take = gtk_button_new_with_label("Take call");
    hat = gtk_check_button_new_with_label("Headset jack");
    computer = gtk_check_button_new_with_label("This computer");
    g_object_set_data(G_OBJECT(hat), "route-pi", GINT_TO_POINTER(0));
    g_object_set_data(G_OBJECT(computer), "route-pi", GINT_TO_POINTER(1));
    gtk_check_button_set_group(GTK_CHECK_BUTTON(computer), GTK_CHECK_BUTTON(hat));
    gtk_widget_set_visible(ui->call_voicemail, FALSE);
    gtk_widget_set_visible(ui->call_mute, FALSE);
    gtk_widget_set_visible(ui->call_speaker, FALSE);
    gtk_widget_set_visible(ui->call_hold, FALSE);
    gtk_widget_set_visible(ui->call_join, FALSE);
    gtk_widget_set_visible(ui->call_answer_waiting, FALSE);
    gtk_widget_set_visible(ui->call_decline_waiting, FALSE);
    g_signal_connect(ui->call_answer, "clicked", G_CALLBACK(on_answer), ui);
    g_signal_connect(ui->call_voicemail, "clicked", G_CALLBACK(on_voicemail), ui);
    g_signal_connect(ui->call_decline, "clicked", G_CALLBACK(on_decline), ui);
    g_signal_connect(ui->call_hangup, "clicked", G_CALLBACK(on_hangup), ui);
    g_signal_connect(ui->call_mute, "clicked", G_CALLBACK(on_mute), ui);
    g_signal_connect(ui->call_speaker, "clicked", G_CALLBACK(on_speaker), ui);
    g_signal_connect(ui->call_hold, "clicked", G_CALLBACK(on_hold), ui);
    g_signal_connect(ui->call_join, "clicked", G_CALLBACK(on_join), ui);
    g_signal_connect(ui->call_answer_waiting, "clicked", G_CALLBACK(on_answer_waiting), ui);
    g_signal_connect(ui->call_decline_waiting, "clicked", G_CALLBACK(on_decline_waiting), ui);
    g_signal_connect(swap, "clicked", G_CALLBACK(on_swap), ui);
    g_signal_connect(deflect, "clicked", G_CALLBACK(on_deflect), ui);
    g_signal_connect(add, "clicked", G_CALLBACK(on_add_call), ui);
    g_signal_connect(take, "clicked", G_CALLBACK(on_take_call), ui);
    g_signal_connect(hat, "toggled", G_CALLBACK(on_panel_route), ui);
    g_signal_connect(computer, "toggled", G_CALLBACK(on_panel_route), ui);
    ui->audio_filling = 1;
    gtk_check_button_set_active(GTK_CHECK_BUTTON(use_pi ? computer : hat), TRUE);
    ui->audio_filling = 0;
    gtk_box_append(GTK_BOX(box), ui->call_label);
    gtk_box_append(GTK_BOX(box), gtk_label_new("DTMF"));
    gtk_box_append(GTK_BOX(box), ui->call_pad);
    gtk_box_append(GTK_BOX(box), ui->call_tones_label);
    gtk_box_append(GTK_BOX(box), ui->call_mute);
    gtk_box_append(GTK_BOX(box), ui->call_speaker);
    gtk_box_append(GTK_BOX(box), ui->call_hold);
    gtk_box_append(GTK_BOX(box), ui->call_join);
    gtk_box_append(GTK_BOX(box), swap);
    gtk_box_append(GTK_BOX(box), deflect);
    gtk_box_append(GTK_BOX(box), ui->call_answer_waiting);
    gtk_box_append(GTK_BOX(box), ui->call_decline_waiting);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(row), add_entry);
    gtk_box_append(GTK_BOX(row), add);
    gtk_box_append(GTK_BOX(box), row);
    gtk_box_append(GTK_BOX(box), take);
    gtk_box_append(GTK_BOX(box), ui->call_answer);
    gtk_box_append(GTK_BOX(box), ui->call_voicemail);
    gtk_box_append(GTK_BOX(box), ui->call_decline);
    gtk_box_append(GTK_BOX(box), ui->call_hangup);
    gtk_box_append(GTK_BOX(box), gtk_label_new("Audio route"));
    gtk_box_append(GTK_BOX(box), hat);
    gtk_box_append(GTK_BOX(box), computer);
    g_object_set_data(G_OBJECT(ui->call_answer), "call-panel", box);
    g_object_set_data(G_OBJECT(box), "take", take);
    g_object_set_data(G_OBJECT(box), "swap", swap);
    g_object_set_data(G_OBJECT(box), "add", row);
    g_object_set_data(G_OBJECT(box), "deflect", deflect);
    return box;
}

/* Strong symbol. A weak stub from the one-window slice must not win. */
void *call_panel_widget(void *ui) {
    if (ui == NULL) {
        return NULL;
    }
    return build_call_panel(ui);
}

static GtkWidget *panel_named(Ui *ui, const char *key) {
    GtkWidget *panel;
    if (ui->call_answer == NULL) {
        return NULL;
    }
    panel = g_object_get_data(G_OBJECT(ui->call_answer), "call-panel");
    if (panel == NULL) {
        return NULL;
    }
    return g_object_get_data(G_OBJECT(panel), key);
}

static void sync_call_pad(Ui *ui, const session_info *info) {
    int state = info->call_state;
    int show = state == 2 || state == 3;
    int live = state == 2 && !info->call_held;
    int i;
    if (ui->call_pad != NULL) {
        gtk_widget_set_visible(ui->call_pad, show);
    }
    if (ui->call_tones_label != NULL) {
        gtk_widget_set_visible(ui->call_tones_label, show);
        gtk_label_set_text(GTK_LABEL(ui->call_tones_label), ui->call_tones);
    }
    for (i = 0; i < 12; i++) {
        if (ui->call_keys[i] != NULL) {
            gtk_widget_set_sensitive(ui->call_keys[i], live);
        }
    }
}

static int call_panel_embedded(GtkWidget *panel) {
    GtkWidget *parent = panel != NULL ? gtk_widget_get_parent(panel) : NULL;
    return parent != NULL && !GTK_IS_WINDOW(parent);
}

void sync_call(Ui *ui, const session_info *info) {
    char line[160];
    const char *peer = info->call_peer[0] != '\0' ? info->call_peer : "unknown";
    GtkWidget *panel = ui->call_answer != NULL ? g_object_get_data(G_OBJECT(ui->call_answer), "call-panel") : NULL;
    int embedded = call_panel_embedded(panel);
    if (!embedded && ui->call_window == NULL && info->call_state == 0) {
        return;
    }
    if (!embedded && info->call_state != 0 && ui->call_window == NULL) {
        present_call(ui);
    }
    if (!embedded && info->call_state != ui->shown_call_state && info->call_state != 0) {
        present_call(ui);
    }
    ui->shown_call_state = info->call_state;
    ui->shown_call_held = info->call_state == 2 && info->call_held;
    if (info->call_state == 0) {
        ui->call_timing = 0;
        ui->call_tones[0] = '\0';
        if (ui->call_tones_label != NULL) {
            gtk_label_set_text(GTK_LABEL(ui->call_tones_label), "");
        }
        if (embedded) {
            gtk_widget_set_visible(panel, FALSE);
        } else if (ui->call_window != NULL) {
            gtk_widget_set_visible(ui->call_window, FALSE);
        }
        return;
    }
    if (panel != NULL) {
        gtk_widget_set_visible(panel, TRUE);
    }
    if (info->call_state == 2 && !ui->call_timing) {
        ui->call_timing = 1;
        ui->call_mark = g_get_monotonic_time();
    }
    if (info->call_state != 2) {
        ui->call_timing = 0;
    }
    if (info->call_state == 1) {
        sim_fmt(line, sizeof line, "Incoming call from %s", peer);
    } else if (info->call_state == 2) {
        gint64 secs = (g_get_monotonic_time() - ui->call_mark) / G_USEC_PER_SEC;
        if (secs < 0) {
            secs = 0;
        }
        if (info->call_waiting[0] != '\0') {
            sim_fmt(line, sizeof line, "In call with %s\nWaiting %s\n%lld s", peer, info->call_waiting, (long long)secs);
        } else {
            sim_fmt(line, sizeof line, "In call with %s\n%lld s", peer, (long long)secs);
        }
    } else {
        sim_fmt(line, sizeof line, "Calling %s", peer);
    }
    gtk_label_set_text(GTK_LABEL(ui->call_label), line);
    gtk_widget_set_sensitive(ui->call_answer, info->call_state == 1);
    if (ui->call_voicemail != NULL) {
        gtk_widget_set_visible(ui->call_voicemail, info->call_state == 1);
    }
    gtk_widget_set_sensitive(ui->call_decline, info->call_state == 1);
    gtk_widget_set_sensitive(ui->call_hangup, info->call_state == 2 || info->call_state == 3);
    if (ui->call_mute != NULL) {
        gtk_button_set_label(GTK_BUTTON(ui->call_mute), info->call_muted ? "Unmute" : "Mute");
        gtk_widget_set_visible(ui->call_mute, info->call_state == 2);
    }
    if (ui->call_speaker != NULL) {
        gtk_button_set_label(GTK_BUTTON(ui->call_speaker), info->call_speaker_muted ? "Speaker on" : "Speaker mute");
        gtk_widget_set_visible(ui->call_speaker, info->call_state == 2);
    }
    if (ui->call_hold != NULL) {
        gtk_button_set_label(GTK_BUTTON(ui->call_hold), info->call_held ? "Resume" : "Hold");
        gtk_widget_set_visible(ui->call_hold, info->call_state == 2);
    }
    if (ui->call_join != NULL) {
        gtk_widget_set_visible(ui->call_join, info->call_state == 2 && info->call_held);
    }
    if (ui->call_answer_waiting != NULL) {
        gtk_widget_set_visible(ui->call_answer_waiting, info->call_state == 2 && info->call_waiting[0] != '\0');
    }
    if (ui->call_decline_waiting != NULL) {
        gtk_widget_set_visible(ui->call_decline_waiting, info->call_state == 2 && info->call_waiting[0] != '\0');
    }
    {
        GtkWidget *take = panel_named(ui, "take");
        GtkWidget *swap = panel_named(ui, "swap");
        GtkWidget *add = panel_named(ui, "add");
        GtkWidget *deflect = panel_named(ui, "deflect");
        int live = info->call_state == 2;
        if (take != NULL) {
            gtk_widget_set_visible(take, live);
        }
        if (swap != NULL) {
            gtk_widget_set_visible(swap, live);
        }
        if (deflect != NULL) {
            gtk_widget_set_visible(deflect, live);
        }
        if (add != NULL) {
            gtk_widget_set_visible(add, info->call_state == 2 || info->call_state == 3);
        }
    }
    sync_call_pad(ui, info);
}

void show_pin(Ui *ui, int attempts) {
    char line[64];
    GtkWidget *box;
    if (attempts >= 0) {
        sim_fmt(line, sizeof line, "Attempts left: %d", attempts);
    } else {
        sim_copy(line, sizeof line, "Attempts left: unknown");
    }
    if (ui->pin_window == NULL) {
        GtkWidget *ok = gtk_button_new_with_label("OK");
        GtkWidget *cancel = gtk_button_new_with_label("Cancel");
        ui->pin_window = gtk_window_new();
        gtk_window_set_title(GTK_WINDOW(ui->pin_window), "SIM PIN");
        gtk_window_set_modal(GTK_WINDOW(ui->pin_window), TRUE);
        gtk_window_set_transient_for(GTK_WINDOW(ui->pin_window), GTK_WINDOW(ui->main_window));
        box = vbox_new();
        ui->pin_attempts = gtk_label_new(line);
        ui->pin_entry = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(ui->pin_entry), FALSE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->pin_entry), "PIN");
        gtk_box_append(GTK_BOX(box), gtk_label_new("SIM PIN required"));
        gtk_box_append(GTK_BOX(box), ui->pin_attempts);
        gtk_box_append(GTK_BOX(box), ui->pin_entry);
        gtk_box_append(GTK_BOX(box), ok);
        gtk_box_append(GTK_BOX(box), cancel);
        gtk_window_set_child(GTK_WINDOW(ui->pin_window), box);
        g_signal_connect(ok, "clicked", G_CALLBACK(on_pin_ok), ui);
        g_signal_connect(cancel, "clicked", G_CALLBACK(on_pin_cancel), ui);
        g_signal_connect(ui->pin_window, "close-request", G_CALLBACK(hide_on_close), NULL);
    }
    gtk_label_set_text(GTK_LABEL(ui->pin_attempts), line);
    gtk_widget_set_visible(ui->pin_window, TRUE);
    gtk_window_present(GTK_WINDOW(ui->pin_window));
}

static void submit_pin(Ui *ui) {
    sim_request req = req_kind(REQ_PIN);
    sim_copy(req.text, sizeof req.text, editable_text(ui->pin_entry));
    gtk_editable_set_text(GTK_EDITABLE(ui->pin_entry), "");
    push_req(ui, &req);
    gtk_widget_set_visible(ui->pin_window, FALSE);
}

static void on_pin_ok(GtkButton *button, gpointer user) {
    (void)button;
    submit_pin(user);
}

static void on_pin_cancel(GtkButton *button, gpointer user) {
    Ui *ui = user;
    (void)button;
    gtk_editable_set_text(GTK_EDITABLE(ui->pin_entry), "");
    gtk_widget_set_visible(ui->pin_window, FALSE);
}

static void on_puk_ok(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_PUK);
    (void)button;
    sim_copy(req.text, sizeof req.text, editable_text(ui->puk_entry));
    sim_copy(req.extra, sizeof req.extra, editable_text(ui->puk_new_entry));
    gtk_editable_set_text(GTK_EDITABLE(ui->puk_entry), "");
    gtk_editable_set_text(GTK_EDITABLE(ui->puk_new_entry), "");
    push_req(ui, &req);
    gtk_widget_set_visible(ui->puk_window, FALSE);
}

static void on_puk_cancel(GtkButton *button, gpointer user) {
    Ui *ui = user;
    (void)button;
    gtk_editable_set_text(GTK_EDITABLE(ui->puk_entry), "");
    gtk_editable_set_text(GTK_EDITABLE(ui->puk_new_entry), "");
    gtk_widget_set_visible(ui->puk_window, FALSE);
}

void show_puk(Ui *ui, int attempts) {
    char line[64];
    GtkWidget *box;
    ui->puk_left_ui = attempts;
    if (attempts >= 0) {
        sim_fmt(line, sizeof line, "Attempts left: %d", attempts);
    } else {
        sim_copy(line, sizeof line, "Attempts left: unknown");
    }
    if (ui->puk_window == NULL) {
        GtkWidget *ok = gtk_button_new_with_label("OK");
        GtkWidget *cancel = gtk_button_new_with_label("Cancel");
        ui->puk_window = gtk_window_new();
        gtk_window_set_title(GTK_WINDOW(ui->puk_window), "SIM PUK");
        gtk_window_set_modal(GTK_WINDOW(ui->puk_window), TRUE);
        gtk_window_set_transient_for(GTK_WINDOW(ui->puk_window), GTK_WINDOW(ui->main_window));
        box = vbox_new();
        ui->puk_attempts = gtk_label_new(line);
        ui->puk_entry = gtk_entry_new();
        ui->puk_new_entry = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(ui->puk_entry), FALSE);
        gtk_entry_set_visibility(GTK_ENTRY(ui->puk_new_entry), FALSE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->puk_entry), "PUK");
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->puk_new_entry), "New PIN");
        gtk_box_append(GTK_BOX(box), gtk_label_new("Another wrong PUK blocks the SIM."));
        gtk_box_append(GTK_BOX(box), ui->puk_attempts);
        gtk_box_append(GTK_BOX(box), ui->puk_entry);
        gtk_box_append(GTK_BOX(box), ui->puk_new_entry);
        gtk_box_append(GTK_BOX(box), ok);
        gtk_box_append(GTK_BOX(box), cancel);
        gtk_window_set_child(GTK_WINDOW(ui->puk_window), box);
        g_signal_connect(ok, "clicked", G_CALLBACK(on_puk_ok), ui);
        g_signal_connect(cancel, "clicked", G_CALLBACK(on_puk_cancel), ui);
        g_signal_connect(ui->puk_window, "close-request", G_CALLBACK(hide_on_close), NULL);
    }
    gtk_label_set_text(GTK_LABEL(ui->puk_attempts), line);
    gtk_widget_set_visible(ui->puk_window, TRUE);
    gtk_window_present(GTK_WINDOW(ui->puk_window));
}

static void close_owner_pcm(Ui *ui, int *open) {
    if (*open && ui->io->pcm_close != NULL) {
        ui->io->pcm_close(ui->io->ctx);
    }
    *open = 0;
}

static void exchange_owner_pcm(Ui *ui, int *open) {
    unsigned char frame[320];
    const char *play = "";
    const char *cap = "";
    if (ui->cfg != NULL) {
        play = ui->cfg->playback;
        cap = ui->cfg->capture;
    }
    if (!*open && ui->io->pcm_open != NULL && ui->io->pcm_open(ui->io->ctx, play, cap, 8000) == 0) {
        *open = 1;
    }
    while (messenger_pcm_take(ui->client, frame, sizeof frame) == 1) {
        if (ui->io->pcm_write != NULL) {
            (void)ui->io->pcm_write(ui->io->ctx, frame, sizeof frame);
        }
    }
    if (*open && ui->io->pcm_read != NULL) {
        unsigned char mic[320];
        int got = ui->io->pcm_read(ui->io->ctx, mic, sizeof mic);
        if (got == (int)sizeof mic) {
            (void)messenger_pcm_send(ui->client, mic, sizeof mic);
        }
    }
}

/* One saved route after the client is up. A full queue retries on the next pump. */
static int queue_saved_route(Ui *ui) {
    sim_request req;
    char play[128];
    char cap[128];
    int use_pi = 0;
    play[0] = '\0';
    cap[0] = '\0';
    if (ui->cfg != NULL) {
        g_mutex_lock(&ui->req_mu);
        use_pi = ui->cfg->audio_pi ? 1 : 0;
        sim_copy(play, sizeof play, ui->cfg->playback);
        sim_copy(cap, sizeof cap, ui->cfg->capture);
        g_mutex_unlock(&ui->req_mu);
    }
    req = req_kind(REQ_AUDIO);
    req.n1 = use_pi;
    sim_copy(req.text, sizeof req.text, play[0] == '\0' ? "-" : play);
    sim_copy(req.extra, sizeof req.extra, cap[0] == '\0' ? "-" : cap);
    return push_req(ui, &req);
}

void pump_remote_audio(Ui *ui) {
    static int open;
    static int route_sent;
    int remote;
    int computer = 0;
    if (ui == NULL || ui->client == NULL) {
        return;
    }
    remote = messenger_client_is_remote(ui->client);
    if (!route_sent && !remote && messenger_client_up(ui->client) && queue_saved_route(ui)) {
        route_sent = 1;
    }
    if (ui->io == NULL) {
        return;
    }
    if (!remote) {
        if (ui->cfg != NULL) {
            g_mutex_lock(&ui->req_mu);
            computer = ui->cfg->audio_pi ? 1 : 0;
            g_mutex_unlock(&ui->req_mu);
        }
        if (!computer || !messenger_client_owns_call(ui->client)) {
            close_owner_pcm(ui, &open);
            return;
        }
        exchange_owner_pcm(ui, &open);
        return;
    }
    if (!messenger_client_owns_call(ui->client)) {
        close_owner_pcm(ui, &open);
        return;
    }
    exchange_owner_pcm(ui, &open);
}
