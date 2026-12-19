#define _GNU_SOURCE

#include "app_internal.h"

static GtkWidget *set_vm_local;
static GtkWidget *set_ring_seconds;

void single_window_attach(void *ui);
int window_is_single(const Ui *ui);
void window_show_page(Ui *ui, const char *name);
void window_set_page(Ui *ui, const char *name, GtkWidget *child);
void refresh_forward_owners(Ui *ui);

static void on_vm_local(GtkSwitch *sw, GParamSpec *pspec, gpointer user) {
    Ui *ui = user;
    (void)pspec;
    if (ui->handset_hold) {
        return;
    }
    g_mutex_lock(&ui->req_mu);
    ui->cfg->voicemail_local = gtk_switch_get_active(sw) ? 1 : 0;
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
    refresh_forward_owners(ui);
}

static void on_ring_seconds(GtkSpinButton *spin, gpointer user) {
    Ui *ui = user;
    g_mutex_lock(&ui->req_mu);
    ui->cfg->ring_seconds = gtk_spin_button_get_value_as_int(spin);
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
}

static void on_volume(GtkRange *range, gpointer user) {
    Ui *ui = user;
    sim_request req;
    int volume = (int)gtk_range_get_value(range);
    if (volume < 0) {
        volume = 0;
    }
    if (volume > 5) {
        volume = 5;
    }
    if (volume == ui->volume_sent) {
        return;
    }
    ui->volume_sent = volume;
    g_mutex_lock(&ui->req_mu);
    ui->cfg->volume = volume;
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
    req = req_kind(REQ_VOLUME);
    req.n1 = volume;
    push_req(ui, &req);
}

#define AUDIO_CHOICES 48

typedef struct {
    int n;
    char id[AUDIO_CHOICES + 1][128];
} AudioIds;

static const char *audio_choice_id(GtkWidget *drop, guint index) {
    AudioIds *ids;
    if (drop == NULL) {
        return "";
    }
    ids = g_object_get_data(G_OBJECT(drop), "audio-ids");
    if (ids == NULL || index >= (guint)ids->n) {
        return "";
    }
    return ids->id[index];
}

static void copy_choice(char *dst, size_t n, GtkWidget *drop) {
    guint sel;
    if (drop == NULL || dst == NULL || n == 0) {
        return;
    }
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(drop));
    if (sel == GTK_INVALID_LIST_POSITION) {
        return;
    }
    sim_copy(dst, n, audio_choice_id(drop, sel));
}

static void queue_audio(Ui *ui) {
    sim_request req;
    char play[128];
    char cap[128];
    int use_pi;
    g_mutex_lock(&ui->req_mu);
    use_pi = ui->cfg->audio_pi;
    sim_copy(play, sizeof play, ui->cfg->playback);
    sim_copy(cap, sizeof cap, ui->cfg->capture);
    ui->audio_sent = use_pi;
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
    req = req_kind(REQ_AUDIO);
    req.n1 = use_pi;
    sim_copy(req.text, sizeof req.text, play[0] == '\0' ? "-" : play);
    sim_copy(req.extra, sizeof req.extra, cap[0] == '\0' ? "-" : cap);
    push_req(ui, &req);
}

