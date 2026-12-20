#ifndef SIM7600_APP_INTERNAL_H
#define SIM7600_APP_INTERNAL_H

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
    char shown_sig[UI_MSG * 40 + 1];
} ChatUi;

typedef struct {
    char peer[SIM_NUM_MAX];
    int open;
} UiOpen;

struct Ui {
    GtkApplication *app;
    session *sess;
    messenger_client *client;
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

extern char g_file_port[64];
extern int g_file_baud;
extern int g_have_file_modem;
extern const char *k_pause_text;

void show_notice(Ui *ui, const char *text);
int push_req(Ui *ui, const sim_request *req);
sim_request req_kind(int kind);
char *buffer_text(GtkTextBuffer *buf);
const char *editable_text(GtkWidget *widget);
int selected_index(GtkWidget *drop, int max_index);
void format_local(const char *iso, char *out, size_t n);
void title_word(const char *in, char *out, size_t n);
void list_clear(GtkWidget *box);
GtkWidget *vbox_new(void);
GtkWidget *scrolled(GtkWidget *child);
GtkWidget *labeled(const char *name, GtkWidget *child);
GtkWidget *view_new(void);
void set_view_text(GtkWidget *view, const char *text);
int normalize_number(const char *in, char *out, size_t n);
gboolean hide_on_close(GtkWindow *win, gpointer user);
void remember_tool(Ui *ui, GtkWidget **slot, const char *title, GtkWidget *child, int w, int h);
unsigned mix_text(unsigned h, const char *text);
void confirm_box(Ui *ui, GtkWindow *parent, const char *text, const sim_request *req, int resume);
void confirm_req(Ui *ui, GtkWindow *parent, const char *text, const sim_request *req);
void prompt_http_save(Ui *ui, char *data, size_t len);
GtkWidget *path_row(Ui *ui, const char *name, GtkWidget **entry_out);
void notify_send(Ui *ui, const char *summary, const char *peer, int is_call);
void on_notify_action(GDBusConnection *bus, const char *sender, const char *path, const char *iface,
                             const char *signal_name, GVariant *params, gpointer user);
void send_simple(Ui *ui, int kind);
void send_n1(Ui *ui, int kind, int n1);
void on_retry(GtkButton *button, gpointer user);
void on_sync(GSimpleAction *action, GVariant *param, gpointer user);
void mark_seen(Ui *ui, const char *peer, int call_focused);
int mms_proxy_ok(const char *proxy);
void open_chat(Ui *ui, const char *number);
void on_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user);
void append_photo_row(Ui *ui, GtkWidget *view, const store_message *msg, GdkTexture *tex, const char *when,
                             const char *status);
void fill_log(Ui *ui, GtkWidget *view, const UiChat *chat);
void present_call(Ui *ui);
void sync_call(Ui *ui, const session_info *info);
void show_pin(Ui *ui, int attempts);
void show_puk(Ui *ui, int attempts);
unsigned calls_signature(const store_call *rows, int n);
unsigned book_signature(const store_contact *rows, int n);
unsigned search_signature(const store_message *rows, int n, int on);
void rebuild_contacts(Ui *ui, const store_contact *rows, int n);
void on_search_changed(GtkEditable *editable, gpointer user);
void on_search_activate(GtkSearchEntry *entry, gpointer user);
void on_message_button(GtkButton *button, gpointer user);
void on_call_button(GtkButton *button, gpointer user);
void query_forwards(Ui *ui);
void on_caller_id(GtkButton *button, gpointer user);
void on_call_waiting_svc(GtkButton *button, gpointer user);
void on_mailbox(GtkButton *button, gpointer user);
void add_forward_row(Ui *ui, GtkWidget *box, int reason, const char *title);
void add_barring_row(Ui *ui, GtkWidget *box, const char *title, int facility);
void add_choice_button(GtkWidget *row, Ui *ui, const char *label, const char *key, int value, GCallback cb);
void on_dial_clicked(GtkButton *button, gpointer user);
void on_pin_button(GtkButton *button, gpointer user);
void window_set_named_visible(Ui *ui, const char *name, int on);
void window_refresh_chrome(Ui *ui);
void show_calls(GSimpleAction *action, GVariant *param, gpointer user);
void show_phonebook(GSimpleAction *action, GVariant *param, gpointer user);
void show_data(GSimpleAction *action, GVariant *param, gpointer user);
void show_gps(GSimpleAction *action, GVariant *param, gpointer user);
void show_ussd(GSimpleAction *action, GVariant *param, gpointer user);
int spin_value(GtkWidget *spin);
void show_sockets(GSimpleAction *action, GVariant *param, gpointer user);
void show_http(GSimpleAction *action, GVariant *param, gpointer user);
void show_ftp(GSimpleAction *action, GVariant *param, gpointer user);
void show_mail(GSimpleAction *action, GVariant *param, gpointer user);
int entry_fits(const char *text, size_t cap);
void copy_entry(char *dst, size_t n, GtkWidget *entry);
GtkWidget *secret_entry(void);
GtkWidget *section_frame(const char *title, GtkWidget **body);
GtkWidget *tls_row(Ui *ui, const char *name, GtkWidget *entry, const char *tls_name);
int network_index(int mode);
void show_settings(GSimpleAction *action, GVariant *param, gpointer user);
void tray_set_present(void (*present)(void *user), void *user);
int tray_attach(GDBusConnection *bus);
void tray_activate(void);
int tray_hides_on_close(void);
void tray_detach(void);

#endif
