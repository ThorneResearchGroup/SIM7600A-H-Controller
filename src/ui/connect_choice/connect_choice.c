#include "../app_internal.h"
#include "../main_gate/main_gate.h"

int messenger_has_password(messenger_client *c);
int messenger_password_check(messenger_client *c, const char *password);
void app_replace_client(Ui *ui, messenger_client *next);

static GtkWidget *g_login;
static GtkWidget *g_status;
static GtkWidget *g_local_box;
static GtkWidget *g_remote_box;
static GtkWidget *g_local_pw;
static GtkWidget *g_confirm;
static GtkWidget *g_ip;
static GtkWidget *g_remote_pw;
static GtkCheckButton *g_here;
static int g_leaving;
static int g_account_ready;

int connect_choice_showing(void) {
    return g_login != NULL;
}

int connect_choice_account_ready(void) {
    return g_account_ready;
}

void connect_choice_present(void) {
    if (g_login == NULL) {
        return;
    }
    gtk_widget_set_visible(g_login, TRUE);
    gtk_window_present(GTK_WINDOW(g_login));
}

static int login_width(GtkWidget *win) {
    GdkDisplay *display = gtk_widget_get_display(win);
    GListModel *mons;
    GdkMonitor *mon;
    GdkRectangle geo;
    int width = 360;
    if (display == NULL) {
        return width;
    }
    mons = gdk_display_get_monitors(display);
    if (mons == NULL || g_list_model_get_n_items(mons) == 0) {
        return width;
    }
    mon = g_list_model_get_item(mons, 0);
    if (mon == NULL) {
        return width;
    }
    gdk_monitor_get_geometry(mon, &geo);
    g_object_unref(mon);
    if (geo.width > 0 && geo.width <= 480) {
        width = geo.width - 16;
    }
    if (width < 160) {
        width = 160;
    }
    return width;
}

static GtkWidget *secret(void) {
    GtkWidget *entry = gtk_password_entry_new();
    gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(entry), FALSE);
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_widget_set_halign(entry, GTK_ALIGN_FILL);
    return entry;
}

static GtkWidget *field_box(const char *name, GtkWidget *entry) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *label = gtk_label_new(name);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_widget_set_halign(label, GTK_ALIGN_FILL);
    gtk_box_append(GTK_BOX(box), label);
    gtk_box_append(GTK_BOX(box), entry);
    return box;
}

static void show_status(const char *text) {
    int on = text != NULL && text[0] != '\0';
    gtk_label_set_text(GTK_LABEL(g_status), on ? text : "");
    gtk_widget_set_visible(g_status, on ? TRUE : FALSE);
}

static void finish_login(Ui *ui, messenger_client *next) {
    GtkWidget *login;
    if (next != NULL) {
        app_replace_client(ui, next);
    }
    g_account_ready = 1;
    login = g_login;
    g_login = NULL;
    g_leaving = 1;
    if (ui->app != NULL) {
        g_application_hold(G_APPLICATION(ui->app));
    }
    if (login != NULL) {
        gtk_window_destroy(GTK_WINDOW(login));
    }
    if (ui->main_window != NULL &&
        messenger_may_present_main(connect_choice_account_ready(), connect_choice_showing())) {
        gtk_window_present(GTK_WINDOW(ui->main_window));
    }
    if (ui->app != NULL) {
        g_application_release(G_APPLICATION(ui->app));
    }
    g_leaving = 0;
}

static gboolean on_login_close(GtkWindow *win, gpointer user) {
    Ui *ui = user;
    if (g_leaving) {
        return FALSE;
    }
    if (tray_hides_on_close()) {
        gtk_widget_set_visible(GTK_WIDGET(win), FALSE);
        return TRUE;
    }
    g_login = NULL;
    if (ui != NULL && !ui->closing) {
        ui->closing = 1;
        ui->quit_posted = 1;
    }
    return FALSE;
}

static void on_create(GtkButton *button, gpointer user) {
    Ui *ui = user;
    const char *password = gtk_editable_get_text(GTK_EDITABLE(g_local_pw));
    const char *confirm = gtk_editable_get_text(GTK_EDITABLE(g_confirm));
    (void)button;
    if (password == NULL) {
        password = "";
    }
    if (confirm == NULL) {
        confirm = "";
    }
    if (strcmp(password, confirm) != 0) {
        show_status("Passwords do not match");
        return;
    }
    if (password[0] == '\0') {
        show_status("");
        return;
    }
    if (ui->client == NULL || !messenger_password_save(ui->client, password)) {
        show_status(MESSENGER_DOWN);
        return;
    }
    finish_login(ui, NULL);
}

static void on_here_toggled(GtkCheckButton *button, gpointer user) {
    (void)user;
    if (!gtk_check_button_get_active(button)) {
        return;
    }
    gtk_widget_set_visible(g_local_box, TRUE);
    gtk_widget_set_visible(g_remote_box, FALSE);
    show_status("");
}

static void on_remote_toggled(GtkCheckButton *button, gpointer user) {
    (void)user;
    if (!gtk_check_button_get_active(button)) {
        return;
    }
    gtk_widget_set_visible(g_local_box, FALSE);
    gtk_widget_set_visible(g_remote_box, TRUE);
    show_status("");
}

