#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/stat.h>

#include <gtk/gtk.h>

#if !GLIB_CHECK_VERSION(2, 74, 0)
#define G_APPLICATION_DEFAULT_FLAGS G_APPLICATION_FLAGS_NONE
#endif

#include "app.h"

#include "sim7600/pdu.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#define UI_CONTACTS 256
#define UI_CALLS 128
#define UI_CHATS 8
#define UI_MSG 120
#define UI_SEARCH 40
#define UI_EV 24
#define UI_REQ 16

static char g_file_port[64];
static int g_file_baud;
static int g_have_file_modem;

void app_note_file_modem(const char *port, int baud) {
    sim_copy(g_file_port, sizeof g_file_port, port != NULL ? port : "");
    g_file_baud = baud;
    g_have_file_modem = 1;
}

static const char *k_pause_text =
    "Transparent mode seizes the AT port. Send +++ to leave it. "
    "SMS, calls, data-mode changes, GNSS, USSD, HTTP, FTP, and mail stay paused until then.";

typedef struct Ui Ui;

typedef struct {
    char peer[SIM_NUM_MAX];
    int nmsgs;
    store_message msgs[UI_MSG];
} UiChat;

typedef struct {
    Ui *ui;
    int slot;
    GtkWidget *window;
    GtkWidget *log;
    GtkTextBuffer *composer;
    GtkWidget *counter;
    char peer[SIM_NUM_MAX];
    int shown_n;
    int64_t shown_tail;
    char shown_status[16];
} ChatUi;

typedef struct {
    char peer[SIM_NUM_MAX];
    int open;
} UiOpen;

struct Ui {
    GtkApplication *app;
    session *sess;
    app_config *cfg;
    const platform *io;
    GThread *worker;
    GMutex req_mu;
    GMutex model_mu;
    GDBusConnection *bus;
    guint action_sub;
    int started;
    int closing;
    int quit_posted;
    int cfg_dirty;
    unsigned carrier_seen;
    int need_pin;
    int need_puk;
    int pin_left_ui;
    int puk_left_ui;
    int volume_sent;
    int audio_sent;
    int audio_filling;
    int handset_hold;
    int ring_chimed;
    int model_ready;
    unsigned model_rev;
    int shown_call_state;
    int shown_call_held;
    int call_timing;
    gint64 call_mark;
    int number_mode;
    unsigned contact_sig;
    unsigned calls_sig;
    unsigned pb_sig;
    unsigned search_sig;
    unsigned filter_gen;
    unsigned seen_filter;
    unsigned http_gen;
    unsigned seen_http;
    unsigned sock_gen;
    unsigned seen_sock;
    char filter[128];
    char notice[512];
    char fwd_note[3][160];
    unsigned fwd_seq[3];
    unsigned fwd_shown[3];
    char notify_peer[SIM_NUM_MAX];
    int notify_is_call;

    sim_request reqs[UI_REQ];
    int req_n;
    UiOpen opens[UI_CHATS];

    session_info info;
    int ncontacts;
    store_contact contacts[UI_CONTACTS];
    int ncalls;
    store_call calls[UI_CALLS];
    UiChat chats[UI_CHATS];
    int nsearch;
    store_message search[UI_SEARCH];
    int search_on;
    int nev;
    session_event evs[UI_EV];
    char *http_show;
    char *http_file;
    size_t http_file_len;
    char *sock_text;
    size_t sock_len;

    GtkWidget *main_window;
    GtkWidget *status_label;
    GtkWidget *banner;
    GtkWidget *banner_label;
    GtkWidget *pin_button;
    GtkWidget *pause_label;
    GtkWidget *notice_label;
    GtkWidget *contacts_list;
    GtkWidget *search_entry;
    ChatUi chat_ui[UI_CHATS];

    GtkWidget *number_window;
    GtkWidget *number_entry;
    GtkWidget *pin_window;
    GtkWidget *pin_entry;
    GtkWidget *pin_attempts;
    GtkWidget *puk_window;
    GtkWidget *puk_entry;
    GtkWidget *puk_new_entry;
    GtkWidget *puk_attempts;
    GtkWidget *call_window;
    GtkWidget *call_label;
    GtkWidget *call_pad;
    GtkWidget *call_keys[12];
    GtkWidget *call_tones_label;
    char call_tones[33];
    GtkWidget *call_answer;
    GtkWidget *call_voicemail;
    GtkWidget *call_decline;
    GtkWidget *call_hangup;
    GtkWidget *call_mute;
    GtkWidget *call_speaker;
    GtkWidget *call_hold;
    GtkWidget *call_join;
    GtkWidget *call_answer_waiting;
    GtkWidget *call_decline_waiting;

    GtkWidget *calls_window;
    GtkWidget *calls_list;
    GtkWidget *dial_entry;
    GtkWidget *fwd_entry[3];
    GtkWidget *fwd_label[3];
    GtkWidget *barring_pass;
    GtkWidget *pb_window;
    GtkWidget *pb_list;
    GtkWidget *pb_name;
    GtkWidget *pb_number;
    GtkWidget *pb_index;
    GtkWidget *pb_memory;
    GtkWidget *data_window;
    GtkWidget *data_label;
    GtkWidget *gps_window;
    GtkWidget *gps_label;
    GtkWidget *ussd_window;
    GtkWidget *ussd_entry;
    GtkWidget *ussd_label;
    GtkWidget *sock_window;
    GtkWidget *sock_host;
    GtkWidget *sock_port;
    GtkWidget *sock_link;
    GtkWidget *sock_udp;
    GtkWidget *sock_tls;
    GtkWidget *sock_verify_off;
    GtkWidget *sock_transparent;
    GtkWidget *sock_hex;
    GtkWidget *sock_send;
    GtkWidget *sock_ca;
    GtkWidget *sock_tls_note;
    GtkWidget *sock_view;
    GtkWidget *http_window;
    GtkWidget *http_method;
    GtkWidget *http_url;
    GtkWidget *http_headers;
    GtkWidget *http_body;
    GtkWidget *http_console;
    GtkWidget *http_view;
    GtkWidget *ftp_window;
    GtkWidget *ftp_remote;
    GtkWidget *ftp_local;
    GtkWidget *ftp_active;
    GtkWidget *ftp_note;
    GtkWidget *ftp_view;
    GtkWidget *mail_window;
    GtkWidget *mail_to;
    GtkWidget *mail_subject;
    GtkWidget *mail_body;
    GtkWidget *mail_attach;
    GtkWidget *mail_index;
    GtkWidget *mail_view;
    GtkWidget *search_window;
    GtkWidget *search_list;
    GtkWidget *settings_window;
    GtkWidget *set_baud;
    GtkWidget *set_port;
    GtkWidget *set_gnss;
    GtkWidget *set_pcm;
    GtkWidget *set_audio_hat;
    GtkWidget *set_audio_pi;
    GtkWidget *set_playback;
    GtkWidget *set_capture;
    GtkWidget *set_volume;
    GtkWidget *set_apn;
    GtkWidget *set_apn_user;
    GtkWidget *set_apn_password;
    GtkWidget *set_auth;
    GtkWidget *set_route;
    GtkWidget *set_quit;
    GtkWidget *set_ftp_host;
    GtkWidget *set_ftp_user;
    GtkWidget *set_ftp_password;
    GtkWidget *set_ftp_port;
    GtkWidget *set_smtp;
    GtkWidget *set_smtp_port;
    GtkWidget *set_mail_user;
    GtkWidget *set_mail_password;
    GtkWidget *set_from;
    GtkWidget *set_pop;
    GtkWidget *set_pop_port;
    GtkWidget *set_ssl;
    GtkWidget *set_ca;
    GtkWidget *set_cert;
    GtkWidget *set_key;
    GtkWidget *set_mailbox;
    GtkWidget *set_mmsc;
    GtkWidget *set_mms_proxy;
    GtkWidget *set_airplane;
    GtkWidget *set_network;
    GtkWidget *set_cell;
    GtkWidget *set_operator;
    GtkWidget *about_window;
    GtkWidget *about_imei;
    GtkWidget *about_iccid;
    GtkWidget *about_clock;
    GtkWidget *picture_window;
    GtkWidget *picture_view;
};

typedef struct {
    Ui *ui;
    sim_request req;
    int resume_choice;
} Confirm;

typedef struct {
    char *data;
    size_t len;
} SaveBlob;

typedef struct {
    GtkWidget *entry;
    Ui *ui;
    char tls_name[32];
} PickTarget;

static void push_req(Ui *ui, const sim_request *req);
static void show_notice(Ui *ui, const char *text);
static GtkWidget *secret_entry(void);
static void open_chat(Ui *ui, const char *number);
static void present_call(Ui *ui);
static void confirm_req(Ui *ui, GtkWindow *parent, const char *text, const sim_request *req);
static void on_answer(GtkButton *button, gpointer user);
static void on_voicemail(GtkButton *button, gpointer user);
static void on_decline(GtkButton *button, gpointer user);
static void on_hangup(GtkButton *button, gpointer user);
static void on_mute(GtkButton *button, gpointer user);
static void on_speaker(GtkButton *button, gpointer user);
static void on_hold(GtkButton *button, gpointer user);
static void on_join(GtkButton *button, gpointer user);
static void on_answer_waiting(GtkButton *button, gpointer user);
static void on_decline_waiting(GtkButton *button, gpointer user);
static void on_dtmf_key(GtkButton *button, gpointer user);
static gboolean on_call_key(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state,
                            gpointer user);
static void submit_pin(Ui *ui);
static void on_pin_ok(GtkButton *button, gpointer user);
static void on_pin_cancel(GtkButton *button, gpointer user);
static void on_puk_ok(GtkButton *button, gpointer user);
static void on_puk_cancel(GtkButton *button, gpointer user);
static char *buffer_text(GtkTextBuffer *buf);
static const char *editable_text(GtkWidget *widget);
static int selected_index(GtkWidget *drop, int max_index);

static void show_notice(Ui *ui, const char *text) {
    g_mutex_lock(&ui->model_mu);
    sim_copy(ui->notice, sizeof ui->notice, text != NULL ? text : "");
    g_mutex_unlock(&ui->model_mu);
    if (ui->notice_label != NULL) {
        gtk_label_set_text(GTK_LABEL(ui->notice_label), text != NULL ? text : "");
    }
}

static void push_req(Ui *ui, const sim_request *req) {
    g_mutex_lock(&ui->req_mu);
    if (ui->req_n < UI_REQ) {
        ui->reqs[ui->req_n] = *req;
        ui->req_n++;
    }
    g_mutex_unlock(&ui->req_mu);
}

static sim_request req_kind(int kind) {
    sim_request req;
    memset(&req, 0, sizeof req);
    req.kind = kind;
    return req;
}

static char *buffer_text(GtkTextBuffer *buf) {
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    return gtk_text_buffer_get_text(buf, &start, &end, FALSE);
}

static const char *editable_text(GtkWidget *widget) {
    const char *text = gtk_editable_get_text(GTK_EDITABLE(widget));
    return text != NULL ? text : "";
}

static int selected_index(GtkWidget *drop, int max_index) {
    guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(drop));
    if (sel > (guint)max_index) {
        return 0;
    }
    return (int)sel;
}

static void format_local(const char *iso, char *out, size_t n) {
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

static void title_word(const char *in, char *out, size_t n) {
    sim_copy(out, n, in != NULL ? in : "");
    if (out[0] >= 'a' && out[0] <= 'z') {
        out[0] = (char)(out[0] - 'a' + 'A');
    }
}

static void list_clear(GtkWidget *box) {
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

static GtkWidget *vbox_new(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    return box;
}

static GtkWidget *scrolled(GtkWidget *child) {
    GtkWidget *window = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(window), child);
    gtk_widget_set_vexpand(window, TRUE);
    gtk_widget_set_hexpand(window, TRUE);
    return window;
}

static GtkWidget *labeled(const char *name, GtkWidget *child) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *lab = gtk_label_new(name);
    gtk_widget_set_hexpand(child, TRUE);
    gtk_box_append(GTK_BOX(box), lab);
    gtk_box_append(GTK_BOX(box), child);
    return box;
}

static GtkWidget *view_new(void) {
    GtkWidget *view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
    return view;
}

static void set_view_text(GtkWidget *view, const char *text) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    gtk_text_buffer_set_text(buf, text != NULL ? text : "", -1);
}

static int normalize_number(const char *in, char *out, size_t n) {
    return number_normalize(in, out, n) == SIM_OK;
}

static gboolean hide_on_close(GtkWindow *win, gpointer user) {
    (void)user;
    gtk_widget_set_visible(GTK_WIDGET(win), FALSE);
    return TRUE;
}

