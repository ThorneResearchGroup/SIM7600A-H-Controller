#define _GNU_SOURCE

#include "app_internal.h"

void single_window_attach(void *ui);
int window_is_single(const Ui *ui);
void window_show_page(Ui *ui, const char *name);
void window_set_page(Ui *ui, const char *name, GtkWidget *child);
int window_missed_unseen(Ui *ui, const char *peer);
unsigned window_missed_gen(void);
void window_see_missed_id(int64_t id);
void add_unreachable_row(Ui *ui, GtkWidget *box);
void refresh_forward_owners(Ui *ui);

unsigned calls_signature(const store_call *rows, int n) {
    unsigned h = 2166136261u + (unsigned)n;
    int i;
    for (i = 0; i < n; i++) {
        h = mix_text(h, rows[i].peer);
        h = mix_text(h, rows[i].direction);
        h = mix_text(h, rows[i].result);
        h = mix_text(h, rows[i].started);
        h = mix_text(h, rows[i].ended);
    }
    return h;
}

unsigned book_signature(const store_contact *rows, int n) {
    unsigned h = 2166136261u + (unsigned)n;
    int i;
    for (i = 0; i < n; i++) {
        h = mix_text(h, rows[i].name);
        h = mix_text(h, rows[i].number);
    }
    return h;
}

unsigned search_signature(const store_message *rows, int n, int on) {
    unsigned h = 2166136261u + (unsigned)n + (unsigned)on;
    int i;
    for (i = 0; i < n; i++) {
        h = mix_text(h, rows[i].peer);
        h = mix_text(h, rows[i].body);
        h = mix_text(h, rows[i].created);
    }
    return h;
}

static unsigned contact_signature(const store_contact *rows, int n, const char *filter) {
    unsigned h = mix_text(2166136261u, filter);
    int i;
    for (i = 0; i < n; i++) {
        h = h * 33u + (unsigned)rows[i].unread;
        h = mix_text(h, rows[i].number);
        h = mix_text(h, rows[i].name);
        h = mix_text(h, rows[i].preview);
    }
    return h;
}

enum { CONTACT_RENAME = 1, CONTACT_DELETE_SIM = 2, CONTACT_DELETE_MODEM = 3 };

typedef struct {
    Ui *ui;
    int kind;
    char number[SIM_NUM_MAX];
    char name[SIM_NAME_MAX];
    GtkWidget *input;
    GtkWidget *window;
} ContactPrompt;

typedef struct {
    Ui *ui;
    char number[SIM_NUM_MAX];
    char name[SIM_NAME_MAX];
} ContactRef;

static void on_contact_prompt_ok(GtkButton *button, gpointer user) {
    ContactPrompt *prompt = user;
    (void)button;
    if (prompt->kind == CONTACT_RENAME) {
        sim_request req = req_kind(REQ_SAVE_CONTACT);
        sim_copy(req.text, sizeof req.text, prompt->number);
        sim_copy(req.name, sizeof req.name, editable_text(prompt->input));
        push_req(prompt->ui, &req);
        gtk_window_destroy(GTK_WINDOW(prompt->window));
        return;
    }
    {
        int index = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(prompt->input));
        sim_request req = req_kind(REQ_DELETE_PB);
        req.n1 = index;
        req.n2 = prompt->kind == CONTACT_DELETE_SIM ? 0 : 1;
        if (req.n1 <= 0) {
            show_notice(prompt->ui, "Phonebook index is missing");
            return;
        }
        confirm_req(prompt->ui, GTK_WINDOW(prompt->ui->main_window),
                    "Delete this entry from the modem phonebook? The local contact stays.", &req);
        gtk_window_destroy(GTK_WINDOW(prompt->window));
    }
}

static void on_contact_prompt_cancel(GtkButton *button, gpointer user) {
    ContactPrompt *prompt = user;
    (void)button;
    gtk_window_destroy(GTK_WINDOW(prompt->window));
}

static void on_contact_prompt_destroy(GtkWidget *widget, gpointer user) {
    (void)widget;
    g_free(user);
}

