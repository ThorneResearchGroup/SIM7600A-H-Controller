#define _GNU_SOURCE

#include "app_internal.h"

int spin_value(GtkWidget *spin) {
    return gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spin));
}

static void socket_flags(Ui *ui, sim_request *req) {
    req->n1 = spin_value(ui->sock_link);
    req->n2 = spin_value(ui->sock_port);
    req->n3 = 0;
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->sock_udp))) {
        req->n3 |= SOCKF_UDP;
    }
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->sock_tls))) {
        req->n3 |= SOCKF_TLS;
    }
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->sock_verify_off))) {
        req->n3 |= SOCKF_VERIFY_OFF;
    }
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->sock_transparent))) {
        req->n3 |= SOCKF_TRANSPARENT;
    }
    sim_copy(req->extra, sizeof req->extra, editable_text(ui->sock_host));
    sim_copy(req->path, sizeof req->path, editable_text(ui->sock_ca));
}

static void on_sock_open(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_SOCKET_OPEN);
    (void)button;
    socket_flags(ui, &req);
    push_req(ui, &req);
}

static void on_sock_listen(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_SOCKET_LISTEN);
    (void)button;
    socket_flags(ui, &req);
    req.n3 |= SOCKF_LISTEN;
    push_req(ui, &req);
}

static void on_sock_send(GtkButton *button, gpointer user) {
    Ui *ui = user;
    char *text = buffer_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(ui->sock_send)));
    sim_request req = req_kind(REQ_SOCKET_SEND);
    (void)button;
    if (text == NULL || text[0] == '\0') {
        g_free(text);
        return;
    }
    if (strlen(text) >= SIM_BODY_MAX) {
        show_notice(ui, "Send data is too long");
        g_free(text);
        return;
    }
    req.n1 = spin_value(ui->sock_link);
    req.n2 = gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->sock_hex)) ? 1 : 0;
    sim_copy(req.text, sizeof req.text, text);
    push_req(ui, &req);
    g_free(text);
}

static void on_sock_close(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_SOCKET_CLOSE);
    (void)button;
    req.n1 = spin_value(ui->sock_link);
    push_req(ui, &req);
}

static void on_sock_escape(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_SOCKET_ESCAPE);
}

static void on_tls_toggled(GtkCheckButton *button, gpointer user) {
    Ui *ui = user;
    gtk_widget_set_visible(ui->sock_tls_note, gtk_check_button_get_active(button));
}

void show_sockets(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->sock_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *open_b = gtk_button_new_with_label("Open");
        GtkWidget *listen_b = gtk_button_new_with_label("Listen");
        GtkWidget *send_b = gtk_button_new_with_label("Send");
        GtkWidget *close_b = gtk_button_new_with_label("Close");
        GtkWidget *esc = gtk_button_new_with_label("Send +++");
        GtkWidget *pause = gtk_label_new(k_pause_text);
        GtkWidget *cgnat = gtk_label_new(sock_cgnat_note());
        ui->sock_host = gtk_entry_new();
        ui->sock_port = gtk_spin_button_new_with_range(1, 65535, 1);
        ui->sock_link = gtk_spin_button_new_with_range(0, 9, 1);
        ui->sock_udp = gtk_check_button_new_with_label("UDP");
        ui->sock_tls = gtk_check_button_new_with_label("TLS");
        ui->sock_verify_off = gtk_check_button_new_with_label("TLS certificate checks are off for this connection");
        ui->sock_transparent = gtk_check_button_new_with_label("Transparent");
        ui->sock_hex = gtk_check_button_new_with_label("Hex");
        ui->sock_ca = gtk_entry_new();
        ui->sock_send = gtk_text_view_new();
        ui->sock_view = view_new();
        ui->sock_tls_note = gtk_label_new("TLS certificate checks are off for this connection");
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->sock_host), "Host");
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->sock_ca), "CA certificate path");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->sock_port), 80);
        gtk_label_set_wrap(GTK_LABEL(pause), TRUE);
        gtk_label_set_wrap(GTK_LABEL(cgnat), TRUE);
        gtk_label_set_wrap(GTK_LABEL(ui->sock_tls_note), TRUE);
        gtk_widget_set_visible(ui->sock_tls_note, FALSE);
        gtk_widget_set_size_request(ui->sock_send, -1, 64);
        g_signal_connect(ui->sock_verify_off, "toggled", G_CALLBACK(on_tls_toggled), ui);
        g_signal_connect(open_b, "clicked", G_CALLBACK(on_sock_open), ui);
        g_signal_connect(listen_b, "clicked", G_CALLBACK(on_sock_listen), ui);
        g_signal_connect(send_b, "clicked", G_CALLBACK(on_sock_send), ui);
        g_signal_connect(close_b, "clicked", G_CALLBACK(on_sock_close), ui);
        g_signal_connect(esc, "clicked", G_CALLBACK(on_sock_escape), ui);
        gtk_box_append(GTK_BOX(box), pause);
        gtk_box_append(GTK_BOX(box), cgnat);
        gtk_box_append(GTK_BOX(box), labeled("Link", ui->sock_link));
        gtk_box_append(GTK_BOX(box), labeled("Port", ui->sock_port));
        gtk_box_append(GTK_BOX(box), ui->sock_host);
        gtk_box_append(GTK_BOX(box), ui->sock_ca);
        gtk_box_append(GTK_BOX(box), ui->sock_udp);
        gtk_box_append(GTK_BOX(box), ui->sock_tls);
        gtk_box_append(GTK_BOX(box), ui->sock_verify_off);
        gtk_box_append(GTK_BOX(box), ui->sock_tls_note);
        gtk_box_append(GTK_BOX(box), ui->sock_transparent);
        gtk_box_append(GTK_BOX(box), ui->sock_hex);
        gtk_box_append(GTK_BOX(box), ui->sock_send);
        gtk_box_append(GTK_BOX(row), open_b);
        gtk_box_append(GTK_BOX(row), listen_b);
        gtk_box_append(GTK_BOX(row), send_b);
        gtk_box_append(GTK_BOX(row), close_b);
        gtk_box_append(GTK_BOX(row), esc);
        gtk_box_append(GTK_BOX(box), row);
        gtk_box_append(GTK_BOX(box), scrolled(ui->sock_view));
        remember_tool(ui, &ui->sock_window, "Sockets", scrolled(box), 520, 640);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->sock_window));
}