static void remember_tool(Ui *ui, GtkWidget **slot, const char *title, GtkWidget *child, int w, int h) {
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

static unsigned mix_text(unsigned h, const char *text) {
    if (text == NULL) {
        return h;
    }
    while (*text != '\0') {
        h = h * 33u + (unsigned char)(*text);
        text++;
    }
    return h;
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

static void confirm_box(Ui *ui, GtkWindow *parent, const char *text, const sim_request *req, int resume) {
    GtkWidget *dialog;
    Confirm *confirm = g_new0(Confirm, 1);
    confirm->ui = ui;
    confirm->req = *req;
    confirm->resume_choice = resume;
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_QUESTION,
                                    GTK_BUTTONS_NONE, "%s", text);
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

static void confirm_req(Ui *ui, GtkWindow *parent, const char *text, const sim_request *req) {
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

static void prompt_http_save(Ui *ui, char *data, size_t len) {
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

static GtkWidget *path_row(Ui *ui, const char *name, GtkWidget **entry_out) {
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

static void notify_send(Ui *ui, const char *summary, const char *peer, int is_call) {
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

static void on_notify_action(GDBusConnection *bus, const char *sender, const char *path, const char *iface,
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

static void send_simple(Ui *ui, int kind) {
    sim_request req = req_kind(kind);
    push_req(ui, &req);
}

static void send_n1(Ui *ui, int kind, int n1) {
    sim_request req = req_kind(kind);
    req.n1 = n1;
    push_req(ui, &req);
}

static void on_retry(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_RETRY);
}

static void on_sync(GSimpleAction *action, GVariant *param, gpointer user) {
    (void)action;
    (void)param;
    send_simple(user, REQ_SYNC_SMS);
}

static void save_main_size(Ui *ui) {
    int width;
    int height;
    if (ui->main_window == NULL) {
        return;
    }
    width = gtk_widget_get_width(ui->main_window);
    height = gtk_widget_get_height(ui->main_window);
    g_mutex_lock(&ui->req_mu);
    if (width > 0 && height > 0) {
        ui->cfg->window_w = width;
        ui->cfg->window_h = height;
    }
    ui->cfg->window_x = 0;
    ui->cfg->window_y = 0;
    ui->cfg->have_window = 1;
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
}

static void request_quit(Ui *ui) {
    sim_request req;
    if (ui->closing) {
        return;
    }
    ui->closing = 1;
    save_main_size(ui);
    req = req_kind(REQ_QUIT);
    push_req(ui, &req);
}

static gboolean on_main_close(GtkWindow *win, gpointer user) {
    (void)win;
    request_quit(user);
    return TRUE;
}

static void on_quit_action(GSimpleAction *action, GVariant *param, gpointer user) {
    (void)action;
    (void)param;
    request_quit(user);
}

static void on_about(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    sim_request req;
    (void)action;
    (void)param;
    if (ui->about_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *name = gtk_label_new("SIM7600 Messenger");
        GtkWidget *version = gtk_label_new(SIM_APP_VERSION);
        GtkWidget *note = gtk_label_new("This is not an emergency telephone.");
        ui->about_imei = gtk_label_new("IMEI");
        ui->about_iccid = gtk_label_new("ICCID");
        ui->about_clock = gtk_label_new("Modem clock");
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_label_set_xalign(GTK_LABEL(version), 0);
        gtk_label_set_xalign(GTK_LABEL(note), 0);
        gtk_label_set_xalign(GTK_LABEL(ui->about_imei), 0);
        gtk_label_set_xalign(GTK_LABEL(ui->about_iccid), 0);
        gtk_label_set_xalign(GTK_LABEL(ui->about_clock), 0);
        gtk_label_set_wrap(GTK_LABEL(ui->about_imei), TRUE);
        gtk_label_set_wrap(GTK_LABEL(ui->about_iccid), TRUE);
        gtk_label_set_wrap(GTK_LABEL(ui->about_clock), TRUE);
        gtk_label_set_selectable(GTK_LABEL(ui->about_imei), TRUE);
        gtk_label_set_selectable(GTK_LABEL(ui->about_iccid), TRUE);
        gtk_label_set_selectable(GTK_LABEL(ui->about_clock), TRUE);
        gtk_box_append(GTK_BOX(box), name);
        gtk_box_append(GTK_BOX(box), version);
        gtk_box_append(GTK_BOX(box), ui->about_imei);
        gtk_box_append(GTK_BOX(box), ui->about_iccid);
        gtk_box_append(GTK_BOX(box), ui->about_clock);
        gtk_box_append(GTK_BOX(box), note);
        remember_tool(ui, &ui->about_window, "About", box, 420, 280);
    } else {
        gtk_window_present(GTK_WINDOW(ui->about_window));
    }
    req = req_kind(REQ_IDENTITY);
    push_req(ui, &req);
}

static void mark_seen(Ui *ui, const char *peer, int call_focused) {
    sim_request req = req_kind(REQ_SEEN);
    if (peer != NULL) {
        sim_copy(req.text, sizeof req.text, peer);
    }
    req.n1 = call_focused ? 1 : 0;
    push_req(ui, &req);
}

static void on_chat_focus(GtkEventControllerFocus *controller, gpointer user) {
    ChatUi *chat = user;
    (void)controller;
    mark_seen(chat->ui, chat->peer, 0);
}

static void on_chat_leave(GtkEventControllerFocus *controller, gpointer user) {
    ChatUi *chat = user;
    (void)controller;
    mark_seen(chat->ui, "", 0);
}

static void on_call_focus(GtkEventControllerFocus *controller, gpointer user) {
    (void)controller;
    mark_seen(user, "", 1);
}

static void on_call_leave(GtkEventControllerFocus *controller, gpointer user) {
    (void)controller;
    mark_seen(user, "", 0);
}

static void update_counter(ChatUi *chat) {
    char *text = buffer_text(chat->composer);
    sms_plan plan;
    char line[96];
    if (sms_compose(text != NULL ? text : "", &plan) != SIM_OK) {
        sim_copy(line, sizeof line, "Cannot encode this message");
    } else if (plan.too_long) {
        sim_fmt(line, sizeof line, "Too long for %d parts", SIM_PARTS_MAX);
    } else if (plan.alphabet == 16) {
        sim_fmt(line, sizeof line, "UCS-2   units %d   parts %d", plan.units, plan.parts);
    } else {
        sim_fmt(line, sizeof line, "GSM   units %d   parts %d", plan.units, plan.parts);
    }
    gtk_label_set_text(GTK_LABEL(chat->counter), line);
    g_free(text);
}

static void on_compose_changed(GtkTextBuffer *buf, gpointer user) {
    (void)buf;
    update_counter(user);
}

static void send_chat(ChatUi *chat) {
    char *text;
    sim_request req;
    if (chat->composer == NULL) {
        return;
    }
    text = buffer_text(chat->composer);
    if (text == NULL || text[0] == '\0') {
        g_free(text);
        return;
    }
    if (strlen(text) >= SIM_BODY_MAX) {
        show_notice(chat->ui, "That message cannot be sent");
        g_free(text);
        return;
    }
    req = req_kind(REQ_SEND_SMS);
    sim_copy(req.text, sizeof req.text, text);
    sim_copy(req.extra, sizeof req.extra, chat->peer);
    push_req(chat->ui, &req);
    gtk_text_buffer_set_text(chat->composer, "", -1);
    g_free(text);
}

static gboolean on_composer_key(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state,
                                gpointer user) {
    (void)controller;
    (void)keycode;
    if (keyval != GDK_KEY_Return && keyval != GDK_KEY_KP_Enter) {
        return FALSE;
    }
    if ((state & GDK_SHIFT_MASK) != 0) {
        return FALSE;
    }
    send_chat(user);
    return TRUE;
}

static int mms_proxy_ok(const char *proxy) {
    cmd_list list;
    if (proxy == NULL || proxy[0] == '\0') {
        return 1;
    }
    return http_form_body("POST", "http://mmsc.example", "application/vnd.wap.mms-message", "x", 1, proxy, &list) ==
           SIM_OK;
}

static void on_picture_chosen(GtkWidget *widget, int response, gpointer user) {
    ChatUi *chat = user;
    if (response == GTK_RESPONSE_ACCEPT && chat->composer != NULL) {
        GFile *file = NULL;
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(widget));
        G_GNUC_END_IGNORE_DEPRECATIONS
        if (file != NULL) {
            char *path = g_file_get_path(file);
            char *caption = buffer_text(chat->composer);
            if (path != NULL && strlen(path) < SIM_PATH_MAX && caption != NULL && strlen(caption) < SIM_BODY_MAX) {
                sim_request req = req_kind(REQ_SEND_MMS);
                sim_copy(req.extra, sizeof req.extra, chat->peer);
                sim_copy(req.path, sizeof req.path, path);
                sim_copy(req.text, sizeof req.text, caption);
                push_req(chat->ui, &req);
                gtk_text_buffer_set_text(chat->composer, "", -1);
            } else if (path == NULL || strlen(path) >= SIM_PATH_MAX) {
                show_notice(chat->ui, "Could not read the picture");
            } else {
                show_notice(chat->ui, "That message cannot be sent");
            }
            g_free(caption);
            g_free(path);
            g_object_unref(file);
        }
    }
    gtk_window_destroy(GTK_WINDOW(widget));
}

static void on_chat_picture(GtkButton *button, gpointer user) {
    ChatUi *chat = user;
    GtkWidget *dialog;
    GtkFileFilter *filter;
    (void)button;
    if (chat->window == NULL) {
        return;
    }
    filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Pictures");
    gtk_file_filter_add_mime_type(filter, "image/png");
    gtk_file_filter_add_mime_type(filter, "image/jpeg");
    gtk_file_filter_add_mime_type(filter, "image/gif");
    gtk_file_filter_add_pattern(filter, "*.png");
    gtk_file_filter_add_pattern(filter, "*.jpg");
    gtk_file_filter_add_pattern(filter, "*.jpeg");
    gtk_file_filter_add_pattern(filter, "*.gif");
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    dialog = gtk_file_chooser_dialog_new("Picture", GTK_WINDOW(chat->window), GTK_FILE_CHOOSER_ACTION_OPEN, "_Cancel",
                                         GTK_RESPONSE_CANCEL, "_Open", GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_signal_connect(dialog, "response", G_CALLBACK(on_picture_chosen), chat);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void on_chat_send(GtkButton *button, gpointer user) {
    (void)button;
    send_chat(user);
}

static void on_chat_call(GtkButton *button, gpointer user) {
    ChatUi *chat = user;
    sim_request req = req_kind(REQ_DIAL);
    (void)button;
    sim_copy(req.text, sizeof req.text, chat->peer);
    push_req(chat->ui, &req);
    present_call(chat->ui);
}

static void on_chat_delete(GtkButton *button, gpointer user) {
    ChatUi *chat = user;
    sim_request req = req_kind(REQ_DELETE_MESSAGES);
    (void)button;
    sim_copy(req.text, sizeof req.text, chat->peer);
    confirm_req(chat->ui, GTK_WINDOW(chat->window),
                "Delete messages with this contact? The contact and call history stay.", &req);
}

static void on_chat_save_name(GtkButton *button, gpointer user) {
    ChatUi *chat = user;
    GtkWidget *entry = g_object_get_data(G_OBJECT(button), "name");
    sim_request req = req_kind(REQ_SAVE_CONTACT);
    sim_copy(req.text, sizeof req.text, chat->peer);
    sim_copy(req.name, sizeof req.name, editable_text(entry));
    push_req(chat->ui, &req);
}

static void on_chat_destroy(GtkWidget *widget, gpointer user) {
    ChatUi *chat = user;
    (void)widget;
    chat->window = NULL;
    chat->log = NULL;
    chat->composer = NULL;
    chat->counter = NULL;
}

static gboolean on_chat_close(GtkWindow *win, gpointer user) {
    ChatUi *chat = user;
    int width = gtk_widget_get_width(GTK_WIDGET(win));
    int height = gtk_widget_get_height(GTK_WIDGET(win));
    g_mutex_lock(&chat->ui->req_mu);
    chat->ui->opens[chat->slot].open = 0;
    if (width > 0 && height > 0) {
        chat->ui->cfg->chat_w = width;
        chat->ui->cfg->chat_h = height;
        chat->ui->cfg_dirty = 1;
    }
    g_mutex_unlock(&chat->ui->req_mu);
    return FALSE;
}

static void ensure_chat_window(Ui *ui, int slot, const char *number) {
    ChatUi *chat = &ui->chat_ui[slot];
    GtkWidget *box;
    GtkWidget *composer;
    GtkWidget *buttons;
    GtkWidget *name;
    GtkEventController *keys;
    GtkEventController *focus;
    int width = ui->cfg->chat_w > 0 ? ui->cfg->chat_w : 420;
    int height = ui->cfg->chat_h > 0 ? ui->cfg->chat_h : 480;
    if (chat->window != NULL) {
        gtk_window_present(GTK_WINDOW(chat->window));
        return;
    }
    chat->ui = ui;
    chat->slot = slot;
    chat->shown_n = -1;
    chat->shown_tail = 0;
    chat->shown_status[0] = '\0';
    sim_copy(chat->peer, sizeof chat->peer, number);
    chat->window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(chat->window), number);
    gtk_window_set_default_size(GTK_WINDOW(chat->window), width, height);
    gtk_window_set_transient_for(GTK_WINDOW(chat->window), GTK_WINDOW(ui->main_window));
    box = vbox_new();
    chat->log = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_hexpand(chat->log, TRUE);
    gtk_widget_set_valign(chat->log, GTK_ALIGN_START);
    chat->counter = gtk_label_new("GSM   units 0   parts 0");
    gtk_label_set_xalign(GTK_LABEL(chat->counter), 0);
    composer = gtk_text_view_new();
    chat->composer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(composer));
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(composer), GTK_WRAP_WORD_CHAR);
    gtk_widget_set_size_request(composer, -1, 72);
    name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(name), "Contact name");
    buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    {
        GtkWidget *save = gtk_button_new_with_label("Save name");
        GtkWidget *call = gtk_button_new_with_label("Call");
        GtkWidget *del = gtk_button_new_with_label("Delete messages");
        GtkWidget *picture = gtk_button_new_with_label("Picture");
        GtkWidget *send = gtk_button_new_with_label("Send");
        g_object_set_data(G_OBJECT(save), "name", name);
        g_signal_connect(save, "clicked", G_CALLBACK(on_chat_save_name), chat);
        g_signal_connect(call, "clicked", G_CALLBACK(on_chat_call), chat);
        g_signal_connect(del, "clicked", G_CALLBACK(on_chat_delete), chat);
        g_signal_connect(picture, "clicked", G_CALLBACK(on_chat_picture), chat);
        g_signal_connect(send, "clicked", G_CALLBACK(on_chat_send), chat);
        gtk_box_append(GTK_BOX(buttons), name);
        gtk_box_append(GTK_BOX(buttons), save);
        gtk_box_append(GTK_BOX(buttons), call);
        gtk_box_append(GTK_BOX(buttons), del);
        gtk_box_append(GTK_BOX(buttons), picture);
        gtk_box_append(GTK_BOX(buttons), send);
    }
    gtk_box_append(GTK_BOX(box), scrolled(chat->log));
    gtk_box_append(GTK_BOX(box), chat->counter);
    gtk_box_append(GTK_BOX(box), composer);
    gtk_box_append(GTK_BOX(box), buttons);
    gtk_window_set_child(GTK_WINDOW(chat->window), box);
    keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_composer_key), chat);
    gtk_widget_add_controller(composer, keys);
    focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "enter", G_CALLBACK(on_chat_focus), chat);
    g_signal_connect(focus, "leave", G_CALLBACK(on_chat_leave), chat);
    gtk_widget_add_controller(chat->window, focus);
    g_signal_connect(chat->composer, "changed", G_CALLBACK(on_compose_changed), chat);
    g_signal_connect(chat->window, "close-request", G_CALLBACK(on_chat_close), chat);
    g_signal_connect(chat->window, "destroy", G_CALLBACK(on_chat_destroy), chat);
    gtk_window_present(GTK_WINDOW(chat->window));
    mark_seen(ui, number, 0);
}

static void open_chat(Ui *ui, const char *number) {
    char norm[SIM_NUM_MAX];
    char kept[SIM_NUM_MAX];
    int slot = -1;
    int reused = 0;
    int i;
    if (!normalize_number(number, norm, sizeof norm)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    kept[0] = '\0';
    g_mutex_lock(&ui->req_mu);
    for (i = 0; i < UI_CHATS; i++) {
        if (ui->opens[i].open && numbers_same(ui->opens[i].peer, norm)) {
            slot = i;
            reused = 1;
            sim_copy(kept, sizeof kept, ui->opens[i].peer);
            break;
        }
        if (slot < 0 && !ui->opens[i].open && ui->chat_ui[i].window == NULL) {
            slot = i;
        }
    }
    if (slot >= 0 && !reused) {
        sim_copy(ui->opens[slot].peer, sizeof ui->opens[slot].peer, norm);
        ui->opens[slot].open = 1;
        sim_copy(kept, sizeof kept, norm);
    }
    g_mutex_unlock(&ui->req_mu);
    if (slot < 0) {
        show_notice(ui, "Close a chat to open another.");
        return;
    }
    ensure_chat_window(ui, slot, kept);
}

static void on_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user) {
    const char *number = g_object_get_data(G_OBJECT(row), "number");
    (void)box;
    if (number != NULL) {
        open_chat(user, number);
    }
}

static void scroll_log_bottom(GtkWidget *widget) {
    GtkWidget *walk = widget;
    GtkAdjustment *adj;
    while (walk != NULL && !GTK_IS_SCROLLED_WINDOW(walk)) {
        walk = gtk_widget_get_parent(walk);
    }
    if (walk == NULL) {
        return;
    }
    adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(walk));
    gtk_adjustment_set_value(adj, gtk_adjustment_get_upper(adj));
}

static gboolean scroll_log_idle(gpointer data) {
    GtkWidget *view = data;
    scroll_log_bottom(view);
    g_object_unref(view);
    return G_SOURCE_REMOVE;
}

static GtkWidget *log_label(const char *text) {
    GtkWidget *lab = gtk_label_new(text != NULL ? text : "");
    gtk_label_set_xalign(GTK_LABEL(lab), 0);
    gtk_label_set_wrap(GTK_LABEL(lab), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(lab), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(GTK_LABEL(lab), TRUE);
    gtk_widget_set_hexpand(lab, TRUE);
    gtk_widget_set_halign(lab, GTK_ALIGN_START);
    return lab;
}

static void on_play_voicemail(GtkButton *button, gpointer user) {
    Ui *ui = user;
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    if (ui == NULL || ui->io == NULL || ui->io->play_wav == NULL || path == NULL || path[0] == '\0') {
        return;
    }
    if (ui->io->play_wav(ui->io->ctx, path, ui->cfg->playback) != 0) {
        show_notice(ui, "Could not play voicemail");
    }
}

static void box_clear(GtkWidget *box) {
    GtkWidget *child = gtk_widget_get_first_child(box);
    while (child != NULL) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(box), child);
        child = next;
    }
}

typedef struct {
    GtkLayoutManager parent;
    int width;
    int height;
} ChatPhotoLayout;

typedef struct {
    GtkLayoutManagerClass parent_class;
} ChatPhotoLayoutClass;

static void chat_photo_layout_measure(GtkLayoutManager *manager, GtkWidget *widget, GtkOrientation orientation,
                                      int for_size, int *minimum, int *natural, int *minimum_baseline,
                                      int *natural_baseline) {
    ChatPhotoLayout *self = (ChatPhotoLayout *)manager;
    (void)widget;
    (void)for_size;
    (void)minimum_baseline;
    (void)natural_baseline;
    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        *minimum = self->width;
        *natural = self->width;
        return;
    }
    *minimum = self->height;
    *natural = self->height;
}

static void chat_photo_layout_allocate(GtkLayoutManager *manager, GtkWidget *widget, int width, int height,
                                       int baseline) {
    GtkWidget *child = gtk_widget_get_first_child(widget);
    (void)manager;
    (void)baseline;
    if (child != NULL) {
        gtk_widget_allocate(child, width, height, -1, NULL);
    }
}

G_DEFINE_TYPE(ChatPhotoLayout, chat_photo_layout, GTK_TYPE_LAYOUT_MANAGER)

static void chat_photo_layout_class_init(ChatPhotoLayoutClass *klass) {
    GtkLayoutManagerClass *layout = GTK_LAYOUT_MANAGER_CLASS(klass);
    layout->measure = chat_photo_layout_measure;
    layout->allocate = chat_photo_layout_allocate;
}

static void chat_photo_layout_init(ChatPhotoLayout *self) {
    self->width = 1;
    self->height = 1;
}

static void on_picture_destroy(GtkWidget *widget, gpointer user) {
    Ui *ui = user;
    if (ui != NULL && ui->picture_window == widget) {
        ui->picture_window = NULL;
        ui->picture_view = NULL;
    }
}

static void present_picture(Ui *ui, const char *path) {
    if (ui == NULL || path == NULL || path[0] == '\0') {
        return;
    }
    if (ui->picture_window == NULL) {
        ui->picture_window = gtk_window_new();
        gtk_window_set_title(GTK_WINDOW(ui->picture_window), "Picture");
        gtk_window_set_default_size(GTK_WINDOW(ui->picture_window), 640, 480);
        if (ui->main_window != NULL) {
            gtk_window_set_transient_for(GTK_WINDOW(ui->picture_window), GTK_WINDOW(ui->main_window));
        }
        ui->picture_view = gtk_picture_new();
        gtk_picture_set_content_fit(GTK_PICTURE(ui->picture_view), GTK_CONTENT_FIT_CONTAIN);
        gtk_window_set_child(GTK_WINDOW(ui->picture_window), ui->picture_view);
        g_signal_connect(ui->picture_window, "destroy", G_CALLBACK(on_picture_destroy), ui);
    }
    gtk_picture_set_filename(GTK_PICTURE(ui->picture_view), path);
    gtk_widget_set_visible(ui->picture_window, TRUE);
    gtk_window_present(GTK_WINDOW(ui->picture_window));
}

