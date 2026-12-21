#define _GNU_SOURCE

#include <cmocka.h>
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "session_fake.h"
#include "session_internal.h"
#include "sim7600/config.h"
#include "sim7600/session.h"
#include "sim7600/str.h"

int messenger_has_password(messenger_client *c);
int messenger_password_check(messenger_client *c, const char *password);

const uint8_t mms_retrieve_body[71];

static int g_rings;
static char g_dir[256];
static char g_addr[512];
static GTestDBus *g_bus;
static GMainLoop *g_logind_loop;
static int g_rows = 1;
static unsigned g_row_uid = 1000;
static int g_active = 1;
static char g_seat[32] = "seat0";
static char g_type[32] = "x11";
static fake_io g_fake;
static session *g_modem;
static messenger_service *g_svc;
static GMainContext *g_ctx;
static GMainLoop *g_loop;
static void *g_svc_bus;
static int g_ready;

void __wrap_alerts_play(int kind) {
    if (kind == 1) {
        g_rings++;
    }
}

static void set_key(const char *key, const char *value) {
    if (value == NULL) {
        unsetenv(key);
    } else {
        setenv(key, value, 1);
    }
}

static session *fake_session(unsigned n) {
    return (session *)(uintptr_t)n;
}

static void touch_file(const char *path, const void *data, size_t n) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert_true(fd >= 0);
    if (n > 0) {
        assert_int_equal(write(fd, data, n), (ssize_t)n);
    }
    close(fd);
}

static int mode_of(const char *path) {
    struct stat st;
    assert_int_equal(stat(path, &st), 0);
    return (int)(st.st_mode & 0777);
}

static void gate_cases(void) {
    char path[SIM_PATH_MAX];
    char pem[128];
    char long_dir[SIM_PATH_MAX];
    char ip[80];
    unsigned char body[48];
    memset(long_dir, 'b', 500);
    long_dir[500] = '\0';
    memset(ip, '1', 65);
    ip[65] = '\0';
    assert_int_equal(remote_gate_has(NULL), 0);
    assert_int_equal(remote_gate_has(""), 0);
    assert_int_equal(remote_gate_has(long_dir), 0);
    assert_int_equal(remote_gate_has(g_dir), 0);
    assert_int_equal(remote_gate_save(NULL, "pw"), 0);
    assert_int_equal(remote_gate_save("", "pw"), 0);
    assert_int_equal(remote_gate_save(g_dir, NULL), 0);
    assert_int_equal(remote_gate_save(g_dir, ""), 0);
    assert_int_equal(remote_gate_save(long_dir, "pw"), -1);
    assert_int_equal(remote_gate_save("/no/such-parent", "pw"), -1);
    set_key("SIM7600_URANDOM", "/no/such-urandom");
    assert_int_equal(remote_gate_save(g_dir, "pw"), -1);
    set_key("SIM7600_URANDOM", "/dev/null");
    assert_int_equal(remote_gate_save(g_dir, "pw"), -1);
    set_key("SIM7600_URANDOM", "");
    set_key("SIM7600_WRITE_FAIL", "a");
    assert_int_equal(remote_gate_save(g_dir, "pw"), -1);
    set_key("SIM7600_WRITE_FAIL", "k");
    assert_int_equal(remote_gate_save(g_dir, "secret"), 1);
    set_key("SIM7600_WRITE_FAIL", NULL);
    assert_int_equal(remote_gate_has(g_dir), 1);
    snprintf(path, sizeof path, "%s/remote-password", g_dir);
    assert_int_equal(mode_of(path), 0600);
    assert_int_equal(remote_gate_check(NULL, NULL), 0);
    assert_int_equal(remote_gate_check(g_dir, NULL), 0);
    assert_int_equal(remote_gate_check(long_dir, "secret"), 0);
    assert_int_equal(remote_gate_check(g_dir, "nope"), 0);
    assert_int_equal(remote_gate_check(g_dir, "secret"), 1);
    unlink(path);
    assert_int_equal(remote_gate_check(g_dir, "secret"), 0);
    mkdir(path, 0700);
    assert_int_equal(remote_gate_has(g_dir), 0);
    rmdir(path);
    touch_file(path, "x", 1);
    assert_int_equal(remote_gate_has(g_dir), 0);
    assert_int_equal(remote_gate_check(g_dir, "secret"), 0);
    memset(body, 7, sizeof body);
    touch_file(path, body, sizeof body);
    assert_int_equal(remote_gate_has(g_dir), 1);
    assert_int_equal(remote_gate_check(g_dir, "secret"), 0);
    unlink(path);
    assert_int_equal(remote_gate_pin_load(g_dir, "1.2.3.4", NULL, 8), 0);
    assert_int_equal(remote_gate_pin_load(g_dir, "1.2.3.4", pem, 1), 0);
    assert_int_equal(remote_gate_pin_load(g_dir, NULL, pem, sizeof pem), 0);
    assert_int_equal(remote_gate_pin_load(g_dir, "", pem, sizeof pem), 0);
    assert_int_equal(remote_gate_pin_load(g_dir, "1/2", pem, sizeof pem), 0);
    assert_int_equal(remote_gate_pin_load(g_dir, "G", pem, sizeof pem), 0);
    assert_int_equal(remote_gate_pin_load(g_dir, "g", pem, sizeof pem), 0);
    assert_int_equal(remote_gate_pin_load(g_dir, ip, pem, sizeof pem), 0);
    assert_int_equal(remote_gate_pin_load(long_dir, "1.2.3.4", pem, sizeof pem), 0);
    {
        char mid[496];
        memset(mid, 'm', 495);
        mid[495] = '\0';
        assert_int_equal(remote_gate_pin_load(mid, "1.2.3.4", pem, sizeof pem), 0);
    }
    memset(ip, 'a', 64);
    ip[64] = '\0';
    assert_int_equal(remote_gate_pin_load(g_dir, ip, pem, sizeof pem), 0);
    assert_int_equal(remote_gate_pin_load(g_dir, "A.a:1", pem, sizeof pem), 0);
    assert_int_equal(remote_gate_pin_save(g_dir, "1.2.3.4", NULL), -1);
    assert_int_equal(remote_gate_pin_save(g_dir, "1.2.3.4", ""), -1);
    assert_int_equal(remote_gate_pin_save(g_dir, "bad ip", "pem"), -1);
    assert_int_equal(remote_gate_pin_save("/no/such-parent", "1.2.3.4", "pem"), -1);
    assert_int_equal(remote_gate_pin_save(long_dir, "1.2.3.4", "pem"), -1);
    snprintf(path, sizeof path, "%s/remote-pins", g_dir);
    symlink("/", path);
    assert_int_equal(remote_gate_pin_save(g_dir, "1.2.3.4", "pem"), -1);
    unlink(path);
    assert_int_equal(remote_gate_pin_save(g_dir, "1.2.3.4", "pem-a"), 0);
    assert_int_equal(remote_gate_pin_save(g_dir, "9.9.9.9", "pem-b"), 0);
    assert_int_equal(mode_of(path), 0700);
    snprintf(path, sizeof path, "%s/remote-pins/1.2.3.4", g_dir);
    assert_int_equal(mode_of(path), 0600);
    assert_int_equal(remote_gate_pin_load(g_dir, "1.2.3.4", pem, sizeof pem), 1);
    assert_string_equal(pem, "pem-a");
    assert_int_equal(remote_gate_pin_load(g_dir, "9.9.9.9", pem, sizeof pem), 1);
    unlink(path);
    assert_int_equal(mkdir(path, 0700), 0);
    assert_int_equal(remote_gate_pin_load(g_dir, "1.2.3.4", pem, sizeof pem), 0);
    rmdir(path);
    touch_file(path, "", 0);
    assert_int_equal(remote_gate_pin_load(g_dir, "1.2.3.4", pem, sizeof pem), 0);
    set_key("SIM7600_WRITE_FAIL", "a");
    assert_int_equal(remote_gate_pin_save(g_dir, "1.2.3.4", "pem-c"), -1);
    set_key("SIM7600_WRITE_FAIL", NULL);
    unlink(path);
}

