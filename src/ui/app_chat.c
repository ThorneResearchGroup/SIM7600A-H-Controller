#define _GNU_SOURCE

#include "app_internal.h"

#include "main_gate/main_gate.h"

#include <unistd.h>

void single_window_attach(void *ui);
int connect_choice_account_ready(void);
int connect_choice_showing(void);
int window_is_single(const Ui *ui);
void window_show_page(Ui *ui, const char *name);
void window_see_missed_peer(Ui *ui, const char *peer);
void window_see_missed_id(int64_t id);
void window_refresh_thread(Ui *ui);

static void on_chat_focus(GtkEventControllerFocus *controller, gpointer user) {
    ChatUi *chat = user;
    (void)controller;
    mark_seen(chat->ui, chat->peer, 0);
}

static void on_chat_leave(GtkEventControllerFocus *controller, gpointer user) {
    ChatUi *chat = user;
    (void)controller;
    mark_seen(chat->ui, "", 0);
}

static void update_counter(ChatUi *chat) {
    char *text = buffer_text(chat->composer);
    sms_plan plan;
    char line[96];
    if (sms_compose(text != NULL ? text : "", &plan) != SIM_OK) {
        sim_copy(line, sizeof line, "Cannot encode this message");
    } else if (plan.too_long) {
        sim_fmt(line, sizeof line, "Too long for %d parts", SIM_PARTS_MAX);
    } else if (plan.alphabet == 16) {
        sim_fmt(line, sizeof line, "UCS-2   units %d   parts %d", plan.units, plan.parts);
    } else {
        sim_fmt(line, sizeof line, "GSM   units %d   parts %d", plan.units, plan.parts);
    }
    gtk_label_set_text(GTK_LABEL(chat->counter), line);
    g_free(text);
}

static void on_compose_changed(GtkTextBuffer *buf, gpointer user) {
    (void)buf;
    update_counter(user);
}

static void send_chat(ChatUi *chat) {
    char *text;
    sim_request req;
    if (chat->composer == NULL) {
        return;
    }
    if (chat->peer[0] == '\0') {
        show_notice(chat->ui, "That number is not valid");
        return;
    }
    text = buffer_text(chat->composer);
    if (text == NULL || text[0] == '\0') {
        g_free(text);
        return;
    }
    if (strlen(text) >= SIM_BODY_MAX) {
        show_notice(chat->ui, "That message cannot be sent");
        g_free(text);
        return;
    }
    req = req_kind(REQ_SEND_SMS);
    sim_copy(req.text, sizeof req.text, text);
    sim_copy(req.extra, sizeof req.extra, chat->peer);
    if (push_req(chat->ui, &req) != 1) {
        show_notice(chat->ui, "Could not send that message");
        g_free(text);
        return;
    }
    gtk_text_buffer_set_text(chat->composer, "", -1);
    g_free(text);
}

static gboolean on_composer_key(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state,
                                gpointer user) {
    (void)controller;
    (void)keycode;
    if (keyval != GDK_KEY_Return && keyval != GDK_KEY_KP_Enter) {
        return FALSE;
    }
    if ((state & GDK_SHIFT_MASK) != 0) {
        return FALSE;
    }
    send_chat(user);
    return TRUE;
}

int mms_proxy_ok(const char *proxy) {
    cmd_list list;
    if (proxy == NULL || proxy[0] == '\0') {
        return 1;
    }
    return http_form_body("POST", "http://mmsc.example", "application/vnd.wap.mms-message", "x", 1, proxy, &list) ==
           SIM_OK;
}

static void on_picture_chosen(GtkWidget *widget, int response, gpointer user) {
    ChatUi *chat = user;
    if (response == GTK_RESPONSE_ACCEPT && chat->composer != NULL) {
        GFile *file = NULL;
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(widget));
        G_GNUC_END_IGNORE_DEPRECATIONS
        if (file != NULL) {
            char *path = g_file_get_path(file);
            char *caption = buffer_text(chat->composer);
            if (path != NULL && strlen(path) < SIM_PATH_MAX && caption != NULL && strlen(caption) < SIM_BODY_MAX) {
                sim_request req = req_kind(REQ_SEND_MMS);
                sim_copy(req.extra, sizeof req.extra, chat->peer);
                sim_copy(req.path, sizeof req.path, path);
                sim_copy(req.text, sizeof req.text, caption);
                push_req(chat->ui, &req);
                gtk_text_buffer_set_text(chat->composer, "", -1);
            } else if (path == NULL || strlen(path) >= SIM_PATH_MAX) {
                show_notice(chat->ui, "Could not read the picture");
            } else {
                show_notice(chat->ui, "That message cannot be sent");
            }
            g_free(caption);
            g_free(path);
            g_object_unref(file);
        }
    }
    gtk_window_destroy(GTK_WINDOW(widget));
}