static void ask_contact_prompt(Ui *ui, int kind, const char *number, const char *name) {
    ContactPrompt *prompt = g_new0(ContactPrompt, 1);
    GtkWidget *box = vbox_new();
    GtkWidget *ok = gtk_button_new_with_label("OK");
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    prompt->ui = ui;
    prompt->kind = kind;
    sim_copy(prompt->number, sizeof prompt->number, number != NULL ? number : "");
    sim_copy(prompt->name, sizeof prompt->name, name != NULL ? name : "");
    prompt->window = gtk_window_new();
    gtk_window_set_modal(GTK_WINDOW(prompt->window), TRUE);
    gtk_window_set_transient_for(GTK_WINDOW(prompt->window), GTK_WINDOW(ui->main_window));
    if (kind == CONTACT_RENAME) {
        gtk_window_set_title(GTK_WINDOW(prompt->window), "Rename");
        prompt->input = gtk_entry_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(prompt->input), "Name");
        gtk_editable_set_text(GTK_EDITABLE(prompt->input), prompt->name);
        gtk_box_append(GTK_BOX(box), gtk_label_new("New name"));
    } else {
        gtk_window_set_title(GTK_WINDOW(prompt->window), kind == CONTACT_DELETE_SIM ? "Delete from SIM" : "Delete from modem");
        prompt->input = gtk_spin_button_new_with_range(0, 65535, 1);
        gtk_box_append(GTK_BOX(box), gtk_label_new("Slot index"));
    }
    gtk_box_append(GTK_BOX(box), prompt->input);
    gtk_box_append(GTK_BOX(box), ok);
    gtk_box_append(GTK_BOX(box), cancel);
    gtk_window_set_child(GTK_WINDOW(prompt->window), box);
    g_signal_connect(ok, "clicked", G_CALLBACK(on_contact_prompt_ok), prompt);
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_contact_prompt_cancel), prompt);
    g_signal_connect(prompt->window, "destroy", G_CALLBACK(on_contact_prompt_destroy), prompt);
    gtk_window_present(GTK_WINDOW(prompt->window));
}

static void contact_write_pb(Ui *ui, const char *number, const char *name, int memory) {
    sim_request req = req_kind(REQ_WRITE_PB);
    req.n1 = 0;
    req.n2 = memory;
    sim_copy(req.text, sizeof req.text, number != NULL ? number : "");
    sim_copy(req.name, sizeof req.name, name != NULL ? name : "");
    push_req(ui, &req);
}

static void contact_delete_messages(Ui *ui, const char *number) {
    sim_request req = req_kind(REQ_DELETE_MESSAGES);
    sim_copy(req.text, sizeof req.text, number != NULL ? number : "");
    confirm_req(ui, GTK_WINDOW(ui->main_window), "Delete messages with this contact? The contact and call history stay.",
                &req);
}

static void contact_dial(Ui *ui, const char *number) {
    sim_request req = req_kind(REQ_DIAL);
    sim_copy(req.text, sizeof req.text, number != NULL ? number : "");
    push_req(ui, &req);
    present_call(ui);
}

static void on_contact_menu(GtkButton *button, gpointer user) {
    ContactRef *ref = user;
    const char *act = g_object_get_data(G_OBJECT(button), "act");
    GtkWidget *pop = g_object_get_data(G_OBJECT(button), "pop");
    if (pop != NULL) {
        gtk_popover_popdown(GTK_POPOVER(pop));
    }
    if (act == NULL || ref == NULL) {
        return;
    }
    if (sim_eq(act, "Message")) {
        open_chat(ref->ui, ref->number);
    } else if (sim_eq(act, "Call")) {
        contact_dial(ref->ui, ref->number);
    } else if (sim_eq(act, "Rename")) {
        ask_contact_prompt(ref->ui, CONTACT_RENAME, ref->number, ref->name);
    } else if (sim_eq(act, "Delete messages")) {
        contact_delete_messages(ref->ui, ref->number);
    } else if (sim_eq(act, "Save to SIM")) {
        contact_write_pb(ref->ui, ref->number, ref->name, 0);
    } else if (sim_eq(act, "Save to modem")) {
        contact_write_pb(ref->ui, ref->number, ref->name, 1);
    } else if (sim_eq(act, "Delete from SIM")) {
        ask_contact_prompt(ref->ui, CONTACT_DELETE_SIM, ref->number, ref->name);
    } else if (sim_eq(act, "Delete from modem")) {
        ask_contact_prompt(ref->ui, CONTACT_DELETE_MODEM, ref->number, ref->name);
    }
}

