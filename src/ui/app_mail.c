#define _GNU_SOURCE

#include "app_internal.h"

static void on_mail_send(GtkButton *button, gpointer user) {
    Ui *ui = user;
    char *body = buffer_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(ui->mail_body)));
    sim_request req = req_kind(REQ_MAIL_SEND);
    (void)button;
    if (body != NULL && strlen(body) >= SIM_BODY_MAX) {
        show_notice(ui, "Message body is too long");
        g_free(body);
        return;
    }
    sim_copy(req.extra, sizeof req.extra, editable_text(ui->mail_to));
    sim_copy(req.name, sizeof req.name, editable_text(ui->mail_subject));
    if (body != NULL) {
        sim_copy(req.text, sizeof req.text, body);
    }
    sim_copy(req.path, sizeof req.path, editable_text(ui->mail_attach));
    push_req(ui, &req);
    g_free(body);
}

static void on_mail_list(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_MAIL_LIST);
}

static void on_mail_read(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_MAIL_READ);
    (void)button;
    req.n1 = spin_value(ui->mail_index);
    push_req(ui, &req);
}

static void on_mail_delete(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_MAIL_DELETE);
    (void)button;
    req.n1 = spin_value(ui->mail_index);
    if (req.n1 <= 0) {
        show_notice(ui, "Message index is missing");
        return;
    }
    confirm_req(ui, GTK_WINDOW(ui->mail_window), "Delete this message from the server?", &req);
}

void show_mail(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->mail_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *send = gtk_button_new_with_label("Send");
        GtkWidget *list_b = gtk_button_new_with_label("List");
        GtkWidget *read_b = gtk_button_new_with_label("Read");
        GtkWidget *delete_b = gtk_button_new_with_label("Delete");
        ui->mail_to = gtk_entry_new();
        ui->mail_subject = gtk_entry_new();
        ui->mail_body = gtk_text_view_new();
        ui->mail_index = gtk_spin_button_new_with_range(1, 200, 1);
        ui->mail_view = view_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->mail_to), "To");
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->mail_subject), "Subject");
        gtk_widget_set_size_request(ui->mail_body, -1, 72);
        g_signal_connect(send, "clicked", G_CALLBACK(on_mail_send), ui);
        g_signal_connect(list_b, "clicked", G_CALLBACK(on_mail_list), ui);
        g_signal_connect(read_b, "clicked", G_CALLBACK(on_mail_read), ui);
        g_signal_connect(delete_b, "clicked", G_CALLBACK(on_mail_delete), ui);
        gtk_box_append(GTK_BOX(box), gtk_label_new("SMTP and POP3 settings are in Settings. Attachments are capped at 5 MiB."));
        gtk_box_append(GTK_BOX(box), ui->mail_to);
        gtk_box_append(GTK_BOX(box), ui->mail_subject);
        gtk_box_append(GTK_BOX(box), ui->mail_body);
        gtk_box_append(GTK_BOX(box), path_row(ui, "Attachment", &ui->mail_attach));
        gtk_box_append(GTK_BOX(box), send);
        gtk_box_append(GTK_BOX(box), labeled("Index", ui->mail_index));
        gtk_box_append(GTK_BOX(row), list_b);
        gtk_box_append(GTK_BOX(row), read_b);
        gtk_box_append(GTK_BOX(row), delete_b);
        gtk_box_append(GTK_BOX(box), row);
        gtk_box_append(GTK_BOX(box), scrolled(ui->mail_view));
        remember_tool(ui, &ui->mail_window, "Mail", box, 520, 560);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->mail_window));
}