static void on_photo_clicked(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user) {
    GtkWidget *pic = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    const char *path = pic != NULL ? g_object_get_data(G_OBJECT(pic), "path") : NULL;
    (void)n_press;
    (void)x;
    (void)y;
    present_picture(user, path);
}

static void style_photo(GtkWidget *pic) {
    static int loaded = 0;
    if (!loaded) {
        GtkCssProvider *css = gtk_css_provider_new();
        GdkDisplay *display = gdk_display_get_default();
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        gtk_css_provider_load_from_data(css, "picture.chat-photo { border-radius: 12px; }", -1);
        G_GNUC_END_IGNORE_DEPRECATIONS
        if (display != NULL) {
            gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(css),
                                                       GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            loaded = 1;
        }
        g_object_unref(css);
    }
    gtk_widget_add_css_class(pic, "chat-photo");
    gtk_widget_set_overflow(pic, GTK_OVERFLOW_HIDDEN);
}

static void photo_fit(GdkTexture *tex, int *width, int *height) {
    int tw = gdk_texture_get_width(tex);
    int th = gdk_texture_get_height(tex);
    if (tw < 1) {
        tw = 1;
    }
    if (th < 1) {
        th = 1;
    }
    if (tw > 280) {
        th = (int)(((long long)th * 280) / tw);
        tw = 280;
        if (th < 1) {
            th = 1;
        }
    }
    *width = tw;
    *height = th;
}

static GtkWidget *chat_photo_host(GtkWidget *pic, int width, int height) {
    ChatPhotoLayout *layout = g_object_new(chat_photo_layout_get_type(), NULL);
    GtkWidget *host = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    layout->width = width;
    layout->height = height;
    gtk_widget_set_layout_manager(host, GTK_LAYOUT_MANAGER(layout));
    gtk_widget_set_hexpand(host, FALSE);
    gtk_widget_set_vexpand(host, FALSE);
    gtk_box_append(GTK_BOX(host), pic);
    return host;
}

static int caption_chars(GtkWidget *widget, int px) {
    PangoFontMetrics *metrics = pango_context_get_metrics(gtk_widget_get_pango_context(widget), NULL, NULL);
    int cw = pango_font_metrics_get_approximate_char_width(metrics) / PANGO_SCALE;
    pango_font_metrics_unref(metrics);
    if (cw < 1) {
        cw = 1;
    }
    if (px < cw) {
        return 1;
    }
    return px / cw;
}

static GtkWidget *photo_label(GtkWidget *context, const char *text, int width) {
    GtkWidget *lab = gtk_label_new(text != NULL ? text : "");
    gtk_label_set_wrap(GTK_LABEL(lab), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(lab), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(lab), 0);
    gtk_label_set_max_width_chars(GTK_LABEL(lab), caption_chars(context, width));
    gtk_widget_set_size_request(lab, width, -1);
    gtk_widget_set_hexpand(lab, FALSE);
    gtk_widget_set_halign(lab, GTK_ALIGN_START);
    return lab;
}

static void append_photo_row(Ui *ui, GtkWidget *view, const store_message *msg, GdkTexture *tex, const char *when,
                             const char *status) {
    int width = 1;
    int height = 1;
    int out = sim_eq(msg->direction, "out");
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *pic = gtk_picture_new_for_paintable(GDK_PAINTABLE(tex));
    GtkGesture *click = gtk_gesture_click_new();
    char meta[96];
    photo_fit(tex, &width, &height);
    gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_CONTAIN);
    gtk_widget_set_size_request(pic, width, height);
    gtk_widget_set_hexpand(pic, TRUE);
    gtk_widget_set_vexpand(pic, TRUE);
    style_photo(pic);
    g_object_set_data_full(G_OBJECT(pic), "path", g_strdup(msg->image), g_free);
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 1);
    g_signal_connect(click, "released", G_CALLBACK(on_photo_clicked), ui);
    gtk_widget_add_controller(pic, GTK_EVENT_CONTROLLER(click));
    gtk_widget_set_hexpand(col, FALSE);
    gtk_widget_set_halign(col, out ? GTK_ALIGN_END : GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(col), chat_photo_host(pic, width, height));
    if (msg->body[0] != '\0' && !sim_eq(msg->body, "Picture")) {
        GtkWidget *cap = photo_label(view, msg->body, width);
        gtk_label_set_selectable(GTK_LABEL(cap), TRUE);
        gtk_box_append(GTK_BOX(col), cap);
    }
    if (out) {
        sim_fmt(meta, sizeof meta, "%s  %s", when, status);
    } else {
        sim_copy(meta, sizeof meta, when);
    }
    gtk_box_append(GTK_BOX(col), photo_label(view, meta, width));
    gtk_box_append(GTK_BOX(view), col);
}

int app_realize_outgoing_photo_row(void) {
    store_message msg;
    GdkTexture *tex;
    GtkWidget *log;
    GtkWidget *window;
    GBytes *bytes;
    unsigned char pixels[64 * 64 * 4];

    gtk_init();
    memset(&msg, 0, sizeof msg);
    sim_copy(msg.direction, sizeof msg.direction, "out");
    sim_copy(msg.body, sizeof msg.body, "Picture");
    memset(pixels, 0x7f, sizeof pixels);
    bytes = g_bytes_new(pixels, sizeof pixels);
    tex = gdk_memory_texture_new(64, 64, GDK_MEMORY_R8G8B8A8, bytes, 64 * 4);
    g_bytes_unref(bytes);
    if (tex == NULL) {
        return 1;
    }
    log = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    append_photo_row(NULL, log, &msg, tex, "", "");
    g_object_unref(tex);
    window = gtk_window_new();
    gtk_window_set_child(GTK_WINDOW(window), log);
    gtk_widget_realize(window);
    gtk_window_destroy(GTK_WINDOW(window));
    return 0;
}

static void fill_log(Ui *ui, GtkWidget *view, const UiChat *chat) {
    int i;
    box_clear(view);
    for (i = 0; i < chat->nmsgs; i++) {
        char when[40];
        char status[32];
        const store_message *msg = &chat->msgs[i];
        const char *who = sim_eq(msg->direction, "out") ? "You" : msg->peer;
        GString *text = g_string_new("");
        GdkTexture *tex = NULL;
        GError *load_err = NULL;
        format_local(msg->created, when, sizeof when);
        title_word(msg->status, status, sizeof status);
        if (msg->image[0] != '\0') {
            tex = gdk_texture_new_from_filename(msg->image, &load_err);
            g_clear_error(&load_err);
        }
        if (tex != NULL) {
            append_photo_row(ui, view, msg, tex, when, status);
            g_object_unref(tex);
        } else if (msg->image[0] == '\0' && msg->audio[0] != '\0') {
            GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            GtkWidget *play = gtk_button_new_with_label("Play");
            g_string_printf(text, "%s  %s  %s\nVoicemail", when, who, status);
            gtk_widget_set_valign(play, GTK_ALIGN_END);
            g_object_set_data_full(G_OBJECT(play), "path", g_strdup(msg->audio), g_free);
            g_signal_connect(play, "clicked", G_CALLBACK(on_play_voicemail), ui);
            gtk_box_append(GTK_BOX(row), log_label(text->str));
            gtk_box_append(GTK_BOX(row), play);
            gtk_box_append(GTK_BOX(view), row);
        } else {
            g_string_printf(text, "%s  %s  %s\n%s", when, who, status, msg->body);
            gtk_box_append(GTK_BOX(view), log_label(text->str));
        }
        g_string_free(text, TRUE);
    }
    scroll_log_bottom(view);
    if (g_idle_add(scroll_log_idle, g_object_ref(view)) == 0) {
        g_object_unref(view);
    }
}

static int tone_from_key(guint keyval, char *out) {
    if (keyval >= GDK_KEY_0 && keyval <= GDK_KEY_9) {
        *out = (char)('0' + (int)(keyval - GDK_KEY_0));
        return 1;
    }
    if (keyval >= GDK_KEY_KP_0 && keyval <= GDK_KEY_KP_9) {
        *out = (char)('0' + (int)(keyval - GDK_KEY_KP_0));
        return 1;
    }
    if (keyval == GDK_KEY_asterisk || keyval == GDK_KEY_KP_Multiply) {
        *out = '*';
        return 1;
    }
    if (keyval == GDK_KEY_numbersign) {
        *out = '#';
        return 1;
    }
    return 0;
}

static void note_tone(Ui *ui, char key) {
    size_t n = strlen(ui->call_tones);
    if (n >= 32) {
        return;
    }
    ui->call_tones[n] = key;
    ui->call_tones[n + 1] = '\0';
    if (ui->call_tones_label != NULL) {
        gtk_label_set_text(GTK_LABEL(ui->call_tones_label), ui->call_tones);
    }
}

static void send_dtmf(Ui *ui, const char *tone) {
    sim_request req;
    if (ui == NULL || ui->shown_call_state != 2 || ui->shown_call_held || tone == NULL || tone[0] == '\0' ||
        tone[1] != '\0') {
        return;
    }
    req = req_kind(REQ_DTMF);
    sim_copy(req.text, sizeof req.text, tone);
    push_req(ui, &req);
    note_tone(ui, tone[0]);
}

static void on_dtmf_key(GtkButton *button, gpointer user) {
    const char *tone = g_object_get_data(G_OBJECT(button), "tone");
    send_dtmf(user, tone);
}

static gboolean on_call_key(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state,
                            gpointer user) {
    Ui *ui = user;
    char key = 0;
    char text[2];
    (void)controller;
    (void)keycode;
    (void)state;
    if (ui->shown_call_state != 2 || ui->shown_call_held || !tone_from_key(keyval, &key)) {
        return FALSE;
    }
    text[0] = key;
    text[1] = '\0';
    send_dtmf(ui, text);
    return TRUE;
}

static void present_call(Ui *ui) {
    GtkWidget *box;
    GtkEventController *focus;
    GtkEventController *keys;
    static const char *pad[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"};
    int i;
    if (ui->call_window != NULL) {
        gtk_widget_set_visible(ui->call_window, TRUE);
        gtk_window_present(GTK_WINDOW(ui->call_window));
        return;
    }
    ui->call_window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(ui->call_window), "Call");
    gtk_window_set_transient_for(GTK_WINDOW(ui->call_window), GTK_WINDOW(ui->main_window));
    gtk_window_set_default_size(GTK_WINDOW(ui->call_window), 320, 640);
    box = vbox_new();
    ui->call_label = gtk_label_new("No call");
    gtk_label_set_wrap(GTK_LABEL(ui->call_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->call_label), 0);
    ui->call_pad = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(ui->call_pad), 6);
    gtk_grid_set_column_spacing(GTK_GRID(ui->call_pad), 6);
    gtk_grid_set_row_homogeneous(GTK_GRID(ui->call_pad), TRUE);
    gtk_grid_set_column_homogeneous(GTK_GRID(ui->call_pad), TRUE);
    for (i = 0; i < 12; i++) {
        ui->call_keys[i] = gtk_button_new_with_label(pad[i]);
        g_object_set_data(G_OBJECT(ui->call_keys[i]), "tone", (gpointer)pad[i]);
        g_signal_connect(ui->call_keys[i], "clicked", G_CALLBACK(on_dtmf_key), ui);
        gtk_grid_attach(GTK_GRID(ui->call_pad), ui->call_keys[i], i % 3, i / 3, 1, 1);
    }
    ui->call_tones_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(ui->call_tones_label), 0);
    gtk_label_set_wrap(GTK_LABEL(ui->call_tones_label), TRUE);
    ui->call_answer = gtk_button_new_with_label("Answer");
    ui->call_voicemail = gtk_button_new_with_label("Voicemail");
    ui->call_decline = gtk_button_new_with_label("Decline");
    ui->call_hangup = gtk_button_new_with_label("Hang up");
    ui->call_mute = gtk_button_new_with_label("Mute");
    ui->call_speaker = gtk_button_new_with_label("Speaker");
    ui->call_hold = gtk_button_new_with_label("Hold");
    ui->call_join = gtk_button_new_with_label("Join");
    ui->call_answer_waiting = gtk_button_new_with_label("Answer waiting");
    ui->call_decline_waiting = gtk_button_new_with_label("Decline waiting");
    gtk_widget_set_visible(ui->call_voicemail, FALSE);
    gtk_widget_set_visible(ui->call_mute, FALSE);
    gtk_widget_set_visible(ui->call_speaker, FALSE);
    gtk_widget_set_visible(ui->call_hold, FALSE);
    gtk_widget_set_visible(ui->call_join, FALSE);
    gtk_widget_set_visible(ui->call_answer_waiting, FALSE);
    gtk_widget_set_visible(ui->call_decline_waiting, FALSE);
    g_signal_connect(ui->call_answer, "clicked", G_CALLBACK(on_answer), ui);
    g_signal_connect(ui->call_voicemail, "clicked", G_CALLBACK(on_voicemail), ui);
    g_signal_connect(ui->call_decline, "clicked", G_CALLBACK(on_decline), ui);
    g_signal_connect(ui->call_hangup, "clicked", G_CALLBACK(on_hangup), ui);
    g_signal_connect(ui->call_mute, "clicked", G_CALLBACK(on_mute), ui);
    g_signal_connect(ui->call_speaker, "clicked", G_CALLBACK(on_speaker), ui);
    g_signal_connect(ui->call_hold, "clicked", G_CALLBACK(on_hold), ui);
    g_signal_connect(ui->call_join, "clicked", G_CALLBACK(on_join), ui);
    g_signal_connect(ui->call_answer_waiting, "clicked", G_CALLBACK(on_answer_waiting), ui);
    g_signal_connect(ui->call_decline_waiting, "clicked", G_CALLBACK(on_decline_waiting), ui);
    gtk_box_append(GTK_BOX(box), ui->call_label);
    gtk_box_append(GTK_BOX(box), ui->call_pad);
    gtk_box_append(GTK_BOX(box), ui->call_tones_label);
    gtk_box_append(GTK_BOX(box), ui->call_mute);
    gtk_box_append(GTK_BOX(box), ui->call_speaker);
    gtk_box_append(GTK_BOX(box), ui->call_hold);
    gtk_box_append(GTK_BOX(box), ui->call_join);
    gtk_box_append(GTK_BOX(box), ui->call_answer_waiting);
    gtk_box_append(GTK_BOX(box), ui->call_decline_waiting);
    gtk_box_append(GTK_BOX(box), ui->call_answer);
    gtk_box_append(GTK_BOX(box), ui->call_voicemail);
    gtk_box_append(GTK_BOX(box), ui->call_decline);
    gtk_box_append(GTK_BOX(box), ui->call_hangup);
    gtk_window_set_child(GTK_WINDOW(ui->call_window), box);
    focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "enter", G_CALLBACK(on_call_focus), ui);
    g_signal_connect(focus, "leave", G_CALLBACK(on_call_leave), ui);
    gtk_widget_add_controller(ui->call_window, focus);
    keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(keys), GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_call_key), ui);
    gtk_widget_add_controller(ui->call_window, keys);
    g_signal_connect(ui->call_window, "close-request", G_CALLBACK(hide_on_close), NULL);
    gtk_window_present(GTK_WINDOW(ui->call_window));
}

static void on_answer(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_ANSWER);
}

static void on_voicemail(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_VOICEMAIL);
}

static void on_decline(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_DECLINE);
}

static void on_hangup(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_HANGUP);
}

static int call_flag(Ui *ui, int which) {
    int value = 0;
    g_mutex_lock(&ui->model_mu);
    if (which == 0) {
        value = ui->info.call_muted;
    } else if (which == 1) {
        value = ui->info.call_speaker_muted;
    } else {
        value = ui->info.call_held;
    }
    g_mutex_unlock(&ui->model_mu);
    return value;
}

static void on_mute(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_MUTE, call_flag(user, 0) ? 0 : 1);
}

static void on_speaker(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_SPEAKER_MUTE, call_flag(user, 1) ? 0 : 1);
}

static void on_hold(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_HOLD, 2);
}

static void on_join(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_HOLD, 3);
}

static void on_answer_waiting(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_HOLD, 2);
}

static void on_decline_waiting(GtkButton *button, gpointer user) {
    (void)button;
    send_n1(user, REQ_HOLD, 0);
}

static void sync_call_pad(Ui *ui, const session_info *info) {
    int state = info->call_state;
    int show = state == 2 || state == 3;
    int live = state == 2 && !info->call_held;
    int i;
    if (ui->call_pad != NULL) {
        gtk_widget_set_visible(ui->call_pad, show);
    }
    if (ui->call_tones_label != NULL) {
        gtk_widget_set_visible(ui->call_tones_label, show);
        gtk_label_set_text(GTK_LABEL(ui->call_tones_label), ui->call_tones);
    }
    for (i = 0; i < 12; i++) {
        if (ui->call_keys[i] != NULL) {
            gtk_widget_set_sensitive(ui->call_keys[i], live);
        }
    }
}

