#define _GNU_SOURCE

#include "app_internal.h"

static void on_http_send(GtkButton *button, gpointer user) {
    Ui *ui = user;
    static const char *methods[] = {"GET", "POST", "HEAD"};
    sim_request req = req_kind(REQ_HTTP);
    char *body = buffer_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(ui->http_body)));
    int sel = selected_index(ui->http_method, 2);
    (void)button;
    if (body != NULL && strlen(body) >= SIM_BODY_MAX) {
        show_notice(ui, "HTTP body is too long");
        g_free(body);
        return;
    }
    sim_copy(req.name, sizeof req.name, methods[sel]);
    sim_copy(req.extra, sizeof req.extra, editable_text(ui->http_url));
    sim_copy(req.path, sizeof req.path, editable_text(ui->http_headers));
    if (body != NULL) {
        sim_copy(req.text, sizeof req.text, body);
    }
    push_req(ui, &req);
    g_free(body);
}

static void on_http_console(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_HTTP_CONSOLE);
    (void)button;
    sim_copy(req.text, sizeof req.text, editable_text(ui->http_console));
    push_req(ui, &req);
}

void show_http(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    const char *methods[] = {"GET", "POST", "HEAD", NULL};
    (void)action;
    (void)param;
    if (ui->http_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *send = gtk_button_new_with_label("Send");
        GtkWidget *console = gtk_button_new_with_label("Console");
        ui->http_method = gtk_drop_down_new_from_strings(methods);
        ui->http_url = gtk_entry_new();
        ui->http_headers = gtk_entry_new();
        ui->http_body = gtk_text_view_new();
        ui->http_console = gtk_entry_new();
        ui->http_view = view_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->http_url), "https://example.com/");
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->http_headers), "Optional header");
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->http_console), "HTTPINIT or AT+HTTPINIT");
        gtk_widget_set_size_request(ui->http_body, -1, 72);
        g_signal_connect(send, "clicked", G_CALLBACK(on_http_send), ui);
        g_signal_connect(console, "clicked", G_CALLBACK(on_http_console), ui);
        gtk_box_append(GTK_BOX(box), labeled("Method", ui->http_method));
        gtk_box_append(GTK_BOX(box), ui->http_url);
        gtk_box_append(GTK_BOX(box), ui->http_headers);
        gtk_box_append(GTK_BOX(box), ui->http_body);
        gtk_box_append(GTK_BOX(box), send);
        gtk_box_append(GTK_BOX(box), ui->http_console);
        gtk_box_append(GTK_BOX(box), console);
        gtk_box_append(GTK_BOX(box), scrolled(ui->http_view));
        remember_tool(ui, &ui->http_window, "HTTP", box, 520, 560);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->http_window));
}
