#define _GNU_SOURCE

#include "app_internal.h"

void show_notice(Ui *ui, const char *text) {
    g_mutex_lock(&ui->model_mu);
    sim_copy(ui->notice, sizeof ui->notice, text != NULL ? text : "");
    g_mutex_unlock(&ui->model_mu);
    if (ui->notice_label != NULL) {
        gtk_label_set_text(GTK_LABEL(ui->notice_label), text != NULL ? text : "");
    }
}

int push_req(Ui *ui, const sim_request *req) {
    int queued = 0;
    g_mutex_lock(&ui->req_mu);
    if (ui->req_n < UI_REQ) {
        ui->reqs[ui->req_n] = *req;
        ui->req_n++;
        queued = 1;
    }
    g_mutex_unlock(&ui->req_mu);
    if (queued == 0) {
        show_notice(ui, "Could not queue that request");
        return 0;
    }
    return 1;
}

sim_request req_kind(int kind) {
    sim_request req;
    memset(&req, 0, sizeof req);
    req.kind = kind;
    return req;
}

static void on_confirm(GtkWidget *widget, int response, gpointer user) {
    Confirm *confirm = user;
    if (response == GTK_RESPONSE_ACCEPT) {
        push_req(confirm->ui, &confirm->req);
    } else if (confirm->resume_choice && response == 1) {
        confirm->req.n3 = 1;
        push_req(confirm->ui, &confirm->req);
    } else if (confirm->resume_choice && response == 2) {
        confirm->req.n3 = 0;
        push_req(confirm->ui, &confirm->req);
    }
    gtk_window_destroy(GTK_WINDOW(widget));
    g_free(confirm);
}

void confirm_box(Ui *ui, GtkWindow *parent, const char *text, const sim_request *req, int resume) {
    GtkWidget *dialog;
    Confirm *confirm = g_new0(Confirm, 1);
    confirm->ui = ui;
    confirm->req = *req;
    confirm->resume_choice = resume;
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    dialog = gtk_message_dialog_new(parent, (GtkDialogFlags)(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
                                    GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", text);
    if (resume) {
        gtk_dialog_add_button(GTK_DIALOG(dialog), "_Resume", 1);
        gtk_dialog_add_button(GTK_DIALOG(dialog), "_Overwrite", 2);
        gtk_dialog_add_button(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL);
    } else {
        gtk_dialog_add_button(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL);
        gtk_dialog_add_button(GTK_DIALOG(dialog), "_Continue", GTK_RESPONSE_ACCEPT);
    }
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_signal_connect(dialog, "response", G_CALLBACK(on_confirm), confirm);
    gtk_window_present(GTK_WINDOW(dialog));
}

void confirm_req(Ui *ui, GtkWindow *parent, const char *text, const sim_request *req) {
    confirm_box(ui, parent, text, req, 0);
}

static void on_save_http(GtkWidget *widget, int response, gpointer user) {
    SaveBlob *blob = user;
    if (response == GTK_RESPONSE_ACCEPT) {
        GFile *file;
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(widget));
        G_GNUC_END_IGNORE_DEPRECATIONS
        if (file != NULL) {
            char *path = g_file_get_path(file);
            if (path != NULL) {
                FILE *out = fopen(path, "wb");
                if (out != NULL) {
                    if (blob->len > 0) {
                        fwrite(blob->data, 1, blob->len, out);
                    }
                    fclose(out);
                }
                g_free(path);
            }
            g_object_unref(file);
        }
    }
    gtk_window_destroy(GTK_WINDOW(widget));
    g_free(blob->data);
    g_free(blob);
}

void prompt_http_save(Ui *ui, char *data, size_t len) {
    GtkWidget *dialog;
    SaveBlob *blob = g_new0(SaveBlob, 1);
    blob->data = data;
    blob->len = len;
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    dialog = gtk_file_chooser_dialog_new("Save HTTP response", GTK_WINDOW(ui->main_window), GTK_FILE_CHOOSER_ACTION_SAVE,
                                         "_Cancel", GTK_RESPONSE_CANCEL, "_Save", GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), "response.bin");
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_signal_connect(dialog, "response", G_CALLBACK(on_save_http), blob);
    gtk_window_present(GTK_WINDOW(dialog));
}

void notify_send(Ui *ui, const char *summary, const char *peer, int is_call) {
    GVariantBuilder actions;
    GVariantBuilder hints;
    GVariant *reply;
    GError *err = NULL;
    const char *title = (summary != NULL && summary[0] != '\0') ? summary : "SIM7600 Messenger";
    sim_copy(ui->notify_peer, sizeof ui->notify_peer, peer != NULL ? peer : "");
    ui->notify_is_call = is_call;
    if (ui->bus == NULL) {
        return;
    }
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&actions, "s", "default");
    g_variant_builder_add(&actions, "s", "Open");
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    reply = g_dbus_connection_call_sync(ui->bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                                        "org.freedesktop.Notifications", "Notify",
                                        g_variant_new("(susssasa{sv}i)", "sim7600-messenger", (guint)0, "sim7600-messenger",
                                                      title, "", &actions, &hints, (gint)-1),
                                        NULL, G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &err);
    if (reply != NULL) {
        g_variant_unref(reply);
    }
    if (err != NULL) {
        g_error_free(err);
    }
}

void on_notify_action(GDBusConnection *bus, const char *sender, const char *path, const char *iface,
                             const char *signal_name, GVariant *params, gpointer user) {
    Ui *ui = user;
    const char *action = NULL;
    guint id = 0;
    (void)bus;
    (void)sender;
    (void)path;
    (void)iface;
    (void)signal_name;
    if (params != NULL) {
        g_variant_get(params, "(u&s)", &id, &action);
    }
    if (action == NULL) {
        return;
    }
    if (!sim_eq(action, "default") && !sim_eq(action, "Open")) {
        return;
    }
    if (ui->notify_is_call) {
        present_call(ui);
        return;
    }
    if (ui->notify_peer[0] != '\0') {
        open_chat(ui, ui->notify_peer);
    }
}

void send_simple(Ui *ui, int kind) {
    sim_request req = req_kind(kind);
    push_req(ui, &req);
}

void send_n1(Ui *ui, int kind, int n1) {
    sim_request req = req_kind(kind);
    req.n1 = n1;
    push_req(ui, &req);
}

void on_retry(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_RETRY);
}

void on_sync(GSimpleAction *action, GVariant *param, gpointer user) {
    (void)action;
    (void)param;
    send_simple(user, REQ_SYNC_SMS);
}

void mark_seen(Ui *ui, const char *peer, int call_focused) {
    sim_request req = req_kind(REQ_SEEN);
    if (peer != NULL) {
        sim_copy(req.text, sizeof req.text, peer);
    }
    req.n1 = call_focused ? 1 : 0;
    push_req(ui, &req);
}
