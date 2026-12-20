#define _GNU_SOURCE

#include "app_internal.h"

#include "main_gate/main_gate.h"
#include "sim7600/cli.h"

static void save_main_size(Ui *ui) {
    int width;
    int height;
    if (ui->main_window == NULL) {
        return;
    }
    width = gtk_widget_get_width(ui->main_window);
    height = gtk_widget_get_height(ui->main_window);
    g_mutex_lock(&ui->req_mu);
    if (width > 0 && height > 0) {
        ui->cfg->window_w = width;
        ui->cfg->window_h = height;
    }
    ui->cfg->window_x = 0;
    ui->cfg->window_y = 0;
    ui->cfg->have_window = 1;
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
}

__attribute__((weak)) void single_window_attach(void *ui) {
    (void)ui;
}

static void request_quit(Ui *ui) {
    if (ui->closing) {
        return;
    }
    save_main_size(ui);
    ui->closing = 1;
    ui->quit_posted = 1;
}

int connect_choice_showing(void);
int connect_choice_account_ready(void);
void connect_choice_present(void);
void connect_choice_open(Ui *ui);

static void present_main(void *user) {
    Ui *ui = user;
    if (connect_choice_showing()) {
        connect_choice_present();
        return;
    }
    if (ui->main_window != NULL &&
        messenger_may_present_main(connect_choice_account_ready(), connect_choice_showing())) {
        gtk_window_present(GTK_WINDOW(ui->main_window));
    }
}

static gboolean on_main_close(GtkWindow *win, gpointer user) {
    if (tray_hides_on_close()) {
        gtk_widget_set_visible(GTK_WIDGET(win), FALSE);
        return TRUE;
    }
    request_quit(user);
    return FALSE;
}

static void on_quit_action(GSimpleAction *action, GVariant *param, gpointer user) {
    (void)action;
    (void)param;
    request_quit(user);
}

static void on_about(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    sim_request req;
    (void)action;
    (void)param;
    if (ui->about_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *name = gtk_label_new("SIM7600 Messenger");
        GtkWidget *version = gtk_label_new(SIM_APP_VERSION);
        GtkWidget *note = gtk_label_new("This is not an emergency telephone.");
        ui->about_imei = gtk_label_new("IMEI");
        ui->about_iccid = gtk_label_new("ICCID");
        ui->about_clock = gtk_label_new("Modem clock");
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_label_set_xalign(GTK_LABEL(version), 0);
        gtk_label_set_xalign(GTK_LABEL(note), 0);
        gtk_label_set_xalign(GTK_LABEL(ui->about_imei), 0);
        gtk_label_set_xalign(GTK_LABEL(ui->about_iccid), 0);
        gtk_label_set_xalign(GTK_LABEL(ui->about_clock), 0);
        gtk_label_set_wrap(GTK_LABEL(ui->about_imei), TRUE);
        gtk_label_set_wrap(GTK_LABEL(ui->about_iccid), TRUE);
        gtk_label_set_wrap(GTK_LABEL(ui->about_clock), TRUE);
        gtk_label_set_selectable(GTK_LABEL(ui->about_imei), TRUE);
        gtk_label_set_selectable(GTK_LABEL(ui->about_iccid), TRUE);
        gtk_label_set_selectable(GTK_LABEL(ui->about_clock), TRUE);
        gtk_box_append(GTK_BOX(box), name);
        gtk_box_append(GTK_BOX(box), version);
        gtk_box_append(GTK_BOX(box), ui->about_imei);
        gtk_box_append(GTK_BOX(box), ui->about_iccid);
        gtk_box_append(GTK_BOX(box), ui->about_clock);
        gtk_box_append(GTK_BOX(box), note);
        remember_tool(ui, &ui->about_window, "About", box, 420, 280);
    } else {
        gtk_window_present(GTK_WINDOW(ui->about_window));
    }
    req = req_kind(REQ_IDENTITY);
    push_req(ui, &req);
}

void attach_raw_page(void *box);

static void show_commands(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    static GtkWidget *commands_window;
    GtkWidget *box;
    (void)action;
    (void)param;
    if (commands_window != NULL) {
        gtk_window_present(GTK_WINDOW(commands_window));
        return;
    }
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    g_object_set_data(G_OBJECT(box), "ui", ui);
    attach_raw_page(box);
    remember_tool(ui, &commands_window, "Commands", box, 480, 280);
}

static int extra_is_phone(const char *extra) {
    size_t i = 0;
    size_t digits = 0;
    if (extra == NULL || extra[0] == '\0') {
        return 0;
    }
    if (extra[0] == '+') {
        i = 1;
    }
    if (extra[i] == '\0') {
        return 0;
    }
    for (; extra[i] != '\0'; i++) {
        if (extra[i] < '0' || extra[i] > '9') {
            return 0;
        }
        digits++;
        if (digits > 20) {
            return 0;
        }
    }
    return digits >= 3;
}

static void play_chime(Ui *ui) {
    char device[128];
    if (ui == NULL || ui->io == NULL || ui->io->chime == NULL || ui->cfg == NULL) {
        return;
    }
    g_mutex_lock(&ui->req_mu);
    sim_copy(device, sizeof device, ui->cfg->playback);
    g_mutex_unlock(&ui->req_mu);
    ui->io->chime(ui->io->ctx, device);
}