static void show_contact_menu(Ui *ui, GtkWidget *row, const char *number, const char *name) {
    static const char *labels[] = {"Message", "Call", "Rename", "Delete messages", "Save to SIM", "Save to modem",
                                   "Delete from SIM", "Delete from modem"};
    GtkWidget *pop = g_object_get_data(G_OBJECT(row), "menu");
    ContactRef *ref;
    GtkWidget *box;
    int i;
    if (pop != NULL) {
        ref = g_object_get_data(G_OBJECT(pop), "ref");
        if (ref != NULL) {
            ref->ui = ui;
            sim_copy(ref->number, sizeof ref->number, number != NULL ? number : "");
            sim_copy(ref->name, sizeof ref->name, name != NULL ? name : "");
        }
        gtk_popover_popup(GTK_POPOVER(pop));
        return;
    }
    ref = g_new0(ContactRef, 1);
    ref->ui = ui;
    sim_copy(ref->number, sizeof ref->number, number != NULL ? number : "");
    sim_copy(ref->name, sizeof ref->name, name != NULL ? name : "");
    pop = gtk_popover_new();
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    g_object_set_data_full(G_OBJECT(pop), "ref", ref, g_free);
    for (i = 0; i < 8; i++) {
        GtkWidget *item = gtk_button_new_with_label(labels[i]);
        gtk_widget_add_css_class(item, "flat");
        gtk_widget_set_hexpand(item, TRUE);
        g_object_set_data(G_OBJECT(item), "act", (gpointer)labels[i]);
        g_object_set_data(G_OBJECT(item), "pop", pop);
        g_signal_connect(item, "clicked", G_CALLBACK(on_contact_menu), ref);
        gtk_box_append(GTK_BOX(box), item);
    }
    gtk_popover_set_child(GTK_POPOVER(pop), box);
    gtk_widget_set_parent(pop, row);
    g_object_set_data(G_OBJECT(row), "menu", pop);
    gtk_popover_popup(GTK_POPOVER(pop));
}

static void on_contact_pressed(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user) {
    GtkWidget *row = user;
    Ui *ui = g_object_get_data(G_OBJECT(row), "ui");
    const char *number = g_object_get_data(G_OBJECT(row), "number");
    const char *name = g_object_get_data(G_OBJECT(row), "name");
    (void)n_press;
    (void)x;
    (void)y;
    if (ui == NULL || number == NULL) {
        return;
    }
    if (gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture)) != 3) {
        return;
    }
    show_contact_menu(ui, row, number, name != NULL ? name : "");
}

