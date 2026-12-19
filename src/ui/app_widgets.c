#define _GNU_SOURCE

#include "app_internal.h"

char *buffer_text(GtkTextBuffer *buf) {
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    return gtk_text_buffer_get_text(buf, &start, &end, FALSE);
}

const char *editable_text(GtkWidget *widget) {
    const char *text = gtk_editable_get_text(GTK_EDITABLE(widget));
    return text != NULL ? text : "";
}

int selected_index(GtkWidget *drop, int max_index) {
    guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(drop));
    if (sel > (guint)max_index) {
        return 0;
    }
    return (int)sel;
}

void format_local(const char *iso, char *out, size_t n) {
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int min = 0;
    int sec = 0;
    struct tm utc;
    struct tm local;
    time_t when;
    if (iso == NULL || sscanf(iso, "%d-%d-%dT%d:%d:%d", &year, &month, &day, &hour, &min, &sec) != 6) {
        sim_copy(out, n, iso != NULL ? iso : "");
        return;
    }
    memset(&utc, 0, sizeof utc);
    utc.tm_year = year - 1900;
    utc.tm_mon = month - 1;
    utc.tm_mday = day;
    utc.tm_hour = hour;
    utc.tm_min = min;
    utc.tm_sec = sec;
    when = timegm(&utc);
    if (when == (time_t)-1 || localtime_r(&when, &local) == NULL || strftime(out, n, "%Y-%m-%d %H:%M", &local) == 0) {
        sim_copy(out, n, iso);
    }
}

void title_word(const char *in, char *out, size_t n) {
    sim_copy(out, n, in != NULL ? in : "");
    if (out[0] >= 'a' && out[0] <= 'z') {
        out[0] = (char)(out[0] - 'a' + 'A');
    }
}

void list_clear(GtkWidget *box) {
    GtkWidget *child = gtk_widget_get_first_child(box);
    while (child != NULL) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
#if GTK_CHECK_VERSION(4, 10, 0)
        gtk_list_box_remove(GTK_LIST_BOX(box), child);
#else
        gtk_widget_unparent(child);
#endif
        child = next;
    }
}

GtkWidget *vbox_new(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    return box;
}

GtkWidget *scrolled(GtkWidget *child) {
    GtkWidget *window = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(window), child);
    gtk_widget_set_vexpand(window, TRUE);
    gtk_widget_set_hexpand(window, TRUE);
    return window;
}

GtkWidget *labeled(const char *name, GtkWidget *child) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *lab = gtk_label_new(name);
    gtk_widget_set_hexpand(child, TRUE);
    gtk_box_append(GTK_BOX(box), lab);
    gtk_box_append(GTK_BOX(box), child);
    return box;
}

GtkWidget *view_new(void) {
    GtkWidget *view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
    return view;
}

void set_view_text(GtkWidget *view, const char *text) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    gtk_text_buffer_set_text(buf, text != NULL ? text : "", -1);
}

int normalize_number(const char *in, char *out, size_t n) {
    return number_normalize(in, out, n) == SIM_OK;
}

gboolean hide_on_close(GtkWindow *win, gpointer user) {
    (void)user;
    gtk_widget_set_visible(GTK_WIDGET(win), FALSE);
    return TRUE;
}

void remember_tool(Ui *ui, GtkWidget **slot, const char *title, GtkWidget *child, int w, int h) {
    GtkWidget *win;
    if (*slot != NULL) {
        gtk_window_present(GTK_WINDOW(*slot));
        return;
    }
    win = gtk_window_new();
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(ui->main_window));
    gtk_window_set_title(GTK_WINDOW(win), title);
    gtk_window_set_default_size(GTK_WINDOW(win), w, h);
    gtk_window_set_child(GTK_WINDOW(win), child);
    g_signal_connect(win, "close-request", G_CALLBACK(hide_on_close), NULL);
    *slot = win;
    gtk_window_present(GTK_WINDOW(win));
}

unsigned mix_text(unsigned h, const char *text) {
    if (text == NULL) {
        return h;
    }
    while (*text != '\0') {
        h = h * 33u + (unsigned char)(*text);
        text++;
    }
    return h;
}