static void fill_device_drop(Ui *ui, GtkWidget *drop, int capture, const char *saved) {
    char ids[AUDIO_CHOICES + 1][128];
    char labels[AUDIO_CHOICES + 1][128];
    int count = 0;
    int i;
    int select = 0;
    int found = 0;
    AudioIds *choices;
    GtkStringList *model;
    if (ui->io != NULL && ui->io->audio_devices != NULL) {
        if (ui->io->audio_devices(ui->io->ctx, capture, ids, labels, AUDIO_CHOICES, &count) != 0) {
            count = 0;
        }
    }
    if (count < 1) {
        ids[0][0] = '\0';
        sim_copy(labels[0], sizeof labels[0], "System default");
        count = 1;
    }
    if (count > AUDIO_CHOICES + 1) {
        count = AUDIO_CHOICES + 1;
    }
    if (saved != NULL && saved[0] != '\0') {
        for (i = 0; i < count; i++) {
            if (sim_eq(ids[i], saved)) {
                found = 1;
                select = i;
                break;
            }
        }
        if (!found && count < AUDIO_CHOICES + 1) {
            sim_copy(ids[count], sizeof ids[count], saved);
            sim_copy(labels[count], sizeof labels[count], saved);
            select = count;
            count++;
        }
    } else {
        for (i = 0; i < count; i++) {
            if (ids[i][0] == '\0') {
                select = i;
                break;
            }
        }
    }
    choices = g_new0(AudioIds, 1);
    choices->n = count;
    model = gtk_string_list_new(NULL);
    for (i = 0; i < count; i++) {
        sim_copy(choices->id[i], sizeof choices->id[i], ids[i]);
        gtk_string_list_append(model, labels[i]);
    }
    g_object_set_data_full(G_OBJECT(drop), "audio-ids", choices, g_free);
    gtk_drop_down_set_model(GTK_DROP_DOWN(drop), G_LIST_MODEL(model));
    g_object_unref(model);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(drop), (guint)select);
}

static void refresh_audio_choices(Ui *ui) {
    char play[128];
    char cap[128];
    int use_pi;
    if (ui->set_playback == NULL || ui->set_capture == NULL) {
        return;
    }
    g_mutex_lock(&ui->req_mu);
    use_pi = ui->cfg->audio_pi;
    sim_copy(play, sizeof play, ui->cfg->playback);
    sim_copy(cap, sizeof cap, ui->cfg->capture);
    g_mutex_unlock(&ui->req_mu);
    ui->audio_filling = 1;
    gtk_check_button_set_active(GTK_CHECK_BUTTON(use_pi ? ui->set_audio_pi : ui->set_audio_hat), TRUE);
    fill_device_drop(ui, ui->set_playback, 0, play);
    fill_device_drop(ui, ui->set_capture, 1, cap);
    ui->audio_sent = use_pi;
    ui->audio_filling = 0;
}

static void on_audio_device(GtkDropDown *drop, GParamSpec *pspec, gpointer user) {
    Ui *ui = user;
    guint sel;
    const char *id;
    int capture;
    (void)pspec;
    if (ui->audio_filling) {
        return;
    }
    sel = gtk_drop_down_get_selected(drop);
    if (sel == GTK_INVALID_LIST_POSITION) {
        return;
    }
    id = audio_choice_id(GTK_WIDGET(drop), sel);
    capture = GTK_WIDGET(drop) == ui->set_capture;
    g_mutex_lock(&ui->req_mu);
    if (capture) {
        sim_copy(ui->cfg->capture, sizeof ui->cfg->capture, id);
    } else {
        sim_copy(ui->cfg->playback, sizeof ui->cfg->playback, id);
    }
    g_mutex_unlock(&ui->req_mu);
    queue_audio(ui);
}

static void on_audio(GtkCheckButton *button, gpointer user) {
    Ui *ui = user;
    int use_pi;
    if (ui->audio_filling || !gtk_check_button_get_active(button)) {
        return;
    }
    use_pi = button == GTK_CHECK_BUTTON(ui->set_audio_pi) ? 1 : 0;
    if (use_pi == ui->audio_sent) {
        return;
    }
    g_mutex_lock(&ui->req_mu);
    ui->cfg->audio_pi = use_pi;
    ui->cfg->audio_chosen = 1;
    g_mutex_unlock(&ui->req_mu);
    queue_audio(ui);
}