static void note_chime(Ui *ui, const session_event *ev) {
    if (ev->kind == EV_CALL && ev->n1 == 0) {
        ui->ring_chimed = 0;
        return;
    }
    if (ev->kind == EV_CALL && ev->n1 == 1) {
        if (ui->info.remote_windows > 0 && (ui->client == NULL || !messenger_client_is_remote(ui->client))) {
            return;
        }
        if (!ui->ring_chimed) {
            play_chime(ui);
            ui->ring_chimed = 1;
        }
        return;
    }
    if (ev->kind != EV_NOTIFY || !extra_is_phone(ev->extra)) {
        return;
    }
    if (ev->id == 0 && ui->ring_chimed) {
        return;
    }
    play_chime(ui);
    if (ev->id == 0) {
        ui->ring_chimed = 1;
    }
}

static void handle_events(Ui *ui, const session_event *evs, int nev) {
    int i;
    for (i = 0; i < nev; i++) {
        const session_event *ev = &evs[i];
        note_chime(ui, ev);
        if (ev->kind == EV_QUIT) {
            ui->quit_posted = 1;
        } else if (ev->kind == EV_PIN) {
            ui->need_pin = 1;
            ui->need_puk = 0;
            ui->pin_left_ui = ev->n1;
            show_pin(ui, ev->n1);
        } else if (ev->kind == EV_PUK) {
            ui->need_pin = 0;
            ui->need_puk = 1;
            show_puk(ui, ev->n1);
        } else if (ev->kind == EV_READY) {
            ui->need_pin = 0;
            ui->need_puk = 0;
        } else if (ev->kind == EV_NOTIFY) {
            int focused = 0;
            int is_call = ev->extra[0] == '\0';
            if (!is_call) {
                int c;
                for (c = 0; c < UI_CHATS; c++) {
                    if (ui->chat_ui[c].window != NULL && numbers_same(ui->chat_ui[c].peer, ev->extra) &&
                        gtk_window_is_active(GTK_WINDOW(ui->chat_ui[c].window))) {
                        focused = 1;
                    }
                }
            } else if (ui->call_window != NULL && gtk_window_is_active(GTK_WINDOW(ui->call_window))) {
                focused = 1;
            }
            if (notify_should(focused)) {
                notify_send(ui, ev->text, ev->extra, is_call);
            }
        } else if (ev->kind == EV_HTTP && sim_has(ev->text, "Choose a file")) {
            char *data = NULL;
            size_t len = 0;
            g_mutex_lock(&ui->model_mu);
            data = ui->http_file;
            len = ui->http_file_len;
            ui->http_file = NULL;
            ui->http_file_len = 0;
            g_mutex_unlock(&ui->model_mu);
            if (data != NULL) {
                prompt_http_save(ui, data, len);
            }
        }
    }
}

static void apply_forward_notes(Ui *ui) {
    char notes[3][160];
    unsigned seq[3];
    int closed;
    int i;
    g_mutex_lock(&ui->model_mu);
    memcpy(notes, ui->fwd_note, sizeof notes);
    memcpy(seq, ui->fwd_seq, sizeof seq);
    g_mutex_unlock(&ui->model_mu);
    closed = ui->calls_window == NULL || !gtk_widget_get_visible(ui->calls_window);
    for (i = 0; i < 3; i++) {
        if (seq[i] == ui->fwd_shown[i]) {
            continue;
        }
        ui->fwd_shown[i] = seq[i];
        if (!closed && ui->fwd_label[i] != NULL) {
            gtk_label_set_text(GTK_LABEL(ui->fwd_label[i]), notes[i]);
        } else if (notes[i][0] != '\0') {
            show_notice(ui, notes[i]);
        }
    }
}

static int take_learned(char *dst, size_t n, const char *value, int learned) {
    if (!learned || value == NULL || value[0] == '\0' || dst == NULL || dst[0] != '\0') {
        return 0;
    }
    if (strlen(value) >= n) {
        return 0;
    }
    sim_copy(dst, n, value);
    return 1;
}

static void fill_learned_entry(GtkWidget *entry, const char *value, int learned) {
    if (!learned || entry == NULL || value == NULL || value[0] == '\0') {
        return;
    }
    if (editable_text(entry)[0] != '\0') {
        return;
    }
    gtk_editable_set_text(GTK_EDITABLE(entry), value);
}

static void apply_learned(Ui *ui, const session_info *info) {
    int dirty = 0;
    if (ui == NULL || info == NULL || info->carrier_gen == ui->carrier_seen) {
        return;
    }
    ui->carrier_seen = info->carrier_gen;
    g_mutex_lock(&ui->req_mu);
    dirty |= take_learned(ui->cfg->apn, sizeof ui->cfg->apn, info->apn, info->learned_apn);
    dirty |= take_learned(ui->cfg->mmsc, sizeof ui->cfg->mmsc, info->mmsc, info->learned_mmsc);
    dirty |= take_learned(ui->cfg->mms_proxy, sizeof ui->cfg->mms_proxy, info->mms_proxy, info->learned_proxy);
    dirty |= take_learned(ui->cfg->mailbox, sizeof ui->cfg->mailbox, info->mailbox, info->learned_mailbox);
    if (dirty) {
        ui->cfg_dirty = 1;
    }
    g_mutex_unlock(&ui->req_mu);
    fill_learned_entry(ui->set_apn, info->apn, info->learned_apn);
    fill_learned_entry(ui->set_mmsc, info->mmsc, info->learned_mmsc);
    fill_learned_entry(ui->set_mms_proxy, info->mms_proxy, info->learned_proxy);
    fill_learned_entry(ui->set_mailbox, info->mailbox, info->learned_mailbox);
}

