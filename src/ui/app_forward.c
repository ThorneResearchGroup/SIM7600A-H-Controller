#define _GNU_SOURCE

#include "app_internal.h"

void query_forwards(Ui *ui) {
    int reason;
    for (reason = 0; reason < 3; reason++) {
        sim_request req = req_kind(REQ_FORWARD);
        req.n1 = reason;
        req.n2 = 2;
        push_req(ui, &req);
    }
}

static void on_forward_on(GtkButton *button, gpointer user) {
    Ui *ui = user;
    int reason = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "reason"));
    char number[SIM_NUM_MAX];
    sim_request req;
    if (reason < 0 || reason > 2 || ui->fwd_entry[reason] == NULL) {
        return;
    }
    if (!normalize_number(editable_text(ui->fwd_entry[reason]), number, sizeof number)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    req = req_kind(REQ_FORWARD);
    req.n1 = reason;
    req.n2 = 3;
    sim_copy(req.text, sizeof req.text, number);
    push_req(ui, &req);
}

static void on_forward_off(GtkButton *button, gpointer user) {
    Ui *ui = user;
    int reason = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "reason"));
    sim_request req;
    if (reason < 0 || reason > 2) {
        return;
    }
    req = req_kind(REQ_FORWARD);
    req.n1 = reason;
    req.n2 = 0;
    push_req(ui, &req);
}

static void on_barring(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req;
    int facility = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "facility"));
    int mode = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "mode"));
    if (ui->barring_pass == NULL) {
        return;
    }
    req = req_kind(REQ_BARRING);
    req.n1 = facility;
    req.n2 = mode;
    sim_copy(req.text, sizeof req.text, editable_text(ui->barring_pass));
    gtk_editable_set_text(GTK_EDITABLE(ui->barring_pass), "");
    push_req(ui, &req);
}

void on_caller_id(GtkButton *button, gpointer user) {
    int n = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "n"));
    send_n1(user, REQ_CALLER_ID, n);
}

void on_call_waiting_svc(GtkButton *button, gpointer user) {
    int on = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "on"));
    (void)button;
    send_n1(user, REQ_CALL_WAITING, on);
}

void on_mailbox(GtkButton *button, gpointer user) {
    Ui *ui = user;
    char saved[SIM_NUM_MAX];
    char number[SIM_NUM_MAX];
    sim_request req;
    (void)button;
    g_mutex_lock(&ui->req_mu);
    sim_copy(saved, sizeof saved, ui->cfg->mailbox);
    g_mutex_unlock(&ui->req_mu);
    if (saved[0] == '\0') {
        show_notice(ui, "Set the mailbox number in Settings");
        return;
    }
    if (!normalize_number(saved, number, sizeof number)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    req = req_kind(REQ_DIAL);
    sim_copy(req.text, sizeof req.text, number);
    push_req(ui, &req);
    present_call(ui);
}

void add_forward_row(Ui *ui, GtkWidget *box, int reason, const char *title) {
    GtkWidget *on = gtk_button_new_with_label("On");
    GtkWidget *off = gtk_button_new_with_label("Off");
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ui->fwd_entry[reason] = gtk_entry_new();
    ui->fwd_label[reason] = gtk_label_new("");
    gtk_entry_set_placeholder_text(GTK_ENTRY(ui->fwd_entry[reason]), "Number");
    gtk_label_set_xalign(GTK_LABEL(ui->fwd_label[reason]), 0);
    gtk_label_set_wrap(GTK_LABEL(ui->fwd_label[reason]), TRUE);
    g_object_set_data(G_OBJECT(on), "reason", GINT_TO_POINTER(reason));
    g_object_set_data(G_OBJECT(off), "reason", GINT_TO_POINTER(reason));
    g_signal_connect(on, "clicked", G_CALLBACK(on_forward_on), ui);
    g_signal_connect(off, "clicked", G_CALLBACK(on_forward_off), ui);
    gtk_box_append(GTK_BOX(row), on);
    gtk_box_append(GTK_BOX(row), off);
    gtk_box_append(GTK_BOX(box), gtk_label_new(title));
    gtk_box_append(GTK_BOX(box), ui->fwd_entry[reason]);
    gtk_box_append(GTK_BOX(box), row);
    gtk_box_append(GTK_BOX(box), ui->fwd_label[reason]);
}

void add_barring_row(Ui *ui, GtkWidget *box, const char *title, int facility) {
    GtkWidget *on = gtk_button_new_with_label("On");
    GtkWidget *off = gtk_button_new_with_label("Off");
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    g_object_set_data(G_OBJECT(on), "facility", GINT_TO_POINTER(facility));
    g_object_set_data(G_OBJECT(off), "facility", GINT_TO_POINTER(facility));
    g_object_set_data(G_OBJECT(on), "mode", GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(off), "mode", GINT_TO_POINTER(0));
    g_signal_connect(on, "clicked", G_CALLBACK(on_barring), ui);
    g_signal_connect(off, "clicked", G_CALLBACK(on_barring), ui);
    gtk_box_append(GTK_BOX(row), on);
    gtk_box_append(GTK_BOX(row), off);
    gtk_box_append(GTK_BOX(box), gtk_label_new(title));
    gtk_box_append(GTK_BOX(box), row);
}

void add_choice_button(GtkWidget *row, Ui *ui, const char *label, const char *key, int value, GCallback cb) {
    GtkWidget *button = gtk_button_new_with_label(label);
    g_object_set_data(G_OBJECT(button), key, GINT_TO_POINTER(value));
    g_signal_connect(button, "clicked", cb, ui);
    gtk_box_append(GTK_BOX(row), button);
}

void on_dial_clicked(GtkButton *button, gpointer user) {
    Ui *ui = user;
    char number[SIM_NUM_MAX];
    sim_request req;
    (void)button;
    if (!normalize_number(editable_text(ui->dial_entry), number, sizeof number)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    req = req_kind(REQ_DIAL);
    sim_copy(req.text, sizeof req.text, number);
    push_req(ui, &req);
    present_call(ui);
}

void on_pin_button(GtkButton *button, gpointer user) {
    Ui *ui = user;
    (void)button;
    if (ui->need_puk) {
        show_puk(ui, ui->puk_left_ui);
    } else {
        show_pin(ui, ui->pin_left_ui);
    }
}
