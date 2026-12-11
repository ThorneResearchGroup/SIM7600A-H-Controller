#define _GNU_SOURCE

#include "app_internal.h"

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
        gtk_window_present(GTK_WINDOW(chat->window));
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
    gtk_window_present(GTK_WINDOW(chat->window));
    mark_seen(ui, number, 0);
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
    if (ui == NULL || ui->io == NULL || ui->io->play_wav == NULL || path == NULL || path[0] == '\0') {
        return;
    }
    if (ui->io->play_wav(ui->io->ctx, path, ui->cfg->playback) != 0) {
        show_notice(ui, "Could not play voicemail");
    }
}

static void box_clear(GtkWidget *box) {
    GtkWidget *child = gtk_widget_get_first_child(box);
    while (child != NULL) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(box), child);
        child = next;
    }
}

void fill_log(Ui *ui, GtkWidget *view, const UiChat *chat) {
    int i;
    box_clear(view);
    for (i = 0; i < chat->nmsgs; i++) {
        char when[40];
        char status[32];
        const store_message *msg = &chat->msgs[i];
        const char *who = sim_eq(msg->direction, "out") ? "You" : msg->peer;
        GString *text = g_string_new("");
        GdkTexture *tex = NULL;
        GError *load_err = NULL;
        format_local(msg->created, when, sizeof when);
        title_word(msg->status, status, sizeof status);
        if (msg->image[0] != '\0') {
            tex = gdk_texture_new_from_filename(msg->image, &load_err);
            g_clear_error(&load_err);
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
            g_signal_connect(play, "clicked", G_CALLBACK(on_play_voicemail), ui);
            gtk_box_append(GTK_BOX(row), log_label(text->str));
            gtk_box_append(GTK_BOX(row), play);
            gtk_box_append(GTK_BOX(view), row);
        } else {
            g_string_printf(text, "%s  %s  %s\n%s", when, who, status, msg->body);
            gtk_box_append(GTK_BOX(view), log_label(text->str));
        }
        g_string_free(text, TRUE);
    }
    scroll_log_bottom(view);
    if (g_idle_add(scroll_log_idle, g_object_ref(view)) == 0) {
        g_object_unref(view);
    }
}