static void strip_trailing_slash(char *text) {
    size_t n;
    if (text == NULL) {
        return;
    }
    n = strlen(text);
    while (n > 1 && text[n - 1] == '/') {
        text[--n] = '\0';
    }
}

static int dirs_equal(const char *a, const char *b) {
    char left[SIM_PATH_MAX];
    char right[SIM_PATH_MAX];
    char real_left[PATH_MAX];
    char real_right[PATH_MAX];
    if (a == NULL || b == NULL) {
        return 0;
    }
    sim_copy(left, sizeof left, a);
    sim_copy(right, sizeof right, b);
    strip_trailing_slash(left);
    strip_trailing_slash(right);
    if (sim_eq(left, right)) {
        return 1;
    }
    if (realpath(left, real_left) != NULL && realpath(right, real_right) != NULL && sim_eq(real_left, real_right)) {
        return 1;
    }
    return 0;
}

static int join_tls_path(char *out, size_t n, const char *dir, const char *name) {
    size_t dir_len;
    size_t name_len;
    int slash;
    if (out == NULL || dir == NULL || dir[0] == '\0' || name == NULL || name[0] == '\0' || n == 0) {
        return -1;
    }
    dir_len = strlen(dir);
    name_len = strlen(name);
    slash = dir[dir_len - 1] != '/';
    if (dir_len + (size_t)slash + name_len + 1 > n) {
        return -1;
    }
    memcpy(out, dir, dir_len);
    if (slash) {
        out[dir_len] = '/';
        memcpy(out + dir_len + 1, name, name_len + 1);
    } else {
        memcpy(out + dir_len, name, name_len + 1);
    }
    return 0;
}

static int write_full(int fd, const char *buf, size_t n) {
    size_t off = 0;
    while (off < n) {
        ssize_t wrote = write(fd, buf + off, n - off);
        if (wrote < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (wrote == 0) {
            return -1;
        }
        off += (size_t)wrote;
    }
    return 0;
}

static int same_file(const char *a, const char *b) {
    struct stat left;
    struct stat right;
    if (stat(a, &left) != 0 || stat(b, &right) != 0) {
        return 0;
    }
    return left.st_ino == right.st_ino && left.st_dev == right.st_dev;
}

static int copy_file_0600(const char *src, const char *dst) {
    int in_fd;
    int out_fd;
    char buf[8192];
    ssize_t got;
    if (src == NULL || dst == NULL) {
        return -1;
    }
    if (same_file(src, dst)) {
        out_fd = open(dst, O_RDONLY | O_CLOEXEC);
        if (out_fd < 0 || fchmod(out_fd, 0600) != 0) {
            if (out_fd >= 0) {
                close(out_fd);
            }
            return -1;
        }
        return close(out_fd) == 0 ? 0 : -1;
    }
    in_fd = open(src, O_RDONLY | O_CLOEXEC);
    if (in_fd < 0) {
        return -1;
    }
    out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (out_fd < 0) {
        close(in_fd);
        return -1;
    }
    if (fchmod(out_fd, 0600) != 0) {
        close(in_fd);
        close(out_fd);
        return -1;
    }
    for (;;) {
        got = read(in_fd, buf, sizeof buf);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            close(in_fd);
            close(out_fd);
            return -1;
        }
        if (got == 0) {
            break;
        }
        if (write_full(out_fd, buf, (size_t)got) != 0) {
            close(in_fd);
            close(out_fd);
            return -1;
        }
    }
    close(in_fd);
    if (close(out_fd) != 0) {
        return -1;
    }
    return 0;
}

static void store_tls_path(Ui *ui, GtkWidget *entry, const char *path) {
    char *dst = NULL;
    size_t cap = 0;
    if (strlen(path) >= SIM_PATH_MAX) {
        show_notice(ui, "Could not copy the TLS file");
        return;
    }
    gtk_editable_set_text(GTK_EDITABLE(entry), path);
    if (entry == ui->set_ca) {
        dst = ui->cfg->tls_ca;
        cap = sizeof ui->cfg->tls_ca;
    } else if (entry == ui->set_cert) {
        dst = ui->cfg->tls_cert;
        cap = sizeof ui->cfg->tls_cert;
    } else if (entry == ui->set_key) {
        dst = ui->cfg->tls_key;
        cap = sizeof ui->cfg->tls_key;
    }
    if (dst == NULL) {
        return;
    }
    g_mutex_lock(&ui->req_mu);
    sim_copy(dst, cap, path);
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
}