static void sync_call(Ui *ui, const session_info *info) {
    char line[160];
    const char *peer = info->call_peer[0] != '\0' ? info->call_peer : "unknown";
    if (ui->call_window == NULL && info->call_state == 0) {
        return;
    }
    if (info->call_state != 0 && ui->call_window == NULL) {
        present_call(ui);
    }
    if (info->call_state != ui->shown_call_state && info->call_state != 0) {
        present_call(ui);
    }
    ui->shown_call_state = info->call_state;
    ui->shown_call_held = info->call_state == 2 && info->call_held;
    if (info->call_state == 0) {
        ui->call_timing = 0;
        ui->call_tones[0] = '\0';
        if (ui->call_tones_label != NULL) {
            gtk_label_set_text(GTK_LABEL(ui->call_tones_label), "");
        }
        if (ui->call_window != NULL) {
            gtk_widget_set_visible(ui->call_window, FALSE);
        }
        return;
    }
    if (info->call_state == 2 && !ui->call_timing) {
        ui->call_timing = 1;
        ui->call_mark = g_get_monotonic_time();
    }
    if (info->call_state != 2) {
        ui->call_timing = 0;
    }
    if (info->call_state == 1) {
        sim_fmt(line, sizeof line, "Incoming call from %s", peer);
    } else if (info->call_state == 2) {
        gint64 secs = (g_get_monotonic_time() - ui->call_mark) / G_USEC_PER_SEC;
        if (secs < 0) {
            secs = 0;
        }
        if (info->call_waiting[0] != '\0') {
            sim_fmt(line, sizeof line, "In call with %s\nWaiting %s\n%lld s", peer, info->call_waiting, (long long)secs);
        } else {
            sim_fmt(line, sizeof line, "In call with %s\n%lld s", peer, (long long)secs);
        }
    } else {
        sim_fmt(line, sizeof line, "Calling %s", peer);
    }
    gtk_label_set_text(GTK_LABEL(ui->call_label), line);
    gtk_widget_set_sensitive(ui->call_answer, info->call_state == 1);
    if (ui->call_voicemail != NULL) {
        gtk_widget_set_visible(ui->call_voicemail, info->call_state == 1);
    }
    gtk_widget_set_sensitive(ui->call_decline, info->call_state == 1);
    gtk_widget_set_sensitive(ui->call_hangup, info->call_state == 2 || info->call_state == 3);
    if (ui->call_mute != NULL) {
        gtk_button_set_label(GTK_BUTTON(ui->call_mute), info->call_muted ? "Unmute" : "Mute");
        gtk_widget_set_visible(ui->call_mute, info->call_state == 2);
    }
    if (ui->call_speaker != NULL) {
        gtk_button_set_label(GTK_BUTTON(ui->call_speaker), info->call_speaker_muted ? "Speaker on" : "Speaker");
        gtk_widget_set_visible(ui->call_speaker, info->call_state == 2);
    }
    if (ui->call_hold != NULL) {
        gtk_button_set_label(GTK_BUTTON(ui->call_hold), info->call_held ? "Resume" : "Hold");
        gtk_widget_set_visible(ui->call_hold, info->call_state == 2);
    }
    if (ui->call_join != NULL) {
        gtk_widget_set_visible(ui->call_join, info->call_state == 2 && info->call_held);
    }
    if (ui->call_answer_waiting != NULL) {
        gtk_widget_set_visible(ui->call_answer_waiting, info->call_state == 2 && info->call_waiting[0] != '\0');
    }
    if (ui->call_decline_waiting != NULL) {
        gtk_widget_set_visible(ui->call_decline_waiting, info->call_state == 2 && info->call_waiting[0] != '\0');
    }
    sync_call_pad(ui, info);
}

static void show_pin(Ui *ui, int attempts) {
    char line[64];
    GtkWidget *box;
    if (attempts >= 0) {
        sim_fmt(line, sizeof line, "Attempts left: %d", attempts);
    } else {
        sim_copy(line, sizeof line, "Attempts left: unknown");
    }
    if (ui->pin_window == NULL) {
        GtkWidget *ok = gtk_button_new_with_label("OK");
        GtkWidget *cancel = gtk_button_new_with_label("Cancel");
        ui->pin_window = gtk_window_new();
        gtk_window_set_title(GTK_WINDOW(ui->pin_window), "SIM PIN");
        gtk_window_set_modal(GTK_WINDOW(ui->pin_window), TRUE);
        gtk_window_set_transient_for(GTK_WINDOW(ui->pin_window), GTK_WINDOW(ui->main_window));
        box = vbox_new();
        ui->pin_attempts = gtk_label_new(line);
        ui->pin_entry = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(ui->pin_entry), FALSE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->pin_entry), "PIN");
        gtk_box_append(GTK_BOX(box), gtk_label_new("SIM PIN required"));
        gtk_box_append(GTK_BOX(box), ui->pin_attempts);
        gtk_box_append(GTK_BOX(box), ui->pin_entry);
        gtk_box_append(GTK_BOX(box), ok);
        gtk_box_append(GTK_BOX(box), cancel);
        gtk_window_set_child(GTK_WINDOW(ui->pin_window), box);
        g_signal_connect(ok, "clicked", G_CALLBACK(on_pin_ok), ui);
        g_signal_connect(cancel, "clicked", G_CALLBACK(on_pin_cancel), ui);
        g_signal_connect(ui->pin_window, "close-request", G_CALLBACK(hide_on_close), NULL);
    }
    gtk_label_set_text(GTK_LABEL(ui->pin_attempts), line);
    gtk_widget_set_visible(ui->pin_window, TRUE);
    gtk_window_present(GTK_WINDOW(ui->pin_window));
}

static void submit_pin(Ui *ui) {
    sim_request req = req_kind(REQ_PIN);
    sim_copy(req.text, sizeof req.text, editable_text(ui->pin_entry));
    gtk_editable_set_text(GTK_EDITABLE(ui->pin_entry), "");
    push_req(ui, &req);
    gtk_widget_set_visible(ui->pin_window, FALSE);
}

static void on_pin_ok(GtkButton *button, gpointer user) {
    (void)button;
    submit_pin(user);
}

static void on_pin_cancel(GtkButton *button, gpointer user) {
    Ui *ui = user;
    (void)button;
    gtk_editable_set_text(GTK_EDITABLE(ui->pin_entry), "");
    gtk_widget_set_visible(ui->pin_window, FALSE);
}

static void on_puk_ok(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_PUK);
    (void)button;
    sim_copy(req.text, sizeof req.text, editable_text(ui->puk_entry));
    sim_copy(req.extra, sizeof req.extra, editable_text(ui->puk_new_entry));
    gtk_editable_set_text(GTK_EDITABLE(ui->puk_entry), "");
    gtk_editable_set_text(GTK_EDITABLE(ui->puk_new_entry), "");
    push_req(ui, &req);
    gtk_widget_set_visible(ui->puk_window, FALSE);
}

static void on_puk_cancel(GtkButton *button, gpointer user) {
    Ui *ui = user;
    (void)button;
    gtk_editable_set_text(GTK_EDITABLE(ui->puk_entry), "");
    gtk_editable_set_text(GTK_EDITABLE(ui->puk_new_entry), "");
    gtk_widget_set_visible(ui->puk_window, FALSE);
}

static void show_puk(Ui *ui, int attempts) {
    char line[64];
    GtkWidget *box;
    ui->puk_left_ui = attempts;
    if (attempts >= 0) {
        sim_fmt(line, sizeof line, "Attempts left: %d", attempts);
    } else {
        sim_copy(line, sizeof line, "Attempts left: unknown");
    }
    if (ui->puk_window == NULL) {
        GtkWidget *ok = gtk_button_new_with_label("OK");
        GtkWidget *cancel = gtk_button_new_with_label("Cancel");
        ui->puk_window = gtk_window_new();
        gtk_window_set_title(GTK_WINDOW(ui->puk_window), "SIM PUK");
        gtk_window_set_modal(GTK_WINDOW(ui->puk_window), TRUE);
        gtk_window_set_transient_for(GTK_WINDOW(ui->puk_window), GTK_WINDOW(ui->main_window));
        box = vbox_new();
        ui->puk_attempts = gtk_label_new(line);
        ui->puk_entry = gtk_entry_new();
        ui->puk_new_entry = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(ui->puk_entry), FALSE);
        gtk_entry_set_visibility(GTK_ENTRY(ui->puk_new_entry), FALSE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->puk_entry), "PUK");
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->puk_new_entry), "New PIN");
        gtk_box_append(GTK_BOX(box), gtk_label_new("Another wrong PUK blocks the SIM."));
        gtk_box_append(GTK_BOX(box), ui->puk_attempts);
        gtk_box_append(GTK_BOX(box), ui->puk_entry);
        gtk_box_append(GTK_BOX(box), ui->puk_new_entry);
        gtk_box_append(GTK_BOX(box), ok);
        gtk_box_append(GTK_BOX(box), cancel);
        gtk_window_set_child(GTK_WINDOW(ui->puk_window), box);
        g_signal_connect(ok, "clicked", G_CALLBACK(on_puk_ok), ui);
        g_signal_connect(cancel, "clicked", G_CALLBACK(on_puk_cancel), ui);
        g_signal_connect(ui->puk_window, "close-request", G_CALLBACK(hide_on_close), NULL);
    }
    gtk_label_set_text(GTK_LABEL(ui->puk_attempts), line);
    gtk_widget_set_visible(ui->puk_window, TRUE);
    gtk_window_present(GTK_WINDOW(ui->puk_window));
}

static unsigned calls_signature(const store_call *rows, int n) {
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

static unsigned book_signature(const store_contact *rows, int n) {
    unsigned h = 2166136261u + (unsigned)n;
    int i;
    for (i = 0; i < n; i++) {
        h = mix_text(h, rows[i].name);
        h = mix_text(h, rows[i].number);
    }
    return h;
}

static unsigned search_signature(const store_message *rows, int n, int on) {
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

static void rebuild_contacts(Ui *ui, const store_contact *rows, int n) {
    unsigned sig = contact_signature(rows, n, ui->filter);
    int i;
    if (sig == ui->contact_sig && ui->filter_gen == ui->seen_filter) {
        return;
    }
    ui->contact_sig = sig;
    ui->seen_filter = ui->filter_gen;
    list_clear(ui->contacts_list);
    for (i = 0; i < n; i++) {
        GtkWidget *row;
        GtkWidget *lab;
        char line[400];
        const char *name = rows[i].name[0] != '\0' ? rows[i].name : rows[i].number;
        if (!contact_visible(rows[i].name, rows[i].number, ui->filter)) {
            continue;
        }
        if (rows[i].unread > 0) {
            sim_fmt(line, sizeof line, "(%d) %s\n%s\n%s", rows[i].unread, name, rows[i].number, rows[i].preview);
        } else {
            sim_fmt(line, sizeof line, "%s\n%s\n%s", name, rows[i].number, rows[i].preview);
        }
        row = gtk_list_box_row_new();
        lab = gtk_label_new(line);
        gtk_label_set_xalign(GTK_LABEL(lab), 0);
        gtk_label_set_wrap(GTK_LABEL(lab), TRUE);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), lab);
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

static void status_text(const session_info *info, char *out, size_t n) {
    char signal[32];
    const char *reg = "not registered";
    const char *number = info->own_number[0] != '\0' ? info->own_number : "No SIM number";
    const char *oper = info->operator_name[0] != '\0' ? info->operator_name : "No operator";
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
        sim_fmt(out, n, "%s    %s    %s    %s    Unsupported: %s", number, oper, reg, signal, info->unsupported);
    } else {
        sim_fmt(out, n, "%s    %s    %s    %s", number, oper, reg, signal);
    }
}

static void on_search_changed(GtkEditable *editable, gpointer user) {
    Ui *ui = user;
    sim_copy(ui->filter, sizeof ui->filter, editable_text(GTK_WIDGET(editable)));
    ui->filter_gen++;
}

static void on_search_activate(GtkSearchEntry *entry, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_SEARCH);
    (void)entry;
    sim_copy(req.text, sizeof req.text, editable_text(ui->search_entry));
    push_req(ui, &req);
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

static void on_message_button(GtkButton *button, gpointer user) {
    (void)button;
    ask_number(user, 0);
}

static void on_call_button(GtkButton *button, gpointer user) {
    (void)button;
    ask_number(user, 1);
}

static void query_forwards(Ui *ui) {
    int reason;
    for (reason = 0; reason < 3; reason++) {
        sim_request req = req_kind(REQ_FORWARD);
        req.n1 = reason;
        req.n2 = 2;
        push_req(ui, &req);
    }
}

static void on_forward_on(GtkButton *button, gpointer user) {
    Ui *ui = user;
    int reason = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "reason"));
    char number[SIM_NUM_MAX];
    sim_request req;
    if (reason < 0 || reason > 2 || ui->fwd_entry[reason] == NULL) {
        return;
    }
    if (!normalize_number(editable_text(ui->fwd_entry[reason]), number, sizeof number)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    req = req_kind(REQ_FORWARD);
    req.n1 = reason;
    req.n2 = 3;
    sim_copy(req.text, sizeof req.text, number);
    push_req(ui, &req);
}

static void on_forward_off(GtkButton *button, gpointer user) {
    Ui *ui = user;
    int reason = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "reason"));
    sim_request req;
    if (reason < 0 || reason > 2) {
        return;
    }
    req = req_kind(REQ_FORWARD);
    req.n1 = reason;
    req.n2 = 0;
    push_req(ui, &req);
}

static void on_barring(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req;
    int facility = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "facility"));
    int mode = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "mode"));
    if (ui->barring_pass == NULL) {
        return;
    }
    req = req_kind(REQ_BARRING);
    req.n1 = facility;
    req.n2 = mode;
    sim_copy(req.text, sizeof req.text, editable_text(ui->barring_pass));
    gtk_editable_set_text(GTK_EDITABLE(ui->barring_pass), "");
    push_req(ui, &req);
}

static void on_caller_id(GtkButton *button, gpointer user) {
    int n = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "n"));
    send_n1(user, REQ_CALLER_ID, n);
}

static void on_call_waiting_svc(GtkButton *button, gpointer user) {
    int on = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "on"));
    (void)button;
    send_n1(user, REQ_CALL_WAITING, on);
}

static void on_mailbox(GtkButton *button, gpointer user) {
    Ui *ui = user;
    char saved[SIM_NUM_MAX];
    char number[SIM_NUM_MAX];
    sim_request req;
    (void)button;
    g_mutex_lock(&ui->req_mu);
    sim_copy(saved, sizeof saved, ui->cfg->mailbox);
    g_mutex_unlock(&ui->req_mu);
    if (saved[0] == '\0') {
        show_notice(ui, "Set the mailbox number in Settings");
        return;
    }
    if (!normalize_number(saved, number, sizeof number)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    req = req_kind(REQ_DIAL);
    sim_copy(req.text, sizeof req.text, number);
    push_req(ui, &req);
    present_call(ui);
}

static void add_forward_row(Ui *ui, GtkWidget *box, int reason, const char *title) {
    GtkWidget *on = gtk_button_new_with_label("On");
    GtkWidget *off = gtk_button_new_with_label("Off");
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ui->fwd_entry[reason] = gtk_entry_new();
    ui->fwd_label[reason] = gtk_label_new("");
    gtk_entry_set_placeholder_text(GTK_ENTRY(ui->fwd_entry[reason]), "Number");
    gtk_label_set_xalign(GTK_LABEL(ui->fwd_label[reason]), 0);
    gtk_label_set_wrap(GTK_LABEL(ui->fwd_label[reason]), TRUE);
    g_object_set_data(G_OBJECT(on), "reason", GINT_TO_POINTER(reason));
    g_object_set_data(G_OBJECT(off), "reason", GINT_TO_POINTER(reason));
    g_signal_connect(on, "clicked", G_CALLBACK(on_forward_on), ui);
    g_signal_connect(off, "clicked", G_CALLBACK(on_forward_off), ui);
    gtk_box_append(GTK_BOX(row), on);
    gtk_box_append(GTK_BOX(row), off);
    gtk_box_append(GTK_BOX(box), gtk_label_new(title));
    gtk_box_append(GTK_BOX(box), ui->fwd_entry[reason]);
    gtk_box_append(GTK_BOX(box), row);
    gtk_box_append(GTK_BOX(box), ui->fwd_label[reason]);
}

static void add_barring_row(Ui *ui, GtkWidget *box, const char *title, int facility) {
    GtkWidget *on = gtk_button_new_with_label("On");
    GtkWidget *off = gtk_button_new_with_label("Off");
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    g_object_set_data(G_OBJECT(on), "facility", GINT_TO_POINTER(facility));
    g_object_set_data(G_OBJECT(off), "facility", GINT_TO_POINTER(facility));
    g_object_set_data(G_OBJECT(on), "mode", GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(off), "mode", GINT_TO_POINTER(0));
    g_signal_connect(on, "clicked", G_CALLBACK(on_barring), ui);
    g_signal_connect(off, "clicked", G_CALLBACK(on_barring), ui);
    gtk_box_append(GTK_BOX(row), on);
    gtk_box_append(GTK_BOX(row), off);
    gtk_box_append(GTK_BOX(box), gtk_label_new(title));
    gtk_box_append(GTK_BOX(box), row);
}

static void add_choice_button(GtkWidget *row, Ui *ui, const char *label, const char *key, int value, GCallback cb) {
    GtkWidget *button = gtk_button_new_with_label(label);
    g_object_set_data(G_OBJECT(button), key, GINT_TO_POINTER(value));
    g_signal_connect(button, "clicked", cb, ui);
    gtk_box_append(GTK_BOX(row), button);
}

static void on_dial_clicked(GtkButton *button, gpointer user) {
    Ui *ui = user;
    char number[SIM_NUM_MAX];
    sim_request req;
    (void)button;
    if (!normalize_number(editable_text(ui->dial_entry), number, sizeof number)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    req = req_kind(REQ_DIAL);
    sim_copy(req.text, sizeof req.text, number);
    push_req(ui, &req);
    present_call(ui);
}

static void on_pin_button(GtkButton *button, gpointer user) {
    Ui *ui = user;
    (void)button;
    if (ui->need_puk) {
        show_puk(ui, ui->puk_left_ui);
    } else {
        show_pin(ui, ui->pin_left_ui);
    }
}

static void show_calls(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->calls_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *dial = gtk_button_new_with_label("Dial");
        GtkWidget *mailbox = gtk_button_new_with_label("Mailbox");
        GtkWidget *id_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *wait_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        ui->calls_list = gtk_list_box_new();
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

static void show_phonebook(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    const char *memories[] = {"SIM", "ME", NULL};
    (void)action;
    (void)param;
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
        remember_tool(ui, &ui->pb_window, "Phonebook", box, 420, 520);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->pb_window));
}

static void on_data_pi(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_DATA_UP);
    (void)button;
    req.n1 = 0;
    confirm_req(ui, GTK_WINDOW(ui->data_window), "This disconnects the other data mode. Continue?", &req);
}