static void on_chat_picture(GtkButton *button, gpointer user) {
    ChatUi *chat = user;
    GtkWidget *dialog;
    GtkFileFilter *filter;
    (void)button;
    if (chat->window == NULL) {
        return;
    }
    filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Pictures");
    gtk_file_filter_add_mime_type(filter, "image/png");
    gtk_file_filter_add_mime_type(filter, "image/jpeg");
    gtk_file_filter_add_mime_type(filter, "image/gif");
    gtk_file_filter_add_pattern(filter, "*.png");
    gtk_file_filter_add_pattern(filter, "*.jpg");
    gtk_file_filter_add_pattern(filter, "*.jpeg");
    gtk_file_filter_add_pattern(filter, "*.gif");
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    dialog = gtk_file_chooser_dialog_new("Picture", GTK_WINDOW(chat->window), GTK_FILE_CHOOSER_ACTION_OPEN, "_Cancel",
                                         GTK_RESPONSE_CANCEL, "_Open", GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_signal_connect(dialog, "response", G_CALLBACK(on_picture_chosen), chat);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void on_chat_send(GtkButton *button, gpointer user) {
    (void)button;
    send_chat(user);
}

static void on_chat_call(GtkButton *button, gpointer user) {
    ChatUi *chat = user;
    sim_request req = req_kind(REQ_DIAL);
    (void)button;
    sim_copy(req.text, sizeof req.text, chat->peer);
    push_req(chat->ui, &req);
    present_call(chat->ui);
}

static void on_chat_delete(GtkButton *button, gpointer user) {
    ChatUi *chat = user;
    sim_request req = req_kind(REQ_DELETE_MESSAGES);
    (void)button;
    sim_copy(req.text, sizeof req.text, chat->peer);
    confirm_req(chat->ui, GTK_WINDOW(chat->window),
                "Delete messages with this contact? The contact and call history stay.", &req);
}

static void on_chat_save_name(GtkButton *button, gpointer user) {
    ChatUi *chat = user;
    GtkWidget *entry = g_object_get_data(G_OBJECT(button), "name");
    sim_request req = req_kind(REQ_SAVE_CONTACT);
    sim_copy(req.text, sizeof req.text, chat->peer);
    sim_copy(req.name, sizeof req.name, editable_text(entry));
    push_req(chat->ui, &req);
}

static void on_chat_destroy(GtkWidget *widget, gpointer user) {
    ChatUi *chat = user;
    (void)widget;
    chat->window = NULL;
    chat->log = NULL;
    chat->composer = NULL;
    chat->counter = NULL;
}

static gboolean on_chat_close(GtkWindow *win, gpointer user) {
    ChatUi *chat = user;
    int width = gtk_widget_get_width(GTK_WIDGET(win));
    int height = gtk_widget_get_height(GTK_WIDGET(win));
    g_mutex_lock(&chat->ui->req_mu);
    chat->ui->opens[chat->slot].open = 0;
    if (width > 0 && height > 0) {
        chat->ui->cfg->chat_w = width;
        chat->ui->cfg->chat_h = height;
        chat->ui->cfg_dirty = 1;
    }
    g_mutex_unlock(&chat->ui->req_mu);
    return FALSE;
}

static void ensure_chat_window(Ui *ui, int slot, const char *number) {
    ChatUi *chat = &ui->chat_ui[slot];
    GtkWidget *box;
    GtkWidget *composer;
    GtkWidget *buttons;
    GtkWidget *name;
    GtkEventController *keys;
    GtkEventController *focus;
    int width = ui->cfg->chat_w > 0 ? ui->cfg->chat_w : 420;
    int height = ui->cfg->chat_h > 0 ? ui->cfg->chat_h : 480;
    if (chat->window != NULL) {
        if (messenger_may_present_main(connect_choice_account_ready(), connect_choice_showing())) {
            gtk_window_present(GTK_WINDOW(chat->window));
        }
        return;
    }
    chat->ui = ui;
    chat->slot = slot;
    chat->shown_sig[0] = '\0';
    sim_copy(chat->peer, sizeof chat->peer, number);
    chat->window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(chat->window), number);
    gtk_window_set_default_size(GTK_WINDOW(chat->window), width, height);
    gtk_window_set_transient_for(GTK_WINDOW(chat->window), GTK_WINDOW(ui->main_window));
    box = vbox_new();
    chat->log = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_hexpand(chat->log, TRUE);
    gtk_widget_set_valign(chat->log, GTK_ALIGN_START);
    chat->counter = gtk_label_new("GSM   units 0   parts 0");
    gtk_label_set_xalign(GTK_LABEL(chat->counter), 0);
    composer = gtk_text_view_new();
    chat->composer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(composer));
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(composer), GTK_WRAP_WORD_CHAR);
    gtk_widget_set_size_request(composer, -1, 72);
    name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(name), "Contact name");
    buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    {
        GtkWidget *save = gtk_button_new_with_label("Save name");
        GtkWidget *call = gtk_button_new_with_label("Call");
        GtkWidget *del = gtk_button_new_with_label("Delete messages");
        GtkWidget *picture = gtk_button_new_with_label("Picture");
        GtkWidget *send = gtk_button_new_with_label("Send");
        g_object_set_data(G_OBJECT(save), "name", name);
        g_signal_connect(save, "clicked", G_CALLBACK(on_chat_save_name), chat);
        g_signal_connect(call, "clicked", G_CALLBACK(on_chat_call), chat);
        g_signal_connect(del, "clicked", G_CALLBACK(on_chat_delete), chat);
        g_signal_connect(picture, "clicked", G_CALLBACK(on_chat_picture), chat);
        g_signal_connect(send, "clicked", G_CALLBACK(on_chat_send), chat);
        gtk_box_append(GTK_BOX(buttons), name);
        gtk_box_append(GTK_BOX(buttons), save);
        gtk_box_append(GTK_BOX(buttons), call);
        gtk_box_append(GTK_BOX(buttons), del);
        gtk_box_append(GTK_BOX(buttons), picture);
        gtk_box_append(GTK_BOX(buttons), send);
    }
    gtk_box_append(GTK_BOX(box), scrolled(chat->log));
    gtk_box_append(GTK_BOX(box), chat->counter);
    gtk_box_append(GTK_BOX(box), composer);
    gtk_box_append(GTK_BOX(box), buttons);
    gtk_window_set_child(GTK_WINDOW(chat->window), box);
    keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_composer_key), chat);
    gtk_widget_add_controller(composer, keys);
    focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "enter", G_CALLBACK(on_chat_focus), chat);
    g_signal_connect(focus, "leave", G_CALLBACK(on_chat_leave), chat);
    gtk_widget_add_controller(chat->window, focus);
    g_signal_connect(chat->composer, "changed", G_CALLBACK(on_compose_changed), chat);
    g_signal_connect(chat->window, "close-request", G_CALLBACK(on_chat_close), chat);
    g_signal_connect(chat->window, "destroy", G_CALLBACK(on_chat_destroy), chat);
    if (messenger_may_present_main(connect_choice_account_ready(), connect_choice_showing())) {
        gtk_window_present(GTK_WINDOW(chat->window));
    }
    mark_seen(ui, number, 0);
}

