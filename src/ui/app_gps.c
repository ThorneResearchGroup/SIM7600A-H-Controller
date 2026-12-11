#define _GNU_SOURCE

#include "app_internal.h"

static void on_gps_start(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_GPS_START);
}

static void on_gps_stop(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_GPS_STOP);
}

void show_gps(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->gps_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *start = gtk_button_new_with_label("Start");
        GtkWidget *stop = gtk_button_new_with_label("Stop");
        ui->gps_label = gtk_label_new("No fix");
        gtk_label_set_xalign(GTK_LABEL(ui->gps_label), 0);
        g_signal_connect(start, "clicked", G_CALLBACK(on_gps_start), ui);
        g_signal_connect(stop, "clicked", G_CALLBACK(on_gps_stop), ui);
        gtk_box_append(GTK_BOX(box), start);
        gtk_box_append(GTK_BOX(box), stop);
        gtk_box_append(GTK_BOX(box), ui->gps_label);
        remember_tool(ui, &ui->gps_window, "GNSS", box, 360, 280);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->gps_window));
}