static void on_connect(GtkButton *button, gpointer user) {
    Ui *ui = user;
    (void)button;
    if (g_here != NULL && gtk_check_button_get_active(g_here)) {
        const char *password = gtk_editable_get_text(GTK_EDITABLE(g_local_pw));
        if (password == NULL) {
            password = "";
        }
        if (ui->client == NULL || !messenger_client_up(ui->client) || !messenger_password_check(ui->client, password)) {
            show_status(MESSENGER_DOWN);
            return;
        }
        finish_login(ui, NULL);
        return;
    }
    {
        const char *ip = g_ip != NULL ? gtk_editable_get_text(GTK_EDITABLE(g_ip)) : "";
        const char *password = g_remote_pw != NULL ? gtk_editable_get_text(GTK_EDITABLE(g_remote_pw)) : "";
        const char *dir = ui->cfg != NULL ? ui->cfg->config_dir : "";
        messenger_client *next;
        if (ip == NULL) {
            ip = "";
        }
        if (password == NULL) {
            password = "";
        }
        next = messenger_client_remote(ip, password, dir);
        if (next != NULL && messenger_client_up(next)) {
            finish_login(ui, next);
            return;
        }
        messenger_client_free(next);
        show_status(MESSENGER_DOWN);
    }
}

static void present_new(Ui *ui, GtkWidget *body) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    g_login = gtk_application_window_new(ui->app);
    g_status = gtk_label_new("");
    gtk_window_set_title(GTK_WINDOW(g_login), "SIM7600 Messenger");
    gtk_window_set_default_size(GTK_WINDOW(g_login), login_width(g_login), -1);
    gtk_window_unmaximize(GTK_WINDOW(g_login));
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    gtk_label_set_xalign(GTK_LABEL(g_status), 0);
    gtk_label_set_wrap(GTK_LABEL(g_status), TRUE);
    gtk_widget_set_halign(g_status, GTK_ALIGN_FILL);
    gtk_widget_set_hexpand(g_status, TRUE);
    gtk_widget_set_visible(g_status, FALSE);
    gtk_box_append(GTK_BOX(box), body);
    gtk_box_append(GTK_BOX(box), g_status);
    gtk_window_set_child(GTK_WINDOW(g_login), box);
    g_signal_connect(g_login, "close-request", G_CALLBACK(on_login_close), ui);
    gtk_window_present(GTK_WINDOW(g_login));
}

static void open_create(Ui *ui) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *heading = gtk_label_new("Create a password");
    GtkWidget *create = gtk_button_new_with_label("Create");
    g_local_pw = secret();
    g_confirm = secret();
    gtk_label_set_xalign(GTK_LABEL(heading), 0);
    gtk_widget_set_halign(create, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(box), heading);
    gtk_box_append(GTK_BOX(box), field_box("Password", g_local_pw));
    gtk_box_append(GTK_BOX(box), field_box("Confirm", g_confirm));
    gtk_box_append(GTK_BOX(box), create);
    g_signal_connect(create, "clicked", G_CALLBACK(on_create), ui);
    present_new(ui, box);
}

static void open_login(Ui *ui, int remote_only) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *connect = gtk_button_new_with_label("Connect");
    GtkCheckButton *remote;
    g_local_pw = secret();
    g_ip = gtk_entry_new();
    g_remote_pw = secret();
    g_here = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("This computer"));
    remote = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Remote"));
    g_local_box = field_box("Password", g_local_pw);
    g_remote_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_hexpand(g_ip, TRUE);
    gtk_widget_set_halign(g_ip, GTK_ALIGN_FILL);
    gtk_check_button_set_group(remote, g_here);
    gtk_widget_set_halign(connect, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(row), GTK_WIDGET(g_here));
    gtk_box_append(GTK_BOX(row), GTK_WIDGET(remote));
    gtk_box_append(GTK_BOX(g_remote_box), field_box("IP", g_ip));
    gtk_box_append(GTK_BOX(g_remote_box), field_box("Password", g_remote_pw));
    gtk_box_append(GTK_BOX(box), row);
    gtk_box_append(GTK_BOX(box), g_local_box);
    gtk_box_append(GTK_BOX(box), g_remote_box);
    gtk_box_append(GTK_BOX(box), connect);
    if (remote_only) {
        gtk_check_button_set_active(remote, TRUE);
        gtk_widget_set_visible(g_local_box, FALSE);
    } else {
        gtk_check_button_set_active(g_here, TRUE);
        gtk_widget_set_visible(g_remote_box, FALSE);
    }
    g_signal_connect(g_here, "toggled", G_CALLBACK(on_here_toggled), ui);
    g_signal_connect(remote, "toggled", G_CALLBACK(on_remote_toggled), ui);
    g_signal_connect(connect, "clicked", G_CALLBACK(on_connect), ui);
    present_new(ui, box);
}

void connect_choice_open(Ui *ui) {
    messenger_client *client = messenger_client_new();
    int live = client != NULL && messenger_client_up(client);
    g_here = NULL;
    g_local_box = NULL;
    g_remote_box = NULL;
    if (live) {
        app_replace_client(ui, client);
        if (!messenger_has_password(client)) {
            open_create(ui);
            return;
        }
        open_login(ui, 0);
        return;
    }
    messenger_client_free(client);
    open_login(ui, 1);
}