static void bind_embedded_chat(Ui *ui, const char *number) {
    ChatUi *chat = &ui->chat_ui[0];
    GtkWidget *view = g_object_get_data(G_OBJECT(ui->main_window), "thread-composer");
    int i;
    chat->ui = ui;
    chat->slot = 0;
    sim_copy(chat->peer, sizeof chat->peer, number);
    chat->log = g_object_get_data(G_OBJECT(ui->main_window), "thread-log");
    chat->counter = g_object_get_data(G_OBJECT(ui->main_window), "thread-counter");
    if (GTK_IS_TEXT_VIEW(view)) {
        chat->composer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    }
    chat->window = ui->main_window;
    chat->shown_sig[0] = '\0';
    g_mutex_lock(&ui->req_mu);
    for (i = 0; i < UI_CHATS; i++) {
        ui->opens[i].open = 0;
        ui->opens[i].peer[0] = '\0';
    }
    sim_copy(ui->opens[0].peer, sizeof ui->opens[0].peer, number);
    ui->opens[0].open = 1;
    g_mutex_unlock(&ui->req_mu);
    window_show_page(ui, "thread");
    if (messenger_may_present_main(connect_choice_account_ready(), connect_choice_showing())) {
        gtk_window_present(GTK_WINDOW(ui->main_window));
    }
    mark_seen(ui, number, 0);
    window_see_missed_peer(ui, number);
    window_refresh_thread(ui);
}