static void on_apply_settings(GtkButton *button, gpointer user) {
    Ui *ui = user;
    const char *port = editable_text(ui->set_port);
    const char *gnss = editable_text(ui->set_gnss);
    const char *pcm = editable_text(ui->set_pcm);
    (void)button;
    if (!entry_fits(port, sizeof ui->cfg->port) || !entry_fits(gnss, sizeof ui->cfg->gnss_port) ||
        !entry_fits(pcm, sizeof ui->cfg->pcm_port)) {
        show_notice(ui, "invalid port");
        return;
    }
    if (ui->set_mailbox != NULL && !entry_fits(editable_text(ui->set_mailbox), sizeof ui->cfg->mailbox)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    if (ui->set_mmsc != NULL && !entry_fits(editable_text(ui->set_mmsc), sizeof ui->cfg->mmsc)) {
        show_notice(ui, "Set the MMSC address in Settings");
        return;
    }
    if (ui->set_mms_proxy != NULL &&
        (!entry_fits(editable_text(ui->set_mms_proxy), sizeof ui->cfg->mms_proxy) ||
         !mms_proxy_ok(editable_text(ui->set_mms_proxy)))) {
        show_notice(ui, "MMS proxy is not valid");
        return;
    }
    g_mutex_lock(&ui->req_mu);
    {
        char new_port[64];
        int new_baud = spin_value(ui->set_baud);
        sim_copy(new_port, sizeof new_port, editable_text(ui->set_port));
        if (!g_have_file_modem || !sim_eq(new_port, g_file_port)) {
            sim_copy(ui->cfg->port, sizeof ui->cfg->port, new_port);
        }
        if (!g_have_file_modem || new_baud != g_file_baud) {
            ui->cfg->baud = new_baud;
        }
        sim_copy(g_file_port, sizeof g_file_port, new_port);
        g_file_baud = new_baud;
        g_have_file_modem = 1;
    }
    copy_entry(ui->cfg->gnss_port, sizeof ui->cfg->gnss_port, ui->set_gnss);
    copy_entry(ui->cfg->pcm_port, sizeof ui->cfg->pcm_port, ui->set_pcm);
    copy_entry(ui->cfg->apn, sizeof ui->cfg->apn, ui->set_apn);
    copy_entry(ui->cfg->apn_user, sizeof ui->cfg->apn_user, ui->set_apn_user);
    copy_entry(ui->cfg->apn_password, sizeof ui->cfg->apn_password, ui->set_apn_password);
    ui->cfg->apn_auth = selected_index(ui->set_auth, 2);
    ui->cfg->route = selected_index(ui->set_route, 2);
    ui->cfg->quit_hangup = selected_index(ui->set_quit, 1);
    copy_entry(ui->cfg->ftp_host, sizeof ui->cfg->ftp_host, ui->set_ftp_host);
    copy_entry(ui->cfg->ftp_user, sizeof ui->cfg->ftp_user, ui->set_ftp_user);
    copy_entry(ui->cfg->ftp_password, sizeof ui->cfg->ftp_password, ui->set_ftp_password);
    ui->cfg->ftp_port = spin_value(ui->set_ftp_port);
    copy_entry(ui->cfg->mail_smtp, sizeof ui->cfg->mail_smtp, ui->set_smtp);
    ui->cfg->mail_smtp_port = spin_value(ui->set_smtp_port);
    copy_entry(ui->cfg->mail_user, sizeof ui->cfg->mail_user, ui->set_mail_user);
    copy_entry(ui->cfg->mail_password, sizeof ui->cfg->mail_password, ui->set_mail_password);
    copy_entry(ui->cfg->mail_from, sizeof ui->cfg->mail_from, ui->set_from);
    copy_entry(ui->cfg->mail_pop, sizeof ui->cfg->mail_pop, ui->set_pop);
    ui->cfg->mail_pop_port = spin_value(ui->set_pop_port);
    ui->cfg->mail_ssl = selected_index(ui->set_ssl, 2);
    copy_entry(ui->cfg->tls_ca, sizeof ui->cfg->tls_ca, ui->set_ca);
    copy_entry(ui->cfg->tls_cert, sizeof ui->cfg->tls_cert, ui->set_cert);
    copy_entry(ui->cfg->tls_key, sizeof ui->cfg->tls_key, ui->set_key);
    ui->cfg->volume = (int)gtk_range_get_value(GTK_RANGE(ui->set_volume));
    if (ui->set_mailbox != NULL) {
        copy_entry(ui->cfg->mailbox, sizeof ui->cfg->mailbox, ui->set_mailbox);
    }
    if (ui->set_mmsc != NULL) {
        copy_entry(ui->cfg->mmsc, sizeof ui->cfg->mmsc, ui->set_mmsc);
    }
    if (ui->set_mms_proxy != NULL) {
        copy_entry(ui->cfg->mms_proxy, sizeof ui->cfg->mms_proxy, ui->set_mms_proxy);
    }
    if (set_vm_local != NULL) {
        ui->cfg->voicemail_local = gtk_switch_get_active(GTK_SWITCH(set_vm_local)) ? 1 : 0;
    }
    if (set_ring_seconds != NULL) {
        ui->cfg->ring_seconds = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(set_ring_seconds));
    }
    ui->cfg->audio_pi = gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->set_audio_pi)) ? 1 : 0;
    copy_choice(ui->cfg->playback, sizeof ui->cfg->playback, ui->set_playback);
    copy_choice(ui->cfg->capture, sizeof ui->cfg->capture, ui->set_capture);
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
    refresh_forward_owners(ui);
    show_notice(ui, "Settings saved for this session. Port changes apply on the next connection.");
}