void rebuild_contacts(Ui *ui, const store_contact *rows, int n) {
    unsigned sig = contact_signature(rows, n, ui->filter);
    unsigned gen = window_missed_gen();
    unsigned call_sig;
    static unsigned applied_gen;
    static unsigned applied_calls;
    int i;
    window_refresh_chrome(ui);
    if (ui->contacts_list == NULL) {
        return;
    }
    g_mutex_lock(&ui->model_mu);
    call_sig = calls_signature(ui->calls, ui->ncalls);
    g_mutex_unlock(&ui->model_mu);
    if (sig == ui->contact_sig && ui->filter_gen == ui->seen_filter && gen == applied_gen && call_sig == applied_calls) {
        return;
    }
    ui->contact_sig = sig;
    ui->seen_filter = ui->filter_gen;
    applied_gen = gen;
    applied_calls = call_sig;
    list_clear(ui->contacts_list);
    for (i = 0; i < n; i++) {
        GtkWidget *row;
        char line[400];
        char badge[64];
        int missed;
        const char *name = rows[i].name[0] != '\0' ? rows[i].name : rows[i].number;
        if (!contact_visible(rows[i].name, rows[i].number, ui->filter)) {
            continue;
        }
        missed = window_missed_unseen(ui, rows[i].number);
        badge[0] = '\0';
        if (rows[i].unread > 0 && missed > 0) {
            sim_fmt(badge, sizeof badge, "(%d) (%d missed) ", rows[i].unread, missed);
        } else if (rows[i].unread > 0) {
            sim_fmt(badge, sizeof badge, "(%d) ", rows[i].unread);
        } else if (missed > 0) {
            sim_fmt(badge, sizeof badge, "(%d missed) ", missed);
        }
        row = gtk_list_box_row_new();
        {
            GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            GtkWidget *name_lab = gtk_label_new("");
            GtkWidget *preview_lab = gtk_label_new("");
            const char *preview = rows[i].preview[0] != '\0' ? rows[i].preview : rows[i].number;
            sim_fmt(line, sizeof line, "%s%s", badge, name);
            gtk_label_set_text(GTK_LABEL(name_lab), line);
            gtk_label_set_text(GTK_LABEL(preview_lab), preview);
            gtk_label_set_xalign(GTK_LABEL(name_lab), 0);
            gtk_label_set_xalign(GTK_LABEL(preview_lab), 0);
            gtk_label_set_wrap(GTK_LABEL(name_lab), TRUE);
            gtk_label_set_wrap(GTK_LABEL(preview_lab), TRUE);
            gtk_widget_add_css_class(name_lab, "contact-name");
            gtk_widget_add_css_class(preview_lab, "contact-preview");
            gtk_box_append(GTK_BOX(col), name_lab);
            gtk_box_append(GTK_BOX(col), preview_lab);
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), col);
        }
        g_object_set_data_full(G_OBJECT(row), "number", g_strdup(rows[i].number), g_free);
        g_object_set_data_full(G_OBJECT(row), "name", g_strdup(rows[i].name), g_free);
        g_object_set_data(G_OBJECT(row), "ui", ui);
        {
            GtkGesture *click = gtk_gesture_click_new();
            gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 3);
            g_signal_connect(click, "pressed", G_CALLBACK(on_contact_pressed), row);
            gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(click));
        }
        gtk_list_box_append(GTK_LIST_BOX(ui->contacts_list), row);
    }
}

void on_search_changed(GtkEditable *editable, gpointer user) {
    Ui *ui = user;
    sim_copy(ui->filter, sizeof ui->filter, editable_text(GTK_WIDGET(editable)));
    ui->filter_gen++;
}

void on_search_activate(GtkSearchEntry *entry, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_SEARCH);
    GtkWidget *parent;
    (void)entry;
    sim_copy(req.text, sizeof req.text, editable_text(ui->search_entry));
    push_req(ui, &req);
    single_window_attach(ui);
    if (window_is_single(ui)) {
        window_show_page(ui, "thread");
        if (ui->search_list != NULL) {
            parent = gtk_widget_get_parent(ui->search_list);
            if (parent != NULL && req.text[0] != '\0') {
                gtk_widget_set_visible(parent, TRUE);
            }
        }
        return;
    }
    if (ui->search_window == NULL) {
        GtkWidget *box = vbox_new();
        ui->search_list = gtk_list_box_new();
        gtk_box_append(GTK_BOX(box), scrolled(ui->search_list));
        remember_tool(ui, &ui->search_window, "Message search", box, 480, 360);
    } else {
        gtk_window_present(GTK_WINDOW(ui->search_window));
    }
}

static void on_number_ok(GtkButton *button, gpointer user) {
    Ui *ui = user;
    char number[SIM_NUM_MAX];
    (void)button;
    if (!normalize_number(editable_text(ui->number_entry), number, sizeof number)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    gtk_widget_set_visible(ui->number_window, FALSE);
    gtk_editable_set_text(GTK_EDITABLE(ui->number_entry), "");
    if (ui->number_mode == 1) {
        sim_request req = req_kind(REQ_DIAL);
        sim_copy(req.text, sizeof req.text, number);
        push_req(ui, &req);
        present_call(ui);
        return;
    }
    open_chat(ui, number);
}

static void ask_number(Ui *ui, int dial) {
    if (ui->number_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *ok = gtk_button_new_with_label("OK");
        ui->number_window = gtk_window_new();
        ui->number_entry = gtk_entry_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->number_entry), "Phone number");
        gtk_window_set_transient_for(GTK_WINDOW(ui->number_window), GTK_WINDOW(ui->main_window));
        gtk_box_append(GTK_BOX(box), ui->number_entry);
        gtk_box_append(GTK_BOX(box), ok);
        gtk_window_set_child(GTK_WINDOW(ui->number_window), box);
        g_signal_connect(ok, "clicked", G_CALLBACK(on_number_ok), ui);
        g_signal_connect(ui->number_window, "close-request", G_CALLBACK(hide_on_close), NULL);
    }
    ui->number_mode = dial;
    gtk_window_set_title(GTK_WINDOW(ui->number_window), dial ? "Call" : "New message");
    gtk_widget_set_visible(ui->number_window, TRUE);
    gtk_window_present(GTK_WINDOW(ui->number_window));
}