static void chat_visible_signature(const UiChat *chat, char *out, size_t n) {
    size_t used = 0;
    int i;
    int count;
    if (out == NULL || n == 0) {
        return;
    }
    out[0] = '\0';
    if (chat == NULL || chat->nmsgs <= 0) {
        return;
    }
    count = chat->nmsgs;
    if (count > UI_MSG) {
        count = UI_MSG;
    }
    for (i = 0; i < count; i++) {
        char piece[48];
        size_t len;
        int wrote = snprintf(piece, sizeof piece, "%lld:%s\n", (long long)chat->msgs[i].id, chat->msgs[i].status);
        if (wrote < 0) {
            break;
        }
        len = strlen(piece);
        if (used + len + 1 > n) {
            break;
        }
        memcpy(out + used, piece, len + 1);
        used += len;
    }
}

static void refresh_ui(Ui *ui) {
    session_info info;
    store_contact *rows;
    store_call calls[UI_CALLS];
    session_event evs[UI_EV];
    UiChat *chat_copy;
    char notice[512];
    char *http_text = NULL;
    char *sock_text = NULL;
    unsigned http_gen;
    unsigned sock_gen;
    int ncontacts;
    int ncalls;
    int nev;
    int search_on;
    int saw_ftp = 0;
    int saw_mail = 0;
    int i;
    if (ui->main_window == NULL) {
        return;
    }
    rows = g_new(store_contact, UI_CONTACTS);
    chat_copy = g_new(UiChat, 1);
    g_mutex_lock(&ui->model_mu);
    info = ui->info;
    ncontacts = ui->ncontacts;
    if (ncontacts > UI_CONTACTS) {
        ncontacts = UI_CONTACTS;
    }
    if (ncontacts > 0) {
        memcpy(rows, ui->contacts, (size_t)ncontacts * sizeof *rows);
    }
    ncalls = ui->ncalls;
    if (ncalls > UI_CALLS) {
        ncalls = UI_CALLS;
    }
    if (ncalls > 0) {
        memcpy(calls, ui->calls, (size_t)ncalls * sizeof *calls);
    }
    nev = ui->nev;
    if (nev > UI_EV) {
        nev = UI_EV;
    }
    if (nev > 0) {
        memcpy(evs, ui->evs, (size_t)nev * sizeof *evs);
    }
    ui->nev = 0;
    sim_copy(notice, sizeof notice, ui->notice);
    http_gen = ui->http_gen;
    sock_gen = ui->sock_gen;
    if (http_gen != ui->seen_http) {
        http_text = g_strdup(ui->http_show != NULL ? ui->http_show : "");
    }
    if (sock_gen != ui->seen_sock) {
        sock_text = g_strdup(ui->sock_text != NULL ? ui->sock_text : "");
    }
    g_mutex_unlock(&ui->model_mu);
    apply_learned(ui, &info);

    handle_events(ui, evs, nev);
    for (i = 0; i < nev; i++) {
        if (evs[i].kind == EV_FTP) {
            saw_ftp = 1;
        } else if (evs[i].kind == EV_MAIL) {
            saw_mail = 1;
        }
    }
    if (ui->quit_posted) {
        g_free(rows);
        g_free(chat_copy);
        g_free(http_text);
        g_free(sock_text);
        g_application_quit(G_APPLICATION(ui->app));
        return;
    }
    gtk_label_set_text(GTK_LABEL(ui->notice_label), notice);
    if (info.connected) {
        gtk_widget_set_visible(ui->banner, FALSE);
    } else {
        gtk_label_set_text(GTK_LABEL(ui->banner_label), info.error[0] != '\0' ? info.error : "Connecting...");
        gtk_widget_set_visible(ui->banner, TRUE);
    }
    gtk_widget_set_visible(ui->pin_button, ui->need_pin || ui->need_puk);
    gtk_widget_set_visible(ui->pause_label, info.paused);
    rebuild_contacts(ui, rows, ncontacts);
    sync_call(ui, &info);

    for (i = 0; i < UI_CHATS; i++) {
        if (ui->chat_ui[i].window == NULL || ui->chat_ui[i].log == NULL) {
            continue;
        }
        g_mutex_lock(&ui->model_mu);
        *chat_copy = ui->chats[i];
        g_mutex_unlock(&ui->model_mu);
        if (sim_eq(chat_copy->peer, ui->chat_ui[i].peer)) {
            char sig[sizeof ui->chat_ui[i].shown_sig];
            chat_visible_signature(chat_copy, sig, sizeof sig);
            if (chat_status_changed(ui->chat_ui[i].shown_sig, sig)) {
                fill_log(ui, ui->chat_ui[i].log, chat_copy);
                sim_copy(ui->chat_ui[i].shown_sig, sizeof ui->chat_ui[i].shown_sig, sig);
            }
        }
    }
    apply_forward_notes(ui);
    if (ui->calls_list != NULL) {
        unsigned sig = calls_signature(calls, ncalls);
        if (sig != ui->calls_sig) {
            ui->calls_sig = sig;
            list_clear(ui->calls_list);
            for (i = 0; i < ncalls; i++) {
                char when[40];
                char line[180];
                GtkWidget *lab = gtk_label_new("");
                format_local(calls[i].started, when, sizeof when);
                sim_fmt(line, sizeof line, "%s  %s  %s  %s", when, calls[i].peer, calls[i].direction, calls[i].result);
                gtk_label_set_text(GTK_LABEL(lab), line);
                gtk_label_set_xalign(GTK_LABEL(lab), 0);
                gtk_list_box_append(GTK_LIST_BOX(ui->calls_list), lab);
            }
        }
    }
    if (ui->pb_list != NULL) {
        unsigned sig = book_signature(rows, ncontacts);
        if (sig != ui->pb_sig) {
            ui->pb_sig = sig;
            list_clear(ui->pb_list);
            for (i = 0; i < ncontacts; i++) {
                char line[160];
                GtkWidget *lab = gtk_label_new("");
                const char *name = rows[i].name[0] != '\0' ? rows[i].name : "(no name)";
                sim_fmt(line, sizeof line, "%s  %s", name, rows[i].number);
                gtk_label_set_text(GTK_LABEL(lab), line);
                gtk_label_set_xalign(GTK_LABEL(lab), 0);
                gtk_list_box_append(GTK_LIST_BOX(ui->pb_list), lab);
            }
        }
    }
    if (ui->search_list != NULL) {
        store_message found[UI_SEARCH];
        unsigned sig;
        int found_n;
        g_mutex_lock(&ui->model_mu);
        found_n = ui->nsearch;
        if (found_n > UI_SEARCH) {
            found_n = UI_SEARCH;
        }
        if (found_n > 0) {
            memcpy(found, ui->search, (size_t)found_n * sizeof *found);
        }
        search_on = ui->search_on;
        g_mutex_unlock(&ui->model_mu);
        sig = search_signature(found, found_n, search_on);
        if (sig != ui->search_sig) {
            ui->search_sig = sig;
            list_clear(ui->search_list);
            if (!search_on) {
                gtk_list_box_append(GTK_LIST_BOX(ui->search_list), gtk_label_new("No search"));
            }
            for (i = 0; i < found_n; i++) {
                char when[40];
                char line[240];
                GtkWidget *lab = gtk_label_new("");
                format_local(found[i].created, when, sizeof when);
                sim_fmt(line, sizeof line, "%s  %s\n%s", when, found[i].peer, found[i].body);
                gtk_label_set_text(GTK_LABEL(lab), line);
                gtk_label_set_wrap(GTK_LABEL(lab), TRUE);
                gtk_label_set_xalign(GTK_LABEL(lab), 0);
                gtk_list_box_append(GTK_LIST_BOX(ui->search_list), lab);
            }
        }
    }
    if (ui->data_label != NULL) {
        char apn[64];
        char line[256];
        g_mutex_lock(&ui->req_mu);
        sim_copy(apn, sizeof apn, ui->cfg->apn);
        g_mutex_unlock(&ui->req_mu);
        sim_fmt(line, sizeof line, "Link: %s\nMode: %s\nIP: %s\nAPN: %s", info.data_up ? "up" : "down",
                info.data_internal ? "modem stack" : "Pi internet", info.data_ip[0] != '\0' ? info.data_ip : "none",
                apn[0] != '\0' ? apn : "(not set)");
        gtk_label_set_text(GTK_LABEL(ui->data_label), line);
    }
    if (ui->gps_label != NULL) {
        char line[256];
        if (!info.gps.valid) {
            sim_copy(line, sizeof line, "No fix");
        } else {
            sim_fmt(line, sizeof line, "Lat %.6f\nLon %.6f\nAlt %.1f m\nSpeed %.1f\nCourse %.1f\nFix %d\nSats %d\n%s",
                    info.gps.lat, info.gps.lon, info.gps.alt, info.gps.speed, info.gps.course, info.gps.fix, info.gps.sats,
                    info.gps.utc);
        }
        gtk_label_set_text(GTK_LABEL(ui->gps_label), line);
    }
    if (ui->ussd_label != NULL) {
        gtk_label_set_text(GTK_LABEL(ui->ussd_label), info.ussd);
    }
    if (http_text != NULL && ui->http_view != NULL) {
        set_view_text(ui->http_view, http_text);
        ui->seen_http = http_gen;
    }
    if (sock_text != NULL && ui->sock_view != NULL) {
        set_view_text(ui->sock_view, sock_text);
        ui->seen_sock = sock_gen;
    }
    if (saw_ftp && ui->ftp_view != NULL && info.last_tool[0] != '\0') {
        set_view_text(ui->ftp_view, info.last_tool);
    }
    if (saw_mail && ui->mail_view != NULL && info.last_tool[0] != '\0') {
        set_view_text(ui->mail_view, info.last_tool);
    }
    if (ui->set_airplane != NULL) {
        int airplane = info.radio_online ? 0 : 1;
        if (gtk_switch_get_active(GTK_SWITCH(ui->set_airplane)) != airplane) {
            ui->handset_hold = 1;
            gtk_switch_set_active(GTK_SWITCH(ui->set_airplane), airplane);
            ui->handset_hold = 0;
        }
    }
    if (ui->set_network != NULL) {
        int idx = network_index(info.network_mode);
        if (idx >= 0 && (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(ui->set_network)) != idx) {
            ui->handset_hold = 1;
            gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_network), (guint)idx);
            ui->handset_hold = 0;
        }
    }
    if (ui->set_cell != NULL) {
        gtk_label_set_text(GTK_LABEL(ui->set_cell), info.cell);
    }
    if (ui->about_imei != NULL) {
        char line[80];
        if (info.imei[0] != '\0') {
            sim_fmt(line, sizeof line, "IMEI %s", info.imei);
        } else {
            sim_copy(line, sizeof line, "IMEI");
        }
        gtk_label_set_text(GTK_LABEL(ui->about_imei), line);
    }
    if (ui->about_iccid != NULL) {
        char line[80];
        if (info.iccid[0] != '\0') {
            sim_fmt(line, sizeof line, "ICCID %s", info.iccid);
        } else {
            sim_copy(line, sizeof line, "ICCID");
        }
        gtk_label_set_text(GTK_LABEL(ui->about_iccid), line);
    }
    if (ui->about_clock != NULL) {
        char line[80];
        if (info.clock[0] != '\0') {
            sim_fmt(line, sizeof line, "Modem clock %s", info.clock);
        } else {
            sim_copy(line, sizeof line, "Modem clock");
        }
        gtk_label_set_text(GTK_LABEL(ui->about_clock), line);
    }
    g_free(rows);
    g_free(chat_copy);
    g_free(http_text);
    g_free(sock_text);
}