int network_index(int mode) {
    if (mode == 2) {
        return 0;
    }
    if (mode == 38) {
        return 1;
    }
    if (mode == 14) {
        return 2;
    }
    if (mode == 13) {
        return 3;
    }
    return -1;
}

static int network_mode_from(guint sel) {
    if (sel == 0) {
        return 2;
    }
    if (sel == 1) {
        return 38;
    }
    if (sel == 2) {
        return 14;
    }
    if (sel == 3) {
        return 13;
    }
    return -1;
}

static int operator_digits(const char *text) {
    size_t i;
    size_t n;
    if (text == NULL) {
        return 0;
    }
    n = strlen(text);
    if (n != 5 && n != 6) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
    }
    return 1;
}

static void on_airplane(GtkSwitch *sw, GParamSpec *pspec, gpointer user) {
    Ui *ui = user;
    (void)pspec;
    if (ui->handset_hold) {
        return;
    }
    send_n1(ui, REQ_AIRPLANE, gtk_switch_get_active(sw) ? 1 : 0);
}

static void on_network_mode(GtkDropDown *drop, GParamSpec *pspec, gpointer user) {
    Ui *ui = user;
    int mode;
    (void)pspec;
    if (ui->handset_hold) {
        return;
    }
    mode = network_mode_from(gtk_drop_down_get_selected(drop));
    if (mode < 0) {
        return;
    }
    send_n1(ui, REQ_NETWORK, mode);
}

static void on_this_network(GtkButton *button, gpointer user) {
    Ui *ui = user;
    const char *text;
    sim_request req;
    (void)button;
    if (ui->set_operator == NULL) {
        return;
    }
    text = editable_text(ui->set_operator);
    if (!operator_digits(text)) {
        show_notice(ui, "Enter 5 or 6 digits");
        return;
    }
    req = req_kind(REQ_OPERATOR);
    sim_copy(req.text, sizeof req.text, text);
    push_req(ui, &req);
}

static void on_operator_auto(GtkButton *button, gpointer user) {
    sim_request req;
    (void)button;
    req = req_kind(REQ_OPERATOR);
    push_req(user, &req);
}