void open_chat(Ui *ui, const char *number) {
    char norm[SIM_NUM_MAX];
    char kept[SIM_NUM_MAX];
    int slot = -1;
    int reused = 0;
    int i;
    if (!normalize_number(number, norm, sizeof norm)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    single_window_attach(ui);
    if (window_is_single(ui)) {
        bind_embedded_chat(ui, norm);
        return;
    }
    kept[0] = '\0';
    g_mutex_lock(&ui->req_mu);
    for (i = 0; i < UI_CHATS; i++) {
        if (ui->opens[i].open && numbers_same(ui->opens[i].peer, norm)) {
            slot = i;
            reused = 1;
            sim_copy(kept, sizeof kept, ui->opens[i].peer);
            break;
        }
        if (slot < 0 && !ui->opens[i].open && ui->chat_ui[i].window == NULL) {
            slot = i;
        }
    }
    if (slot >= 0 && !reused) {
        sim_copy(ui->opens[slot].peer, sizeof ui->opens[slot].peer, norm);
        ui->opens[slot].open = 1;
        sim_copy(kept, sizeof kept, norm);
    }
    g_mutex_unlock(&ui->req_mu);
    if (slot < 0) {
        show_notice(ui, "Close a chat to open another.");
        return;
    }
    ensure_chat_window(ui, slot, kept);
}

void on_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user) {
    const char *number = g_object_get_data(G_OBJECT(row), "number");
    (void)box;
    if (number != NULL) {
        open_chat(user, number);
    }
}

static void scroll_log_bottom(GtkWidget *widget) {
    GtkWidget *walk = widget;
    GtkAdjustment *adj;
    while (walk != NULL && !GTK_IS_SCROLLED_WINDOW(walk)) {
        walk = gtk_widget_get_parent(walk);
    }
    if (walk == NULL) {
        return;
    }
    adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(walk));
    gtk_adjustment_set_value(adj, gtk_adjustment_get_upper(adj));
}

static gboolean scroll_log_idle(gpointer data) {
    GtkWidget *view = data;
    scroll_log_bottom(view);
    g_object_unref(view);
    return G_SOURCE_REMOVE;
}

static GtkWidget *log_label(const char *text) {
    GtkWidget *lab = gtk_label_new(text != NULL ? text : "");
    gtk_label_set_xalign(GTK_LABEL(lab), 0);
    gtk_label_set_wrap(GTK_LABEL(lab), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(lab), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(GTK_LABEL(lab), TRUE);
    gtk_widget_set_hexpand(lab, TRUE);
    gtk_widget_set_halign(lab, GTK_ALIGN_START);
    return lab;
}

static void on_play_voicemail(GtkButton *button, gpointer user) {
    Ui *ui = user;
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    const char *peer = g_object_get_data(G_OBJECT(button), "peer");
    if (peer != NULL) {
        mark_seen(ui, peer, 0);
    }
    if (ui == NULL || ui->io == NULL || ui->io->play_wav == NULL) {
        return;
    }
    {
        int64_t *blob = g_object_get_data(G_OBJECT(button), "blob");
        if (blob != NULL && ui->client != NULL && messenger_client_is_remote(ui->client)) {
            unsigned char *data = NULL;
            size_t n = 0;
            char err[80];
            char *tmp = NULL;
            GError *file_err = NULL;
            if (messenger_read_blob(ui->client, *blob, &data, &n, err, sizeof err) == SIM_OK && data != NULL &&
                g_file_open_tmp("sim7600-vmXXXXXX.wav", &tmp, &file_err) >= 0 &&
                g_file_set_contents(tmp, (const char *)data, (gssize)n, &file_err)) {
                if (ui->io->play_wav(ui->io->ctx, tmp, ui->cfg->playback) != 0) {
                    show_notice(ui, "Could not play voicemail");
                }
                unlink(tmp);
            }
            g_clear_error(&file_err);
            g_free(tmp);
            g_free(data);
            return;
        }
    }
    if (path == NULL || path[0] == '\0') {
        return;
    }
    if (ui->io->play_wav(ui->io->ctx, path, ui->cfg->playback) != 0) {
        show_notice(ui, "Could not play voicemail");
    }
}

static void on_row_peer(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user) {
    const char *peer;
    (void)n_press;
    (void)x;
    (void)y;
    peer = g_object_get_data(G_OBJECT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture))), "peer");
    if (user != NULL && peer != NULL) {
        mark_seen(user, peer, 0);
    }
}

