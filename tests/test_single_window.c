#include "app_internal.h"

#include "sim7600/platform.h"

#include <stdio.h>
#include <string.h>

/* main.c is the UI file that references these and pulls posix_init.o into the link. */
static posix_state *(*volatile keep_posix_state_new)(void);
static void (*volatile keep_posix_state_free)(posix_state *);
static void (*volatile keep_platform_posix_init)(platform *, posix_state *);

static int criticals;

static void on_critical(const gchar *log_domain, GLogLevelFlags log_level, const gchar *message, gpointer user) {
    (void)user;
    if ((log_level & G_LOG_LEVEL_CRITICAL) == 0) {
        return;
    }
    if (log_domain == NULL || (strcmp(log_domain, "Gtk") != 0 && strcmp(log_domain, "GLib-GObject") != 0)) {
        return;
    }
    criticals++;
    fprintf(stderr, "%s critical: %s\n", log_domain, message != NULL ? message : "");
}

static int widget_kept(GtkWidget *widget, GType type) {
    if (!GTK_IS_WIDGET(widget) || G_OBJECT_TYPE(widget) != type) {
        return 0;
    }
    return gtk_widget_get_parent(widget) != NULL;
}

int main(void) {
    Ui ui;
    GtkWidget *box;
    GtkWidget *banner;
    GtkWidget *status;
    GtkWidget *pause;
    GtkWidget *search;
    GtkWidget *contacts;
    GtkWidget *notice;
    GtkWidget *parents[6];
    GtkWidget *child;
    const char *name;
    int seen;
    int i;

    keep_posix_state_new = posix_state_new;
    keep_posix_state_free = posix_state_free;
    keep_platform_posix_init = platform_posix_init;
    if (keep_posix_state_new == NULL || keep_posix_state_free == NULL || keep_platform_posix_init == NULL) {
        return 1;
    }
    gtk_init();
    memset(&ui, 0, sizeof ui);
    g_mutex_init(&ui.req_mu);
    g_mutex_init(&ui.model_mu);
    ui.main_window = gtk_window_new();
    box = vbox_new();
    ui.banner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ui.status_label = gtk_label_new("No SIM number    No operator    not registered    signal unknown");
    ui.pause_label = gtk_label_new(k_pause_text);
    ui.search_entry = gtk_search_entry_new();
    ui.contacts_list = gtk_list_box_new();
    ui.notice_label = gtk_label_new("");
    gtk_box_append(GTK_BOX(box), ui.banner);
    gtk_box_append(GTK_BOX(box), ui.status_label);
    gtk_box_append(GTK_BOX(box), ui.pause_label);
    gtk_box_append(GTK_BOX(box), ui.search_entry);
    gtk_box_append(GTK_BOX(box), scrolled(ui.contacts_list));
    gtk_box_append(GTK_BOX(box), ui.notice_label);
    gtk_window_set_child(GTK_WINDOW(ui.main_window), box);
    banner = ui.banner;
    status = ui.status_label;
    pause = ui.pause_label;
    search = ui.search_entry;
    contacts = ui.contacts_list;
    notice = ui.notice_label;

    g_log_set_handler("Gtk", G_LOG_LEVEL_CRITICAL | G_LOG_FLAG_FATAL | G_LOG_FLAG_RECURSION, on_critical, NULL);
    g_log_set_handler("GLib-GObject", G_LOG_LEVEL_CRITICAL | G_LOG_FLAG_FATAL | G_LOG_FLAG_RECURSION, on_critical, NULL);
    single_window_attach(&ui);
    if (criticals != 0) {
        return 1;
    }
    if (ui.banner != banner || !widget_kept(banner, GTK_TYPE_BOX)) {
        return 1;
    }
    if (ui.status_label != status || !widget_kept(status, GTK_TYPE_LABEL)) {
        return 1;
    }
    if (ui.pause_label != pause || !widget_kept(pause, GTK_TYPE_LABEL)) {
        return 1;
    }
    if (ui.search_entry != search || !widget_kept(search, GTK_TYPE_SEARCH_ENTRY)) {
        return 1;
    }
    if (ui.contacts_list != contacts || !widget_kept(contacts, GTK_TYPE_LIST_BOX)) {
        return 1;
    }
    if (ui.notice_label != notice || !widget_kept(notice, GTK_TYPE_LABEL)) {
        return 1;
    }
    child = gtk_window_get_child(GTK_WINDOW(ui.main_window));
    name = child != NULL ? gtk_widget_get_name(child) : NULL;
    if (name == NULL || strcmp(name, "single-window") != 0) {
        return 1;
    }
    parents[0] = gtk_widget_get_parent(banner);
    parents[1] = gtk_widget_get_parent(status);
    parents[2] = gtk_widget_get_parent(pause);
    parents[3] = gtk_widget_get_parent(search);
    parents[4] = gtk_widget_get_parent(contacts);
    parents[5] = gtk_widget_get_parent(notice);
    gtk_widget_realize(ui.main_window);
    g_main_context_iteration(NULL, FALSE);
    seen = criticals;
    single_window_attach(&ui);
    if (criticals != seen) {
        return 1;
    }
    if (gtk_widget_get_parent(banner) != parents[0] || gtk_widget_get_parent(status) != parents[1] ||
        gtk_widget_get_parent(pause) != parents[2] || gtk_widget_get_parent(search) != parents[3] ||
        gtk_widget_get_parent(contacts) != parents[4] || gtk_widget_get_parent(notice) != parents[5]) {
        return 1;
    }
    for (i = 0; i < 6; i++) {
        if (parents[i] == NULL) {
            return 1;
        }
    }
    g_mutex_clear(&ui.req_mu);
    g_mutex_clear(&ui.model_mu);
    return criticals != 0;
}