static void apply_tls_choice(Ui *ui, GtkWidget *entry, const char *path, const char *tls_name) {
    char *parent;
    char dest[SIM_PATH_MAX];
    const char *stored = path;
    if (ui == NULL || entry == NULL || path == NULL || path[0] == '\0' || tls_name == NULL) {
        return;
    }
    parent = g_path_get_dirname(path);
    if (parent != NULL && dirs_equal(parent, ui->cfg->config_dir)) {
        g_free(parent);
        store_tls_path(ui, entry, path);
        return;
    }
    g_free(parent);
    if (join_tls_path(dest, sizeof dest, ui->cfg->config_dir, tls_name) != 0 || copy_file_0600(path, dest) != 0) {
        show_notice(ui, "Could not copy the TLS file");
        return;
    }
    stored = dest;
    store_tls_path(ui, entry, stored);
}

static void on_pick_file(GtkWidget *widget, int response, gpointer user) {
    PickTarget *pick = user;
    if (response == GTK_RESPONSE_ACCEPT) {
        GFile *file;
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(widget));
        G_GNUC_END_IGNORE_DEPRECATIONS
        if (file != NULL) {
            char *path = g_file_get_path(file);
            if (path != NULL) {
                if (pick->tls_name[0] != '\0') {
                    apply_tls_choice(pick->ui, pick->entry, path, pick->tls_name);
                } else {
                    gtk_editable_set_text(GTK_EDITABLE(pick->entry), path);
                }
                g_free(path);
            }
            g_object_unref(file);
        }
    }
    gtk_window_destroy(GTK_WINDOW(widget));
    g_free(pick);
}

static void pick_file(Ui *ui, GtkWidget *entry, const char *title, const char *tls_name) {
    GtkWidget *dialog;
    PickTarget *pick = g_new0(PickTarget, 1);
    pick->entry = entry;
    pick->ui = ui;
    if (tls_name != NULL) {
        sim_copy(pick->tls_name, sizeof pick->tls_name, tls_name);
    }
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    dialog = gtk_file_chooser_dialog_new(title, GTK_WINDOW(ui->main_window), GTK_FILE_CHOOSER_ACTION_OPEN, "_Cancel",
                                         GTK_RESPONSE_CANCEL, "_Open", GTK_RESPONSE_ACCEPT, NULL);
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_signal_connect(dialog, "response", G_CALLBACK(on_pick_file), pick);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void on_pick_clicked(GtkButton *button, gpointer user) {
    Ui *ui = user;
    GtkWidget *entry = g_object_get_data(G_OBJECT(button), "entry");
    pick_file(ui, entry, "Choose a file", NULL);
}

static void on_tls_choose(GtkButton *button, gpointer user) {
    Ui *ui = user;
    GtkWidget *entry = g_object_get_data(G_OBJECT(button), "entry");
    const char *tls_name = g_object_get_data(G_OBJECT(button), "tls");
    pick_file(ui, entry, "Choose a file", tls_name);
}

GtkWidget *path_row(Ui *ui, const char *name, GtkWidget **entry_out) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *entry = gtk_entry_new();
    GtkWidget *button = gtk_button_new_with_label("Browse");
    *entry_out = entry;
    gtk_widget_set_hexpand(entry, TRUE);
    g_object_set_data(G_OBJECT(button), "entry", entry);
    g_signal_connect(button, "clicked", G_CALLBACK(on_pick_clicked), ui);
    gtk_box_append(GTK_BOX(box), gtk_label_new(name));
    gtk_box_append(GTK_BOX(box), entry);
    gtk_box_append(GTK_BOX(box), button);
    return box;
}

int entry_fits(const char *text, size_t cap) {
    return text == NULL || strlen(text) < cap;
}

void copy_entry(char *dst, size_t n, GtkWidget *entry) {
    sim_copy(dst, n, editable_text(entry));
}

