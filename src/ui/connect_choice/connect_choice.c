#include "../app_internal.h"

static GtkWidget *g_section;
static GtkWidget *g_local_box;
static GtkWidget *g_remote_box;
static GtkWidget *g_local_pw;
static GtkWidget *g_ip;
static GtkWidget *g_remote_pw;
static GtkCheckButton *g_here;
static GtkCheckButton *g_remote;

void app_replace_client(Ui *ui, messenger_client *next);

static GtkWidget *field(const char *name, GtkWidget *entry) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *label = gtk_label_new(name);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_halign(entry, GTK_ALIGN_START);
    gtk_widget_set_hexpand(entry, FALSE);
    gtk_widget_set_size_request(entry, 280, -1);
    gtk_box_append(GTK_BOX(box), label);
    gtk_box_append(GTK_BOX(box), entry);
    return box;
}

static GtkWidget *secret(void) {
    GtkWidget *entry = gtk_password_entry_new();
    gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(entry), FALSE);
    return entry;
}

static void show_remote(int remote) {
    gtk_widget_set_visible(g_local_box, remote ? FALSE : TRUE);
    gtk_widget_set_visible(g_remote_box, remote ? TRUE : FALSE);
}

static void use_client(Ui *ui, messenger_client *client) {
    if (client != NULL && messenger_client_up(client)) {
        app_replace_client(ui, client);
        gtk_widget_set_visible(g_section, FALSE);
        return;
    }
    messenger_client_free(client);
}

static void choose_here(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user) {
    Ui *ui = user;
    const char *password;
    messenger_client *client;
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    gtk_check_button_set_active(g_here, TRUE);
    show_remote(0);
    client = messenger_client_new();
    password = gtk_editable_get_text(GTK_EDITABLE(g_local_pw));
    if (client != NULL && messenger_client_up(client) && password != NULL && password[0] != '\0') {
        (void)messenger_password_save(client, password);
    }
    use_client(ui, client);
}

static void on_remote_toggled(GtkCheckButton *button, gpointer user) {
    (void)user;
    if (gtk_check_button_get_active(button)) {
        show_remote(1);
    }
}

static void on_connect_clicked(GtkButton *button, gpointer user) {
    Ui *ui = user;
    const char *ip = gtk_editable_get_text(GTK_EDITABLE(g_ip));
    const char *password = gtk_editable_get_text(GTK_EDITABLE(g_remote_pw));
    (void)button;
    use_client(ui, messenger_client_remote(ip, password, ui->cfg->config_dir));
}

void connect_choice_attach(Ui *ui, GtkWidget *box) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *connect = gtk_button_new_with_label("Connect");
    GtkGesture *click = gtk_gesture_click_new();
    g_section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    g_here = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("This computer"));
    g_remote = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Remote"));
    g_local_pw = secret();
    g_ip = gtk_entry_new();
    g_remote_pw = secret();
    g_local_box = field("Password", g_local_pw);
    g_remote_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_check_button_set_group(g_remote, g_here);
    gtk_check_button_set_active(g_here, TRUE);
    gtk_widget_set_halign(connect, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(row), GTK_WIDGET(g_here));
    gtk_box_append(GTK_BOX(row), GTK_WIDGET(g_remote));
    gtk_box_append(GTK_BOX(g_remote_box), field("IP", g_ip));
    gtk_box_append(GTK_BOX(g_remote_box), field("Password", g_remote_pw));
    gtk_box_append(GTK_BOX(g_remote_box), connect);
    gtk_box_append(GTK_BOX(g_section), row);
    gtk_box_append(GTK_BOX(g_section), g_local_box);
    gtk_box_append(GTK_BOX(g_section), g_remote_box);
    gtk_widget_set_halign(g_section, GTK_ALIGN_START);
    gtk_widget_set_visible(g_remote_box, FALSE);
    g_signal_connect(click, "released", G_CALLBACK(choose_here), ui);
    gtk_widget_add_controller(GTK_WIDGET(g_here), GTK_EVENT_CONTROLLER(click));
    g_signal_connect(g_remote, "toggled", G_CALLBACK(on_remote_toggled), ui);
    g_signal_connect(connect, "clicked", G_CALLBACK(on_connect_clicked), ui);
    gtk_box_append(GTK_BOX(box), g_section);
}