static void on_missed_row(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user) {
    int64_t *id;
    (void)user;
    (void)n_press;
    (void)x;
    (void)y;
    id = g_object_get_data(G_OBJECT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture))), "missed-id");
    if (id != NULL) {
        window_see_missed_id(*id);
    }
}

static void watch_peer(GtkWidget *widget, Ui *ui, const char *peer) {
    GtkGesture *click = gtk_gesture_click_new();
    g_object_set_data_full(G_OBJECT(widget), "peer", g_strdup(peer != NULL ? peer : ""), g_free);
    g_signal_connect(click, "released", G_CALLBACK(on_row_peer), ui);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(click));
}

enum { THREAD_MSG = 0, THREAD_MISSED = 1, THREAD_VOICEMAIL = 2 };

typedef struct {
    int kind;
    int index;
} ThreadSlot;

static int voicemail_message_present(const UiChat *chat) {
    int i;
    if (chat == NULL) {
        return 0;
    }
    for (i = 0; i < chat->nmsgs; i++) {
        if (chat->msgs[i].audio[0] != '\0' || sim_eq(chat->msgs[i].body, "Voicemail")) {
            return 1;
        }
    }
    return 0;
}

int thread_model_rows(const UiChat *chat, const store_call *calls, int ncalls, ThreadSlot *out, int max) {
    int n = 0;
    int i;
    int have_vm;
    if (chat == NULL || out == NULL || max <= 0) {
        return 0;
    }
    for (i = 0; i < chat->nmsgs && n < max; i++) {
        out[n].kind = THREAD_MSG;
        out[n].index = i;
        n++;
    }
    have_vm = voicemail_message_present(chat);
    for (i = 0; i < ncalls && n < max; i++) {
        if (!numbers_same(calls[i].peer, chat->peer)) {
            continue;
        }
        if (sim_eq(calls[i].result, "missed")) {
            out[n].kind = THREAD_MISSED;
            out[n].index = i;
            n++;
        } else if (sim_eq(calls[i].result, "voicemail") && !have_vm) {
            out[n].kind = THREAD_VOICEMAIL;
            out[n].index = i;
            n++;
        }
    }
    return n;
}

static void box_clear(GtkWidget *box) {
    GtkWidget *child = gtk_widget_get_first_child(box);
    while (child != NULL) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(box), child);
        child = next;
    }
}

static void append_call_line(GtkWidget *view, Ui *ui, const store_call *call, int missed) {
    char when[40];
    char line[180];
    GtkWidget *lab;
    format_local(call->started, when, sizeof when);
    if (missed) {
        sim_fmt(line, sizeof line, "%s  %s  Missed\nMissed call", when, call->peer);
    } else {
        sim_fmt(line, sizeof line, "%s  %s  Voicemail\nVoicemail", when, call->peer);
    }
    lab = log_label(line);
    if (missed) {
        int64_t *id = g_new(int64_t, 1);
        GtkGesture *click = gtk_gesture_click_new();
        *id = call->id;
        g_object_set_data_full(G_OBJECT(lab), "missed-id", id, g_free);
        g_signal_connect(click, "released", G_CALLBACK(on_missed_row), ui);
        gtk_widget_add_controller(lab, GTK_EVENT_CONTROLLER(click));
    } else {
        watch_peer(lab, ui, call->peer);
    }
    gtk_box_append(GTK_BOX(view), lab);
}