GtkWidget *secret_entry(void) {
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(entry), FALSE);
    return entry;
}

GtkWidget *section_frame(const char *title, GtkWidget **body) {
    GtkWidget *frame = gtk_frame_new(title);
    GtkWidget *box = vbox_new();
    gtk_frame_set_child(GTK_FRAME(frame), box);
    *body = box;
    return frame;
}

GtkWidget *tls_row(Ui *ui, const char *name, GtkWidget *entry, const char *tls_name) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *button = gtk_button_new_with_label("Choose");
    gtk_widget_set_hexpand(entry, TRUE);
    g_object_set_data(G_OBJECT(button), "entry", entry);
    g_object_set_data_full(G_OBJECT(button), "tls", g_strdup(tls_name), g_free);
    g_signal_connect(button, "clicked", G_CALLBACK(on_tls_choose), ui);
    gtk_box_append(GTK_BOX(row), gtk_label_new(name));
    gtk_box_append(GTK_BOX(row), entry);
    gtk_box_append(GTK_BOX(row), button);
    return row;
}

void window_mount_calls(Ui *ui);
GtkWidget *window_thread_column(Ui *ui);
void window_refresh_thread(Ui *ui);
void refresh_forward_owners(Ui *ui);

__attribute__((weak)) void *call_panel_widget(void *ui) {
    (void)ui;
    return NULL;
}

__attribute__((weak)) void attach_raw_page(void *box) {
    (void)box;
}

static int64_t g_seen_missed[256];
static int g_seen_n;
static unsigned g_seen_gen;

static int missed_is_seen(int64_t id) {
    int i;
    for (i = 0; i < g_seen_n; i++) {
        if (g_seen_missed[i] == id) {
            return 1;
        }
    }
    return 0;
}

unsigned window_missed_gen(void) {
    return g_seen_gen;
}

void window_see_missed_id(int64_t id) {
    if (id <= 0 || missed_is_seen(id)) {
        return;
    }
    if (g_seen_n >= (int)(sizeof g_seen_missed / sizeof g_seen_missed[0])) {
        g_seen_n = 0;
    }
    g_seen_missed[g_seen_n++] = id;
    g_seen_gen++;
}

void window_see_missed_peer(Ui *ui, const char *peer) {
    int64_t ids[UI_CALLS];
    int n = 0;
    int i;
    if (ui == NULL || peer == NULL || peer[0] == '\0') {
        return;
    }
    g_mutex_lock(&ui->model_mu);
    for (i = 0; i < ui->ncalls && n < UI_CALLS; i++) {
        if (sim_eq(ui->calls[i].result, "missed") && numbers_same(ui->calls[i].peer, peer)) {
            ids[n++] = ui->calls[i].id;
        }
    }
    g_mutex_unlock(&ui->model_mu);
    for (i = 0; i < n; i++) {
        window_see_missed_id(ids[i]);
    }
}

int window_missed_unseen(Ui *ui, const char *peer) {
    int n = 0;
    int i;
    if (ui == NULL || peer == NULL) {
        return 0;
    }
    g_mutex_lock(&ui->model_mu);
    for (i = 0; i < ui->ncalls; i++) {
        if (!sim_eq(ui->calls[i].result, "missed") || !numbers_same(ui->calls[i].peer, peer)) {
            continue;
        }
        if (!missed_is_seen(ui->calls[i].id)) {
            n++;
        }
    }
    g_mutex_unlock(&ui->model_mu);
    return n;
}

int window_is_single(const Ui *ui) {
    if (ui == NULL || ui->main_window == NULL) {
        return 0;
    }
    return g_object_get_data(G_OBJECT(ui->main_window), "single-window") != NULL;
}

static GtkStack *window_stack(const Ui *ui) {
    if (!window_is_single(ui)) {
        return NULL;
    }
    return g_object_get_data(G_OBJECT(ui->main_window), "window-stack");
}

void window_show_page(Ui *ui, const char *name) {
    GtkStack *stack = window_stack(ui);
    if (stack == NULL || name == NULL || gtk_stack_get_child_by_name(stack, name) == NULL) {
        return;
    }
    gtk_stack_set_visible_child_name(stack, name);
    window_set_named_visible(ui, "calls", FALSE);
    window_set_named_visible(ui, "raw-page", FALSE);
}