static gboolean ui_tick(gpointer user) {
    Ui *ui = user;
    if (ui->quit_posted) {
        g_application_quit(G_APPLICATION(ui->app));
        return G_SOURCE_REMOVE;
    }
    refresh_ui(ui);
    if (ui->quit_posted) {
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void queue_event(Ui *ui, const session_event *ev) {
    char line[512];
    g_mutex_lock(&ui->model_mu);
    if (ui->nev < UI_EV) {
        ui->evs[ui->nev] = *ev;
        ui->nev++;
    }
    if (ev->kind == EV_CALL && ev->n1 == 8) {
        int which = ev->code;
        if (which >= 0 && which < 3) {
            sim_copy(ui->fwd_note[which], sizeof ui->fwd_note[which], ev->text);
            ui->fwd_seq[which]++;
        }
    } else if (ev->text[0] != '\0' && ev->kind != EV_NOTIFY && ev->kind != EV_REFRESH) {
        if (ev->extra[0] != '\0') {
            sim_fmt(line, sizeof line, "%s: %s", ev->text, ev->extra);
        } else {
            sim_copy(line, sizeof line, ev->text);
        }
        sim_copy(ui->notice, sizeof ui->notice, line);
    }
    g_mutex_unlock(&ui->model_mu);
}

static void capture_payload(Ui *ui, const session_event *ev) {
    size_t n = 0;
    char *payload = NULL;
    char *copy;
    if (ev->kind != EV_HTTP && ev->kind != EV_SOCKET && ev->kind != EV_PAUSED) {
        return;
    }
    if (ui->client == NULL || messenger_payload(ui->client, &payload, &n) != SIM_OK) {
        payload = NULL;
        n = 0;
    }
    if (ev->kind == EV_HTTP && sim_has(ev->text, "Choose a file")) {
        copy = NULL;
        if (payload != NULL && n > 0) {
            copy = g_malloc(n + 1);
            memcpy(copy, payload, n);
            copy[n] = '\0';
        }
        g_mutex_lock(&ui->model_mu);
        g_free(ui->http_file);
        ui->http_file = copy;
        ui->http_file_len = copy != NULL ? n : 0;
        g_mutex_unlock(&ui->model_mu);
        g_free(payload);
        return;
    }
    if (ev->kind == EV_HTTP) {
        copy = g_strdup(payload != NULL ? payload : "");
        g_free(payload);
        payload = NULL;
        g_mutex_lock(&ui->model_mu);
        g_free(ui->http_show);
        ui->http_show = copy;
        ui->http_gen++;
        g_mutex_unlock(&ui->model_mu);
    }
    g_free(payload);
}

static int client_busy;

void app_replace_client(Ui *ui, messenger_client *next) {
    messenger_client *old = NULL;
    if (ui == NULL) {
        return;
    }
    for (;;) {
        g_mutex_lock(&ui->req_mu);
        if (!client_busy) {
            old = ui->client;
            ui->client = next;
            g_mutex_unlock(&ui->req_mu);
            break;
        }
        g_mutex_unlock(&ui->req_mu);
        g_usleep(2000);
    }
    if (old != NULL && old != next) {
        messenger_client_free(old);
    }
}

static int pump_session(Ui *ui, int rounds) {
    int i;
    int quit = 0;
    for (i = 0; i < rounds; i++) {
        session_event ev;
        if (ui->client == NULL || messenger_poll(ui->client, &ev) != 1) {
            break;
        }
        messenger_client_note_event(ui->client, &ev);
        capture_payload(ui, &ev);
        queue_event(ui, &ev);
        if (ev.kind == EV_QUIT) {
            quit = 1;
        }
    }
    return quit;
}

static void take_request(Ui *ui, sim_request *req, int *have) {
    g_mutex_lock(&ui->req_mu);
    *have = 0;
    if (ui->req_n > 0) {
        *req = ui->reqs[0];
        if (ui->req_n > 1) {
            memmove(&ui->reqs[0], &ui->reqs[1], (size_t)(ui->req_n - 1) * sizeof *req);
        }
        ui->req_n--;
        *have = 1;
    }
    g_mutex_unlock(&ui->req_mu);
}

static void restore_request(Ui *ui, const sim_request *req) {
    g_mutex_lock(&ui->req_mu);
    if (ui->req_n < UI_REQ) {
        if (ui->req_n > 0) {
            memmove(&ui->reqs[1], &ui->reqs[0], (size_t)ui->req_n * sizeof *req);
        }
        ui->reqs[0] = *req;
        ui->req_n++;
    }
    g_mutex_unlock(&ui->req_mu);
}

static void publish_model(Ui *ui) {
    store_contact *contacts = NULL;
    store_call *calls = NULL;
    store_message *found = NULL;
    store_message *msgs = NULL;
    UiOpen opens[UI_CHATS];
    session_info info;
    int nc = 0;
    int ncalls = 0;
    int nsearch = -1;
    int i;
    size_t sock_n = 0;
    char *sock_copy = NULL;
    size_t keep = 0;
    unsigned rev;
    int refresh;
    if (ui->client != NULL) {
        messenger_snapshot(ui->client, &info, &rev);
    } else {
        memset(&info, 0, sizeof info);
        sim_copy(info.error, sizeof info.error, MESSENGER_DOWN);
        rev = 0;
    }
    refresh = !ui->model_ready || rev != ui->model_rev;
    if (refresh) {
        contacts = g_new(store_contact, UI_CONTACTS);
        calls = g_new(store_call, UI_CALLS);
        found = g_new(store_message, UI_SEARCH);
        msgs = g_new(store_message, UI_MSG);
        nc = ui->client != NULL ? messenger_contacts(ui->client, contacts, UI_CONTACTS) : -1;
        if (nc < 0) {
            nc = 0;
        }
        ncalls = ui->client != NULL ? messenger_calls(ui->client, calls, UI_CALLS) : -1;
        if (ncalls < 0) {
            ncalls = 0;
        }
        nsearch = ui->client != NULL ? messenger_search(ui->client, found, UI_SEARCH) : -1;
        g_mutex_lock(&ui->req_mu);
        memcpy(opens, ui->opens, sizeof opens);
        g_mutex_unlock(&ui->req_mu);
    }
    if (ui->client != NULL) {
        (void)messenger_socket_log(ui->client, &sock_copy, &sock_n);
    }
    if (sock_copy != NULL && sock_n > 48000) {
        memmove(sock_copy, sock_copy + (sock_n - 48000), 48000);
        sock_copy[48000] = '\0';
        sock_n = 48000;
    }
    keep = sock_copy != NULL ? sock_n : 0;
    g_mutex_lock(&ui->model_mu);
    ui->info = info;
    if (refresh) {
        ui->ncontacts = nc;
        if (nc > 0) {
            memcpy(ui->contacts, contacts, (size_t)nc * sizeof *contacts);
        }
        ui->ncalls = ncalls;
        if (ncalls > 0) {
            memcpy(ui->calls, calls, (size_t)ncalls * sizeof *calls);
        }
        ui->search_on = nsearch >= 0;
        ui->nsearch = nsearch > 0 ? nsearch : 0;
        if (ui->nsearch > 0) {
            memcpy(ui->search, found, (size_t)ui->nsearch * sizeof *found);
        }
        ui->model_rev = rev;
        ui->model_ready = 1;
    }
    if (sock_copy != NULL && (ui->sock_text == NULL || ui->sock_len != keep || memcmp(ui->sock_text, sock_copy, keep) != 0)) {
        g_free(ui->sock_text);
        ui->sock_text = sock_copy;
        ui->sock_len = keep;
        ui->sock_gen++;
        sock_copy = NULL;
    }
    g_mutex_unlock(&ui->model_mu);
    g_free(sock_copy);
    if (refresh) {
        for (i = 0; i < UI_CHATS; i++) {
            int n = 0;
            if (opens[i].open && opens[i].peer[0] != '\0') {
                n = ui->client != NULL ? messenger_messages_tail(ui->client, opens[i].peer, msgs, UI_MSG) : 0;
                if (n < 0) {
                    n = 0;
                }
            }
            g_mutex_lock(&ui->model_mu);
            sim_copy(ui->chats[i].peer, sizeof ui->chats[i].peer, opens[i].peer);
            ui->chats[i].nmsgs = n;
            if (n > 0) {
                memcpy(ui->chats[i].msgs, msgs, (size_t)n * sizeof *msgs);
            }
            g_mutex_unlock(&ui->model_mu);
        }
    }
    g_free(contacts);
    g_free(calls);
    g_free(found);
    g_free(msgs);
}

void pump_remote_audio(Ui *ui);

static gpointer worker_main(gpointer user) {
    Ui *ui = user;
    for (;;) {
        app_config cfg;
        sim_request req;
        int have_cfg = 0;
        int have_req = 0;
        int quit;
        g_mutex_lock(&ui->req_mu);
        client_busy = 1;
        g_mutex_unlock(&ui->req_mu);
        g_mutex_lock(&ui->req_mu);
        if (ui->cfg_dirty) {
            cfg = *ui->cfg;
            ui->cfg_dirty = 0;
            have_cfg = 1;
        }
        g_mutex_unlock(&ui->req_mu);
        (void)have_cfg;
        (void)cfg;
        quit = pump_session(ui, 4);
        take_request(ui, &req, &have_req);
        if (have_req && ui->client != NULL) {
            char err[160];
            sim_status st = messenger_request(ui->client, &req, err, sizeof err);
            messenger_client_note_request(ui->client, req.kind, (int)st);
            if (st == SIM_BUSY) {
                session_info info;
                unsigned rev = 0;
                messenger_snapshot(ui->client, &info, &rev);
                if (!info.paused) {
                    restore_request(ui, &req);
                }
            }
        }
        quit |= pump_session(ui, 4);
        pump_remote_audio(ui);
        publish_model(ui);
        g_mutex_lock(&ui->req_mu);
        client_busy = 0;
        quit = quit || ui->quit_posted || ui->closing;
        g_mutex_unlock(&ui->req_mu);
        if (quit) {
            break;
        }
        g_mutex_lock(&ui->req_mu);
        have_req = ui->req_n > 0;
        g_mutex_unlock(&ui->req_mu);
        if (!have_req) {
            g_usleep(20000);
        }
    }
    return NULL;
}

const char *k_pause_text =
    "Transparent mode seizes the AT port. Send +++ to leave it. "
    "SMS, calls, data-mode changes, GNSS, USSD, HTTP, FTP, and mail stay paused until then.";

static void build_main(Ui *ui) {
    GtkWidget *box;
    GtkWidget *header;
    GtkWidget *menu_button;
    GtkWidget *retry;
    GtkWidget *message;
    GtkWidget *call;
    GMenu *menu;
    int width = 280;
    int height = 520;
    const GActionEntry entries[] = {
        {"sync", on_sync, NULL, NULL, NULL, {0}},
        {"calls", show_calls, NULL, NULL, NULL, {0}},
        {"commands", show_commands, NULL, NULL, NULL, {0}},
        {"phonebook", show_phonebook, NULL, NULL, NULL, {0}},
        {"data", show_data, NULL, NULL, NULL, {0}},
        {"gps", show_gps, NULL, NULL, NULL, {0}},
        {"ussd", show_ussd, NULL, NULL, NULL, {0}},
        {"sockets", show_sockets, NULL, NULL, NULL, {0}},
        {"http", show_http, NULL, NULL, NULL, {0}},
        {"ftp", show_ftp, NULL, NULL, NULL, {0}},
        {"mail", show_mail, NULL, NULL, NULL, {0}},
        {"settings", show_settings, NULL, NULL, NULL, {0}},
        {"about", on_about, NULL, NULL, NULL, {0}},
        {"quit", on_quit_action, NULL, NULL, NULL, {0}},
    };
    g_action_map_add_action_entries(G_ACTION_MAP(ui->app), entries, G_N_ELEMENTS(entries), ui);
    menu = g_menu_new();
    g_menu_append(menu, "Sync messages", "app.sync");
    g_menu_append(menu, "Calls", "app.calls");
    g_menu_append(menu, "Commands", "app.commands");
    g_menu_append(menu, "Phonebook", "app.phonebook");
    g_menu_append(menu, "Mobile data", "app.data");
    g_menu_append(menu, "GNSS", "app.gps");
    g_menu_append(menu, "USSD", "app.ussd");
    g_menu_append(menu, "Sockets", "app.sockets");
    g_menu_append(menu, "HTTP", "app.http");
    g_menu_append(menu, "FTP", "app.ftp");
    g_menu_append(menu, "Mail", "app.mail");
    g_menu_append(menu, "Settings", "app.settings");
    g_menu_append(menu, "About", "app.about");
    g_menu_append(menu, "Quit", "app.quit");
    menu_button = gtk_menu_button_new();
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu_button), "Tools");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_button), G_MENU_MODEL(menu));
    g_object_unref(menu);

    if (ui->cfg->have_window && ui->cfg->window_w > 0 && ui->cfg->window_h > 0) {
        width = ui->cfg->window_w;
        height = ui->cfg->window_h;
    }
    ui->main_window = gtk_application_window_new(ui->app);
    gtk_window_set_title(GTK_WINDOW(ui->main_window), "SIM7600 Messenger");
    gtk_window_set_default_size(GTK_WINDOW(ui->main_window), width, height);
    header = gtk_header_bar_new();
    message = gtk_button_new_with_label("Message");
    call = gtk_button_new_with_label("Call");
    g_signal_connect(message, "clicked", G_CALLBACK(on_message_button), ui);
    g_signal_connect(call, "clicked", G_CALLBACK(on_call_button), ui);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), menu_button);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), call);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), message);
    gtk_window_set_titlebar(GTK_WINDOW(ui->main_window), header);

    box = vbox_new();
    ui->banner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ui->banner_label = gtk_label_new(MESSENGER_DOWN);
    retry = gtk_button_new_with_label("Retry");
    ui->pin_button = gtk_button_new_with_label("Enter PIN");
    gtk_label_set_wrap(GTK_LABEL(ui->banner_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->banner_label), 0);
    gtk_widget_set_hexpand(ui->banner_label, TRUE);
    g_signal_connect(retry, "clicked", G_CALLBACK(on_retry), ui);
    g_signal_connect(ui->pin_button, "clicked", G_CALLBACK(on_pin_button), ui);
    gtk_box_append(GTK_BOX(ui->banner), ui->banner_label);
    gtk_box_append(GTK_BOX(ui->banner), retry);
    gtk_box_append(GTK_BOX(ui->banner), ui->pin_button);
    gtk_widget_set_visible(ui->pin_button, FALSE);
    ui->status_label = gtk_label_new("No SIM number    No operator    not registered    signal unknown");
    gtk_label_set_wrap(GTK_LABEL(ui->status_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->status_label), 0);
    ui->pause_label = gtk_label_new(k_pause_text);
    gtk_label_set_wrap(GTK_LABEL(ui->pause_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->pause_label), 0);
    gtk_widget_set_visible(ui->pause_label, FALSE);
    ui->search_entry = gtk_search_entry_new();