void on_message_button(GtkButton *button, gpointer user) {
    (void)button;
    ask_number(user, 0);
}

void on_call_button(GtkButton *button, gpointer user) {
    (void)button;
    ask_number(user, 1);
}

static void on_calls_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user) {
    Ui *ui = user;
    int index = gtk_list_box_row_get_index(row);
    store_call call;
    (void)box;
    memset(&call, 0, sizeof call);
    g_mutex_lock(&ui->model_mu);
    if (index >= 0 && index < ui->ncalls) {
        call = ui->calls[index];
    } else {
        index = -1;
    }
    g_mutex_unlock(&ui->model_mu);
    if (index < 0 || call.peer[0] == '\0') {
        return;
    }
    if (sim_eq(call.result, "missed")) {
        window_see_missed_id(call.id);
    }
    open_chat(ui, call.peer);
}

static void build_calls_controls(Ui *ui, GtkWidget *box) {
    GtkWidget *dial = gtk_button_new_with_label("Dial");
    GtkWidget *mailbox = gtk_button_new_with_label("Mailbox");
    GtkWidget *id_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *wait_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ui->dial_entry = gtk_entry_new();
    ui->barring_pass = secret_entry();
    gtk_entry_set_placeholder_text(GTK_ENTRY(ui->dial_entry), "Number");
    gtk_entry_set_placeholder_text(GTK_ENTRY(ui->barring_pass), "Barring password");
    g_signal_connect(dial, "clicked", G_CALLBACK(on_dial_clicked), ui);
    g_signal_connect(mailbox, "clicked", G_CALLBACK(on_mailbox), ui);
    gtk_box_append(GTK_BOX(box), ui->dial_entry);
    gtk_box_append(GTK_BOX(box), dial);
    gtk_box_append(GTK_BOX(box), mailbox);
    add_forward_row(ui, box, 0, "Forward all");
    add_forward_row(ui, box, 1, "Forward when busy");
    add_forward_row(ui, box, 2, "Forward when unanswered");
    add_unreachable_row(ui, box);
    gtk_box_append(GTK_BOX(box), gtk_label_new("Barring"));
    gtk_box_append(GTK_BOX(box), ui->barring_pass);
    add_barring_row(ui, box, "Outgoing", 0);
    add_barring_row(ui, box, "Incoming", 1);
    add_barring_row(ui, box, "International", 2);
    gtk_box_append(GTK_BOX(box), gtk_label_new("Caller ID"));
    add_choice_button(id_row, ui, "Default", "n", 0, G_CALLBACK(on_caller_id));
    add_choice_button(id_row, ui, "Hide", "n", 1, G_CALLBACK(on_caller_id));
    add_choice_button(id_row, ui, "Show", "n", 2, G_CALLBACK(on_caller_id));
    gtk_box_append(GTK_BOX(box), id_row);
    gtk_box_append(GTK_BOX(box), gtk_label_new("Call waiting"));
    add_choice_button(wait_row, ui, "On", "on", 1, G_CALLBACK(on_call_waiting_svc));
    add_choice_button(wait_row, ui, "Off", "on", 0, G_CALLBACK(on_call_waiting_svc));
    gtk_box_append(GTK_BOX(box), wait_row);
}

void window_mount_calls(Ui *ui) {
    GtkWidget *pane;
    GtkWidget *scroll;
    if (ui == NULL || ui->main_window == NULL || ui->calls_list != NULL) {
        return;
    }
    pane = g_object_get_data(G_OBJECT(ui->main_window), "calls-pane");
    if (pane == NULL) {
        return;
    }
    ui->calls_list = gtk_list_box_new();
    gtk_widget_set_name(ui->calls_list, "calls-list");
    g_signal_connect(ui->calls_list, "row-activated", G_CALLBACK(on_calls_row_activated), ui);
    build_calls_controls(ui, pane);
    scroll = scrolled(ui->calls_list);
    gtk_widget_set_size_request(scroll, -1, 160);
    gtk_box_append(GTK_BOX(pane), scroll);
    ui->calls_window = ui->main_window;
    refresh_forward_owners(ui);
}