void fill_log(Ui *ui, GtkWidget *view, const UiChat *chat) {
    ThreadSlot slots[UI_MSG + UI_CALLS];
    store_call calls[UI_CALLS];
    int ncalls = 0;
    int nslots;
    int i;
    if (ui != NULL) {
        g_mutex_lock(&ui->model_mu);
        ncalls = ui->ncalls;
        if (ncalls > UI_CALLS) {
            ncalls = UI_CALLS;
        }
        if (ncalls > 0) {
            memcpy(calls, ui->calls, (size_t)ncalls * sizeof *calls);
        }
        g_mutex_unlock(&ui->model_mu);
    }
    nslots = thread_model_rows(chat, calls, ncalls, slots, UI_MSG + UI_CALLS);
    box_clear(view);
    for (i = 0; i < nslots; i++) {
        if (slots[i].kind != THREAD_MSG) {
            append_call_line(view, ui, &calls[slots[i].index], slots[i].kind == THREAD_MISSED);
            continue;
        }
        {
        char when[40];
        char status[32];
        const store_message *msg = &chat->msgs[slots[i].index];
        const char *who = sim_eq(msg->direction, "out") ? "You" : msg->peer;
        GString *text = g_string_new("");
        GdkTexture *tex = NULL;
        GError *load_err = NULL;
        format_local(msg->created, when, sizeof when);
        title_word(msg->status, status, sizeof status);
        if (msg->image[0] != '\0') {
            if (ui != NULL && ui->client != NULL && messenger_client_is_remote(ui->client)) {
                unsigned char *blob = NULL;
                size_t blob_n = 0;
                char blob_err[80];
                if (messenger_read_blob(ui->client, msg->id, &blob, &blob_n, blob_err, sizeof blob_err) == SIM_OK &&
                    blob != NULL) {
                    GBytes *bytes = g_bytes_new_take(blob, blob_n);
                    tex = gdk_texture_new_from_bytes(bytes, &load_err);
                    g_bytes_unref(bytes);
                    g_clear_error(&load_err);
                }
            }
            if (tex == NULL) {
                tex = gdk_texture_new_from_filename(msg->image, &load_err);
                g_clear_error(&load_err);
            }
        }
        if (tex != NULL) {
            append_photo_row(ui, view, msg, tex, when, status);
            g_object_unref(tex);
        } else if (msg->image[0] == '\0' && msg->audio[0] != '\0') {
            GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            GtkWidget *play = gtk_button_new_with_label("Play");
            g_string_printf(text, "%s  %s  %s\nVoicemail", when, who, status);
            gtk_widget_set_valign(play, GTK_ALIGN_END);
            g_object_set_data_full(G_OBJECT(play), "path", g_strdup(msg->audio), g_free);
            g_object_set_data_full(G_OBJECT(play), "peer", g_strdup(msg->peer), g_free);
            if (ui != NULL && ui->client != NULL && messenger_client_is_remote(ui->client)) {
                int64_t *id = g_new(int64_t, 1);
                *id = msg->id;
                g_object_set_data_full(G_OBJECT(play), "blob", id, g_free);
            }
            g_signal_connect(play, "clicked", G_CALLBACK(on_play_voicemail), ui);
            watch_peer(row, ui, msg->peer);
            gtk_box_append(GTK_BOX(row), log_label(text->str));
            gtk_box_append(GTK_BOX(row), play);
            gtk_box_append(GTK_BOX(view), row);
        } else {
            g_string_printf(text, "%s  %s  %s\n%s", when, who, status, msg->body);
            gtk_box_append(GTK_BOX(view), log_label(text->str));
        }
        g_string_free(text, TRUE);
        }
    }
    scroll_log_bottom(view);
    if (g_idle_add(scroll_log_idle, g_object_ref(view)) == 0) {
        g_object_unref(view);
    }
}