#if GTK_CHECK_VERSION(4, 10, 0)
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(ui->search_entry), "Search contacts");
#else
    gtk_widget_set_tooltip_text(ui->search_entry, "Search contacts");
#endif
    g_signal_connect(ui->search_entry, "changed", G_CALLBACK(on_search_changed), ui);
    g_signal_connect(ui->search_entry, "activate", G_CALLBACK(on_search_activate), ui);
    ui->contacts_list = gtk_list_box_new();
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(ui->contacts_list), FALSE);
    g_signal_connect(ui->contacts_list, "row-activated", G_CALLBACK(on_row_activated), ui);
    ui->notice_label = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(ui->notice_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->notice_label), 0);
    gtk_box_append(GTK_BOX(box), ui->banner);
    gtk_box_append(GTK_BOX(box), ui->status_label);
    gtk_box_append(GTK_BOX(box), ui->pause_label);
    gtk_box_append(GTK_BOX(box), ui->search_entry);
    gtk_box_append(GTK_BOX(box), scrolled(ui->contacts_list));
    gtk_box_append(GTK_BOX(box), ui->notice_label);
    gtk_window_set_child(GTK_WINDOW(ui->main_window), box);
    g_signal_connect(ui->main_window, "close-request", G_CALLBACK(on_main_close), ui);
    tray_set_present(present_main, ui);
    (void)tray_attach(ui->bus);
    window_refresh_chrome(ui);
}