static int g_down_n;

static void dummy_down(session *s, const void *frame, size_t n) {
    (void)s;
    (void)frame;
    assert_int_equal(n, 320);
    g_down_n++;
}

static void owner_cases(void) {
    session *a = fake_session(1);
    session *b = fake_session(2);
    session *c = fake_session(3);
    session *d = fake_session(4);
    session *e = fake_session(5);
    unsigned char frame[320];
    unsigned char out[320];
    void *conn = (void *)(uintptr_t)9;
    void *other = (void *)(uintptr_t)8;
    memset(frame, 3, sizeof frame);
    assert_int_equal(call_owner_allows(NULL, conn, 0, 0, REQ_ANSWER, 1, 0), 0);
    call_owner_claim(NULL, conn, 1);
    call_owner_clear(NULL);
    assert_int_equal(call_owner_is_remote(NULL), 0);
    assert_null(call_owner_conn(NULL));
    call_owner_claim(a, NULL, 0);
    assert_int_equal(call_owner_is_remote(a), 0);
    assert_null(call_owner_conn(a));
    call_owner_claim(a, conn, 0);
    assert_int_equal(call_owner_is_remote(a), 0);
    assert_ptr_equal(call_owner_conn(a), conn);
    assert_int_equal(call_owner_begin_vmute(a), 0);
    assert_int_equal(call_owner_end_vmute(a), 0);
    call_owner_claim(a, conn, 1);
    assert_int_equal(call_owner_is_remote(a), 1);
    assert_ptr_equal(call_owner_conn(a), conn);
    call_owner_claim(a, NULL, 1);
    assert_null(call_owner_conn(a));
    assert_int_equal(call_owner_allows(a, NULL, 1, 1, REQ_DTMF, 2, 1), 0);
    call_owner_clear(a);
    assert_int_equal(call_owner_allows(a, conn, 0, 0, REQ_ANSWER, 1, 0), 1);
    assert_int_equal(call_owner_allows(a, conn, 0, 1, REQ_ANSWER, 2, 0), 1);
    assert_int_equal(call_owner_allows(a, conn, 0, 1, REQ_ANSWER, 1, 0), 0);
    assert_int_equal(call_owner_allows(a, conn, 1, 1, REQ_ANSWER, 1, 1), 0);
    assert_int_equal(call_owner_allows(a, conn, 1, 1, REQ_ANSWER, 0, 0), 0);
    call_owner_claim(a, conn, 1);
    assert_int_equal(call_owner_allows(a, conn, 1, 1, REQ_ANSWER, 1, 0), 0);
    call_owner_clear(a);
    assert_int_equal(call_owner_allows(a, conn, 1, 1, REQ_ANSWER, 1, 0), 1);
    assert_int_equal(call_owner_allows(a, conn, 1, 0, REQ_VOICEMAIL, 1, 0), 1);
    assert_int_equal(call_owner_allows(a, conn, 0, 1, REQ_DECLINE, 1, 0), 0);
    assert_int_equal(call_owner_allows(a, conn, 0, 0, REQ_HANGUP, 2, 1), 1);
    assert_int_equal(call_owner_allows(a, conn, 1, 0, REQ_HANGUP, 2, 1), 0);
    call_owner_claim(a, conn, 1);
    assert_int_equal(call_owner_allows(a, conn, 1, 1, REQ_DTMF, 2, 1), 1);
    assert_int_equal(call_owner_allows(a, other, 1, 1, REQ_DTMF, 2, 1), 0);
    assert_int_equal(call_owner_allows(a, NULL, 0, 0, REQ_HANGUP, 2, 1), 0);
    call_owner_clear(a);
    assert_int_equal(call_owner_allows(a, conn, 0, 1, REQ_DTMF, 2, 0), 1);
    assert_int_equal(call_owner_allows(a, conn, 0, 1, REQ_SEND_SMS, 1, 0), 1);
    assert_int_equal(call_owner_begin_vmute(NULL), 0);
    assert_int_equal(call_owner_begin_vmute(a), 0);
    call_owner_claim(a, NULL, 0);
    assert_int_equal(call_owner_begin_vmute(a), 0);
    call_owner_claim(a, conn, 1);
    assert_int_equal(call_owner_begin_vmute(a), 1);
    assert_int_equal(call_owner_begin_vmute(a), 0);
    assert_int_equal(call_owner_end_vmute(NULL), 0);
    assert_int_equal(call_owner_end_vmute(b), 0);
    call_owner_claim(b, NULL, 0);
    assert_int_equal(call_owner_end_vmute(b), 0);
    call_owner_clear(b);
    call_owner_claim(b, conn, 1);
    assert_int_equal(call_owner_end_vmute(b), 0);
    assert_int_equal(call_owner_begin_vmute(b), 1);
    assert_int_equal(call_owner_end_vmute(b), 1);
    assert_int_equal(call_owner_end_vmute(b), 0);
    assert_int_equal(call_owner_push_up(NULL, frame, 320), 0);
    assert_int_equal(call_owner_push_up(a, NULL, 320), 0);
    call_owner_claim(a, NULL, 0);
    assert_int_equal(call_owner_push_up(a, frame, 320), 1);
    call_owner_claim(a, conn, 0);
    assert_int_equal(call_owner_push_up(a, frame, 320), 1);
    assert_int_equal(call_owner_take_up(a, out, 320), 1);
    assert_int_equal(out[0], 3);
    call_owner_claim(a, conn, 1);
    assert_int_equal(call_owner_push_up(a, NULL, 320), 0);
    assert_int_equal(call_owner_push_up(a, frame, 4), 0);
    assert_int_equal(call_owner_push_up(a, frame, 320), 1);
    assert_int_equal(call_owner_take_up(NULL, out, 320), 0);
    assert_int_equal(call_owner_take_up(c, out, 320), 0);
    assert_int_equal(call_owner_take_up(a, NULL, 320), 0);
    assert_int_equal(call_owner_take_up(a, out, 10), 0);
    assert_int_equal(call_owner_take_up(a, out, 320), 1);
    assert_int_equal(out[0], 3);
    assert_int_equal(call_owner_take_up(a, out, 320), 0);
    call_owner_set_down(NULL);
    call_owner_down(a, frame, 320);
    call_owner_set_down(dummy_down);
    call_owner_down(NULL, frame, 320);
    call_owner_down(a, NULL, 320);
    call_owner_down(a, frame, 8);
    call_owner_down(a, frame, 320);
    assert_int_equal(g_down_n, 1);
    call_owner_set_down(NULL);
    call_owner_claim(a, conn, 1);
    call_owner_claim(b, conn, 1);
    call_owner_claim(c, conn, 1);
    call_owner_claim(d, conn, 1);
    call_owner_claim(e, conn, 1);
    assert_int_equal(call_owner_is_remote(e), 0);
    call_owner_clear(a);
    call_owner_clear(b);
    call_owner_clear(c);
    call_owner_clear(d);
    call_owner_clear(fake_session(9));
}