static void on_data_internal(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_DATA_UP);
    (void)button;
    req.n1 = 1;
    confirm_req(ui, GTK_WINDOW(ui->data_window), "This disconnects the other data mode. Continue?", &req);
}

static void on_data_down(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_DATA_DOWN);
    (void)button;
    confirm_req(ui, GTK_WINDOW(ui->data_window), "Disconnect mobile data?", &req);
}

static void show_data(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->data_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *pi = gtk_button_new_with_label("Pi internet");
        GtkWidget *internal = gtk_button_new_with_label("Modem stack");
        GtkWidget *down = gtk_button_new_with_label("Disconnect");
        ui->data_label = gtk_label_new("Data is down");
        gtk_label_set_xalign(GTK_LABEL(ui->data_label), 0);
        gtk_label_set_wrap(GTK_LABEL(ui->data_label), TRUE);
        g_signal_connect(pi, "clicked", G_CALLBACK(on_data_pi), ui);
        g_signal_connect(internal, "clicked", G_CALLBACK(on_data_internal), ui);
        g_signal_connect(down, "clicked", G_CALLBACK(on_data_down), ui);
        gtk_box_append(GTK_BOX(box), gtk_label_new("Change the APN in Settings, then Apply."));
        gtk_box_append(GTK_BOX(box), ui->data_label);
        gtk_box_append(GTK_BOX(box), pi);
        gtk_box_append(GTK_BOX(box), internal);
        gtk_box_append(GTK_BOX(box), down);
        remember_tool(ui, &ui->data_window, "Mobile data", box, 420, 320);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->data_window));
}

static void on_gps_start(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_GPS_START);
}

static void on_gps_stop(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_GPS_STOP);
}

static void show_gps(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->gps_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *start = gtk_button_new_with_label("Start");
        GtkWidget *stop = gtk_button_new_with_label("Stop");
        ui->gps_label = gtk_label_new("No fix");
        gtk_label_set_xalign(GTK_LABEL(ui->gps_label), 0);
        g_signal_connect(start, "clicked", G_CALLBACK(on_gps_start), ui);
        g_signal_connect(stop, "clicked", G_CALLBACK(on_gps_stop), ui);
        gtk_box_append(GTK_BOX(box), start);
        gtk_box_append(GTK_BOX(box), stop);
        gtk_box_append(GTK_BOX(box), ui->gps_label);
        remember_tool(ui, &ui->gps_window, "GNSS", box, 360, 280);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->gps_window));
}

static void on_ussd_send(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_USSD);
    (void)button;
    sim_copy(req.text, sizeof req.text, editable_text(ui->ussd_entry));
    push_req(ui, &req);
}

static void on_ussd_cancel(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_USSD_CANCEL);
}

static void show_ussd(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->ussd_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *send = gtk_button_new_with_label("Send");
        GtkWidget *cancel = gtk_button_new_with_label("Cancel");
        ui->ussd_entry = gtk_entry_new();
        ui->ussd_label = gtk_label_new("");
        gtk_label_set_wrap(GTK_LABEL(ui->ussd_label), TRUE);
        gtk_label_set_xalign(GTK_LABEL(ui->ussd_label), 0);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->ussd_entry), "*100#");
        g_signal_connect(send, "clicked", G_CALLBACK(on_ussd_send), ui);
        g_signal_connect(cancel, "clicked", G_CALLBACK(on_ussd_cancel), ui);
        gtk_box_append(GTK_BOX(box), ui->ussd_entry);
        gtk_box_append(GTK_BOX(box), send);
        gtk_box_append(GTK_BOX(box), cancel);
        gtk_box_append(GTK_BOX(box), ui->ussd_label);
        remember_tool(ui, &ui->ussd_window, "USSD", box, 360, 240);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->ussd_window));
}

static int spin_value(GtkWidget *spin) {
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

static void show_sockets(GSimpleAction *action, GVariant *param, gpointer user) {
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

static void show_http(GSimpleAction *action, GVariant *param, gpointer user) {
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

static void show_ftp(GSimpleAction *action, GVariant *param, gpointer user) {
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

static void on_mail_send(GtkButton *button, gpointer user) {
    Ui *ui = user;
    char *body = buffer_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(ui->mail_body)));
    sim_request req = req_kind(REQ_MAIL_SEND);
    (void)button;
    if (body != NULL && strlen(body) >= SIM_BODY_MAX) {
        show_notice(ui, "Message body is too long");
        g_free(body);
        return;
    }
    sim_copy(req.extra, sizeof req.extra, editable_text(ui->mail_to));
    sim_copy(req.name, sizeof req.name, editable_text(ui->mail_subject));
    if (body != NULL) {
        sim_copy(req.text, sizeof req.text, body);
    }
    sim_copy(req.path, sizeof req.path, editable_text(ui->mail_attach));
    push_req(ui, &req);
    g_free(body);
}

static void on_mail_list(GtkButton *button, gpointer user) {
    (void)button;
    send_simple(user, REQ_MAIL_LIST);
}

static void on_mail_read(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_MAIL_READ);
    (void)button;
    req.n1 = spin_value(ui->mail_index);
    push_req(ui, &req);
}

static void on_mail_delete(GtkButton *button, gpointer user) {
    Ui *ui = user;
    sim_request req = req_kind(REQ_MAIL_DELETE);
    (void)button;
    req.n1 = spin_value(ui->mail_index);
    if (req.n1 <= 0) {
        show_notice(ui, "Message index is missing");
        return;
    }
    confirm_req(ui, GTK_WINDOW(ui->mail_window), "Delete this message from the server?", &req);
}

static void show_mail(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    (void)action;
    (void)param;
    if (ui->mail_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *send = gtk_button_new_with_label("Send");
        GtkWidget *list_b = gtk_button_new_with_label("List");
        GtkWidget *read_b = gtk_button_new_with_label("Read");
        GtkWidget *delete_b = gtk_button_new_with_label("Delete");
        ui->mail_to = gtk_entry_new();
        ui->mail_subject = gtk_entry_new();
        ui->mail_body = gtk_text_view_new();
        ui->mail_index = gtk_spin_button_new_with_range(1, 200, 1);
        ui->mail_view = view_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->mail_to), "To");
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->mail_subject), "Subject");
        gtk_widget_set_size_request(ui->mail_body, -1, 72);
        g_signal_connect(send, "clicked", G_CALLBACK(on_mail_send), ui);
        g_signal_connect(list_b, "clicked", G_CALLBACK(on_mail_list), ui);
        g_signal_connect(read_b, "clicked", G_CALLBACK(on_mail_read), ui);
        g_signal_connect(delete_b, "clicked", G_CALLBACK(on_mail_delete), ui);
        gtk_box_append(GTK_BOX(box), gtk_label_new("SMTP and POP3 settings are in Settings. Attachments are capped at 5 MiB."));
        gtk_box_append(GTK_BOX(box), ui->mail_to);
        gtk_box_append(GTK_BOX(box), ui->mail_subject);
        gtk_box_append(GTK_BOX(box), ui->mail_body);
        gtk_box_append(GTK_BOX(box), path_row(ui, "Attachment", &ui->mail_attach));
        gtk_box_append(GTK_BOX(box), send);
        gtk_box_append(GTK_BOX(box), labeled("Index", ui->mail_index));
        gtk_box_append(GTK_BOX(row), list_b);
        gtk_box_append(GTK_BOX(row), read_b);
        gtk_box_append(GTK_BOX(row), delete_b);
        gtk_box_append(GTK_BOX(box), row);
        gtk_box_append(GTK_BOX(box), scrolled(ui->mail_view));
        remember_tool(ui, &ui->mail_window, "Mail", box, 520, 560);
        return;
    }
    gtk_window_present(GTK_WINDOW(ui->mail_window));
}

static int entry_fits(const char *text, size_t cap) {
    return text == NULL || strlen(text) < cap;
}

static void on_volume(GtkRange *range, gpointer user) {
    Ui *ui = user;
    sim_request req;
    int volume = (int)gtk_range_get_value(range);
    if (volume < 0) {
        volume = 0;
    }
    if (volume > 5) {
        volume = 5;
    }
    if (volume == ui->volume_sent) {
        return;
    }
    ui->volume_sent = volume;
    g_mutex_lock(&ui->req_mu);
    ui->cfg->volume = volume;
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
    req = req_kind(REQ_VOLUME);
    req.n1 = volume;
    push_req(ui, &req);
}

#define AUDIO_CHOICES 48

typedef struct {
    int n;
    char id[AUDIO_CHOICES + 1][128];
} AudioIds;

static const char *audio_choice_id(GtkWidget *drop, guint index) {
    AudioIds *ids;
    if (drop == NULL) {
        return "";
    }
    ids = g_object_get_data(G_OBJECT(drop), "audio-ids");
    if (ids == NULL || index >= (guint)ids->n) {
        return "";
    }
    return ids->id[index];
}

static void copy_choice(char *dst, size_t n, GtkWidget *drop) {
    guint sel;
    if (drop == NULL || dst == NULL || n == 0) {
        return;
    }
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(drop));
    if (sel == GTK_INVALID_LIST_POSITION) {
        return;
    }
    sim_copy(dst, n, audio_choice_id(drop, sel));
}

static void queue_audio(Ui *ui) {
    sim_request req;
    char play[128];
    char cap[128];
    int use_pi;
    g_mutex_lock(&ui->req_mu);
    use_pi = ui->cfg->audio_pi;
    sim_copy(play, sizeof play, ui->cfg->playback);
    sim_copy(cap, sizeof cap, ui->cfg->capture);
    ui->audio_sent = use_pi;
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
    req = req_kind(REQ_AUDIO);
    req.n1 = use_pi;
    sim_copy(req.text, sizeof req.text, play[0] == '\0' ? "-" : play);
    sim_copy(req.extra, sizeof req.extra, cap[0] == '\0' ? "-" : cap);
    push_req(ui, &req);
}

static void fill_device_drop(Ui *ui, GtkWidget *drop, int capture, const char *saved) {
    char ids[AUDIO_CHOICES + 1][128];
    char labels[AUDIO_CHOICES + 1][128];
    int count = 0;
    int i;
    int select = 0;
    int found = 0;
    AudioIds *choices;
    GtkStringList *model;
    if (ui->io != NULL && ui->io->audio_devices != NULL) {
        if (ui->io->audio_devices(ui->io->ctx, capture, ids, labels, AUDIO_CHOICES, &count) != 0) {
            count = 0;
        }
    }
    if (count < 1) {
        ids[0][0] = '\0';
        sim_copy(labels[0], sizeof labels[0], "System default");
        count = 1;
    }
    if (count > AUDIO_CHOICES + 1) {
        count = AUDIO_CHOICES + 1;
    }
    if (saved != NULL && saved[0] != '\0') {
        for (i = 0; i < count; i++) {
            if (sim_eq(ids[i], saved)) {
                found = 1;
                select = i;
                break;
            }
        }
        if (!found && count < AUDIO_CHOICES + 1) {
            sim_copy(ids[count], sizeof ids[count], saved);
            sim_copy(labels[count], sizeof labels[count], saved);
            select = count;
            count++;
        }
    } else {
        for (i = 0; i < count; i++) {
            if (ids[i][0] == '\0') {
                select = i;
                break;
            }
        }
    }
    choices = g_new0(AudioIds, 1);
    choices->n = count;
    model = gtk_string_list_new(NULL);
    for (i = 0; i < count; i++) {
        sim_copy(choices->id[i], sizeof choices->id[i], ids[i]);
        gtk_string_list_append(model, labels[i]);
    }
    g_object_set_data_full(G_OBJECT(drop), "audio-ids", choices, g_free);
    gtk_drop_down_set_model(GTK_DROP_DOWN(drop), G_LIST_MODEL(model));
    g_object_unref(model);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(drop), (guint)select);
}

static void refresh_audio_choices(Ui *ui) {
    char play[128];
    char cap[128];
    int use_pi;
    if (ui->set_playback == NULL || ui->set_capture == NULL) {
        return;
    }
    g_mutex_lock(&ui->req_mu);
    use_pi = ui->cfg->audio_pi;
    sim_copy(play, sizeof play, ui->cfg->playback);
    sim_copy(cap, sizeof cap, ui->cfg->capture);
    g_mutex_unlock(&ui->req_mu);
    ui->audio_filling = 1;
    gtk_check_button_set_active(GTK_CHECK_BUTTON(use_pi ? ui->set_audio_pi : ui->set_audio_hat), TRUE);
    fill_device_drop(ui, ui->set_playback, 0, play);
    fill_device_drop(ui, ui->set_capture, 1, cap);
    ui->audio_sent = use_pi;
    ui->audio_filling = 0;
}

static void on_audio_device(GtkDropDown *drop, GParamSpec *pspec, gpointer user) {
    Ui *ui = user;
    guint sel;
    const char *id;
    int capture;
    (void)pspec;
    if (ui->audio_filling) {
        return;
    }
    sel = gtk_drop_down_get_selected(drop);
    if (sel == GTK_INVALID_LIST_POSITION) {
        return;
    }
    id = audio_choice_id(GTK_WIDGET(drop), sel);
    capture = GTK_WIDGET(drop) == ui->set_capture;
    g_mutex_lock(&ui->req_mu);
    if (capture) {
        sim_copy(ui->cfg->capture, sizeof ui->cfg->capture, id);
    } else {
        sim_copy(ui->cfg->playback, sizeof ui->cfg->playback, id);
    }
    g_mutex_unlock(&ui->req_mu);
    queue_audio(ui);
}

static void on_audio(GtkCheckButton *button, gpointer user) {
    Ui *ui = user;
    int use_pi;
    if (ui->audio_filling || !gtk_check_button_get_active(button)) {
        return;
    }
    use_pi = button == GTK_CHECK_BUTTON(ui->set_audio_pi) ? 1 : 0;
    if (use_pi == ui->audio_sent) {
        return;
    }
    g_mutex_lock(&ui->req_mu);
    ui->cfg->audio_pi = use_pi;
    ui->cfg->audio_chosen = 1;
    g_mutex_unlock(&ui->req_mu);
    queue_audio(ui);
}

static void copy_entry(char *dst, size_t n, GtkWidget *entry) {
    sim_copy(dst, n, editable_text(entry));
}

