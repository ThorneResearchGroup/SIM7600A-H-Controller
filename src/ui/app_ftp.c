#define _GNU_SOURCE

#include "app_internal.h"

static void ftp_go(Ui *ui, int action) {
    sim_request req = req_kind(REQ_FTP);
    char note[320];
    req.n1 = action;
    req.n2 = gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->ftp_active)) ? 1 : 0;
    sim_copy(req.extra, sizeof req.extra, editable_text(ui->ftp_remote));
    sim_copy(req.path, sizeof req.path, editable_text(ui->ftp_local));
    if (action == FTP_LIST) {
        push_req(ui, &req);
        return;
    }
    sim_copy(note, sizeof note, "Resume from the local file, or overwrite?");
    if (req.n2) {
        sim_fmt(note, sizeof note, "Resume from the local file, or overwrite?\n%s", ftp_active_note());
    }
    confirm_box(ui, GTK_WINDOW(ui->ftp_window), note, &req, 1);
}

static void on_ftp_list(GtkButton *button, gpointer user) {
    (void)button;
    ftp_go(user, FTP_LIST);
}

static void on_ftp_get(GtkButton *button, gpointer user) {
    (void)button;
    ftp_go(user, FTP_GET);
}

static void on_ftp_put(GtkButton *button, gpointer user) {
    (void)button;
    ftp_go(user, FTP_PUT);
}

static void on_ftp_active(GtkCheckButton *button, gpointer user) {
    Ui *ui = user;
    gtk_label_set_text(GTK_LABEL(ui->ftp_note), gtk_check_button_get_active(button) ? ftp_active_note() : "");
}

void show_ftp(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->ftp_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *list_b = gtk_button_new_with_label("List");
        GtkWidget *get_b = gtk_button_new_with_label("Get");
        GtkWidget *put_b = gtk_button_new_with_label("Put");
        ui->ftp_remote = gtk_entry_new();
        ui->ftp_active = gtk_check_button_new_with_label("Active mode");
        ui->ftp_note = gtk_label_new("");
        ui->ftp_view = view_new();
        gtk_label_set_wrap(GTK_LABEL(ui->ftp_note), TRUE);
        gtk_label_set_xalign(GTK_LABEL(ui->ftp_note), 0);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->ftp_remote), "Remote path");
        g_signal_connect(ui->ftp_active, "toggled", G_CALLBACK(on_ftp_active), ui);
        g_signal_connect(list_b, "clicked", G_CALLBACK(on_ftp_list), ui);
        g_signal_connect(get_b, "clicked", G_CALLBACK(on_ftp_get), ui);
        g_signal_connect(put_b, "clicked", G_CALLBACK(on_ftp_put), ui);
        gtk_box_append(GTK_BOX(box), gtk_label_new("FTP host, user, and password are in Settings."));
        gtk_box_append(GTK_BOX(box), ui->ftp_remote);
        gtk_box_append(GTK_BOX(box), path_row(ui, "Local", &ui->ftp_local));
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->ftp_local), "Local path");
        gtk_box_append(GTK_BOX(box), ui->ftp_active);
        gtk_box_append(GTK_BOX(box), ui->ftp_note);
        gtk_box_append(GTK_BOX(row), list_b);
        gtk_box_append(GTK_BOX(row), get_b);
        gtk_box_append(GTK_BOX(row), put_b);
        gtk_box_append(GTK_BOX(box), row);
        gtk_box_append(GTK_BOX(box), scrolled(ui->ftp_view));
        remember_tool(ui, &ui->ftp_window, "FTP", box, 480, 420);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->ftp_window));
}