void window_set_page(Ui *ui, const char *name, GtkWidget *child) {
    GtkStack *stack = window_stack(ui);
    if (stack == NULL || name == NULL || child == NULL) {
        return;
    }
    if (gtk_stack_get_child_by_name(stack, name) == NULL) {
        gtk_stack_add_named(stack, child, name);
    }
    gtk_stack_set_visible_child_name(stack, name);
}

/* The parent holds the only reference. Keep one across unparent or GTK finalizes the widget.
 * Viewport and scrolled window also store the child aside from the sibling list. */
static void detach_kept(GtkWidget *child) {
    GtkWidget *old = gtk_widget_get_parent(child);
    if (old == NULL) {
        return;
    }
    gtk_widget_unparent(child);
    if (GTK_IS_VIEWPORT(old) && gtk_viewport_get_child(GTK_VIEWPORT(old)) == child) {
        gtk_viewport_set_child(GTK_VIEWPORT(old), NULL);
    } else if (GTK_IS_SCROLLED_WINDOW(old) && gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(old)) == child) {
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(old), NULL);
    }
}

static void reparent_box(GtkWidget *child, GtkWidget *box) {
    GtkWidget *old;
    if (child == NULL || box == NULL) {
        return;
    }
    old = gtk_widget_get_parent(child);
    if (old == box) {
        return;
    }
    g_object_ref(child);
    detach_kept(child);
    gtk_box_append(GTK_BOX(box), child);
    g_object_unref(child);
}

static GtkWidget *scrolled_kept(GtkWidget *child) {
    GtkWidget *window;
    g_object_ref(child);
    detach_kept(child);
    window = scrolled(child);
    g_object_unref(child);
    return window;
}

static const char k_messenger_css[] =
    "window.messenger { background-color: #f3f6fb; }\n"
    "window.messenger headerbar { background: #0078d7; color: #ffffff; }\n"
    "window.messenger headerbar title { color: #ffffff; }\n"
    "window.messenger headerbar button { background-color: rgba(255,255,255,0.16); color: #ffffff; border-radius: 4px; }\n"
    "window.messenger list { background-color: #ffffff; }\n"
    "window.messenger row:hover { background-color: #e8f2fc; }\n"
    "window.messenger row:selected { background-color: #cce4f7; }\n"
    "window.messenger .contact-name { font-weight: 700; color: #1a1a1a; }\n"
    "window.messenger .contact-preview { color: #6b7280; font-size: 12px; }\n"
    "window.messenger .message-you { color: #0078d7; font-weight: 700; }\n"
    "window.messenger .message-them { color: #7a2e8a; font-weight: 700; }\n"
    "window.messenger .message-body { color: #1a1a1a; }\n"
    "window.messenger .message-time { color: #6b7280; font-size: 11px; }\n"
    "window.messenger .hint { color: #6b7280; font-size: 11px; }\n"
    "window.messenger .thread-title { color: #1a1a1a; font-size: 16px; font-weight: 700; }\n"
    "window.messenger textview { background-color: #ffffff; color: #1a1a1a; }\n";

void messenger_style_window(GtkWidget *window) {
    static int loaded;
    if (!loaded) {
        GtkCssProvider *css = gtk_css_provider_new();
        GdkDisplay *display = gdk_display_get_default();
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        gtk_css_provider_load_from_data(css, k_messenger_css, -1);
        G_GNUC_END_IGNORE_DEPRECATIONS
        if (display != NULL) {
            gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(css),
                                                       GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            loaded = 1;
        }
        g_object_unref(css);
    }
    if (window != NULL) {
        gtk_widget_add_css_class(window, "messenger");
    }
}

static GtkWidget *find_named(GtkWidget *widget, const char *name) {
    const char *got;
    GtkWidget *child;
    if (widget == NULL || name == NULL) {
        return NULL;
    }
    got = gtk_widget_get_name(widget);
    if (got != NULL && strcmp(got, name) == 0) {
        return widget;
    }
    for (child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *found = find_named(child, name);
        if (found != NULL) {
            return found;
        }
    }
    return NULL;
}