static void on_activate(GtkApplication *app, gpointer user) {
    Ui *ui = user;
    (void)app;
    single_window_attach(ui);
    if (!ui->started) {
        ui->started = 1;
        ui->volume_sent = ui->cfg->volume;
        ui->audio_sent = ui->cfg->audio_pi;
        ui->bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
        if (ui->bus != NULL) {
            ui->action_sub = g_dbus_connection_signal_subscribe(
                ui->bus, NULL, "org.freedesktop.Notifications", "ActionInvoked", "/org/freedesktop/Notifications", NULL,
                G_DBUS_SIGNAL_FLAGS_NONE, on_notify_action, ui, NULL);
        }
        build_main(ui);
        connect_choice_open(ui);
        ui->worker = g_thread_new("sim7600", worker_main, ui);
        g_timeout_add(80, ui_tick, ui);
    }
    present_main(ui);
}

char g_file_port[64];
int g_file_baud;
int g_have_file_modem;

void app_note_file_modem(const char *port, int baud) {
    sim_copy(g_file_port, sizeof g_file_port, port != NULL ? port : "");
    g_file_baud = baud;
    g_have_file_modem = 1;
}

#if !GLIB_CHECK_VERSION(2, 74, 0)
#define G_APPLICATION_DEFAULT_FLAGS G_APPLICATION_FLAGS_NONE
#endif