static void on_apply_settings(GtkButton *button, gpointer user) {
    Ui *ui = user;
    const char *port = editable_text(ui->set_port);
    const char *gnss = editable_text(ui->set_gnss);
    const char *pcm = editable_text(ui->set_pcm);
    (void)button;
    if (!entry_fits(port, sizeof ui->cfg->port) || !entry_fits(gnss, sizeof ui->cfg->gnss_port) ||
        !entry_fits(pcm, sizeof ui->cfg->pcm_port)) {
        show_notice(ui, "invalid port");
        return;
    }
    if (ui->set_mailbox != NULL && !entry_fits(editable_text(ui->set_mailbox), sizeof ui->cfg->mailbox)) {
        show_notice(ui, "That number is not valid");
        return;
    }
    if (ui->set_mmsc != NULL && !entry_fits(editable_text(ui->set_mmsc), sizeof ui->cfg->mmsc)) {
        show_notice(ui, "Set the MMSC address in Settings");
        return;
    }
    if (ui->set_mms_proxy != NULL &&
        (!entry_fits(editable_text(ui->set_mms_proxy), sizeof ui->cfg->mms_proxy) ||
         !mms_proxy_ok(editable_text(ui->set_mms_proxy)))) {
        show_notice(ui, "MMS proxy is not valid");
        return;
    }
    g_mutex_lock(&ui->req_mu);
    {
        char new_port[64];
        int new_baud = spin_value(ui->set_baud);
        sim_copy(new_port, sizeof new_port, editable_text(ui->set_port));
        if (!g_have_file_modem || !sim_eq(new_port, g_file_port)) {
            sim_copy(ui->cfg->port, sizeof ui->cfg->port, new_port);
        }
        if (!g_have_file_modem || new_baud != g_file_baud) {
            ui->cfg->baud = new_baud;
        }
        sim_copy(g_file_port, sizeof g_file_port, new_port);
        g_file_baud = new_baud;
        g_have_file_modem = 1;
    }
    copy_entry(ui->cfg->gnss_port, sizeof ui->cfg->gnss_port, ui->set_gnss);
    copy_entry(ui->cfg->pcm_port, sizeof ui->cfg->pcm_port, ui->set_pcm);
    copy_entry(ui->cfg->apn, sizeof ui->cfg->apn, ui->set_apn);
    copy_entry(ui->cfg->apn_user, sizeof ui->cfg->apn_user, ui->set_apn_user);
    copy_entry(ui->cfg->apn_password, sizeof ui->cfg->apn_password, ui->set_apn_password);
    ui->cfg->apn_auth = selected_index(ui->set_auth, 2);
    ui->cfg->route = selected_index(ui->set_route, 2);
    ui->cfg->quit_hangup = selected_index(ui->set_quit, 1);
    copy_entry(ui->cfg->ftp_host, sizeof ui->cfg->ftp_host, ui->set_ftp_host);
    copy_entry(ui->cfg->ftp_user, sizeof ui->cfg->ftp_user, ui->set_ftp_user);
    copy_entry(ui->cfg->ftp_password, sizeof ui->cfg->ftp_password, ui->set_ftp_password);
    ui->cfg->ftp_port = spin_value(ui->set_ftp_port);
    copy_entry(ui->cfg->mail_smtp, sizeof ui->cfg->mail_smtp, ui->set_smtp);
    ui->cfg->mail_smtp_port = spin_value(ui->set_smtp_port);
    copy_entry(ui->cfg->mail_user, sizeof ui->cfg->mail_user, ui->set_mail_user);
    copy_entry(ui->cfg->mail_password, sizeof ui->cfg->mail_password, ui->set_mail_password);
    copy_entry(ui->cfg->mail_from, sizeof ui->cfg->mail_from, ui->set_from);
    copy_entry(ui->cfg->mail_pop, sizeof ui->cfg->mail_pop, ui->set_pop);
    ui->cfg->mail_pop_port = spin_value(ui->set_pop_port);
    ui->cfg->mail_ssl = selected_index(ui->set_ssl, 2);
    copy_entry(ui->cfg->tls_ca, sizeof ui->cfg->tls_ca, ui->set_ca);
    copy_entry(ui->cfg->tls_cert, sizeof ui->cfg->tls_cert, ui->set_cert);
    copy_entry(ui->cfg->tls_key, sizeof ui->cfg->tls_key, ui->set_key);
    ui->cfg->volume = (int)gtk_range_get_value(GTK_RANGE(ui->set_volume));
    if (ui->set_mailbox != NULL) {
        copy_entry(ui->cfg->mailbox, sizeof ui->cfg->mailbox, ui->set_mailbox);
    }
    if (ui->set_mmsc != NULL) {
        copy_entry(ui->cfg->mmsc, sizeof ui->cfg->mmsc, ui->set_mmsc);
    }
    if (ui->set_mms_proxy != NULL) {
        copy_entry(ui->cfg->mms_proxy, sizeof ui->cfg->mms_proxy, ui->set_mms_proxy);
    }
    ui->cfg->audio_pi = gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->set_audio_pi)) ? 1 : 0;
    copy_choice(ui->cfg->playback, sizeof ui->cfg->playback, ui->set_playback);
    copy_choice(ui->cfg->capture, sizeof ui->cfg->capture, ui->set_capture);
    ui->cfg_dirty = 1;
    g_mutex_unlock(&ui->req_mu);
    show_notice(ui, "Settings saved for this session. Port changes apply on the next connection.");
}

static GtkWidget *secret_entry(void) {
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(entry), FALSE);
    return entry;
}

static GtkWidget *section_frame(const char *title, GtkWidget **body) {
    GtkWidget *frame = gtk_frame_new(title);
    GtkWidget *box = vbox_new();
    gtk_frame_set_child(GTK_FRAME(frame), box);
    *body = box;
    return frame;
}

static GtkWidget *tls_row(Ui *ui, const char *name, GtkWidget *entry, const char *tls_name) {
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

static int network_index(int mode) {
    if (mode == 2) {
        return 0;
    }
    if (mode == 38) {
        return 1;
    }
    if (mode == 14) {
        return 2;
    }
    if (mode == 13) {
        return 3;
    }
    return -1;
}

static int network_mode_from(guint sel) {
    if (sel == 0) {
        return 2;
    }
    if (sel == 1) {
        return 38;
    }
    if (sel == 2) {
        return 14;
    }
    if (sel == 3) {
        return 13;
    }
    return -1;
}

static int operator_digits(const char *text) {
    size_t i;
    size_t n;
    if (text == NULL) {
        return 0;
    }
    n = strlen(text);
    if (n != 5 && n != 6) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
    }
    return 1;
}

static void on_airplane(GtkSwitch *sw, GParamSpec *pspec, gpointer user) {
    Ui *ui = user;
    (void)pspec;
    if (ui->handset_hold) {
        return;
    }
    send_n1(ui, REQ_AIRPLANE, gtk_switch_get_active(sw) ? 1 : 0);
}

static void on_network_mode(GtkDropDown *drop, GParamSpec *pspec, gpointer user) {
    Ui *ui = user;
    int mode;
    (void)pspec;
    if (ui->handset_hold) {
        return;
    }
    mode = network_mode_from(gtk_drop_down_get_selected(drop));
    if (mode < 0) {
        return;
    }
    send_n1(ui, REQ_NETWORK, mode);
}

static void on_this_network(GtkButton *button, gpointer user) {
    Ui *ui = user;
    const char *text;
    sim_request req;
    (void)button;
    if (ui->set_operator == NULL) {
        return;
    }
    text = editable_text(ui->set_operator);
    if (!operator_digits(text)) {
        show_notice(ui, "Enter 5 or 6 digits");
        return;
    }
    req = req_kind(REQ_OPERATOR);
    sim_copy(req.text, sizeof req.text, text);
    push_req(ui, &req);
}

static void on_operator_auto(GtkButton *button, gpointer user) {
    sim_request req;
    (void)button;
    req = req_kind(REQ_OPERATOR);
    push_req(user, &req);
}

static void show_settings(GSimpleAction *action, GVariant *param, gpointer user) {
    Ui *ui = user;
    const char *nets[] = {"Automatic", "LTE", "3G", "2G", NULL};
    const char *auth[] = {"None", "PAP", "CHAP", NULL};
    const char *routes[] = {"LAN preferred", "LTE preferred", "Never default", NULL};
    const char *quits[] = {"Leave the link", "Hang up", NULL};
    const char *ssl_modes[] = {"None", "SSL", "STARTTLS", NULL};
    (void)action;
    (void)param;
    if (ui->settings_window == NULL) {
        GtkWidget *box = vbox_new();
        GtkWidget *apply = gtk_button_new_with_label("Apply");
        ui->set_baud = gtk_spin_button_new_with_range(300, 4000000, 1);
        ui->set_port = gtk_entry_new();
        ui->set_gnss = gtk_entry_new();
        ui->set_pcm = gtk_entry_new();
        ui->set_audio_hat = gtk_check_button_new_with_label("Headset jack");
        ui->set_audio_pi = gtk_check_button_new_with_label("This computer");
        ui->set_playback = gtk_drop_down_new(NULL, NULL);
        ui->set_capture = gtk_drop_down_new(NULL, NULL);
        ui->set_volume = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 5, 1);
        ui->set_apn = gtk_entry_new();
        ui->set_apn_user = gtk_entry_new();
        ui->set_apn_password = secret_entry();
        ui->set_auth = gtk_drop_down_new_from_strings(auth);
        ui->set_route = gtk_drop_down_new_from_strings(routes);
        ui->set_quit = gtk_drop_down_new_from_strings(quits);
        ui->set_ftp_host = gtk_entry_new();
        ui->set_ftp_user = gtk_entry_new();
        ui->set_ftp_password = secret_entry();
        ui->set_ftp_port = gtk_spin_button_new_with_range(1, 65535, 1);
        ui->set_smtp = gtk_entry_new();
        ui->set_smtp_port = gtk_spin_button_new_with_range(1, 65535, 1);
        ui->set_mail_user = gtk_entry_new();
        ui->set_mail_password = secret_entry();
        ui->set_from = gtk_entry_new();
        ui->set_pop = gtk_entry_new();
        ui->set_pop_port = gtk_spin_button_new_with_range(1, 65535, 1);
        ui->set_ssl = gtk_drop_down_new_from_strings(ssl_modes);
        ui->set_ca = gtk_entry_new();
        ui->set_cert = gtk_entry_new();
        ui->set_key = gtk_entry_new();
        ui->set_mailbox = gtk_entry_new();
        ui->set_mmsc = gtk_entry_new();
        ui->set_mms_proxy = gtk_entry_new();
        ui->set_airplane = gtk_switch_new();
        ui->set_network = gtk_drop_down_new_from_strings(nets);
        ui->set_cell = gtk_label_new("");
        ui->set_operator = gtk_entry_new();
        gtk_check_button_set_group(GTK_CHECK_BUTTON(ui->set_audio_pi), GTK_CHECK_BUTTON(ui->set_audio_hat));
        gtk_scale_set_digits(GTK_SCALE(ui->set_volume), 0);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->set_baud), g_have_file_modem ? g_file_baud : ui->cfg->baud);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_port), g_have_file_modem ? g_file_port : ui->cfg->port);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_gnss), ui->cfg->gnss_port);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_pcm), ui->cfg->pcm_port);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(ui->cfg->audio_pi ? ui->set_audio_pi : ui->set_audio_hat), TRUE);
        gtk_range_set_value(GTK_RANGE(ui->set_volume), ui->cfg->volume);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_apn), ui->cfg->apn);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_apn_user), ui->cfg->apn_user);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_apn_password), ui->cfg->apn_password);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_auth), (guint)ui->cfg->apn_auth);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_route), (guint)ui->cfg->route);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_quit), (guint)ui->cfg->quit_hangup);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_ftp_host), ui->cfg->ftp_host);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_ftp_user), ui->cfg->ftp_user);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_ftp_password), ui->cfg->ftp_password);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->set_ftp_port), ui->cfg->ftp_port);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_smtp), ui->cfg->mail_smtp);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->set_smtp_port), ui->cfg->mail_smtp_port);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mail_user), ui->cfg->mail_user);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mail_password), ui->cfg->mail_password);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_from), ui->cfg->mail_from);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_pop), ui->cfg->mail_pop);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->set_pop_port), ui->cfg->mail_pop_port);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_ssl),
                                   (guint)(ui->cfg->mail_ssl >= 0 && ui->cfg->mail_ssl <= 2 ? ui->cfg->mail_ssl : 1));
        gtk_editable_set_text(GTK_EDITABLE(ui->set_ca), ui->cfg->tls_ca);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_cert), ui->cfg->tls_cert);
        gtk_editable_set_text(GTK_EDITABLE(ui->set_key), ui->cfg->tls_key);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->set_mailbox), "Voicemail number");
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mailbox), ui->cfg->mailbox);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->set_mmsc), "http://mmsc");
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mmsc), ui->cfg->mmsc);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->set_mms_proxy), "host:port");
        gtk_editable_set_text(GTK_EDITABLE(ui->set_mms_proxy), ui->cfg->mms_proxy);
        gtk_label_set_xalign(GTK_LABEL(ui->set_cell), 0);
        gtk_label_set_wrap(GTK_LABEL(ui->set_cell), TRUE);
        gtk_widget_set_hexpand(ui->set_cell, TRUE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(ui->set_operator), "5 or 6 digits");
        g_signal_connect(ui->set_airplane, "notify::active", G_CALLBACK(on_airplane), ui);
        g_signal_connect(ui->set_network, "notify::selected", G_CALLBACK(on_network_mode), ui);
        g_signal_connect(ui->set_volume, "value-changed", G_CALLBACK(on_volume), ui);
        g_signal_connect(ui->set_audio_hat, "toggled", G_CALLBACK(on_audio), ui);
        g_signal_connect(ui->set_audio_pi, "toggled", G_CALLBACK(on_audio), ui);
        g_signal_connect(ui->set_playback, "notify::selected", G_CALLBACK(on_audio_device), ui);
        g_signal_connect(ui->set_capture, "notify::selected", G_CALLBACK(on_audio_device), ui);
        g_signal_connect(apply, "clicked", G_CALLBACK(on_apply_settings), ui);
        {
            GtkWidget *hand_body;
            GtkWidget *modem_body;
            GtkWidget *audio_body;
            GtkWidget *data_body;
            GtkWidget *accounts_body;
            GtkWidget *handset = section_frame("Handset", &hand_body);
            GtkWidget *modem = section_frame("Modem", &modem_body);
            GtkWidget *audio = section_frame("Audio", &audio_body);
            GtkWidget *data = section_frame("Data", &data_body);
            GtkWidget *accounts = section_frame("Accounts", &accounts_body);
            GtkWidget *this_net = gtk_button_new_with_label("This network");
            GtkWidget *auto_net = gtk_button_new_with_label("Automatic");
            GtkWidget *op_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
            g_signal_connect(this_net, "clicked", G_CALLBACK(on_this_network), ui);
            g_signal_connect(auto_net, "clicked", G_CALLBACK(on_operator_auto), ui);
            gtk_box_append(GTK_BOX(op_row), this_net);
            gtk_box_append(GTK_BOX(op_row), auto_net);
            gtk_box_append(GTK_BOX(hand_body), labeled("Airplane", ui->set_airplane));
            gtk_box_append(GTK_BOX(hand_body), labeled("Network", ui->set_network));
            gtk_box_append(GTK_BOX(hand_body), ui->set_cell);
            gtk_box_append(GTK_BOX(hand_body), ui->set_operator);
            gtk_box_append(GTK_BOX(hand_body), op_row);
            gtk_box_append(GTK_BOX(modem_body), gtk_label_new("Port changes apply on the next connection."));
            gtk_box_append(GTK_BOX(modem_body), labeled("Baud", ui->set_baud));
            gtk_box_append(GTK_BOX(modem_body), labeled("AT port", ui->set_port));
            gtk_box_append(GTK_BOX(modem_body), labeled("GNSS port", ui->set_gnss));
            gtk_box_append(GTK_BOX(modem_body), labeled("PCM port", ui->set_pcm));
            gtk_box_append(GTK_BOX(modem_body), labeled("Mailbox", ui->set_mailbox));
            gtk_box_append(GTK_BOX(audio_body), ui->set_audio_hat);
            gtk_box_append(GTK_BOX(audio_body), ui->set_audio_pi);
            gtk_box_append(GTK_BOX(audio_body), labeled("Playback", ui->set_playback));
            gtk_box_append(GTK_BOX(audio_body), labeled("Microphone", ui->set_capture));
            gtk_box_append(GTK_BOX(audio_body), labeled("Volume", ui->set_volume));
            gtk_box_append(GTK_BOX(data_body), labeled("APN", ui->set_apn));
            gtk_box_append(GTK_BOX(data_body), labeled("APN user", ui->set_apn_user));
            gtk_box_append(GTK_BOX(data_body), labeled("APN password", ui->set_apn_password));
            gtk_box_append(GTK_BOX(data_body), labeled("Auth", ui->set_auth));
            gtk_box_append(GTK_BOX(data_body), labeled("Route", ui->set_route));
            gtk_box_append(GTK_BOX(data_body), labeled("On quit", ui->set_quit));
            gtk_box_append(GTK_BOX(data_body), labeled("MMSC", ui->set_mmsc));
            gtk_box_append(GTK_BOX(data_body), labeled("MMS proxy", ui->set_mms_proxy));
            gtk_box_append(GTK_BOX(accounts_body), labeled("FTP host", ui->set_ftp_host));
            gtk_box_append(GTK_BOX(accounts_body), labeled("FTP user", ui->set_ftp_user));
            gtk_box_append(GTK_BOX(accounts_body), labeled("FTP password", ui->set_ftp_password));
            gtk_box_append(GTK_BOX(accounts_body), labeled("FTP port", ui->set_ftp_port));
            gtk_box_append(GTK_BOX(accounts_body), labeled("SMTP", ui->set_smtp));
            gtk_box_append(GTK_BOX(accounts_body), labeled("SMTP port", ui->set_smtp_port));
            gtk_box_append(GTK_BOX(accounts_body), labeled("Mail user", ui->set_mail_user));
            gtk_box_append(GTK_BOX(accounts_body), labeled("Mail password", ui->set_mail_password));
            gtk_box_append(GTK_BOX(accounts_body), labeled("From", ui->set_from));
            gtk_box_append(GTK_BOX(accounts_body), labeled("POP3", ui->set_pop));
            gtk_box_append(GTK_BOX(accounts_body), labeled("POP3 port", ui->set_pop_port));
            gtk_box_append(GTK_BOX(accounts_body), labeled("Mail SSL", ui->set_ssl));
            gtk_box_append(GTK_BOX(accounts_body), tls_row(ui, "TLS CA", ui->set_ca, "tls-ca.pem"));
            gtk_box_append(GTK_BOX(accounts_body), tls_row(ui, "TLS cert", ui->set_cert, "tls-cert.pem"));
            gtk_box_append(GTK_BOX(accounts_body), tls_row(ui, "TLS key", ui->set_key, "tls-key.pem"));
            gtk_box_append(GTK_BOX(box), handset);
            gtk_box_append(GTK_BOX(box), modem);
            gtk_box_append(GTK_BOX(box), audio);
            gtk_box_append(GTK_BOX(box), data);
            gtk_box_append(GTK_BOX(box), accounts);
        }
        gtk_box_append(GTK_BOX(box), apply);
        refresh_audio_choices(ui);
        remember_tool(ui, &ui->settings_window, "Settings", scrolled(box), 520, 640);
    } else {
        refresh_audio_choices(ui);
        gtk_window_present(GTK_WINDOW(ui->settings_window));
    }
    {
        sim_request req = req_kind(REQ_HANDSET);
        push_req(ui, &req);
    }
}