void window_set_named_visible(Ui *ui, const char *name, int on) {
    GtkWidget *widget;
    if (ui == NULL || ui->main_window == NULL || name == NULL) {
        return;
    }
    widget = find_named(ui->main_window, name);
    if (widget != NULL) {
        gtk_widget_set_visible(widget, on ? TRUE : FALSE);
    }
}

static int note_is_on(const char *text) {
    return text != NULL && text[0] == 'o' && text[1] == 'n' && (text[2] == '\0' || text[2] == ' ');
}

static int text_keeps_banner(const char *text) {
    if (text == NULL || text[0] == '\0') {
        return 0;
    }
    return sim_has(text, "Empty store") || sim_has(text, "Modem missing") || sim_has(text, "modem missing") ||
           sim_has(text, "Service is not running") || sim_has(text, "service down");
}

static void presence_line(const session_info *info, char *out, size_t n) {
    int home = info->connected && info->registered == 1;
    int roam = info->connected && info->registered == 5;
    const char *oper = info->operator_name;
    if (!home && !roam) {
        sim_copy(out, n, "Offline");
        return;
    }
    if (roam && oper[0] == '\0') {
        sim_copy(out, n, "Online · roaming");
        return;
    }
    if (roam) {
        sim_fmt(out, n, "Online · %s · roaming", oper);
        return;
    }
    if (oper[0] == '\0') {
        sim_copy(out, n, "Online");
        return;
    }
    sim_fmt(out, n, "Online · %s", oper);
}

static void detail_line(const Ui *ui, const session_info *info, char *out, size_t n) {
    char signal[32];
    char next[768];
    char extra[768];
    const char *reg = "not registered";
    const char *number = info->own_number[0] != '\0' ? info->own_number : "No SIM number";
    const char *oper = info->operator_name[0] != '\0' ? info->operator_name : "No operator";
    const char *svc = info->connected ? "service connected" : "service down";
    if (info->registered == 1) {
        reg = "registered";
    } else if (info->registered == 5) {
        reg = "roaming";
    } else if (info->registered < 0) {
        reg = "registration unknown";
    }
    if (info->rssi < 0 || info->rssi > 31) {
        sim_copy(signal, sizeof signal, "signal unknown");
    } else {
        sim_fmt(signal, sizeof signal, "signal %d/31", info->rssi);
    }
    if (info->unsupported[0] != '\0') {
        sim_fmt(next, sizeof next, "%s    %s    %s    %s    Unsupported: %s", number, oper, reg, signal,
                info->unsupported);
    } else {
        sim_fmt(next, sizeof next, "%s    %s    %s    %s", number, oper, reg, signal);
    }
    sim_fmt(extra, sizeof extra, "%s    %s", next, svc);
    sim_copy(next, sizeof next, extra);
    if (ui != NULL && note_is_on(ui->fwd_note[0])) {
        sim_fmt(extra, sizeof extra, "%s    Unconditional forwarding is on", next);
        sim_copy(next, sizeof next, extra);
    }
    if (ui != NULL && (sim_has(ui->notice, "Voicemail recorder unavailable") ||
                       sim_has(info->error, "Voicemail recorder unavailable") ||
                       sim_has(info->unsupported, "Voicemail recorder unavailable"))) {
        sim_fmt(extra, sizeof extra, "%s    Voicemail recorder unavailable", next);
        sim_copy(next, sizeof next, extra);
    }
    sim_copy(out, n, next);
}

static void apply_presence(Ui *ui) {
    char face[160];
    char detail[768];
    if (ui == NULL || ui->status_label == NULL) {
        return;
    }
    presence_line(&ui->info, face, sizeof face);
    detail_line(ui, &ui->info, detail, sizeof detail);
    gtk_label_set_text(GTK_LABEL(ui->status_label), face);
    gtk_widget_set_tooltip_text(ui->status_label, detail);
}

static void keep_banner(Ui *ui) {
    if (ui == NULL || ui->banner == NULL) {
        return;
    }
    if (!ui->info.connected || text_keeps_banner(ui->info.error) || text_keeps_banner(ui->notice)) {
        gtk_widget_set_visible(ui->banner, TRUE);
    }
}