void show_settings(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    const char *nets[] = {"Automatic", "LTE", "3G", "2G", NULL};
    single_window_attach(ui);
    const char *auth[] = {"None", "PAP", "CHAP", NULL};
    const char *routes[] = {"LAN preferred", "LTE preferred", "Never default", NULL};
    const char *quits[] = {"Leave the link", "Hang up", NULL};
    const char *ssl_modes[] = {"None", "SSL", "STARTTLS", NULL};
    (void)action;
    (void)param;
    if (ui->settings_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *apply = gtk_button_new_with_label("Apply");
        ui->set_baud = gtk_spin_button_new_with_range(300, 4000000, 1);
        ui->set_port = gtk_entry_new();
        ui->set_gnss = gtk_entry_new();
        ui->set_pcm = gtk_entry_new();
        ui->set_audio_hat = gtk_check_button_new_with_label("Headset jack");
        ui->set_audio_pi = gtk_check_button_new_with_label("This computer");
        ui->set_playback = gtk_drop_down_new(NULL, NULL);
        ui->set_capture = gtk_drop_down_new(NULL, NULL);
        ui->set_volume = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 5, 1);
        ui->set_apn = gtk_entry_new();
        ui->set_apn_user = gtk_entry_new();
        ui->set_apn_password = secret_entry();
        ui->set_auth = gtk_drop_down_new_from_strings(auth);
        ui->set_route = gtk_drop_down_new_from_strings(routes);
        ui->set_quit = gtk_drop_down_new_from_strings(quits);
        ui->set_ftp_host = gtk_entry_new();
        ui->set_ftp_user = gtk_entry_new();
        ui->set_ftp_password = secret_entry();
        ui->set_ftp_port = gtk_spin_button_new_with_range(1, 65535, 1);
        ui->set_smtp = gtk_entry_new();
        ui->set_smtp_port = gtk_spin_button_new_with_range(1, 65535, 1);
        ui->set_mail_user = gtk_entry_new();
        ui->set_mail_password = secret_entry();
        ui->set_from = gtk_entry_new();
        ui->set_pop = gtk_entry_new();
        ui->set_pop_port = gtk_spin_button_new_with_range(1, 65535, 1);
        ui->set_ssl = gtk_drop_down_new_from_strings(ssl_modes);
        ui->set_ca = gtk_entry_new();
        ui->set_cert = gtk_entry_new();
        ui->set_key = gtk_entry_new();
        ui->set_mailbox = gtk_entry_new();
        set_vm_local = gtk_switch_new();
        set_ring_seconds = gtk_spin_button_new_with_range(5, 45, 1);
        ui->set_mmsc = gtk_entry_new();
        ui->set_mms_proxy = gtk_entry_new();
        ui->set_airplane = gtk_switch_new();
        ui->set_network = gtk_drop_down_new_from_strings(nets);
        ui->set_cell = gtk_label_new("");
        ui->set_operator = gtk_entry_new();
        gtk_check_button_set_group(GTK_CHECK_BUTTON(ui->set_audio_pi), GTK_CHECK_BUTTON(ui->set_audio_hat));
        gtk_scale_set_digits(GTK_SCALE(ui->set_volume), 0);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->set_baud), g_have_file_modem ? g_file_baud : ui->cfg->baud);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_port), g_have_file_modem ? g_file_port : ui->cfg->port);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_gnss), ui->cfg->gnss_port);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_pcm), ui->cfg->pcm_port);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(ui->cfg->audio_pi ? ui->set_audio_pi : ui->set_audio_hat), TRUE);
        gtk_range_set_value(GTK_RANGE(ui->set_volume), ui->cfg->volume);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_apn), ui->cfg->apn);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_apn_user), ui->cfg->apn_user);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_apn_password), ui->cfg->apn_password);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_auth), (guint)ui->cfg->apn_auth);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_route), (guint)ui->cfg->route);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_quit), (guint)ui->cfg->quit_hangup);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_ftp_host), ui->cfg->ftp_host);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_ftp_user), ui->cfg->ftp_user);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_ftp_password), ui->cfg->ftp_password);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->set_ftp_port), ui->cfg->ftp_port);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_smtp), ui->cfg->mail_smtp);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->set_smtp_port), ui->cfg->mail_smtp_port);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mail_user), ui->cfg->mail_user);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mail_password), ui->cfg->mail_password);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_from), ui->cfg->mail_from);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_pop), ui->cfg->mail_pop);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->set_pop_port), ui->cfg->mail_pop_port);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_ssl),
                                   (guint)(ui->cfg->mail_ssl >= 0 && ui->cfg->mail_ssl <= 2 ? ui->cfg->mail_ssl : 1));
        gtk_editable_set_text(GTK_EDITABLE(ui->set_ca), ui->cfg->tls_ca);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_cert), ui->cfg->tls_cert);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_key), ui->cfg->tls_key);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->set_mailbox), "Carrier mailbox number");
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mailbox), ui->cfg->mailbox);
        ui->handset_hold = 1;
        gtk_switch_set_active(GTK_SWITCH(set_vm_local), voicemail_local_on(ui->cfg));
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(set_ring_seconds), voicemail_ring_seconds(ui->cfg));
        ui->handset_hold = 0;
        g_signal_connect(set_vm_local, "notify::active", G_CALLBACK(on_vm_local), ui);
        g_signal_connect(set_ring_seconds, "value-changed", G_CALLBACK(on_ring_seconds), ui);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->set_mmsc), "http://mmsc");
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mmsc), ui->cfg->mmsc);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->set_mms_proxy), "host:port");
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mms_proxy), ui->cfg->mms_proxy);
        gtk_label_set_xalign(GTK_LABEL(ui->set_cell), 0);
        gtk_label_set_wrap(GTK_LABEL(ui->set_cell), TRUE);
        gtk_widget_set_hexpand(ui->set_cell, TRUE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->set_operator), "5 or 6 digits");
        g_signal_connect(ui->set_airplane, "notify::active", G_CALLBACK(on_airplane), ui);
        g_signal_connect(ui->set_network, "notify::selected", G_CALLBACK(on_network_mode), ui);
        g_signal_connect(ui->set_volume, "value-changed", G_CALLBACK(on_volume), ui);
        g_signal_connect(ui->set_audio_hat, "toggled", G_CALLBACK(on_audio), ui);
        g_signal_connect(ui->set_audio_pi, "toggled", G_CALLBACK(on_audio), ui);
        g_signal_connect(ui->set_playback, "notify::selected", G_CALLBACK(on_audio_device), ui);
        g_signal_connect(ui->set_capture, "notify::selected", G_CALLBACK(on_audio_device), ui);
        g_signal_connect(apply, "clicked", G_CALLBACK(on_apply_settings), ui);
        {
            GtkWidget *hand_body;
            GtkWidget *modem_body;
            GtkWidget *audio_body;
            GtkWidget *data_body;
            GtkWidget *accounts_body;
            GtkWidget *handset = section_frame("Handset", &hand_body);
            GtkWidget *modem = section_frame("Modem", &modem_body);
            GtkWidget *audio = section_frame("Audio", &audio_body);
            GtkWidget *data = section_frame("Data", &data_body);
            GtkWidget *accounts = section_frame("Accounts", &accounts_body);
            GtkWidget *this_net = gtk_button_new_with_label("This network");
            GtkWidget *auto_net = gtk_button_new_with_label("Automatic");
            GtkWidget *op_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
            g_signal_connect(this_net, "clicked", G_CALLBACK(on_this_network), ui);
            g_signal_connect(auto_net, "clicked", G_CALLBACK(on_operator_auto), ui);
            gtk_box_append(GTK_BOX(op_row), this_net);
            gtk_box_append(GTK_BOX(op_row), auto_net);
            gtk_box_append(GTK_BOX(hand_body), labeled("Airplane", ui->set_airplane));
            gtk_box_append(GTK_BOX(hand_body), labeled("Network", ui->set_network));
            gtk_box_append(GTK_BOX(hand_body), ui->set_cell);
            gtk_box_append(GTK_BOX(hand_body), ui->set_operator);
            gtk_box_append(GTK_BOX(hand_body), op_row);
            gtk_box_append(GTK_BOX(modem_body), gtk_label_new("Port changes apply on the next connection."));
            gtk_box_append(GTK_BOX(modem_body), labeled("Baud", ui->set_baud));
            gtk_box_append(GTK_BOX(modem_body), labeled("AT port", ui->set_port));
            gtk_box_append(GTK_BOX(modem_body), labeled("GNSS port", ui->set_gnss));
            gtk_box_append(GTK_BOX(modem_body), labeled("PCM port", ui->set_pcm));
            gtk_box_append(GTK_BOX(modem_body), labeled("Carrier mailbox", ui->set_mailbox));
            gtk_box_append(GTK_BOX(modem_body), labeled("Local voicemail", set_vm_local));
            gtk_box_append(GTK_BOX(modem_body), labeled("Ring seconds", set_ring_seconds));
            gtk_box_append(GTK_BOX(audio_body), ui->set_audio_hat);
            gtk_box_append(GTK_BOX(audio_body), ui->set_audio_pi);
            gtk_box_append(GTK_BOX(audio_body), labeled("Playback", ui->set_playback));
            gtk_box_append(GTK_BOX(audio_body), labeled("Microphone", ui->set_capture));
            gtk_box_append(GTK_BOX(audio_body), labeled("Volume", ui->set_volume));
            gtk_box_append(GTK_BOX(data_body), labeled("APN", ui->set_apn));
            gtk_box_append(GTK_BOX(data_body), labeled("APN user", ui->set_apn_user));
            gtk_box_append(GTK_BOX(data_body), labeled("APN password", ui->set_apn_password));
            gtk_box_append(GTK_BOX(data_body), labeled("Auth", ui->set_auth));
            gtk_box_append(GTK_BOX(data_body), labeled("Route", ui->set_route));
            gtk_box_append(GTK_BOX(data_body), labeled("On quit", ui->set_quit));
            gtk_box_append(GTK_BOX(data_body), labeled("MMSC", ui->set_mmsc));
            gtk_box_append(GTK_BOX(data_body), labeled("MMS proxy", ui->set_mms_proxy));
            gtk_box_append(GTK_BOX(accounts_body), labeled("FTP host", ui->set_ftp_host));
            gtk_box_append(GTK_BOX(accounts_body), labeled("FTP user", ui->set_ftp_user));
            gtk_box_append(GTK_BOX(accounts_body), labeled("FTP password", ui->set_ftp_password));
            gtk_box_append(GTK_BOX(accounts_body), labeled("FTP port", ui->set_ftp_port));
            gtk_box_append(GTK_BOX(accounts_body), labeled("SMTP", ui->set_smtp));
            gtk_box_append(GTK_BOX(accounts_body), labeled("SMTP port", ui->set_smtp_port));
            gtk_box_append(GTK_BOX(accounts_body), labeled("Mail user", ui->set_mail_user));
            gtk_box_append(GTK_BOX(accounts_body), labeled("Mail password", ui->set_mail_password));
            gtk_box_append(GTK_BOX(accounts_body), labeled("From", ui->set_from));
            gtk_box_append(GTK_BOX(accounts_body), labeled("POP3", ui->set_pop));
            gtk_box_append(GTK_BOX(accounts_body), labeled("POP3 port", ui->set_pop_port));
            gtk_box_append(GTK_BOX(accounts_body), labeled("Mail SSL", ui->set_ssl));
            gtk_box_append(GTK_BOX(accounts_body), tls_row(ui, "TLS CA", ui->set_ca, "tls-ca.pem"));
            gtk_box_append(GTK_BOX(accounts_body), tls_row(ui, "TLS cert", ui->set_cert, "tls-cert.pem"));
            gtk_box_append(GTK_BOX(accounts_body), tls_row(ui, "TLS key", ui->set_key, "tls-key.pem"));
            gtk_box_append(GTK_BOX(box), handset);
            gtk_box_append(GTK_BOX(box), modem);
            gtk_box_append(GTK_BOX(box), audio);
            gtk_box_append(GTK_BOX(box), data);
            gtk_box_append(GTK_BOX(box), accounts);
        }
        gtk_box_append(GTK_BOX(box), apply);
        refresh_audio_choices(ui);
        if (window_is_single(ui)) {
            window_set_page(ui, "settings", scrolled(box));
            ui->settings_window = ui->main_window;
        } else {
            remember_tool(ui, &ui->settings_window, "Settings", scrolled(box), 520, 640);
        }
    } else {
        refresh_audio_choices(ui);
        if (window_is_single(ui)) {
            window_show_page(ui, "settings");
        } else {
            gtk_window_present(GTK_WINDOW(ui->settings_window));
        }
    }
    {
        sim_request req = req_kind(REQ_HANDSET);
        push_req(ui, &req);
    }
}