static int extra_is_phone(const char *extra) {
    size_t i = 0;
    size_t digits = 0;
    if (extra == NULL || extra[0] == '\0') {
        return 0;
    }
    if (extra[0] == '+') {
        i = 1;
    }
    if (extra[i] == '\0') {
        return 0;
    }
    for (; extra[i] != '\0'; i++) {
        if (extra[i] < '0' || extra[i] > '9') {
            return 0;
        }
        digits++;
        if (digits > 20) {
            return 0;
        }
    }
    return digits >= 3;
}

static void play_chime(Ui *ui) {
    char device[128];
    if (ui == NULL || ui->io == NULL || ui->io->chime == NULL || ui->cfg == NULL) {
        return;
    }
    g_mutex_lock(&ui->req_mu);
    sim_copy(device, sizeof device, ui->cfg->playback);
    g_mutex_unlock(&ui->req_mu);
    ui->io->chime(ui->io->ctx, device);
}

static void note_chime(Ui *ui, const session_event *ev) {
    if (ev->kind == EV_CALL && ev->n1 == 0) {
        ui->ring_chimed = 0;
        return;
    }
    if (ev->kind == EV_CALL && ev->n1 == 1) {
        if (!ui->ring_chimed) {
            play_chime(ui);
            ui->ring_chimed = 1;
        }
        return;
    }
    if (ev->kind != EV_NOTIFY || !extra_is_phone(ev->extra)) {
        return;
    }
    if (ev->id == 0 && ui->ring_chimed) {
        return;
    }
    play_chime(ui);
    if (ev->id == 0) {
        ui->ring_chimed = 1;
    }
}

static void handle_events(Ui *ui, const session_event *evs, int nev) {
    int i;
    for (i = 0; i < nev; i++) {
        const session_event *ev = &evs[i];
        note_chime(ui, ev);
        if (ev->kind == EV_QUIT) {
            ui->quit_posted = 1;
        } else if (ev->kind == EV_PIN) {
            ui->need_pin = 1;
            ui->need_puk = 0;
            ui->pin_left_ui = ev->n1;
            show_pin(ui, ev->n1);
        } else if (ev->kind == EV_PUK) {
            ui->need_pin = 0;
            ui->need_puk = 1;
            show_puk(ui, ev->n1);
        } else if (ev->kind == EV_READY) {
            ui->need_pin = 0;
            ui->need_puk = 0;
        } else if (ev->kind == EV_NOTIFY) {
            int focused = 0;
            int is_call = ev->extra[0] == '\0';
            if (!is_call) {
                int c;
                for (c = 0; c < UI_CHATS; c++) {
                    if (ui->chat_ui[c].window != NULL && numbers_same(ui->chat_ui[c].peer, ev->extra) &&
                        gtk_window_is_active(GTK_WINDOW(ui->chat_ui[c].window))) {
                        focused = 1;
                    }
                }
            } else if (ui->call_window != NULL && gtk_window_is_active(GTK_WINDOW(ui->call_window))) {
                focused = 1;
            }
            if (notify_should(focused)) {
                notify_send(ui, ev->text, ev->extra, is_call);
            }
        } else if (ev->kind == EV_HTTP && sim_has(ev->text, "Choose a file")) {
            char *data = NULL;
            size_t len = 0;
            g_mutex_lock(&ui->model_mu);
            data = ui->http_file;
            len = ui->http_file_len;
            ui->http_file = NULL;
            ui->http_file_len = 0;
            g_mutex_unlock(&ui->model_mu);
            if (data != NULL) {
                prompt_http_save(ui, data, len);
            }
        }
    }
}

static void apply_forward_notes(Ui *ui) {
    char notes[3][160];
    unsigned seq[3];
    int closed;
    int i;
    g_mutex_lock(&ui->model_mu);
    memcpy(notes, ui->fwd_note, sizeof notes);
    memcpy(seq, ui->fwd_seq, sizeof seq);
    g_mutex_unlock(&ui->model_mu);
    closed = ui->calls_window == NULL || !gtk_widget_get_visible(ui->calls_window);
    for (i = 0; i < 3; i++) {
        if (seq[i] == ui->fwd_shown[i]) {
            continue;
        }
        ui->fwd_shown[i] = seq[i];
        if (!closed && ui->fwd_label[i] != NULL) {
            gtk_label_set_text(GTK_LABEL(ui->fwd_label[i]), notes[i]);
        } else if (notes[i][0] != '\0') {
            show_notice(ui, notes[i]);
        }
    }
}

static int take_learned(char *dst, size_t n, const char *value, int learned) {
    if (!learned || value == NULL || value[0] == '\0' || dst == NULL || dst[0] != '\0') {
        return 0;
    }
    if (strlen(value) >= n) {
        return 0;
    }
    sim_copy(dst, n, value);
    return 1;
}

static void fill_learned_entry(GtkWidget *entry, const char *value, int learned) {
    if (!learned || entry == NULL || value == NULL || value[0] == '\0') {
        return;
    }
    if (editable_text(entry)[0] != '\0') {
        return;
    }
    gtk_editable_set_text(GTK_EDITABLE(entry), value);
}

static void apply_learned(Ui *ui, const session_info *info) {
    int dirty = 0;
    if (ui == NULL || info == NULL || info->carrier_gen == ui->carrier_seen) {
        return;
    }
    ui->carrier_seen = info->carrier_gen;
    g_mutex_lock(&ui->req_mu);
    dirty |= take_learned(ui->cfg->apn, sizeof ui->cfg->apn, info->apn, info->learned_apn);
    dirty |= take_learned(ui->cfg->mmsc, sizeof ui->cfg->mmsc, info->mmsc, info->learned_mmsc);
    dirty |= take_learned(ui->cfg->mms_proxy, sizeof ui->cfg->mms_proxy, info->mms_proxy, info->learned_proxy);
    dirty |= take_learned(ui->cfg->mailbox, sizeof ui->cfg->mailbox, info->mailbox, info->learned_mailbox);
    if (dirty) {
        ui->cfg_dirty = 1;
    }
    g_mutex_unlock(&ui->req_mu);
    fill_learned_entry(ui->set_apn, info->apn, info->learned_apn);
    fill_learned_entry(ui->set_mmsc, info->mmsc, info->learned_mmsc);
    fill_learned_entry(ui->set_mms_proxy, info->mms_proxy, info->learned_proxy);
    fill_learned_entry(ui->set_mailbox, info->mailbox, info->learned_mailbox);
}

static void refresh_ui(Ui *ui) {
    session_info info;
    store_contact *rows;
    store_call calls[UI_CALLS];
    session_event evs[UI_EV];
    UiChat *chat_copy;
    char notice[512];
    char status[640];
    char *http_text = NULL;
    char *sock_text = NULL;
    unsigned http_gen;
    unsigned sock_gen;
    int ncontacts;
    int ncalls;
    int nev;
    int search_on;
    int i;
    if (ui->main_window == NULL) {
        return;
    }
    rows = g_new(store_contact, UI_CONTACTS);
    chat_copy = g_new(UiChat, 1);
    g_mutex_lock(&ui->model_mu);
    info = ui->info;
    ncontacts = ui->ncontacts;
    if (ncontacts > UI_CONTACTS) {
        ncontacts = UI_CONTACTS;
    }
    if (ncontacts > 0) {
        memcpy(rows, ui->contacts, (size_t)ncontacts * sizeof *rows);
    }
    ncalls = ui->ncalls;
    if (ncalls > UI_CALLS) {
        ncalls = UI_CALLS;
    }
    if (ncalls > 0) {
        memcpy(calls, ui->calls, (size_t)ncalls * sizeof *calls);
    }
    nev = ui->nev;
    if (nev > UI_EV) {
        nev = UI_EV;
    }
    if (nev > 0) {
        memcpy(evs, ui->evs, (size_t)nev * sizeof *evs);
    }
    ui->nev = 0;
    sim_copy(notice, sizeof notice, ui->notice);
    search_on = ui->search_on;
    http_gen = ui->http_gen;
    sock_gen = ui->sock_gen;
    if (http_gen != ui->seen_http) {
        http_text = g_strdup(ui->http_show != NULL ? ui->http_show : "");
    }
    if (sock_gen != ui->seen_sock) {
        sock_text = g_strdup(ui->sock_text != NULL ? ui->sock_text : "");
    }
    g_mutex_unlock(&ui->model_mu);
    apply_learned(ui, &info);

    handle_events(ui, evs, nev);
    if (ui->quit_posted) {
        g_free(rows);
        g_free(chat_copy);
        g_free(http_text);
        g_free(sock_text);
        g_application_quit(G_APPLICATION(ui->app));
        return;
    }
    status_text(&info, status, sizeof status);
    gtk_label_set_text(GTK_LABEL(ui->status_label), status);
    gtk_label_set_text(GTK_LABEL(ui->notice_label), notice);
    if (info.connected) {
        gtk_widget_set_visible(ui->banner, FALSE);
    } else {
        gtk_label_set_text(GTK_LABEL(ui->banner_label), info.error[0] != '\0' ? info.error : "Connecting...");
        gtk_widget_set_visible(ui->banner, TRUE);
    }
    gtk_widget_set_visible(ui->pin_button, ui->need_pin || ui->need_puk);
    gtk_widget_set_visible(ui->pause_label, info.paused);
    rebuild_contacts(ui, rows, ncontacts);
    sync_call(ui, &info);

    for (i = 0; i < UI_CHATS; i++) {
        if (ui->chat_ui[i].window == NULL || ui->chat_ui[i].log == NULL) {
            continue;
        }
        g_mutex_lock(&ui->model_mu);
        *chat_copy = ui->chats[i];
        g_mutex_unlock(&ui->model_mu);
        if (sim_eq(chat_copy->peer, ui->chat_ui[i].peer)) {
            const store_message *tail = chat_copy->nmsgs > 0 ? &chat_copy->msgs[chat_copy->nmsgs - 1] : NULL;
            int64_t tail_id = tail != NULL ? tail->id : 0;
            const char *tail_status = tail != NULL ? tail->status : "";
            if (chat_copy->nmsgs != ui->chat_ui[i].shown_n || tail_id != ui->chat_ui[i].shown_tail ||
                !sim_eq(tail_status, ui->chat_ui[i].shown_status)) {
                fill_log(ui, ui->chat_ui[i].log, chat_copy);
                ui->chat_ui[i].shown_n = chat_copy->nmsgs;
                ui->chat_ui[i].shown_tail = tail_id;
                sim_copy(ui->chat_ui[i].shown_status, sizeof ui->chat_ui[i].shown_status, tail_status);
            }
        }
    }
    apply_forward_notes(ui);
    if (ui->calls_list != NULL) {
        unsigned sig = calls_signature(calls, ncalls);
        if (sig != ui->calls_sig) {
            ui->calls_sig = sig;
            list_clear(ui->calls_list);
            for (i = 0; i < ncalls; i++) {
                char when[40];
                char line[180];
                GtkWidget *lab = gtk_label_new("");
                format_local(calls[i].started, when, sizeof when);
                sim_fmt(line, sizeof line, "%s  %s  %s  %s", when, calls[i].peer, calls[i].direction, calls[i].result);
                gtk_label_set_text(GTK_LABEL(lab), line);
                gtk_label_set_xalign(GTK_LABEL(lab), 0);
                gtk_list_box_append(GTK_LIST_BOX(ui->calls_list), lab);
            }
        }
    }
    if (ui->pb_list != NULL) {
        unsigned sig = book_signature(rows, ncontacts);
        if (sig != ui->pb_sig) {
            ui->pb_sig = sig;
            list_clear(ui->pb_list);
            for (i = 0; i < ncontacts; i++) {
                char line[160];
                GtkWidget *lab = gtk_label_new("");
                const char *name = rows[i].name[0] != '\0' ? rows[i].name : "(no name)";
                sim_fmt(line, sizeof line, "%s  %s", name, rows[i].number);
                gtk_label_set_text(GTK_LABEL(lab), line);
                gtk_label_set_xalign(GTK_LABEL(lab), 0);
                gtk_list_box_append(GTK_LIST_BOX(ui->pb_list), lab);
            }
        }
    }
    if (ui->search_list != NULL) {
        store_message found[UI_SEARCH];
        unsigned sig;
        int found_n;
        g_mutex_lock(&ui->model_mu);
        found_n = ui->nsearch;
        if (found_n > UI_SEARCH) {
            found_n = UI_SEARCH;
        }
        if (found_n > 0) {
            memcpy(found, ui->search, (size_t)found_n * sizeof *found);
        }
        search_on = ui->search_on;
        g_mutex_unlock(&ui->model_mu);
        sig = search_signature(found, found_n, search_on);
        if (sig != ui->search_sig) {
            ui->search_sig = sig;
            list_clear(ui->search_list);
            if (!search_on) {
                gtk_list_box_append(GTK_LIST_BOX(ui->search_list), gtk_label_new("No search"));
            }
            for (i = 0; i < found_n; i++) {
                char when[40];
                char line[240];
                GtkWidget *lab = gtk_label_new("");
                format_local(found[i].created, when, sizeof when);
                sim_fmt(line, sizeof line, "%s  %s\n%s", when, found[i].peer, found[i].body);
                gtk_label_set_text(GTK_LABEL(lab), line);
                gtk_label_set_wrap(GTK_LABEL(lab), TRUE);
                gtk_label_set_xalign(GTK_LABEL(lab), 0);
                gtk_list_box_append(GTK_LIST_BOX(ui->search_list), lab);
            }
        }
    }
    if (ui->data_label != NULL) {
        char apn[64];
        char line[256];
        g_mutex_lock(&ui->req_mu);
        sim_copy(apn, sizeof apn, ui->cfg->apn);
        g_mutex_unlock(&ui->req_mu);
        sim_fmt(line, sizeof line, "Link: %s\nMode: %s\nIP: %s\nAPN: %s", info.data_up ? "up" : "down",
                info.data_internal ? "modem stack" : "Pi internet", info.data_ip[0] != '\0' ? info.data_ip : "none",
                apn[0] != '\0' ? apn : "(not set)");
        gtk_label_set_text(GTK_LABEL(ui->data_label), line);
    }
    if (ui->gps_label != NULL) {
        char line[256];
        if (!info.gps.valid) {
            sim_copy(line, sizeof line, "No fix");
        } else {
            sim_fmt(line, sizeof line, "Lat %.6f\nLon %.6f\nAlt %.1f m\nSpeed %.1f\nCourse %.1f\nFix %d\nSats %d\n%s",
                    info.gps.lat, info.gps.lon, info.gps.alt, info.gps.speed, info.gps.course, info.gps.fix, info.gps.sats,
                    info.gps.utc);
        }
        gtk_label_set_text(GTK_LABEL(ui->gps_label), line);
    }
    if (ui->ussd_label != NULL) {
        gtk_label_set_text(GTK_LABEL(ui->ussd_label), info.ussd);
    }
    if (http_text != NULL && ui->http_view != NULL) {
        set_view_text(ui->http_view, http_text);
        ui->seen_http = http_gen;
    }
    if (sock_text != NULL && ui->sock_view != NULL) {
        set_view_text(ui->sock_view, sock_text);
        ui->seen_sock = sock_gen;
    }
    if (ui->ftp_view != NULL && info.last_tool[0] != '\0') {
        set_view_text(ui->ftp_view, info.last_tool);
    }
    if (ui->mail_view != NULL && info.last_tool[0] != '\0') {
        set_view_text(ui->mail_view, info.last_tool);
    }
    if (ui->set_airplane != NULL) {
        int airplane = info.radio_online ? 0 : 1;
        if (gtk_switch_get_active(GTK_SWITCH(ui->set_airplane)) != airplane) {
            ui->handset_hold = 1;
            gtk_switch_set_active(GTK_SWITCH(ui->set_airplane), airplane);
            ui->handset_hold = 0;
        }
    }
    if (ui->set_network != NULL) {
        int idx = network_index(info.network_mode);
        if (idx >= 0 && (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(ui->set_network)) != idx) {
            ui->handset_hold = 1;
            gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->set_network), (guint)idx);
            ui->handset_hold = 0;
        }
    }
    if (ui->set_cell != NULL) {
        gtk_label_set_text(GTK_LABEL(ui->set_cell), info.cell);
    }
    if (ui->about_imei != NULL) {
        char line[80];
        if (info.imei[0] != '\0') {
            sim_fmt(line, sizeof line, "IMEI %s", info.imei);
        } else {
            sim_copy(line, sizeof line, "IMEI");
        }
        gtk_label_set_text(GTK_LABEL(ui->about_imei), line);
    }
    if (ui->about_iccid != NULL) {
        char line[80];
        if (info.iccid[0] != '\0') {
            sim_fmt(line, sizeof line, "ICCID %s", info.iccid);
        } else {
            sim_copy(line, sizeof line, "ICCID");
        }
        gtk_label_set_text(GTK_LABEL(ui->about_iccid), line);
    }
    if (ui->about_clock != NULL) {
        char line[80];
        if (info.clock[0] != '\0') {
            sim_fmt(line, sizeof line, "Modem clock %s", info.clock);
        } else {
            sim_copy(line, sizeof line, "Modem clock");
        }
        gtk_label_set_text(GTK_LABEL(ui->about_clock), line);
    }
    g_free(rows);
    g_free(chat_copy);
    g_free(http_text);
    g_free(sock_text);
}