static void on_logind(GDBusConnection *connection, const gchar *sender, const gchar *object_path, const gchar *interface_name,
                      const gchar *method_name, GVariant *parameters, GDBusMethodInvocation *invocation, gpointer user_data) {
    (void)connection;
    (void)sender;
    (void)object_path;
    (void)interface_name;
    (void)user_data;
    if (strcmp(method_name, "ListSessions") == 0) {
        GVariantBuilder b;
        g_variant_builder_init(&b, G_VARIANT_TYPE("a(susso)"));
        if (g_rows >= 1) {
            g_variant_builder_add(&b, "(susso)", "1", (guint32)g_row_uid, "me", g_seat, "/org/freedesktop/login1/session/c1");
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(a(susso))", &b));
        return;
    }
    if (strcmp(method_name, "Get") == 0) {
        const char *iface = NULL;
        const char *name = NULL;
        g_variant_get(parameters, "(&s&s)", &iface, &name);
        if (strcmp(name, "Active") == 0) {
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(v)", g_variant_new_boolean(g_active ? TRUE : FALSE)));
            return;
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(v)", g_variant_new_string(g_type)));
        return;
    }
    g_dbus_method_invocation_return_error_literal(invocation, G_IO_ERROR, G_IO_ERROR_FAILED, "no");
}

static gpointer logind_thread(gpointer user) {
    GMainContext *ctx = g_main_context_new();
    GDBusConnection *bus;
    GDBusNodeInfo *info;
    GError *err = NULL;
    static const char *xml =
        "<node><interface name='org.freedesktop.login1.Manager'><method name='ListSessions'>"
        "<arg type='a(susso)' direction='out'/></method></interface>"
        "<interface name='org.freedesktop.DBus.Properties'><method name='Get'>"
        "<arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='v' direction='out'/>"
        "</method></interface></node>";
    static const GDBusInterfaceVTable vt = {on_logind, NULL, NULL, {NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL}};
    (void)user;
    g_main_context_push_thread_default(ctx);
    bus = g_dbus_connection_new_for_address_sync(
        g_addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL,
        &err);
    g_clear_error(&err);
    info = g_dbus_node_info_new_for_xml(xml, NULL);
    g_bus_own_name_on_connection(bus, "org.freedesktop.login1", G_BUS_NAME_OWNER_FLAGS_NONE, NULL, NULL, NULL, NULL);
    g_dbus_connection_register_object(bus, "/org/freedesktop/login1", info->interfaces[0], &vt, NULL, NULL, NULL);
    g_dbus_connection_register_object(bus, "/org/freedesktop/login1/session/c1", info->interfaces[1], &vt, NULL, NULL, NULL);
    g_logind_loop = g_main_loop_new(ctx, FALSE);
    g_main_loop_run(g_logind_loop);
    g_dbus_node_info_unref(info);
    g_object_unref(bus);
    g_main_context_pop_thread_default(ctx);
    g_main_context_unref(ctx);
    return NULL;
}

static gboolean pump_cb(gpointer user) {
    messenger_service_pump(user);
    return G_SOURCE_CONTINUE;
}

static gpointer srv_thread(gpointer user) {
    GSource *src;
    (void)user;
    g_ctx = g_main_context_new();
    g_main_context_push_thread_default(g_ctx);
    g_loop = g_main_loop_new(g_ctx, FALSE);
    g_svc_bus = messenger_bus_open();
    g_svc = messenger_service_new(g_modem);
    messenger_service_set_config(NULL, g_dir);
    messenger_service_set_config(g_svc, NULL);
    messenger_service_set_config(g_svc, g_dir);
    assert_int_equal(messenger_service_bind(g_svc, g_svc_bus), 0);
    src = g_timeout_source_new(20);
    g_source_set_callback(src, pump_cb, g_svc, NULL);
    g_source_attach(src, g_ctx);
    g_ready = 1;
    g_main_loop_run(g_loop);
    remote_listen_close();
    g_source_destroy(src);
    g_source_unref(src);
    messenger_service_free(g_svc);
    g_object_unref(g_svc_bus);
    g_main_loop_unref(g_loop);
    g_main_context_pop_thread_default(g_ctx);
    g_main_context_unref(g_ctx);
    return NULL;
}

struct task {
    void (*fn)(void *);
    void *user;
    int done;
};

static gboolean run_task(gpointer user) {
    struct task *task = user;
    task->fn(task->user);
    task->done = 1;
    return G_SOURCE_REMOVE;
}

static void on_srv(void (*fn)(void *), void *user) {
    struct task task;
    task.fn = fn;
    task.user = user;
    task.done = 0;
    g_main_context_invoke(g_ctx, run_task, &task);
    while (!task.done) {
        g_usleep(1000);
    }
}

static void boot_now(void *user) {
    (void)user;
    remote_listen_boot(NULL, g_dir);
    remote_listen_boot(g_svc, NULL);
    remote_listen_boot(g_svc, g_dir);
}

static void close_listen(void *user) {
    (void)user;
    remote_listen_close();
}

static int occupy_port(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in in;
    int yes = 1;
    memset(&in, 0, sizeof in);
    in.sin_family = AF_INET;
    in.sin_port = htons(MESSENGER_REMOTE_PORT);
    in.sin_addr.s_addr = htonl(INADDR_ANY);
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    if (bind(fd, (struct sockaddr *)&in, sizeof in) != 0) {
        close(fd);
        return -1;
    }
    listen(fd, 1);
    return fd;
}

static int tcp_open(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in in;
    memset(&in, 0, sizeof in);
    in.sin_family = AF_INET;
    in.sin_port = htons(MESSENGER_REMOTE_PORT);
    in.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&in, sizeof in) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static gboolean accept_any(GTlsConnection *conn, GTlsCertificate *peer, GTlsCertificateFlags errors, gpointer user) {
    (void)conn;
    (void)peer;
    (void)errors;
    (void)user;
    return TRUE;
}

static GDBusConnection *raw_remote(void) {
    GSocketClient *sock = g_socket_client_new();
    g_socket_client_set_enable_proxy(sock, FALSE);
    GError *err = NULL;
    GSocketConnection *conn;
    GIOStream *tls;
    GDBusConnection *bus;
    conn = g_socket_client_connect_to_host(sock, "127.0.0.1", MESSENGER_REMOTE_PORT, NULL, &err);
    g_object_unref(sock);
    g_assert_no_error(err);
    tls = g_tls_client_connection_new(G_IO_STREAM(conn), NULL, &err);
    g_object_unref(conn);
    g_signal_connect(tls, "accept-certificate", G_CALLBACK(accept_any), NULL);
    g_assert_true(g_tls_connection_handshake(G_TLS_CONNECTION(tls), NULL, &err));
    bus = g_dbus_connection_new_sync(tls, NULL,
                                     G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_ALLOW_ANONYMOUS,
                                     NULL, NULL, &err);
    g_object_unref(tls);
    g_assert_no_error(err);
    return bus;
}

static void raw_call_fails(GDBusConnection *bus, const char *method, GVariant *args, const GVariantType *reply) {
    GError *err = NULL;
    GVariant *ret = g_dbus_connection_call_sync(bus, NULL, MESSENGER_BUS_PATH, MESSENGER_BUS_IFACE, method, args, reply,
                                                G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &err);
    assert_null(ret);
    assert_non_null(err);
    g_error_free(err);
}

static void reg_again(void *user) {
    void *bus;
    (void)user;
    assert_null(messenger_service_remote_bus(NULL, 0));
    assert_null(messenger_service_remote_bus(g_svc, -1));
    assert_null(messenger_service_remote_bus(g_svc, 8));
    bus = messenger_service_remote_bus(g_svc, 0);
    assert_non_null(bus);
    assert_int_equal(messenger_service_add_remote(g_svc, bus), -1);
}

static void client_edges(void) {
    unsigned char frame[320];
    unsigned char out[320];
    session_event ev;
    messenger_client *down;
    memset(frame, 9, sizeof frame);
    memset(&ev, 0, sizeof ev);
    assert_int_equal(messenger_password_save(NULL, "x"), 0);
    assert_int_equal(messenger_has_password(NULL), 0);
    assert_int_equal(messenger_password_check(NULL, NULL), 0);
    assert_int_equal(messenger_password_check(NULL, "x"), 0);
    {
        sim_request req;
        memset(&req, 0, sizeof req);
        req.kind = REQ_HANGUP;
        assert_int_equal(messenger_request(NULL, &req, NULL, 0), SIM_ERR);
    }
    assert_int_equal(messenger_client_is_remote(NULL), 0);
    assert_int_equal(messenger_client_owns_call(NULL), 0);
    messenger_client_note_request(NULL, REQ_DIAL, SIM_OK);
    messenger_client_note_event(NULL, &ev);
    messenger_client_note_event((messenger_client *)1, NULL);
    messenger_client_pcm_push(NULL, frame, 320);
    assert_int_equal(messenger_pcm_take(NULL, out, 320), 0);
    assert_int_equal(messenger_pcm_send(NULL, frame, 320), 0);
    down = messenger_client_remote(NULL, "pw", g_dir);
    assert_int_equal(messenger_client_up(down), 0);
    messenger_client_free(down);
    down = messenger_client_remote("", "pw", g_dir);
    messenger_client_free(down);
    down = messenger_client_remote("127.0.0.1", NULL, g_dir);
    messenger_client_free(down);
    down = messenger_client_remote("127.0.0.1", "pw", NULL);
    assert_int_equal(messenger_client_is_remote(down), 0);
    messenger_client_free(down);
    down = messenger_client_remote("127.0.0.1", "pw", g_dir);
    assert_int_equal(messenger_client_up(down), 0);
    assert_int_equal(messenger_client_is_remote(down), 1);
    assert_int_equal(messenger_password_save(down, NULL), 0);
    assert_int_equal(messenger_password_save(down, "x"), 0);
    assert_int_equal(messenger_has_password(down), 0);
    assert_int_equal(messenger_password_check(down, NULL), 0);
    assert_int_equal(messenger_password_check(down, "x"), 0);
    messenger_client_note_request(down, REQ_DIAL, SIM_ERR);
    messenger_client_note_request(down, REQ_SEND_SMS, SIM_OK);
    assert_int_equal(messenger_client_owns_call(down), 0);
    messenger_client_note_request(down, REQ_DIAL, SIM_OK);
    messenger_client_note_request(down, REQ_ANSWER, SIM_OK);
    assert_int_equal(messenger_client_owns_call(down), 1);
    assert_int_equal(messenger_pcm_send(down, NULL, 320), 0);
    assert_int_equal(messenger_pcm_send(down, frame, 0), 0);
    assert_int_equal(messenger_pcm_send(down, frame, 65537), 0);
    ev.kind = EV_NOTIFY;
    messenger_client_note_event(down, &ev);
    assert_int_equal(messenger_client_owns_call(down), 1);
    ev.kind = EV_CALL;
    ev.n1 = 1;
    messenger_client_note_event(down, &ev);
    ev.n1 = 0;
    messenger_client_note_event(down, &ev);
    assert_int_equal(messenger_client_owns_call(down), 0);
    messenger_client_pcm_push(down, NULL, 320);
    messenger_client_pcm_push(down, frame, 4);
    assert_int_equal(messenger_pcm_take(down, NULL, 320), 0);
    assert_int_equal(messenger_pcm_take(down, out, 8), 0);
    assert_int_equal(messenger_pcm_take(down, out, 320), 0);
    frame[0] = 1;
    messenger_client_pcm_push(down, frame, 320);
    frame[0] = 2;
    messenger_client_pcm_push(down, frame, 320);
    frame[0] = 3;
    messenger_client_pcm_push(down, frame, 320);
    frame[0] = 4;
    messenger_client_pcm_push(down, frame, 320);
    frame[0] = 5;
    messenger_client_pcm_push(down, frame, 320);
    assert_int_equal(messenger_pcm_take(down, out, 320), 1);
    assert_int_equal(out[0], 2);
    assert_int_equal(messenger_pcm_take(down, out, 320), 1);
    assert_int_equal(out[0], 3);
    assert_int_equal(messenger_pcm_take(down, out, 320), 1);
    assert_int_equal(out[0], 4);
    assert_int_equal(messenger_pcm_take(down, out, 320), 1);
    assert_int_equal(out[0], 5);
    assert_int_equal(messenger_pcm_send(down, NULL, 320), 0);
    assert_int_equal(messenger_pcm_send(down, frame, 3), 0);
    messenger_client_note_request(down, REQ_DIAL, SIM_OK);
    assert_int_equal(messenger_pcm_send(down, frame, 320), 0);
    messenger_client_free(down);
    {
        messenger_client *local = messenger_client_new();
        if (local != NULL && !messenger_client_is_remote(local)) {
            messenger_client_note_request(local, REQ_DIAL, SIM_ERR);
            assert_int_equal(messenger_client_owns_call(local), 0);
            messenger_client_note_request(local, REQ_SEND_SMS, SIM_OK);
            assert_int_equal(messenger_client_owns_call(local), 0);
            messenger_client_note_request(local, REQ_DIAL, SIM_OK);
            messenger_client_note_request(local, REQ_ANSWER, SIM_OK);
            assert_int_equal(messenger_client_owns_call(local), 1);
            assert_int_equal(messenger_pcm_send(local, frame, 320), 0);
        }
        messenger_client_free(local);
    }
}

static int count_text(const char *hay, const char *needle) {
    int n = 0;
    const char *p = hay;
    size_t len;
    if (hay == NULL || needle == NULL) {
        return 0;
    }
    len = strlen(needle);
    while ((p = strstr(p, needle)) != NULL) {
        n++;
        p += len;
    }
    return n;
}

static void add_tail(void *user) {
    int64_t id = 0;
    (void)user;
    assert_int_equal(store_add_message(session_db(g_modem), "+15551212", "in", "hello-tail", "2026-01-01T00:00:00Z", "received", 1,
                                       "", &id),
                     SIM_OK);
}

static void ring_now(void *user) {
    (void)user;
    g_modem->info.call_state = 0;
    g_modem->info.call_answered = 0;
    on_ring(g_modem);
    messenger_service_pump(g_svc);
}

static void ring_extra(void *user) {
    messenger_service *extra = user;
    g_modem->info.call_state = 0;
    g_modem->info.call_answered = 0;
    on_ring(g_modem);
    messenger_service_pump(extra);
}

static void down_null(void *user) {
    unsigned char frame[320];
    (void)user;
    memset(frame, 3, sizeof frame);
    call_owner_claim(g_modem, NULL, 1);
    g_modem->pcm_fd = 7;
    session_on_pcm(g_modem, frame, 320);
    call_owner_clear(g_modem);
    g_modem->pcm_fd = -1;
}

static int fail_pcm_open(void *ctx, const char *playback, const char *capture, int rate_hz) {
    (void)ctx;
    (void)playback;
    (void)capture;
    (void)rate_hz;
    return -1;
}

static void arm_pcm_open(void) {
    g_modem->info.call_state = 2;
    g_modem->pcm_reg_ok = 1;
    g_modem->usb_hold = 0;
    g_modem->pcm_fd = -1;
    g_modem->pcm_on = 0;
    g_modem->pcm_running = 0;
    if (g_modem->pcm_path[0] == '\0') {
        sim_copy(g_modem->pcm_path, sizeof g_modem->pcm_path, g_modem->cfg.pcm_port);
    }
}

static void release_pcm(void) {
    if (g_modem->pcm_running) {
        stop_pcm_thread(g_modem);
    }
    if (g_modem->pcm_fd >= 0 && g_modem->io.serial_close != NULL) {
        g_modem->io.serial_close(g_modem->io.ctx, g_modem->pcm_fd);
    }
    g_modem->pcm_fd = -1;
    g_modem->pcm_on = 0;
    g_modem->info.call_state = 0;
    call_owner_clear(g_modem);
}

static void open_pcm_edges(void *user) {
    int (*saved)(void *, const char *, const char *, int) = g_modem->io.pcm_open;
    (void)user;
    g_fake.pcm_rate = 0;
    arm_pcm_open();
    call_owner_claim(g_modem, (void *)(uintptr_t)3, 0);
    sync_pcm_thread(g_modem);
    assert_int_equal(g_fake.pcm_rate, 0);
    assert_int_equal(g_modem->pcm_on, 0);
    release_pcm();
    arm_pcm_open();
    g_modem->io.pcm_open = NULL;
    sync_pcm_thread(g_modem);
    release_pcm();
    arm_pcm_open();
    g_modem->io.pcm_open = fail_pcm_open;
    sync_pcm_thread(g_modem);
    g_modem->io.pcm_open = saved;
    release_pcm();
    arm_pcm_open();
    g_fake.pcm_rate = 0;
    sync_pcm_thread(g_modem);
    assert_int_equal(g_modem->pcm_on, 1);
    assert_int_equal(g_fake.pcm_rate, 8000);
    release_pcm();
    {
        unsigned char frame[320];
        memset(frame, 4, sizeof frame);
        g_modem->pcm_fd = 7;
        call_owner_clear(g_modem);
        session_on_pcm(g_modem, frame, 320);
        session_pcm_uplink(g_modem, NULL);
        g_modem->pcm_fd = -1;
    }
}

static void pump_events(void *user) {
    int i;
    (void)user;
    for (i = 0; i < 30; i++) {
        messenger_service_pump(g_svc);
    }
}

static void drive_voice(void *user) {
    int i;
    session_event ev;
    (void)user;
    queue_text(&g_fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 80; i++) {
        session_poll(g_modem, &ev);
        if (strstr(g_fake.sent, "AT+VMUTE=1") != NULL && strstr(g_fake.sent, "AT+CPCMREG=1") != NULL) {
            break;
        }
    }
}

static void clear_modem_sent(void *user) {
    (void)user;
    clear_sent(&g_fake);
}

static unsigned char g_pcm_frame[320];

static void play_remote_pcm(void *user) {
    (void)user;
    g_fake.pcm_fd = 7;
    g_fake.pcm_fd_set = 1;
    g_modem->pcm_fd = 7;
    session_on_pcm(g_modem, g_pcm_frame, 320);
    session_pcm_uplink(g_modem, NULL);
}

static sim_request req_kind(int kind, const char *text) {
    sim_request req;
    memset(&req, 0, sizeof req);
    req.kind = kind;
    if (text != NULL) {
        sim_copy(req.text, sizeof req.text, text);
    }
    return req;
}

static void local_owner_pcm(void *user) {
    unsigned char down[320];
    int i;
    int state;
    int reg;
    int hold;
    int script_n;
    int saw;
    (void)user;
    script_n = g_modem->script_n;
    script_pcm_reg(g_modem, 1, 1000);
    script_pcm_reg(g_modem, 0, 1000);
    saw = 0;
    for (i = script_n; i < g_modem->script_n; i++) {
        assert_null(strstr(g_modem->script[i].cmd, "AT+VMUTE"));
        if (strstr(g_modem->script[i].cmd, "AT+CPCMREG") != NULL) {
            saw++;
        }
    }
    assert_true(saw >= 1);
    g_modem->script_n = script_n;
    state = g_modem->info.call_state;
    reg = g_modem->pcm_reg_ok;
    hold = g_modem->usb_hold;
    g_fake.pcm_rate = 0;
    g_fake.pcm_from_dev = 0;
    g_fake.pcm_to_dev = 0;
    g_fake.pcm_last_n = 0;
    g_fake.pcm_last[0] = 0;
    arm_pcm_open();
    sync_pcm_thread(g_modem);
    assert_int_equal(g_fake.pcm_rate, 0);
    assert_int_equal(g_modem->pcm_on, 0);
    assert_true(g_modem->pcm_fd >= 0);
    memset(down, 4, sizeof down);
    session_on_pcm(g_modem, down, 320);
    assert_int_equal(g_fake.pcm_to_dev, 0);
    session_pcm_uplink(g_modem, NULL);
    assert_int_equal(g_fake.pcm_from_dev, 0);
    assert_int_equal(g_fake.pcm_last_n, 320);
    assert_int_equal(g_fake.pcm_last[0], 7);
    release_pcm();
    g_modem->pcm_reg_ok = reg;
    g_modem->usb_hold = hold;
    g_modem->info.call_state = state;
}

static void reset_call_script(void *user) {
    (void)user;
    g_modem->req_head = 0;
    g_modem->req_tail = 0;
    g_modem->req_count = 0;
    commands_reset(g_modem);
    g_modem->info.call_state = 0;
    g_modem->info.call_answered = 0;
    call_owner_clear(g_modem);
}

static void test_remote(void **state) {
    platform io;
    app_config cfg;
    store *db;
    GThread *logind;
    GThread *srv;
    messenger_client *local;
    messenger_client *one;
    messenger_client *two;
    messenger_service *extra;
    store_message rows[8];
    session_event ev;
    char err[160];
    char path[SIM_PATH_MAX];
    unsigned char hash_a[48];
    unsigned char hash_b[48];
    int fd;
    int held = -1;
    int i;
    int saw;
    unsigned char frame[320];
    unsigned char *blob = NULL;
    size_t blob_n = 0;
    int64_t audio_id = 0;
    (void)state;
    sim_copy(g_dir, sizeof g_dir, "/tmp/sim7600-remote-XXXXXX");
    assert_non_null(mkdtemp(g_dir));
    gate_cases();
    owner_cases();
    set_key("SIM7600_URANDOM", NULL);
    set_key("SIM7600_WRITE_FAIL", NULL);
    set_key("SIM7600_ASSUME_UID", "1000");
    {
        int argc = 1;
        char arg0[] = "test_dbus_remote";
        char *argv0[] = {arg0, NULL};
        char **argv = argv0;
        g_test_init(&argc, &argv, NULL);
    }
    g_bus = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(g_bus);
    sim_copy(g_addr, sizeof g_addr, g_test_dbus_get_bus_address(g_bus));
    set_key("SIM7600_BUS_ADDRESS", g_addr);
    set_key("DBUS_SYSTEM_BUS_ADDRESS", g_addr);
    logind = g_thread_new("logind", logind_thread, NULL);
    g_usleep(50000);
    memset(&g_fake, 0, sizeof g_fake);
    arm_platform(&io, &g_fake);
    io.pcm_open = fake_pcm_open;
    io.start_pcm = fake_start_pcm;
    io.stop_pcm = fake_stop_pcm;
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.pcm_port, sizeof cfg.pcm_port, "/dev/ttyUSB4");
    cfg.audio_pi = 1;
    snprintf(path, sizeof path, "%s/live.sqlite3", g_dir);
    db = store_open(path);
    assert_non_null(db);
    g_modem = boot_modem(&g_fake, &io, &cfg, db, NULL);
    client_edges();
    srv = g_thread_new("srv", srv_thread, NULL);
    for (i = 0; i < 200 && !g_ready; i++) {
        g_usleep(10000);
    }
    assert_int_equal(g_ready, 1);
    extra = messenger_service_new(g_modem);
    assert_int_equal(messenger_service_add_remote(extra, g_svc_bus), -1);
    on_srv(ring_extra, extra);
    messenger_service_free(extra);
    g_modem->info.call_state = 0;
    on_srv(down_null, NULL);
    assert_int_equal(messenger_service_add_remote(NULL, g_svc_bus), -1);
    assert_int_equal(messenger_service_add_remote(g_svc, NULL), -1);
    assert_int_equal(messenger_service_remote_windows(NULL), 0);
    on_srv(boot_now, NULL);
    assert_true(tcp_open() < 0);
    local = messenger_client_new();
    assert_int_equal(messenger_client_up(local), 1);
    {
        GError *errg = NULL;
        GDBusConnection *sys;
        unsigned char tiny[4];
        GVariant *ret;
        gint status = 0;
        const char *message = "";
        session_info info;
        memset(tiny, 2, sizeof tiny);
        sys = g_dbus_connection_new_for_address_sync(
            g_addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL,
            &errg);
        assert_non_null(sys);
        ret = g_dbus_connection_call_sync(
            sys, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, MESSENGER_BUS_IFACE, "Pcm",
            g_variant_new("(@ay)", g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, tiny, sizeof tiny, 1)), G_VARIANT_TYPE("(is)"),
            G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &errg);
        assert_non_null(ret);
        g_variant_get(ret, "(i&s)", &status, &message);
        g_variant_unref(ret);
        assert_int_equal(status, SIM_DENIED);
        set_key("SIM7600_ASSUME_UID", "0");
        messenger_snapshot(local, &info, NULL);
        set_key("SIM7600_ASSUME_UID", "1000");
        g_object_unref(sys);
    }
    assert_int_equal(messenger_has_password(local), 0);
    assert_int_equal(remote_gate_has(g_dir), 0);
    assert_int_equal(messenger_password_check(local, ""), 0);
    assert_int_equal(messenger_password_check(local, "secret"), 0);
    assert_int_equal(remote_gate_has(g_dir), 0);
    assert_int_equal(messenger_password_save(local, ""), 1);
    set_key("SIM7600_URANDOM", "/dev/null");
    assert_int_equal(messenger_password_save(local, "secret"), 1);
    set_key("SIM7600_URANDOM", NULL);
    assert_int_equal(messenger_password_save(local, "secret"), 1);
    snprintf(path, sizeof path, "%s/remote-password", g_dir);
    fd = open(path, O_RDONLY);
    assert_true(fd >= 0);
    assert_int_equal(read(fd, hash_a, sizeof hash_a), 48);
    close(fd);
    assert_int_equal(messenger_has_password(local), 1);
    assert_int_equal(messenger_password_check(local, "wrong"), 0);
    fd = open(path, O_RDONLY);
    assert_int_equal(read(fd, hash_b, sizeof hash_b), 48);
    close(fd);
    assert_memory_equal(hash_a, hash_b, 48);
    assert_int_equal(messenger_password_check(local, "secret"), 1);
    fd = open(path, O_RDONLY);
    assert_int_equal(read(fd, hash_b, sizeof hash_b), 48);
    close(fd);
    assert_memory_equal(hash_a, hash_b, 48);
    assert_int_equal(messenger_password_check(local, ""), 0);
    fd = open(path, O_RDONLY);
    assert_int_equal(read(fd, hash_b, sizeof hash_b), 48);
    close(fd);
    assert_memory_equal(hash_a, hash_b, 48);
    on_srv(close_listen, NULL);
    snprintf(path, sizeof path, "%s/remote-cert.pem", g_dir);
    unlink(path);
    snprintf(path, sizeof path, "%s/remote-key.pem", g_dir);
    unlink(path);
    set_key("SIM7600_WRITE_FAIL", "a");
    on_srv(boot_now, NULL);
    set_key("SIM7600_WRITE_FAIL", "k");
    on_srv(boot_now, NULL);
    on_srv(boot_now, NULL);
    snprintf(path, sizeof path, "%s/remote-cert.pem", g_dir);
    unlink(path);
    set_key("SIM7600_WRITE_FAIL", "");
    held = occupy_port();
    assert_true(held >= 0);
    on_srv(boot_now, NULL);
    close(held);
    held = -1;
    snprintf(path, sizeof path, "%s/remote-cert.pem", g_dir);
    unlink(path);
    snprintf(path, sizeof path, "%s/remote-key.pem", g_dir);
    unlink(path);
    set_key("SIM7600_WRITE_FAIL", "x");
    on_srv(boot_now, NULL);
    on_srv(close_listen, NULL);
    snprintf(path, sizeof path, "%s/remote-cert.pem", g_dir);
    unlink(path);
    mkdir(path, 0700);
    set_key("SIM7600_WRITE_FAIL", NULL);
    on_srv(boot_now, NULL);
    rmdir(path);
    touch_file(path, "", 0);
    on_srv(boot_now, NULL);
    unlink(path);
    on_srv(close_listen, NULL);
    on_srv(boot_now, NULL);
    on_srv(boot_now, NULL);
    snprintf(path, sizeof path, "%s/remote-password", g_dir);
    assert_int_equal(mode_of(path), 0600);
    snprintf(path, sizeof path, "%s/remote-cert.pem", g_dir);
    assert_int_equal(mode_of(path), 0600);
    snprintf(path, sizeof path, "%s/remote-key.pem", g_dir);
    assert_int_equal(mode_of(path), 0600);
    fd = tcp_open();
    assert_true(fd >= 0);
    close(fd);
    g_rings = 0;
    on_srv(ring_now, NULL);
    assert_int_equal(g_rings, 1);
    g_modem->info.call_state = 0;
    {
        GDBusConnection *raw = raw_remote();
        unsigned char tiny[4];
        memset(tiny, 0, sizeof tiny);
        raw_call_fails(raw, "ReadTail", g_variant_new("(s)", ""), G_VARIANT_TYPE("(a(xsssssisss))"));
        raw_call_fails(raw, "Request", g_variant_new("(issssiii)", REQ_HANGUP, "", "", "", "", 0, 0, 0),
                       G_VARIANT_TYPE("(is)"));
        raw_call_fails(raw, "HasPassword", NULL, G_VARIANT_TYPE("(b)"));
        raw_call_fails(raw, "CheckPassword", g_variant_new("(s)", "secret"), G_VARIANT_TYPE("(is)"));
        {
            GError *prop_err = NULL;
            GVariant *prop = g_dbus_connection_call_sync(
                raw, NULL, MESSENGER_BUS_PATH, "org.freedesktop.DBus.Properties", "Get",
                g_variant_new("(ss)", MESSENGER_BUS_IFACE, "Info"), G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
                &prop_err);
            assert_null(prop);
            assert_non_null(prop_err);
            assert_non_null(strstr(prop_err->message, "refused"));
            g_error_free(prop_err);
        }
        g_rings = 0;
        on_srv(ring_now, NULL);
        assert_int_equal(g_rings, 1);
        g_dbus_connection_close_sync(raw, NULL, NULL);
        g_object_unref(raw);
        g_modem->info.call_state = 0;
    }
    set_key("SIM7600_SKIP_BUS", "");
    one = messenger_client_remote("127.0.0.1", "secret", g_dir);
    assert_int_equal(messenger_client_up(one), 1);
    snprintf(path, sizeof path, "%s/remote-password", g_dir);
    fd = open(path, O_RDONLY);
    assert_int_equal(read(fd, hash_a, sizeof hash_a), 48);
    close(fd);
    assert_int_equal(messenger_has_password(one), 0);
    assert_int_equal(messenger_password_check(one, "secret"), 0);
    assert_int_equal(messenger_password_check(one, ""), 0);
    fd = open(path, O_RDONLY);
    assert_int_equal(read(fd, hash_b, sizeof hash_b), 48);
    close(fd);
    assert_memory_equal(hash_a, hash_b, 48);
    messenger_client_free(one);
    set_key("SIM7600_FAIL_TLS", "1");
    one = messenger_client_remote("127.0.0.1", "secret", g_dir);
    assert_int_equal(messenger_client_up(one), 0);
    messenger_client_free(one);
    set_key("SIM7600_FAIL_TLS", NULL);
    g_usleep(50000);
    set_key("SIM7600_SKIP_BUS", "1");
    one = messenger_client_remote("127.0.0.1", "secret", g_dir);
    assert_int_equal(messenger_client_up(one), 0);
    messenger_client_free(one);
    set_key("SIM7600_SKIP_BUS", NULL);
    set_key("SIM7600_SKIP_CLIENT_BUS", "1");
    one = messenger_client_remote("127.0.0.1", "secret", g_dir);
    assert_int_equal(messenger_client_up(one), 0);
    messenger_client_free(one);
    set_key("SIM7600_SKIP_CLIENT_BUS", "");
    g_usleep(50000);
    one = messenger_client_remote("127.0.0.1", "wrong", g_dir);
    assert_int_equal(messenger_client_up(one), 0);
    {
        session_info info;
        messenger_snapshot(one, &info, NULL);
        assert_string_equal(info.error, MESSENGER_DOWN);
    }
    messenger_client_free(one);
    assert_int_equal(messenger_service_remote_windows(g_svc), 0);
    one = messenger_client_remote("127.0.0.1", "secret", g_dir);
    assert_int_equal(messenger_client_up(one), 1);
    {
        session_info info;
        unsigned rev = 0;
        messenger_snapshot(one, &info, &rev);
    }
    set_key("SIM7600_NULL_PEM", "1");
    {
        messenger_client *blank = messenger_client_remote("127.0.0.1", "secret", g_dir);
        assert_int_equal(messenger_client_up(blank), 1);
        messenger_client_free(blank);
    }
    set_key("SIM7600_NULL_PEM", NULL);
    set_key("SIM7600_SKIP_PASSWORD", "1");
    {
        messenger_client *skip = messenger_client_remote("127.0.0.1", "secret", g_dir);
        assert_int_equal(messenger_client_up(skip), 0);
        messenger_client_free(skip);
    }
    set_key("SIM7600_SKIP_PASSWORD", NULL);
    g_usleep(50000);
    on_srv(add_tail, NULL);
    {
        int ntail = messenger_messages_tail(one, "", rows, 8);
        assert_true(ntail >= 1);
        saw = 0;
        for (i = 0; i < ntail; i++) {
            if (strcmp(rows[i].body, "hello-tail") == 0) {
                saw = 1;
            }
        }
    }
    assert_int_equal(saw, 1);
    two = messenger_client_remote("127.0.0.1", "secret", g_dir);
    assert_int_equal(messenger_client_up(two), 1);
    assert_true(messenger_messages_tail(two, "+15551212", rows, 8) >= 1);
    assert_int_equal(messenger_service_remote_windows(g_svc), 2);
    on_srv(reg_again, NULL);
    g_rings = 0;
    on_srv(ring_now, NULL);
    saw = 0;
    for (i = 0; i < 50 && saw < 2; i++) {
        if (messenger_poll(one, &ev) == 1 && ev.kind == EV_CALL && ev.n1 == 1) {
            saw++;
        }
        if (messenger_poll(two, &ev) == 1 && ev.kind == EV_CALL && ev.n1 == 1) {
            saw++;
        }
        g_usleep(10000);
    }
    assert_int_equal(saw, 2);
    assert_int_equal(g_rings, 0);
    on_srv(clear_modem_sent, NULL);
    {
        sim_request req = req_kind(REQ_ANSWER, "");
        assert_int_equal(messenger_request(local, &req, err, sizeof err), SIM_DENIED);
        assert_string_equal(err, "refused");
    }
    on_srv(pump_events, NULL);
    assert_null(strstr(g_fake.sent, "ATA"));
    {
        sim_request req = req_kind(REQ_ANSWER, "");
        assert_int_equal(messenger_request(one, &req, err, sizeof err), SIM_OK);
        messenger_client_note_request(one, REQ_ANSWER, SIM_OK);
        {
            unsigned char tiny[4];
            memset(tiny, 1, sizeof tiny);
            assert_int_equal(messenger_pcm_send(one, tiny, 4), 0);
        }
        assert_int_equal(messenger_request(two, &req, err, sizeof err), SIM_DENIED);
        assert_string_equal(err, "refused");
    }
    on_srv(pump_events, NULL);
    assert_non_null(strstr(g_fake.sent, "ATA"));
    assert_int_equal(count_text(g_fake.sent, "ATA"), 1);
    on_srv(drive_voice, NULL);
    assert_non_null(strstr(g_fake.sent, "AT+VMUTE=1"));
    assert_non_null(strstr(g_fake.sent, "AT+CPCMREG=1"));
    assert_int_equal(g_fake.pcm_rate, 0);
    memset(frame, 5, sizeof frame);
    memcpy(g_pcm_frame, frame, sizeof g_pcm_frame);
    on_srv(play_remote_pcm, NULL);
    {
        unsigned char got[320];
        int spins;
        int took = 0;
        for (spins = 0; spins < 50 && took == 0; spins++) {
            while (g_main_context_pending(NULL)) {
                g_main_context_iteration(NULL, FALSE);
            }
            took = messenger_pcm_take(one, got, 320);
            if (took == 0) {
                g_usleep(10000);
            }
        }
        assert_int_equal(took, 1);
        assert_int_equal(got[0], 5);
    }
    assert_int_equal(messenger_pcm_send(one, frame, 320), 1);
    messenger_client_note_request(two, REQ_ANSWER, SIM_OK);
    assert_int_equal(messenger_pcm_send(two, frame, 320), 0);
    messenger_client_note_event(two, &(session_event){.kind = EV_CALL, .n1 = 0});
    on_srv(pump_events, NULL);
    on_srv(play_remote_pcm, NULL);
    on_srv(clear_modem_sent, NULL);
    {
        sim_request req = req_kind(REQ_HANGUP, "");
        assert_int_equal(messenger_request(two, &req, err, sizeof err), SIM_DENIED);
        assert_int_equal(messenger_request(one, &req, err, sizeof err), SIM_OK);
    }
    on_srv(pump_events, NULL);
    assert_int_equal(count_text(g_fake.sent, "AT+VMUTE=0"), 1);
    g_modem->info.call_state = 0;
    call_owner_clear(g_modem);
    on_srv(clear_modem_sent, NULL);
    call_owner_claim(g_modem, NULL, 0);
    script_pcm_reg(g_modem, 1, 1000);
    script_pcm_reg(g_modem, 0, 1000);
    assert_null(strstr(g_fake.sent, "AT+VMUTE"));
    for (i = 0; i < g_modem->script_n; i++) {
        assert_null(strstr(g_modem->script[i].cmd, "AT+VMUTE"));
    }
    call_owner_clear(g_modem);
    {
        sim_request req = req_kind(REQ_SEND_SMS, "hi");
        sim_copy(req.extra, sizeof req.extra, "+15551212");
        messenger_request(one, &req, err, sizeof err);
        messenger_request(local, &req, err, sizeof err);
        req = req_kind(REQ_DIAL, "+15551212");
        assert_int_equal(messenger_request(local, &req, err, sizeof err), SIM_OK);
        assert_int_equal(call_owner_is_remote(g_modem), 0);
        assert_non_null(call_owner_conn(g_modem));
        messenger_client_note_request(local, REQ_DIAL, SIM_OK);
        assert_int_equal(messenger_client_owns_call(local), 1);
        memset(frame, 7, sizeof frame);
        assert_int_equal(messenger_pcm_send(local, frame, 320), 1);
        messenger_client_note_request(one, REQ_DIAL, SIM_OK);
        assert_int_equal(messenger_pcm_send(one, frame, 320), 0);
        messenger_client_note_event(one, &(session_event){.kind = EV_CALL, .n1 = 0});
        on_srv(local_owner_pcm, NULL);
        {
            unsigned char got[320];
            int spins;
            int took = 0;
            for (spins = 0; spins < 50 && took == 0; spins++) {
                while (g_main_context_pending(NULL)) {
                    g_main_context_iteration(NULL, FALSE);
                }
                took = messenger_pcm_take(local, got, 320);
                if (took == 0) {
                    g_usleep(10000);
                }
            }
            assert_int_equal(took, 1);
            assert_int_equal(got[0], 4);
        }
        g_modem->info.call_state = 2;
        assert_int_equal(messenger_request(one, &req, err, sizeof err), SIM_OK);
        req = req_kind(REQ_HANGUP, "");
        assert_int_equal(messenger_request(one, &req, err, sizeof err), SIM_DENIED);
        assert_int_equal(messenger_request(local, &req, err, sizeof err), SIM_OK);
    }
    on_srv(pump_events, NULL);
    g_modem->info.call_state = 0;
    g_modem->info.paused = 1;
    call_owner_clear(g_modem);
    {
        sim_request req = req_kind(REQ_DIAL, "+15551212");
        assert_int_equal(messenger_request(one, &req, err, sizeof err), SIM_BUSY);
    }
    g_modem->info.paused = 0;
    call_owner_clear(g_modem);
    g_modem->info.call_state = 0;
    on_srv(ring_now, NULL);
    {
        sim_request req = req_kind(REQ_VOICEMAIL, "");
        messenger_request(one, &req, err, sizeof err);
        req = req_kind(REQ_HANGUP, "");
        messenger_request(one, &req, err, sizeof err);
    }
    on_srv(pump_events, NULL);
    g_modem->info.call_state = 0;
    call_owner_clear(g_modem);
    {
        sim_request req = req_kind(REQ_VOICEMAIL, "");
        messenger_request(local, &req, err, sizeof err);
        assert_null(call_owner_conn(g_modem));
        assert_int_equal(call_owner_is_remote(g_modem), 0);
        req = req_kind(REQ_ANSWER, "");
        assert_int_equal(messenger_request(local, &req, err, sizeof err), SIM_OK);
        assert_int_equal(call_owner_is_remote(g_modem), 0);
        assert_non_null(call_owner_conn(g_modem));
    }
    on_srv(reset_call_script, NULL);
    snprintf(path, sizeof path, "%s/tone.wav", g_dir);
    touch_file(path, "RIFFxxxx", 8);
    assert_int_equal(store_add_voicemail(db, "+15551212", path, "2026-01-01T00:00:00Z", &audio_id), SIM_OK);
    g_rows = 0;
    assert_int_equal(messenger_read_blob(one, audio_id, &blob, &blob_n, err, sizeof err), SIM_OK);
    g_free(blob);
    g_rows = 1;
    snprintf(path, sizeof path, "%s/remote-password", g_dir);
    fd = open(path, O_RDONLY);
    assert_int_equal(read(fd, hash_a, sizeof hash_a), 48);
    close(fd);
    assert_int_equal(messenger_password_save(local, "next-secret"), 1);
    fd = open(path, O_RDONLY);
    assert_int_equal(read(fd, hash_b, sizeof hash_b), 48);
    close(fd);
    assert_memory_not_equal(hash_a, hash_b, 48);
    g_usleep(100000);
    assert_int_equal(messenger_client_up(one) == 1 ? messenger_messages_tail(one, "", rows, 4) : -1, -1);
    messenger_client_free(one);
    messenger_client_free(two);
    one = messenger_client_remote("127.0.0.1", "next-secret", g_dir);
    assert_int_equal(messenger_client_up(one), 1);
    snprintf(path, sizeof path, "%s/remote-pins/127.0.0.1", g_dir);
    touch_file(path, "not-the-cert", 12);
    two = messenger_client_remote("127.0.0.1", "next-secret", g_dir);
    assert_int_equal(messenger_client_up(two), 0);
    {
        session_info info;
        messenger_snapshot(two, &info, NULL);
        assert_string_equal(info.error, MESSENGER_DOWN);
    }
    messenger_client_free(two);
    unlink(path);
    two = messenger_client_remote("127.0.0.1", "next-secret", g_dir);
    assert_int_equal(messenger_client_up(two), 1);
    messenger_client_free(one);
    messenger_client_free(two);
    messenger_client_free(local);
    g_usleep(100000);
    on_srv(pump_events, NULL);
    {
        GDBusConnection *slots[8];
        int n;
        GSocketClient *sock;
        GError *errg = NULL;
        GSocketConnection *conn;
        for (n = 0; n < 8; n++) {
            slots[n] = raw_remote();
        }
        sock = g_socket_client_new();
        g_socket_client_set_enable_proxy(sock, FALSE);
        conn = g_socket_client_connect_to_host(sock, "127.0.0.1", MESSENGER_REMOTE_PORT, NULL, &errg);
        g_object_unref(sock);
        if (conn != NULL) {
            GIOStream *tls = g_tls_client_connection_new(G_IO_STREAM(conn), NULL, &errg);
            g_object_unref(conn);
            if (tls != NULL) {
                g_signal_connect(tls, "accept-certificate", G_CALLBACK(accept_any), NULL);
                if (g_tls_connection_handshake(G_TLS_CONNECTION(tls), NULL, &errg)) {
                    GDBusConnection *extra_bus = g_dbus_connection_new_sync(
                        tls, NULL,
                        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_ALLOW_ANONYMOUS,
                        NULL, NULL, &errg);
                    if (extra_bus != NULL) {
                        g_dbus_connection_close_sync(extra_bus, NULL, NULL);
                        g_object_unref(extra_bus);
                    }
                    g_clear_error(&errg);
                }
                g_object_unref(tls);
            }
            g_clear_error(&errg);
        }
        for (n = 0; n < 8; n++) {
            g_dbus_connection_close_sync(slots[n], NULL, NULL);
            g_object_unref(slots[n]);
        }
    }
    on_srv(open_pcm_edges, NULL);
    on_srv(close_listen, NULL);
    snprintf(path, sizeof path, "%s/remote-cert.pem", g_dir);
    touch_file(path, "not-a-certificate", 16);
    on_srv(boot_now, NULL);
    g_main_loop_quit(g_loop);
    g_thread_join(srv);
    g_main_loop_quit(g_logind_loop);
    g_thread_join(logind);
    session_free(g_modem);
    store_close(db);
    g_test_dbus_down(g_bus);
    g_object_unref(g_bus);
    printf("remote password then tail\n");
}

int main(void) {
    const struct CMUnitTest tests[] = {cmocka_unit_test(test_remote)};
    return cmocka_run_group_tests(tests, NULL, NULL);
}
