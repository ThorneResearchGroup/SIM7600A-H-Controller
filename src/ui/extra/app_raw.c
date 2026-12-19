#define _GNU_SOURCE

#include "../app_internal.h"

#include <string.h>

/* Kind 55 is REQ_MANUAL. The request enum is owned by another change. */
enum { RAW_REQ = 55 };

static const char *k_families[] = {"stk", "filesystem", "tts", "record", "ssl", "sleep", "band", "network", "clock",
                                   "firmware", NULL};

static const char *k_wait =
    "The command waits while a call, a voicemail capture, or transparent mode holds the port.";

typedef struct {
    GtkWidget *box;
    GtkWidget *family;
    GtkWidget *entry;
    GtkWidget *status;
} RawPage;

typedef struct {
    RawPage *page;
    char family[32];
    char text[SIM_CMD_LEN];
} RawHold;

sim_status manual_family(const char *family, const char *text, int confirmed, char *out, size_t n);

static Ui *raw_ui(GtkWidget *widget) {
    GtkWidget *walk = widget;
    while (walk != NULL) {
        Ui *ui = g_object_get_data(G_OBJECT(walk), "ui");
        if (ui != NULL) {
            return ui;
        }
        walk = gtk_widget_get_parent(walk);
    }
    return NULL;
}

static void raw_show(RawPage *page, const char *text) {
    gtk_label_set_text(GTK_LABEL(page->status), text != NULL ? text : "");
}

static void raw_queue(RawPage *page, const char *family, const char *text, int confirmed, const char *command) {
    Ui *ui = raw_ui(page->box);
    sim_request req;
    raw_show(page, command);
    if (ui == NULL) {
        return;
    }
    req = req_kind(RAW_REQ);
    sim_copy(req.extra, sizeof req.extra, family);
    sim_copy(req.text, sizeof req.text, text != NULL ? text : "");
    req.n1 = confirmed;
    push_req(ui, &req);
}

static void on_raw_confirm(GtkWidget *widget, int response, gpointer user) {
    RawHold *hold = user;
    char out[SIM_CMD_LEN];
    sim_status st;
    if (response == GTK_RESPONSE_ACCEPT) {
        st = manual_family(hold->family, hold->text, 1, out, sizeof out);
        if (st == SIM_OK) {
            raw_queue(hold->page, hold->family, hold->text, 1, out);
        } else {
            raw_show(hold->page, "Could not build that command");
        }
    }
    gtk_window_destroy(GTK_WINDOW(widget));
    g_free(hold);
}

static void raw_ask(RawPage *page, const char *family, const char *text, const char *command) {
    RawHold *hold = g_new0(RawHold, 1);
    GtkWidget *dialog;
    GtkRoot *root;
    GtkWindow *parent = NULL;
    char body[SIM_CMD_LEN + 32];
    hold->page = page;
    sim_copy(hold->family, sizeof hold->family, family);
    sim_copy(hold->text, sizeof hold->text, text != NULL ? text : "");
    root = gtk_widget_get_root(page->box);
    if (GTK_IS_WINDOW(root)) {
        parent = GTK_WINDOW(root);
    }
    sim_fmt(body, sizeof body, "Send %s?", command);
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    dialog = gtk_message_dialog_new(parent, (GtkDialogFlags)(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
                                    GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", body);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "_Continue", GTK_RESPONSE_ACCEPT);
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_signal_connect(dialog, "response", G_CALLBACK(on_raw_confirm), hold);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void on_raw_send(GtkButton *button, gpointer user) {
    RawPage *page = user;
    const char *typed;
    const char *family;
    char out[SIM_CMD_LEN];
    sim_status st;
    guint sel;
    (void)button;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(page->family));
    if (sel >= G_N_ELEMENTS(k_families) - 1) {
        raw_show(page, "Could not build that command");
        return;
    }
    family = k_families[sel];
    typed = gtk_editable_get_text(GTK_EDITABLE(page->entry));
    if (typed == NULL) {
        typed = "";
    }
    if (strlen(typed) >= SIM_CMD_LEN) {
        raw_show(page, "Could not build that command");
        return;
    }
    st = manual_family(family, typed, 0, out, sizeof out);
    if (st == SIM_CONFIRM) {
        raw_ask(page, family, typed, out);
        return;
    }
    if (st == SIM_OK) {
        raw_queue(page, family, typed, 0, out);
        return;
    }
    if (st == SIM_UNSUPPORTED) {
        raw_show(page, "Unsupported");
        return;
    }
    raw_show(page, "Could not build that command");
}

void attach_raw_page(void *box) {
    GtkWidget *host = box;
    GtkWidget *wait;
    GtkWidget *send;
    RawPage *page;
    if (!GTK_IS_BOX(host) || g_object_get_data(G_OBJECT(host), "raw-page") != NULL) {
        return;
    }
    page = g_new0(RawPage, 1);
    page->box = host;
    page->family = gtk_drop_down_new_from_strings(k_families);
    page->entry = gtk_entry_new();
    page->status = gtk_label_new("");
    wait = gtk_label_new(k_wait);
    send = gtk_button_new_with_label("Send");
    gtk_entry_set_placeholder_text(GTK_ENTRY(page->entry), "AT command");
    gtk_label_set_wrap(GTK_LABEL(wait), TRUE);
    gtk_label_set_wrap(GTK_LABEL(page->status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(wait), 0);
    gtk_label_set_xalign(GTK_LABEL(page->status), 0);
    gtk_widget_set_hexpand(page->entry, TRUE);
    g_object_set_data_full(G_OBJECT(host), "raw-page", page, g_free);
    g_signal_connect(send, "clicked", G_CALLBACK(on_raw_send), page);
    gtk_box_append(GTK_BOX(host), wait);
    gtk_box_append(GTK_BOX(host), page->family);
    gtk_box_append(GTK_BOX(host), page->entry);
    gtk_box_append(GTK_BOX(host), send);
    gtk_box_append(GTK_BOX(host), page->status);
}