int app_run(int argc, char **argv, session *sess, app_config *cfg, const platform *io) {
    Ui *ui = g_new0(Ui, 1);
    int status;
    ui->sess = NULL;
    (void)sess;
    ui->cfg = cfg;
    ui->io = io;
    ui->volume_sent = cfg->volume;
    ui->audio_sent = cfg->audio_pi;
    ui->pin_left_ui = -1;
    ui->puk_left_ui = -1;
    g_mutex_init(&ui->req_mu);
    g_mutex_init(&ui->model_mu);
    ui->app = gtk_application_new("io.github.jaredslt.Sim7600Messenger", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(ui->app, "activate", G_CALLBACK(on_activate), ui);
    status = g_application_run(G_APPLICATION(ui->app), argc, argv);
    if (ui->worker != NULL) {
        g_thread_join(ui->worker);
    }
    if (g_have_file_modem) {
        sim_copy(cfg->port, sizeof cfg->port, g_file_port);
        cfg->baud = g_file_baud;
    }
    if (config_save(cfg, io) != SIM_OK) {
        fprintf(stderr, "Could not save the configuration\n");
    }
    messenger_client_free(ui->client);
    tray_detach();
    if (ui->bus != NULL && ui->action_sub != 0) {
        g_dbus_connection_signal_unsubscribe(ui->bus, ui->action_sub);
    }
    if (ui->bus != NULL) {
        g_object_unref(ui->bus);
    }
    g_object_unref(ui->app);
    g_free(ui->http_show);
    g_free(ui->http_file);
    g_free(ui->sock_text);
    g_mutex_clear(&ui->req_mu);
    g_mutex_clear(&ui->model_mu);
    g_free(ui);
    return status;
}
