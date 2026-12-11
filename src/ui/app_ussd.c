#define _GNU_SOURCE

#include "app_internal.h"

static void on_ussd_send(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_USSD);
    (void)button;
    sim_copy(req.text, sizeof req.text, editable_text(ui->ussd_entry));
    push_req(ui, &req);
}

static void on_ussd_cancel(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_USSD_CANCEL);
}

void show_ussd(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->ussd_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *send = gtk_button_new_with_label("Send");
        GtkWidget *cancel = gtk_button_new_with_label("Cancel");
        ui->ussd_entry = gtk_entry_new();
        ui->ussd_label = gtk_label_new("");
        gtk_label_set_wrap(GTK_LABEL(ui->ussd_label), TRUE);
        gtk_label_set_xalign(GTK_LABEL(ui->ussd_label), 0);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->ussd_entry), "*100#");
        g_signal_connect(send, "clicked", G_CALLBACK(on_ussd_send), ui);
        g_signal_connect(cancel, "clicked", G_CALLBACK(on_ussd_cancel), ui);
        gtk_box_append(GTK_BOX(box), ui->ussd_entry);
        gtk_box_append(GTK_BOX(box), send);
        gtk_box_append(GTK_BOX(box), cancel);
        gtk_box_append(GTK_BOX(box), ui->ussd_label);
        remember_tool(ui, &ui->ussd_window, "USSD", box, 360, 240);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->ussd_window));
}