void show_calls(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    single_window_attach(ui);
    if (window_is_single(ui)) {
        window_set_named_visible(ui, "calls", TRUE);
        if (ui->calls_list != NULL) {
            gtk_widget_grab_focus(ui->calls_list);
        }
        query_forwards(ui);
        refresh_forward_owners(ui);
        return;
    }
    if (ui->calls_window == NULL) {
        GtkWidget *box = vbox_new();
        ui->calls_list = gtk_list_box_new();
        gtk_widget_set_name(ui->calls_list, "calls-list");
        g_signal_connect(ui->calls_list, "row-activated", G_CALLBACK(on_calls_row_activated), ui);
        build_calls_controls(ui, box);
        gtk_box_append(GTK_BOX(box), scrolled(ui->calls_list));
        remember_tool(ui, &ui->calls_window, "Calls", scrolled(box), 420, 640);
    } else {
        gtk_window_present(GTK_WINDOW(ui->calls_window));
    }
    query_forwards(ui);
}

static void on_pb_import(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_IMPORT_PB);
}

static void on_pb_write(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_WRITE_PB);
    (void)button;
    req.n1 = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->pb_index));
    req.n2 = selected_index(ui->pb_memory, 1);
    sim_copy(req.text, sizeof req.text, editable_text(ui->pb_number));
    sim_copy(req.name, sizeof req.name, editable_text(ui->pb_name));
    push_req(ui, &req);
}

static void on_pb_delete(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_DELETE_PB);
    (void)button;
    req.n1 = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->pb_index));
    req.n2 = selected_index(ui->pb_memory, 1);
    if (req.n1 <= 0) {
        show_notice(ui, "Phonebook index is missing");
        return;
    }
    confirm_req(ui, GTK_WINDOW(ui->pb_window), "Delete this entry from the modem phonebook? The local contact stays.",
                &req);
}

void show_phonebook(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    const char *memories[] = {"SIM", "ME", NULL};
    (void)action;
    (void)param;
    single_window_attach(ui);
    if (ui->pb_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *import_b = gtk_button_new_with_label("Import");
        GtkWidget *write_b = gtk_button_new_with_label("Write");
        GtkWidget *delete_b = gtk_button_new_with_label("Delete");
        ui->pb_list = gtk_list_box_new();
        ui->pb_name = gtk_entry_new();
        ui->pb_number = gtk_entry_new();
        ui->pb_index = gtk_spin_button_new_with_range(0, 250, 1);
        ui->pb_memory = gtk_drop_down_new_from_strings(memories);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->pb_name), "Name");
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->pb_number), "Number");
        g_signal_connect(import_b, "clicked", G_CALLBACK(on_pb_import), ui);
        g_signal_connect(write_b, "clicked", G_CALLBACK(on_pb_write), ui);
        g_signal_connect(delete_b, "clicked", G_CALLBACK(on_pb_delete), ui);
        gtk_box_append(GTK_BOX(box), gtk_label_new("Names longer than 14 characters are truncated on the modem."));
        gtk_box_append(GTK_BOX(box), labeled("Index", ui->pb_index));
        gtk_box_append(GTK_BOX(box), labeled("Memory", ui->pb_memory));
        gtk_box_append(GTK_BOX(box), ui->pb_name);
        gtk_box_append(GTK_BOX(box), ui->pb_number);
        gtk_box_append(GTK_BOX(row), import_b);
        gtk_box_append(GTK_BOX(row), write_b);
        gtk_box_append(GTK_BOX(row), delete_b);
        gtk_box_append(GTK_BOX(box), row);
        gtk_box_append(GTK_BOX(box), scrolled(ui->pb_list));
        if (window_is_single(ui)) {
            window_set_page(ui, "phonebook", box);
            ui->pb_window = ui->main_window;
            return;
        }
        remember_tool(ui, &ui->pb_window, "Phonebook", box, 420, 520);
        return;
    }
    if (window_is_single(ui)) {
        window_show_page(ui, "phonebook");
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->pb_window));
}