static gboolean ui_tick(gpointer user) {
    Ui *ui = user;
    if (ui->quit_posted) {
        g_application_quit(G_APPLICATION(ui->app));
        return G_SOURCE_REMOVE;
    }
    refresh_ui(ui);
    if (ui->quit_posted) {
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void queue_event(Ui *ui, const session_event *ev) {
    char line[512];
    g_mutex_lock(&ui->model_mu);
    if (ui->nev < UI_EV) {
        ui->evs[ui->nev] = *ev;
        ui->nev++;
    }
    if (ev->kind == EV_CALL && ev->n1 == 8) {
        int which = ev->code;
        if (which >= 0 && which < 3) {
            sim_copy(ui->fwd_note[which], sizeof ui->fwd_note[which], ev->text);
            ui->fwd_seq[which]++;
        }
    } else if (ev->text[0] != '\0' && ev->kind != EV_NOTIFY && ev->kind != EV_REFRESH) {
        if (ev->extra[0] != '\0') {
            sim_fmt(line, sizeof line, "%s: %s", ev->text, ev->extra);
        } else {
            sim_copy(line, sizeof line, ev->text);
        }
        sim_copy(ui->notice, sizeof ui->notice, line);
    }
    g_mutex_unlock(&ui->model_mu);
}

static void capture_payload(Ui *ui, const session_event *ev) {
    size_t n = 0;
    const char *payload;
    char *copy;
    if (ev->kind != EV_HTTP && ev->kind != EV_SOCKET && ev->kind != EV_PAUSED) {
        return;
    }
    payload = session_payload(ui->sess, &n);
    if (ev->kind == EV_HTTP && sim_has(ev->text, "Choose a file")) {
        copy = NULL;
        if (payload != NULL && n > 0) {
            copy = g_malloc(n + 1);
            memcpy(copy, payload, n);
            copy[n] = '\0';
        }
        g_mutex_lock(&ui->model_mu);
        g_free(ui->http_file);
        ui->http_file = copy;
        ui->http_file_len = copy != NULL ? n : 0;
        g_mutex_unlock(&ui->model_mu);
        return;
    }
    if (ev->kind == EV_HTTP) {
        copy = g_strdup(payload != NULL ? payload : "");
        g_mutex_lock(&ui->model_mu);
        g_free(ui->http_show);
        ui->http_show = copy;
        ui->http_gen++;
        g_mutex_unlock(&ui->model_mu);
    }
}

static int pump_session(Ui *ui, int rounds) {
    int i;
    int quit = 0;
    for (i = 0; i < rounds; i++) {
        session_event ev;
        if (session_poll(ui->sess, &ev) != 1) {
            break;
        }
        capture_payload(ui, &ev);
        queue_event(ui, &ev);
        if (ev.kind == EV_QUIT) {
            quit = 1;
        }
    }
    return quit;
}

static void take_request(Ui *ui, sim_request *req, int *have) {
    g_mutex_lock(&ui->req_mu);
    *have = 0;
    if (ui->req_n > 0) {
        *req = ui->reqs[0];
        if (ui->req_n > 1) {
            memmove(&ui->reqs[0], &ui->reqs[1], (size_t)(ui->req_n - 1) * sizeof *req);
        }
        ui->req_n--;
        *have = 1;
    }
    g_mutex_unlock(&ui->req_mu);
}

static void restore_request(Ui *ui, const sim_request *req) {
    g_mutex_lock(&ui->req_mu);
    if (ui->req_n < UI_REQ) {
        if (ui->req_n > 0) {
            memmove(&ui->reqs[1], &ui->reqs[0], (size_t)ui->req_n * sizeof *req);
        }
        ui->reqs[0] = *req;
        ui->req_n++;
    }
    g_mutex_unlock(&ui->req_mu);
}

static void publish_model(Ui *ui) {
    store_contact *contacts = NULL;
    store_call *calls = NULL;
    store_message *found = NULL;
    store_message *msgs = NULL;
    UiOpen opens[UI_CHATS];
    session_info info;
    int nc = 0;
    int ncalls = 0;
    int nsearch = -1;
    int i;
    size_t sock_n = 0;
    const char *sock;
    char *sock_copy = NULL;
    size_t keep = 0;
    unsigned rev;
    int refresh;
    session_info_copy(ui->sess, &info);
    rev = session_rev(ui->sess);
    refresh = !ui->model_ready || rev != ui->model_rev;
    if (refresh) {
        contacts = g_new(store_contact, UI_CONTACTS);
        calls = g_new(store_call, UI_CALLS);
        found = g_new(store_message, UI_SEARCH);
        msgs = g_new(store_message, UI_MSG);
        nc = session_contacts(ui->sess, contacts, UI_CONTACTS);
        if (nc < 0) {
            nc = 0;
        }
        ncalls = session_calls(ui->sess, calls, UI_CALLS);
        if (ncalls < 0) {
            ncalls = 0;
        }
        nsearch = session_search_results(ui->sess, found, UI_SEARCH);
        g_mutex_lock(&ui->req_mu);
        memcpy(opens, ui->opens, sizeof opens);
        g_mutex_unlock(&ui->req_mu);
    }
    sock = session_socket_log(ui->sess, &sock_n);
    if (sock_n > 48000) {
        sock += sock_n - 48000;
        sock_n = 48000;
    }
    if (sock_n > 0 && sock != NULL) {
        sock_copy = g_malloc(sock_n + 1);
        memcpy(sock_copy, sock, sock_n);
        sock_copy[sock_n] = '\0';
        keep = sock_n;
    }
    g_mutex_lock(&ui->model_mu);
    ui->info = info;
    if (refresh) {
        ui->ncontacts = nc;
        if (nc > 0) {
            memcpy(ui->contacts, contacts, (size_t)nc * sizeof *contacts);
        }
        ui->ncalls = ncalls;
        if (ncalls > 0) {
            memcpy(ui->calls, calls, (size_t)ncalls * sizeof *calls);
        }
        ui->search_on = nsearch >= 0;
        ui->nsearch = nsearch > 0 ? nsearch : 0;
        if (ui->nsearch > 0) {
            memcpy(ui->search, found, (size_t)ui->nsearch * sizeof *found);
        }
        ui->model_rev = rev;
        ui->model_ready = 1;
    }
    if (sock_copy != NULL && (ui->sock_text == NULL || ui->sock_len != keep || memcmp(ui->sock_text, sock_copy, keep) != 0)) {
        g_free(ui->sock_text);
        ui->sock_text = sock_copy;
        ui->sock_len = keep;
        ui->sock_gen++;
        sock_copy = NULL;
    }
    g_mutex_unlock(&ui->model_mu);
    g_free(sock_copy);
    if (refresh) {
        for (i = 0; i < UI_CHATS; i++) {
            int n = 0;
            if (opens[i].open && opens[i].peer[0] != '\0') {
                n = store_messages_tail(session_db(ui->sess), opens[i].peer, msgs, UI_MSG);
                if (n < 0) {
                    n = 0;
                }
            }
            g_mutex_lock(&ui->model_mu);
            sim_copy(ui->chats[i].peer, sizeof ui->chats[i].peer, opens[i].peer);
            ui->chats[i].nmsgs = n;
            if (n > 0) {
                memcpy(ui->chats[i].msgs, msgs, (size_t)n * sizeof *msgs);
            }
            g_mutex_unlock(&ui->model_mu);
        }
    }
    g_free(contacts);
    g_free(calls);
    g_free(found);
    g_free(msgs);
}

static gpointer worker_main(gpointer user) {
    Ui *ui = user;
    for (;;) {
        app_config cfg;
        sim_request req;
        int have_cfg = 0;
        int have_req = 0;
        int quit;
        g_mutex_lock(&ui->req_mu);
        if (ui->cfg_dirty) {
            cfg = *ui->cfg;
            ui->cfg_dirty = 0;
            have_cfg = 1;
        }
        g_mutex_unlock(&ui->req_mu);
        if (have_cfg) {
            session_set_config(ui->sess, &cfg);
        }
        quit = pump_session(ui, 4);
        take_request(ui, &req, &have_req);
        if (have_req) {
            sim_status st = session_request(ui->sess, &req);
            if (st == SIM_BUSY) {
                session_info info;
                session_info_copy(ui->sess, &info);
                if (!info.paused) {
                    restore_request(ui, &req);
                }
            }
        }
        quit |= pump_session(ui, 4);
        publish_model(ui);
        if (quit) {
            break;
        }
        g_mutex_lock(&ui->req_mu);
        have_req = ui->req_n > 0;
        g_mutex_unlock(&ui->req_mu);
        if (!have_req) {
            int waited = session_wait(ui->sess, 20);
            if (waited == 0) {
                g_usleep(20000);
            }
        }
    }
    return NULL;
}

static void build_main(Ui *ui) {
    GtkWidget *box;
    GtkWidget *header;
    GtkWidget *menu_button;
    GtkWidget *retry;
    GtkWidget *message;
    GtkWidget *call;
    GMenu *menu;
    int width = 280;
    int height = 520;
    const GActionEntry entries[] = {
        {"sync", on_sync, NULL, NULL, NULL, {0}},
        {"calls", show_calls, NULL, NULL, NULL, {0}},
        {"phonebook", show_phonebook, NULL, NULL, NULL, {0}},
        {"data", show_data, NULL, NULL, NULL, {0}},
        {"gps", show_gps, NULL, NULL, NULL, {0}},
        {"ussd", show_ussd, NULL, NULL, NULL, {0}},
        {"sockets", show_sockets, NULL, NULL, NULL, {0}},
        {"http", show_http, NULL, NULL, NULL, {0}},
        {"ftp", show_ftp, NULL, NULL, NULL, {0}},
        {"mail", show_mail, NULL, NULL, NULL, {0}},
        {"settings", show_settings, NULL, NULL, NULL, {0}},
        {"about", on_about, NULL, NULL, NULL, {0}},
        {"quit", on_quit_action, NULL, NULL, NULL, {0}},
    };
    g_action_map_add_action_entries(G_ACTION_MAP(ui->app), entries, G_N_ELEMENTS(entries), ui);
    menu = g_menu_new();
    g_menu_append(menu, "Sync messages", "app.sync");
    g_menu_append(menu, "Calls", "app.calls");
    g_menu_append(menu, "Phonebook", "app.phonebook");
    g_menu_append(menu, "Mobile data", "app.data");
    g_menu_append(menu, "GNSS", "app.gps");
    g_menu_append(menu, "USSD", "app.ussd");
    g_menu_append(menu, "Sockets", "app.sockets");
    g_menu_append(menu, "HTTP", "app.http");
    g_menu_append(menu, "FTP", "app.ftp");
    g_menu_append(menu, "Mail", "app.mail");
    g_menu_append(menu, "Settings", "app.settings");
    g_menu_append(menu, "About", "app.about");
    g_menu_append(menu, "Quit", "app.quit");
    menu_button = gtk_menu_button_new();
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu_button), "Tools");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_button), G_MENU_MODEL(menu));
    g_object_unref(menu);

    if (ui->cfg->have_window && ui->cfg->window_w > 0 && ui->cfg->window_h > 0) {
        width = ui->cfg->window_w;
        height = ui->cfg->window_h;
    }
    ui->main_window = gtk_application_window_new(ui->app);
    gtk_window_set_title(GTK_WINDOW(ui->main_window), "SIM7600 Messenger");
    gtk_window_set_default_size(GTK_WINDOW(ui->main_window), width, height);
    header = gtk_header_bar_new();
    message = gtk_button_new_with_label("Message");
    call = gtk_button_new_with_label("Call");
    g_signal_connect(message, "clicked", G_CALLBACK(on_message_button), ui);
    g_signal_connect(call, "clicked", G_CALLBACK(on_call_button), ui);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), menu_button);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), call);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), message);
    gtk_window_set_titlebar(GTK_WINDOW(ui->main_window), header);

    box = vbox_new();
    ui->banner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ui->banner_label = gtk_label_new("Connecting...");
    retry = gtk_button_new_with_label("Retry");
    ui->pin_button = gtk_button_new_with_label("Enter PIN");
    gtk_label_set_wrap(GTK_LABEL(ui->banner_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->banner_label), 0);
    gtk_widget_set_hexpand(ui->banner_label, TRUE);
    g_signal_connect(retry, "clicked", G_CALLBACK(on_retry), ui);
    g_signal_connect(ui->pin_button, "clicked", G_CALLBACK(on_pin_button), ui);
    gtk_box_append(GTK_BOX(ui->banner), ui->banner_label);
    gtk_box_append(GTK_BOX(ui->banner), retry);
    gtk_box_append(GTK_BOX(ui->banner), ui->pin_button);
    gtk_widget_set_visible(ui->pin_button, FALSE);
    ui->status_label = gtk_label_new("No SIM number    No operator    not registered    signal unknown");
    gtk_label_set_wrap(GTK_LABEL(ui->status_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->status_label), 0);
    ui->pause_label = gtk_label_new(k_pause_text);
    gtk_label_set_wrap(GTK_LABEL(ui->pause_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->pause_label), 0);
    gtk_widget_set_visible(ui->pause_label, FALSE);
    ui->search_entry = gtk_search_entry_new();
#if GTK_CHECK_VERSION(4, 10, 0)
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(ui->search_entry), "Search contacts");
#else
    gtk_widget_set_tooltip_text(ui->search_entry, "Search contacts");
#endif
    g_signal_connect(ui->search_entry, "changed", G_CALLBACK(on_search_changed), ui);
    g_signal_connect(ui->search_entry, "activate", G_CALLBACK(on_search_activate), ui);
    ui->contacts_list = gtk_list_box_new();
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(ui->contacts_list), FALSE);
    g_signal_connect(ui->contacts_list, "row-activated", G_CALLBACK(on_row_activated), ui);
    ui->notice_label = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(ui->notice_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui->notice_label), 0);
    gtk_box_append(GTK_BOX(box), ui->banner);
    gtk_box_append(GTK_BOX(box), ui->status_label);
    gtk_box_append(GTK_BOX(box), ui->pause_label);
    gtk_box_append(GTK_BOX(box), ui->search_entry);
    gtk_box_append(GTK_BOX(box), scrolled(ui->contacts_list));
    gtk_box_append(GTK_BOX(box), ui->notice_label);
    gtk_window_set_child(GTK_WINDOW(ui->main_window), box);
    g_signal_connect(ui->main_window, "close-request", G_CALLBACK(on_main_close), ui);
    gtk_window_present(GTK_WINDOW(ui->main_window));
}

static void on_activate(GtkApplication *app, gpointer user) {
    Ui *ui = user;
    sim_request req;
    (void)app;
    if (!ui->started) {
        ui->started = 1;
        ui->volume_sent = ui->cfg->volume;
        ui->audio_sent = ui->cfg->audio_pi;
        ui->bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
        if (ui->bus != NULL) {
            ui->action_sub = g_dbus_connection_signal_subscribe(
                ui->bus, NULL, "org.freedesktop.Notifications", "ActionInvoked", "/org/freedesktop/Notifications", NULL,
                G_DBUS_SIGNAL_FLAGS_NONE, on_notify_action, ui, NULL);
        }
        build_main(ui);
        req = req_kind(REQ_START);
        push_req(ui, &req);
        ui->worker = g_thread_new("sim7600", worker_main, ui);
        g_timeout_add(80, ui_tick, ui);
    }
    if (ui->main_window != NULL) {
        gtk_window_present(GTK_WINDOW(ui->main_window));
    }
}

int app_run(int argc, char **argv, session *sess, app_config *cfg, const platform *io) {
    Ui *ui = g_new0(Ui, 1);
    int status;
    ui->sess = sess;
    ui->cfg = cfg;
    ui->io = io;
    ui->volume_sent = cfg->volume;
    ui->audio_sent = cfg->audio_pi;
    ui->pin_left_ui = -1;
    ui->puk_left_ui = -1;
    g_mutex_init(&ui->req_mu);
    g_mutex_init(&ui->model_mu);
    ui->app = gtk_application_new("io.github.jaredslt.Sim7600Messenger", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(ui->app, "activate", G_CALLBACK(on_activate), ui);
    status = g_application_run(G_APPLICATION(ui->app), argc, argv);
    if (ui->worker != NULL) {
        g_thread_join(ui->worker);
    }
    if (g_have_file_modem) {
        sim_copy(cfg->port, sizeof cfg->port, g_file_port);
        cfg->baud = g_file_baud;
    }
    if (config_save(cfg, io) != SIM_OK) {
        fprintf(stderr, "Could not save the configuration\n");
    }
    if (ui->bus != NULL && ui->action_sub != 0) {
        g_dbus_connection_signal_unsubscribe(ui->bus, ui->action_sub);
    }
    if (ui->bus != NULL) {
        g_object_unref(ui->bus);
    }
    g_object_unref(ui->app);
    g_free(ui->http_show);
    g_free(ui->http_file);
    g_free(ui->sock_text);
    g_mutex_clear(&ui->req_mu);
    g_mutex_clear(&ui->model_mu);
    g_free(ui);
    return status;
}