void single_window_attach(void *ui) {
    Ui *u = ui;
    GtkWidget *root;
    GtkWidget *paned;
    GtkWidget *calls_pane;
    GtkWidget *raw;
    GtkWidget *search_scroll;
    GtkStack *stack;
    GtkWidget *thread;
    GtkWidget *contacts_scroll;
    void *panel;
    if (u == NULL || u->main_window == NULL || u->contacts_list == NULL || u->status_label == NULL) {
        return;
    }
    if (g_object_get_data(G_OBJECT(u->main_window), "single-window") != NULL) {
        return;
    }
    messenger_style_window(u->main_window);
    root = vbox_new();
    gtk_widget_set_name(root, "single-window");
    reparent_box(u->banner, root);
    reparent_box(u->status_label, root);
    reparent_box(u->pause_label, root);
    reparent_box(u->search_entry, root);
#if GTK_CHECK_VERSION(4, 10, 0)
    if (u->search_entry != NULL) {
        gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(u->search_entry), "Find a contact");
    }
#endif
    stack = GTK_STACK(gtk_stack_new());
    gtk_widget_set_vexpand(GTK_WIDGET(stack), TRUE);
    gtk_widget_set_hexpand(GTK_WIDGET(stack), TRUE);
    thread = window_thread_column(u);
    gtk_stack_add_named(stack, thread, "thread");
    contacts_scroll = scrolled_kept(u->contacts_list);
    gtk_widget_set_size_request(contacts_scroll, 280, -1);
    paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(paned), contacts_scroll);
    gtk_paned_set_end_child(GTK_PANED(paned), GTK_WIDGET(stack));
    gtk_paned_set_resize_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_resize_end_child(GTK_PANED(paned), TRUE);
    gtk_widget_set_vexpand(paned, TRUE);
    gtk_box_append(GTK_BOX(root), paned);
    calls_pane = vbox_new();
    gtk_widget_set_name(calls_pane, "calls");
    g_object_set_data(G_OBJECT(u->main_window), "calls-pane", calls_pane);
    g_object_set_data(G_OBJECT(u->main_window), "window-stack", stack);
    gtk_widget_set_visible(calls_pane, FALSE);
    gtk_box_append(GTK_BOX(root), calls_pane);
    if (u->search_list == NULL) {
        u->search_list = gtk_list_box_new();
    }
    search_scroll = scrolled_kept(u->search_list);
    gtk_widget_set_visible(search_scroll, FALSE);
    gtk_widget_set_size_request(search_scroll, -1, 120);
    gtk_box_append(GTK_BOX(root), search_scroll);
    reparent_box(u->notice_label, root);
    raw = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(raw, "raw-page");
    attach_raw_page(raw);
    gtk_widget_set_visible(raw, FALSE);
    gtk_box_append(GTK_BOX(root), raw);
    panel = call_panel_widget(u);
    if (panel != NULL) {
        gtk_widget_set_visible(GTK_WIDGET(panel), FALSE);
        gtk_box_append(GTK_BOX(root), GTK_WIDGET(panel));
    }
    window_mount_calls(u);
    g_object_set_data(G_OBJECT(u->main_window), "single-window", u->main_window);
    gtk_window_set_child(GTK_WINDOW(u->main_window), root);
    if (u->cfg != NULL && u->cfg->window_w <= 320) {
        gtk_window_set_default_size(GTK_WINDOW(u->main_window), 980, 700);
    }
}

void window_refresh_chrome(Ui *ui) {
    static int forwards_queried;
    GtkWidget *search_parent;
    single_window_attach(ui);
    if (ui == NULL) {
        return;
    }
    apply_presence(ui);
    keep_banner(ui);
    refresh_forward_owners(ui);
    if (!forwards_queried && ui->info.connected) {
        forwards_queried = 1;
        query_forwards(ui);
    }
    if (ui->search_list != NULL) {
        search_parent = gtk_widget_get_parent(ui->search_list);
        if (search_parent != NULL) {
            gtk_widget_set_visible(search_parent, ui->search_on);
        }
    }
    window_refresh_thread(ui);
}
