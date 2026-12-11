#define _GNU_SOURCE

#include "app_internal.h"

static void on_data_pi(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_DATA_UP);
    (void)button;
    req.n1 = 0;
    confirm_req(ui, GTK_WINDOW(ui->data_window), "This disconnects the other data mode. Continue?", &req);
}

static void on_data_internal(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_DATA_UP);
    (void)button;
    req.n1 = 1;
    confirm_req(ui, GTK_WINDOW(ui->data_window), "This disconnects the other data mode. Continue?", &req);
}

static void on_data_down(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_DATA_DOWN);
    (void)button;
    confirm_req(ui, GTK_WINDOW(ui->data_window), "Disconnect mobile data?", &req);
}

void show_data(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->data_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *pi = gtk_button_new_with_label("Pi internet");
        GtkWidget *internal = gtk_button_new_with_label("Modem stack");
        GtkWidget *down = gtk_button_new_with_label("Disconnect");
        ui->data_label = gtk_label_new("Data is down");
        gtk_label_set_xalign(GTK_LABEL(ui->data_label), 0);
        gtk_label_set_wrap(GTK_LABEL(ui->data_label), TRUE);
        g_signal_connect(pi, "clicked", G_CALLBACK(on_data_pi), ui);
        g_signal_connect(internal, "clicked", G_CALLBACK(on_data_internal), ui);
        g_signal_connect(down, "clicked", G_CALLBACK(on_data_down), ui);
        gtk_box_append(GTK_BOX(box), gtk_label_new("Change the APN in Settings, then Apply."));
        gtk_box_append(GTK_BOX(box), ui->data_label);
        gtk_box_append(GTK_BOX(box), pi);
        gtk_box_append(GTK_BOX(box), internal);
        gtk_box_append(GTK_BOX(box), down);
        remember_tool(ui, &ui->data_window, "Mobile data", box, 420, 320);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->data_window));
}