GtkWidget *window_thread_column(Ui *ui) {
    ChatUi *chat = &ui->chat_ui[0];
    GtkWidget *box = vbox_new();
    GtkWidget *composer;
    GtkWidget *buttons;
    GtkWidget *name;
    GtkEventController *keys;
    GtkEventController *focus;
    gtk_widget_set_name(box, "thread");
    chat->ui = ui;
    chat->slot = 0;
    chat->shown_sig[0] = '\0';
    chat->log = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_name(chat->log, "thread");
    gtk_widget_set_hexpand(chat->log, TRUE);
    gtk_widget_set_valign(chat->log, GTK_ALIGN_START);
    chat->counter = gtk_label_new("GSM   units 0   parts 0");
    gtk_label_set_xalign(GTK_LABEL(chat->counter), 0);
    composer = gtk_text_view_new();
    chat->composer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(composer));
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(composer), GTK_WRAP_WORD_CHAR);
    gtk_widget_set_size_request(composer, -1, 72);
    name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(name), "Contact name");
    buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    {
        GtkWidget *save = gtk_button_new_with_label("Save name");
        GtkWidget *call = gtk_button_new_with_label("Call");
        GtkWidget *del = gtk_button_new_with_label("Delete messages");
        GtkWidget *picture = gtk_button_new_with_label("Picture");
        GtkWidget *send = gtk_button_new_with_label("Send");
        g_object_set_data(G_OBJECT(save), "name", name);
        g_signal_connect(save, "clicked", G_CALLBACK(on_chat_save_name), chat);
        g_signal_connect(call, "clicked", G_CALLBACK(on_chat_call), chat);
        g_signal_connect(del, "clicked", G_CALLBACK(on_chat_delete), chat);
        g_signal_connect(picture, "clicked", G_CALLBACK(on_chat_picture), chat);
        g_signal_connect(send, "clicked", G_CALLBACK(on_chat_send), chat);
        gtk_box_append(GTK_BOX(buttons), name);
        gtk_box_append(GTK_BOX(buttons), save);
        gtk_box_append(GTK_BOX(buttons), call);
        gtk_box_append(GTK_BOX(buttons), del);
        gtk_box_append(GTK_BOX(buttons), picture);
        gtk_box_append(GTK_BOX(buttons), send);
    }
    gtk_box_append(GTK_BOX(box), scrolled(chat->log));
    gtk_box_append(GTK_BOX(box), chat->counter);
    gtk_box_append(GTK_BOX(box), composer);
    gtk_box_append(GTK_BOX(box), buttons);
    keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_composer_key), chat);
    gtk_widget_add_controller(composer, keys);
    focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "enter", G_CALLBACK(on_chat_focus), chat);
    g_signal_connect(focus, "leave", G_CALLBACK(on_chat_leave), chat);
    gtk_widget_add_controller(box, focus);
    g_signal_connect(chat->composer, "changed", G_CALLBACK(on_compose_changed), chat);
    g_object_set_data(G_OBJECT(ui->main_window), "thread-log", chat->log);
    g_object_set_data(G_OBJECT(ui->main_window), "thread-counter", chat->counter);
    g_object_set_data(G_OBJECT(ui->main_window), "thread-composer", composer);
    chat->window = ui->main_window;
    return box;
}

void window_refresh_thread(Ui *ui) {
    static unsigned last_sig;
    static char last_peer[SIM_NUM_MAX];
    ChatUi *chat;
    UiChat *copy;
    unsigned sig;
    int force = 0;
    if (ui == NULL || !window_is_single(ui)) {
        return;
    }
    chat = &ui->chat_ui[0];
    if (chat->log == NULL || chat->peer[0] == '\0') {
        return;
    }
    g_mutex_lock(&ui->model_mu);
    sig = calls_signature(ui->calls, ui->ncalls);
    g_mutex_unlock(&ui->model_mu);
    if (!sim_eq(last_peer, chat->peer)) {
        force = 1;
        sim_copy(last_peer, sizeof last_peer, chat->peer);
    }
    if (!force && sig == last_sig) {
        return;
    }
    last_sig = sig;
    copy = g_new(UiChat, 1);
    g_mutex_lock(&ui->model_mu);
    *copy = ui->chats[0];
    g_mutex_unlock(&ui->model_mu);
    if (copy->peer[0] == '\0') {
        sim_copy(copy->peer, sizeof copy->peer, chat->peer);
    }
    fill_log(ui, chat->log, copy);
    g_free(copy);
}
