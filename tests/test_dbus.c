#define _GNU_SOURCE

#include <cmocka.h>
#include <errno.h>
#include <gio/gio.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/config.h"
#include "sim7600/session.h"
#include "sim7600/str.h"
#include "session_fake.h"
#include "session_internal.h"

const uint8_t mms_retrieve_body[71];

static char g_addr[512];
static GTestDBus *g_bus;
static GThread *g_logind_thread;
static GMainLoop *g_logind_loop;
static int g_rows;
static unsigned g_row_uid;
static int g_active;
static int g_active_kind;
static int g_type_kind;
static char g_seat[32];
static char g_type[32];
static char g_logbuf[8192];
static int g_closes;
static int64_t g_clock;

static int64_t fast_now(void *ctx) {
    (void)ctx;
    g_clock += 1;
    return g_clock;
}

static void set_key(const char *key, const char *value) {
    if (value == NULL) {
        unsetenv(key);
    } else {
        setenv(key, value, 1);
    }
}

static void write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    assert_non_null(f);
    fputs(text, f);
    fclose(f);
}

static int cap_append(void *ctx, const char *path, const void *data, size_t n, int mode) {
    size_t have;
    (void)ctx;
    (void)path;
    (void)mode;
    have = strlen(g_logbuf);
    if (have + n < sizeof g_logbuf) {
        memcpy(g_logbuf + have, data, n);
        g_logbuf[have + n] = '\0';
    }
    return 0;
}

static int cap_size(void *ctx, const char *path, int64_t *out) {
    (void)ctx;
    (void)path;
    (void)out;
    return -1;
}

static int cap_rename(void *ctx, const char *from, const char *to) {
    (void)ctx;
    (void)from;
    (void)to;
    return 0;
}

static void count_close(void *ctx, int fd) {
    g_closes++;
    fake_close(ctx, fd);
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
        if (g_rows >= 2) {
            g_variant_builder_add(&b, "(susso)", "0", (guint32)1, "other", "seat0", "/org/freedesktop/login1/session/c1");
        }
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
            if (g_active_kind == 1) {
                g_dbus_method_invocation_return_value(invocation, g_variant_new("(v)", g_variant_new_string("no")));
                return;
            }
            if (g_active_kind == 2) {
                g_dbus_method_invocation_return_error_literal(invocation, G_IO_ERROR, G_IO_ERROR_FAILED, "no");
                return;
            }
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(v)", g_variant_new_boolean(g_active ? TRUE : FALSE)));
            return;
        }
        if (g_type_kind == 1) {
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(v)", g_variant_new_int32(1)));
            return;
        }
        if (g_type_kind == 2) {
            g_dbus_method_invocation_return_error_literal(invocation, G_IO_ERROR, G_IO_ERROR_FAILED, "no");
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
        "<node>"
        "<interface name='org.freedesktop.login1.Manager'>"
        "<method name='ListSessions'><arg type='a(susso)' direction='out'/></method>"
        "</interface>"
        "<interface name='org.freedesktop.DBus.Properties'>"
        "<method name='Get'>"
        "<arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='v' direction='out'/>"
        "</method>"
        "</interface>"
        "</node>";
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

static int name_owned(const char *name) {
    GError *err = NULL;
    GDBusConnection *bus;
    GVariant *ret;
    gboolean has = FALSE;
    bus = g_dbus_connection_new_for_address_sync(
        g_addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL,
        &err);
    g_clear_error(&err);
    if (bus == NULL) {
        return 0;
    }
    ret = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner",
                                      g_variant_new("(s)", name), G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &err);
    g_clear_error(&err);
    if (ret != NULL) {
        g_variant_get(ret, "(b)", &has);
        g_variant_unref(ret);
    }
    g_object_unref(bus);
    return has ? 1 : 0;
}

static void wait_owned(const char *name) {
    int i;
    for (i = 0; i < 100 && !name_owned(name); i++) {
        g_usleep(20000);
    }
    assert_int_equal(name_owned(name), 1);
}

static void bus_up(void) {
    int argc = 1;
    char arg0[] = "test_dbus";
    char *argv0[] = {arg0, NULL};
    char **argv = argv0;
    g_test_init(&argc, &argv, NULL);
    g_bus = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(g_bus);
    sim_copy(g_addr, sizeof g_addr, g_test_dbus_get_bus_address(g_bus));
    set_key("SIM7600_BUS_ADDRESS", g_addr);
    g_row_uid = 1000;
    g_rows = 1;
    g_active = 1;
    g_active_kind = 0;
    g_type_kind = 0;
    sim_copy(g_seat, sizeof g_seat, "seat0");
    sim_copy(g_type, sizeof g_type, "x11");
    g_logind_thread = g_thread_new("logind", logind_thread, NULL);
    wait_owned("org.freedesktop.login1");
}

static void bus_down(void) {
    if (g_logind_loop != NULL) {
        g_main_loop_quit(g_logind_loop);
    }
    if (g_logind_thread != NULL) {
        g_thread_join(g_logind_thread);
    }
    g_test_dbus_down(g_bus);
    g_object_unref(g_bus);
    set_key("SIM7600_BUS_ADDRESS", NULL);
}

static session *boot_ready(fake_io *fake, platform *io, store *db, app_config *cfg) {
    session *modem;
    sim_request req;
    session_event ev;
    int spins;
    int ready = 0;
    memset(fake, 0, sizeof *fake);
    arm_platform(io, fake);
    io->read_file = fake_read_file;
    io->append_file = cap_append;
    io->file_size = cap_size;
    io->rename_path = cap_rename;
    io->serial_close = count_close;
    io->mono_ms = fast_now;
    config_init(cfg);
    sim_copy(cfg->port, sizeof cfg->port, "/dev/ttyUSB2");
    sim_copy(cfg->log_path, sizeof cfg->log_path, "/tmp/sim7600-dbus-log");
    modem = session_new(io, cfg, db);
    assert_non_null(modem);
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (spins = 0; spins < 400 && !ready; spins++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_READY) {
            ready = 1;
        }
    }
    assert_int_equal(ready, 1);
    g_clock += 20000;
    for (spins = 0; spins < 800 && modem->info.registered == 0; spins++) {
        (void)session_poll(modem, &ev);
    }
    return modem;
}

static gpointer run_io(gpointer user) {
    return GINT_TO_POINTER(messengerd_main_io(0, NULL, user));
}

static GMainLoop *g_svc_loop;
static GMainContext *g_svc_ctx;
static gint g_pumped;

static gboolean pump_cb(gpointer user) {
    messenger_service_pump(user);
    g_atomic_int_set(&g_pumped, 1);
    return G_SOURCE_REMOVE;
}

static void pump_svc(messenger_service *svc) {
    int i;
    g_atomic_int_set(&g_pumped, 0);
    g_main_context_invoke(g_svc_ctx, pump_cb, svc);
    for (i = 0; i < 500 && !g_atomic_int_get(&g_pumped); i++) {
        g_usleep(1000);
    }
}

static void pump_n(messenger_service *svc, int n) {
    int i;
    for (i = 0; i < n; i++) {
        pump_svc(svc);
    }
}

static gpointer bind_twice(gpointer user) {
    session *modem = user;
    GMainContext *ctx = g_main_context_new();
    GDBusConnection *bus;
    messenger_service *svc;
    GError *err = NULL;
    g_main_context_push_thread_default(ctx);
    bus = g_dbus_connection_new_for_address_sync(
        g_addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL,
        &err);
    g_clear_error(&err);
    svc = messenger_service_new(modem);
    assert_int_equal(messenger_service_bind(svc, bus), 0);
    assert_int_equal(messenger_service_bind(svc, bus), -1);
    messenger_service_free(svc);
    g_object_unref(bus);
    g_main_context_pop_thread_default(ctx);
    g_main_context_unref(ctx);
    return NULL;
}

static gpointer svc_thread(gpointer user) {
    messenger_service *svc = user;
    GDBusConnection *bus;
    GError *err = NULL;
    g_svc_ctx = g_main_context_new();
    g_main_context_push_thread_default(g_svc_ctx);
    bus = g_dbus_connection_new_for_address_sync(
        g_addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL,
        &err);
    g_clear_error(&err);
    assert_non_null(bus);
    assert_int_equal(messenger_service_bind(svc, bus), 0);
    g_svc_loop = g_main_loop_new(g_svc_ctx, FALSE);
    g_main_loop_run(g_svc_loop);
    messenger_service_free(svc);
    g_object_unref(bus);
    g_main_context_pop_thread_default(g_svc_ctx);
    g_main_context_unref(g_svc_ctx);
    g_svc_ctx = NULL;
    return NULL;
}

static void test_local(void **state) {
    char dir[] = "/tmp/sim7600-dbus-local-XXXXXX";
    char path[600];
    char longdir[520];
    app_config cfg;
    int fd;
    int i;
    sim_request req;
    char manual[8];
    (void)state;
    assert_int_equal(messenger_lock(NULL), -1);
    assert_int_equal(messenger_lock(""), -1);
    assert_non_null(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/lock", dir);
    fd = messenger_lock(path);
    assert_true(fd >= 0);
    assert_int_equal(messenger_lock(path), -1);
    close(fd);
    assert_int_equal(messenger_prepare_dirs(NULL), -1);
    messenger_system_paths(NULL);
    set_key("SIM7600_STATE_DIR", NULL);
    set_key("SIM7600_CONFIG_DIR", NULL);
    messenger_system_paths(&cfg);
    assert_string_equal(cfg.data_dir, MESSENGER_STATE_DIR);
    set_key("SIM7600_STATE_DIR", "");
    set_key("SIM7600_CONFIG_DIR", dir);
    messenger_system_paths(&cfg);
    assert_string_equal(cfg.data_dir, MESSENGER_STATE_DIR);
    set_key("SIM7600_STATE_DIR", dir);
    messenger_system_paths(&cfg);
    assert_int_equal(messenger_prepare_dirs(&cfg), 0);
    snprintf(path, sizeof path, "%s/file", dir);
    write_text(path, "x");
    sim_copy(cfg.data_dir, sizeof cfg.data_dir, path);
    assert_int_equal(messenger_prepare_dirs(&cfg), -1);
    sim_copy(cfg.data_dir, sizeof cfg.data_dir, dir);
    sim_copy(cfg.config_dir, sizeof cfg.config_dir, "/proc");
    assert_int_equal(messenger_prepare_dirs(&cfg), -1);
    assert_int_equal(messenger_uid_allowed(0), 0);
    assert_int_equal(messenger_uid_allowed(999), 0);
    assert_int_equal(messenger_uid_allowed(1000), 1);
    assert_int_equal(messenger_needs_seat(REQ_DIAL), 1);
    assert_int_equal(messenger_needs_seat(REQ_ANSWER), 1);
    assert_int_equal(messenger_needs_seat(REQ_DECLINE), 1);
    assert_int_equal(messenger_needs_seat(REQ_HANGUP), 1);
    assert_int_equal(messenger_needs_seat(REQ_DTMF), 1);
    assert_int_equal(messenger_needs_seat(REQ_SEND_SMS), 0);
    assert_int_equal(messenger_needs_seat(REQ_MANUAL), 0);
    assert_int_equal(messenger_needs_seat(REQ_VOICEMAIL), 0);
    assert_int_equal(messenger_seat_ok(0, "x11", "seat0"), 0);
    assert_int_equal(messenger_seat_ok(1, NULL, "seat0"), 0);
    assert_int_equal(messenger_seat_ok(1, "x11", NULL), 0);
    assert_int_equal(messenger_seat_ok(1, "x11", ""), 0);
    assert_int_equal(messenger_seat_ok(1, "tty", "seat0"), 0);
    assert_int_equal(messenger_seat_ok(1, "x11", "seat0"), 1);
    assert_int_equal(messenger_seat_ok(1, "wayland", "seat0"), 1);
    assert_int_equal(messenger_seat_ok(1, "mir", "seat0"), 1);
    assert_int_equal(messenger_introspect_ok(NULL), 0);
    assert_int_equal(messenger_introspect_ok(""), 0);
    assert_int_equal(messenger_introspect_ok("<not"), 0);
    assert_int_equal(messenger_introspect_ok("<node></node>"), 1);
    set_key("SIM7600_ASSUME_UID", "1000");
    assert_int_equal(messenger_unix_uid(NULL, NULL), 1000);
    set_key("SIM7600_ASSUME_UID", "nope");
    assert_int_equal(messenger_unix_uid(NULL, NULL), 0);
    set_key("SIM7600_ASSUME_UID", "");
    assert_int_equal(messenger_unix_uid(NULL, NULL), 0);
    assert_int_equal(messenger_unix_uid((void *)1, NULL), 0);
    assert_int_equal(messenger_unix_uid((void *)1, ""), 0);
    set_key("SIM7600_ASSUME_UID", NULL);
    assert_int_equal(messenger_logind_graphical(NULL, 1000), 0);
    assert_int_equal(notify_action_request(NULL, 0, 1, NULL), 0);
    memset(&req, 0, sizeof req);
    assert_int_equal(notify_action_request(NULL, 0, 1, &req), 0);
    assert_int_equal(notify_action_request("nope", 0, 1, &req), 0);
    assert_int_equal(notify_action_request("Open", 1, 0, &req), 0);
    assert_int_equal(notify_action_request("default", 1, 1, &req), 1);
    assert_int_equal(notify_action_request("Open", 0, 1, &req), 2);
    assert_int_equal(manual_family("a", "b", 1, NULL, 0), SIM_UNSUPPORTED);
    manual[0] = 'x';
    assert_int_equal(manual_family("a", "b", 0, manual, 0), SIM_UNSUPPORTED);
    assert_int_equal(manual_family("a", "b", 1, manual, sizeof manual), SIM_UNSUPPORTED);
    assert_int_equal(manual[0], '\0');
    alerts_play(1);
    alerts_play(2);
    assert_null(messenger_service_new(NULL));
    sim_alloc_fail_from(0);
    assert_null(messenger_service_new((session *)1));
    sim_alloc_reset();
    messenger_service_free(NULL);
    assert_int_equal(messenger_service_bind(NULL, NULL), -1);
    messenger_service_pump(NULL);
    assert_int_equal(messenger_client_up(NULL), 0);
    assert_int_equal(messenger_poll(NULL, NULL), 0);
    messenger_snapshot(NULL, NULL, NULL);
    assert_int_equal(messenger_request(NULL, NULL, NULL, 0), SIM_ERR);
    messengerd_on_signal(15);
    messengerd_request_stop();
    assert_int_equal(messengerd_running(), 0);
    {
        char leaf[201];
        char mid[201];
        char parent[520];
        memset(leaf, 'p', 200);
        leaf[200] = '\0';
        memset(mid, 'q', 200);
        mid[200] = '\0';
        snprintf(parent, sizeof parent, "/tmp/%s", mid);
        assert_int_equal(g_mkdir_with_parents(parent, 0700), 0);
        snprintf(longdir, sizeof longdir, "/tmp/%s/%s", mid, leaf);
    }
    set_key("SIM7600_LOCK_PATH", path);
    set_key("SIM7600_STATE_DIR", longdir);
    set_key("SIM7600_CONFIG_DIR", dir);
    set_key("SIM7600_BUS_ADDRESS", "unix:path=/tmp/sim7600-no-bus");
    set_key("SIM7600_NO_START", "1");
    set_key("SIM7600_PUMP_LIMIT", NULL);
    assert_int_equal(messengerd_main_io(0, NULL, NULL), 1);
    rmdir(longdir);
    set_key("SIM7600_LOCK_PATH", "/tmp");
    assert_int_equal(messengerd_main_io(0, NULL, NULL), 1);
    for (i = 0; i < 2; i++) {
        (void)i;
    }
    remove(path);
    rmdir(dir);
    rmdir(longdir);
}

static void fill_part(pdu_message *msg, const char *peer, int ref, int total, int seq, const char *text) {
    memset(msg, 0, sizeof *msg);
    sim_copy(msg->number, sizeof msg->number, peer);
    sim_copy(msg->text, sizeof msg->text, text);
    sim_copy(msg->service_time, sizeof msg->service_time, "2026-01-01T00:00:00Z");
    msg->has_concat = 1;
    msg->ref = ref;
    msg->total = total;
    msg->seq = seq;
    msg->kind = 0;
}

static void test_parts(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    store *db;
    session *modem;
    pdu_message msg;
    store_message rows[4];
    store_sms_part_row parts[4];
    char dir[] = "/tmp/sim7600-dbus-parts-XXXXXX";
    char db_path[256];
    store *saved;
    (void)state;
    sim_alloc_reset();
    g_logbuf[0] = '\0';
    assert_non_null(mkdtemp(dir));
    snprintf(db_path, sizeof db_path, "%s/messenger.sqlite3", dir);
    db = store_open(db_path);
    assert_non_null(db);
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.append_file = cap_append;
    io.file_size = cap_size;
    io.rename_path = cap_rename;
    config_init(&cfg);
    sim_copy(cfg.log_path, sizeof cfg.log_path, "/tmp/sim7600-part.log");
    modem = session_new(&io, &cfg, db);
    assert_non_null(modem);
    session_load_sms_parts(NULL);
    saved = modem->db;
    modem->db = NULL;
    session_load_sms_parts(modem);
    memset(&msg, 0, sizeof msg);
    session_ingest_deliver(NULL, &msg);
    session_ingest_deliver(modem, NULL);
    fill_part(&msg, "+1555", 7, 2, 1, "secret-body");
    session_ingest_deliver(modem, &msg);
    modem->db = saved;
    fill_part(&msg, "+1555", 7, 0, 1, "bad");
    session_ingest_deliver(modem, &msg);
    sim_alloc_fail_from(0);
    fill_part(&msg, "+1555", 8, 2, 1, "aa");
    session_ingest_deliver(modem, &msg);
    sim_alloc_reset();
    fill_part(&msg, "+1555", 9, 2, 1, "secret-");
    session_ingest_deliver(modem, &msg);
    session_ingest_deliver(modem, &msg);
    assert_int_equal(store_messages(db, "+1555", rows, 4), 0);
    assert_true(store_sms_load(db, parts, 4) >= 1);
    fill_part(&msg, "+1555", 9, 2, 2, "body");
    session_ingest_deliver(modem, &msg);
    assert_int_equal(store_messages(db, "+1555", rows, 4), 1);
    assert_string_equal(rows[0].body, "secret-body");
    assert_non_null(strstr(g_logbuf, "peer=+1555"));
    assert_non_null(strstr(g_logbuf, "len=11"));
    assert_null(strstr(g_logbuf, "secret-body"));
    assert_int_equal(store_sms_part(db, "+1666", 3, 2, 1, "only"), SIM_OK);
    assert_int_equal(store_sms_part(db, "+1666", 3, 2, 2, "done"), SIM_OK);
    modem->io.iso_utc = NULL;
    session_load_sms_parts(modem);
    assert_int_equal(store_messages(db, "+1666", rows, 4), 1);
    assert_string_equal(rows[0].created, "1970-01-01T00:00:00Z");
    assert_int_equal(store_sms_part(db, "+1777", 1, 2, 1, "stay"), SIM_OK);
    sim_alloc_fail_from(1);
    session_load_sms_parts(modem);
    sim_alloc_reset();
    assert_true(store_sms_load(db, parts, 4) >= 1);
    session_free(modem);
    store_close(db);
    rmdir(dir);
}

static void test_live(void **state) {
    fake_io fake;
    fake_io other;
    platform io;
    platform io2;
    app_config cfg;
    store *db;
    session *modem;
    messenger_service *svc;
    messenger_client *client;
    session_info info;
    sim_request req;
    session_event ev;
    store_message messages[4];
    store_contact contacts[4];
    store_call calls[4];
    char err[160];
    char dir[] = "/tmp/sim7600-dbus-live-XXXXXX";
    char home[] = "/tmp/sim7600-dbus-home-XXXXXX";
    char db_path[320];
    char cfg_path[320];
    char user_db[400];
    char blob[320];
    char image[320];
    char empty[320];
    char big[320];
    char *payload = NULL;
    unsigned char *bytes = NULL;
    size_t n = 0;
    unsigned rev = 1;
    int fd_before;
    int reg_before;
    int i;
    int polled;
    GThread *daemon;
    GError *gerr = NULL;
    GDBusConnection *raw;
    GVariant *prop;
    GVariant *inner;
    const char *route;
    gpointer rc;
    (void)state;
    bus_up();
    assert_non_null(mkdtemp(dir));
    assert_non_null(mkdtemp(home));
    snprintf(user_db, sizeof user_db, "%s/.local/share/sim7600-messenger", home);
    assert_int_equal(g_mkdir_with_parents(user_db, 0700), 0);
    snprintf(user_db, sizeof user_db, "%s/.local/share/sim7600-messenger/messenger.sqlite3", home);
    db = store_open(user_db);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "+1999", "in", "old", "2026-01-01T00:00:00Z", "received", 1, "", NULL), SIM_OK);
    store_close(db);
    set_key("HOME", home);
    snprintf(db_path, sizeof db_path, "%s/lock", dir);
    set_key("SIM7600_LOCK_PATH", db_path);
    set_key("SIM7600_STATE_DIR", dir);
    set_key("SIM7600_CONFIG_DIR", dir);
    set_key("SIM7600_NO_START", "1");
    set_key("SIM7600_PUMP_LIMIT", "1");
    set_key("SIM7600_CATCH_SIGNALS", NULL);
    set_key("SIM7600_FORCE_BIND_FAIL", NULL);
    set_key("SIM7600_BAD_XML", NULL);
    set_key("SIM7600_ASSUME_UID", "1000");
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    io.read_file = fake_read_file;
    assert_int_equal(messengerd_main_io(0, NULL, &io), 0);
    assert_int_equal(fake.saved_port[0], '\0');
    snprintf(db_path, sizeof db_path, "%s/messenger.sqlite3", dir);
    db = store_open(db_path);
    assert_non_null(db);
    assert_int_equal(store_messages(db, "+1999", messages, 4), 0);
    store_close(db);
    db = store_open(user_db);
    assert_non_null(db);
    assert_int_equal(store_messages(db, "+1999", messages, 4), 1);
    store_close(db);
    set_key("SIM7600_CATCH_SIGNALS", "");
    set_key("SIM7600_PUMP_LIMIT", "0");
    daemon = g_thread_new("d0", run_io, &io);
    for (i = 0; i < 100 && !messengerd_running(); i++) {
        g_usleep(10000);
    }
    messengerd_request_stop();
    rc = g_thread_join(daemon);
    assert_int_equal(GPOINTER_TO_INT(rc), 0);
    set_key("SIM7600_PUMP_LIMIT", NULL);
    set_key("SIM7600_CATCH_SIGNALS", "1");
    daemon = g_thread_new("d1", run_io, &io);
    for (i = 0; i < 100 && !messengerd_running(); i++) {
        g_usleep(10000);
    }
    assert_int_equal(messengerd_running(), 1);
    messengerd_request_stop();
    rc = g_thread_join(daemon);
    assert_int_equal(GPOINTER_TO_INT(rc), 0);
    set_key("SIM7600_FORCE_BIND_FAIL", "1");
    assert_int_equal(messengerd_main_io(0, NULL, &io), 1);
    set_key("SIM7600_FORCE_BIND_FAIL", "");
    set_key("SIM7600_BAD_XML", "<bad");
    assert_int_equal(messengerd_main_io(0, NULL, &io), 1);
    set_key("SIM7600_BAD_XML", "");
    set_key("SIM7600_BUS_ADDRESS", "unix:path=/tmp/sim7600-missing-bus");
    assert_int_equal(messengerd_main_io(0, NULL, &io), 1);
    assert_int_equal(messenger_logind_graphical((void *)1, 1000), 0);
    set_key("SIM7600_BUS_ADDRESS", NULL);
    set_key("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/tmp/sim7600-missing-bus");
    assert_int_equal(messenger_logind_graphical((void *)1, 1000), 0);
    set_key("DBUS_SYSTEM_BUS_ADDRESS", NULL);
    set_key("SIM7600_ASSUME_UID", NULL);
    assert_int_equal(messenger_unix_uid((void *)1, "not-a-name"), 0);
    set_key("SIM7600_ASSUME_UID", "1000");
    set_key("SIM7600_BUS_ADDRESS", g_addr);
    set_key("DBUS_SYSTEM_BUS_ADDRESS", g_addr);
    set_key("SIM7600_BUS_ADDRESS", NULL);
    assert_int_equal(messenger_logind_graphical((void *)1, 1000), 1);
    set_key("SIM7600_BUS_ADDRESS", g_addr);
    client = messenger_client_new();
    assert_int_equal(messenger_client_up(client), 0);
    messenger_snapshot(client, &info, &rev);
    assert_string_equal(info.error, MESSENGER_DOWN);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_SMS;
    assert_int_equal(messenger_request(client, NULL, err, sizeof err), SIM_ERR);
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_ERR);
    assert_string_equal(err, MESSENGER_DOWN);
    assert_int_equal(messenger_request(client, &req, NULL, 0), SIM_ERR);
    assert_int_equal(messenger_messages(client, "+1", messages, 0), -1);
    assert_int_equal(messenger_messages(client, NULL, NULL, 1), -1);
    assert_int_equal(messenger_contacts(client, NULL, 1), -1);
    assert_int_equal(messenger_calls(client, NULL, 1), -1);
    assert_int_equal(messenger_payload(client, NULL, NULL), SIM_ERR);
    messenger_client_free(client);
    messenger_client_free(NULL);
    snprintf(db_path, sizeof db_path, "%s/live.sqlite3", dir);
    db = store_open(db_path);
    assert_non_null(db);
    g_closes = 0;
    modem = boot_ready(&fake, &io, db, &cfg);
    fd_before = modem->fd;
    session_info_copy(modem, &info);
    reg_before = info.registered;
    assert_true(fd_before >= 3);
    assert_int_equal(reg_before, 1);
    g_thread_join(g_thread_new("twice", bind_twice, modem));
    svc = messenger_service_new(modem);
    assert_non_null(svc);
    raw = g_dbus_connection_new_for_address_sync(
        g_addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL,
        &gerr);
    g_clear_error(&gerr);
    assert_non_null(raw);
    daemon = g_thread_new("svc", svc_thread, svc);
    wait_owned(MESSENGER_BUS_NAME);
    client = messenger_client_new();
    assert_int_equal(messenger_client_up(client), 1);
    messenger_client_free(client);
    session_info_copy(modem, &info);
    assert_int_equal(modem->fd, fd_before);
    assert_int_equal(info.registered, 1);
    assert_int_equal(g_closes, 0);
    assert_string_equal(fake.saved_port, "/dev/ttyUSB2");
    client = messenger_client_new();
    assert_int_equal(messenger_client_up(client), 1);
    messenger_snapshot(client, &info, &rev);
    assert_int_equal(info.registered, 1);
    polled = 0;
    pump_svc(svc);
    while (messenger_poll(client, &ev) == 1 && polled < 20) {
        polled++;
    }
    sim_copy(g_type, sizeof g_type, "tty");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_SMS;
    sim_copy(req.text, sizeof req.text, "hello");
    sim_copy(req.extra, sizeof req.extra, "+15551212");
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_OK);
    assert_string_not_equal(err, MESSENGER_SEAT_DENY);
    req.kind = REQ_MANUAL;
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_UNSUPPORTED);
    req.kind = REQ_MUTE;
    messenger_request(client, &req, err, sizeof err);
    assert_string_not_equal(err, MESSENGER_SEAT_DENY);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_DENIED);
    assert_string_equal(err, MESSENGER_SEAT_DENY);
    req.kind = REQ_ANSWER;
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_DENIED);
    req.kind = REQ_DECLINE;
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_DENIED);
    req.kind = REQ_HANGUP;
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_DENIED);
    req.kind = REQ_DTMF;
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_DENIED);
    assert_string_equal(err, MESSENGER_SEAT_DENY);
    set_key("SIM7600_ASSUME_UID", "0");
    req.kind = REQ_SEND_SMS;
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_DENIED);
    assert_string_equal(err, "refused");
    assert_int_equal(messenger_read_blob(client, 1, &bytes, &n, err, sizeof err), SIM_ERR);
    assert_string_equal(err, "refused");
    assert_int_equal(messenger_messages(client, "", messages, 4), -1);
    set_key("SIM7600_ASSUME_UID", "1000");
    sim_copy(g_type, sizeof g_type, "x11");
    g_active = 1;
    sim_copy(g_seat, sizeof g_seat, "seat0");
    req.kind = REQ_DIAL;
    messenger_request(client, &req, err, sizeof err);
    assert_string_not_equal(err, MESSENGER_SEAT_DENY);
    sim_copy(g_type, sizeof g_type, "wayland");
    assert_int_equal(messenger_logind_graphical(raw, 1000), 1);
    sim_copy(g_type, sizeof g_type, "mir");
    assert_int_equal(messenger_logind_graphical(raw, 1000), 1);
    sim_copy(g_type, sizeof g_type, "tty");
    g_rows = 0;
    assert_int_equal(messenger_logind_graphical(raw, 1000), 0);
    g_rows = 2;
    g_row_uid = 1000;
    sim_copy(g_type, sizeof g_type, "x11");
    assert_int_equal(messenger_logind_graphical(raw, 1000), 1);
    g_active = 0;
    assert_int_equal(messenger_logind_graphical(raw, 1000), 0);
    g_active = 1;
    sim_copy(g_seat, sizeof g_seat, "");
    assert_int_equal(messenger_logind_graphical(raw, 1000), 0);
    sim_copy(g_seat, sizeof g_seat, "seat0");
    g_active_kind = 1;
    assert_int_equal(messenger_logind_graphical(raw, 1000), 0);
    g_active_kind = 2;
    assert_int_equal(messenger_logind_graphical(raw, 1000), 0);
    g_active_kind = 0;
    g_type_kind = 1;
    assert_int_equal(messenger_logind_graphical(raw, 1000), 0);
    g_type_kind = 2;
    assert_int_equal(messenger_logind_graphical(raw, 1000), 0);
    g_type_kind = 0;
    g_rows = 1;
    {
        const char *sender = g_dbus_connection_get_unique_name(raw);
        set_key("SIM7600_ASSUME_UID", NULL);
        assert_true(messenger_unix_uid(raw, sender) >= 1000);
        set_key("SIM7600_ASSUME_UID", "");
        assert_true(messenger_unix_uid(raw, sender) >= 1000);
        set_key("SIM7600_BUS_ADDRESS", NULL);
        set_key("DBUS_SYSTEM_BUS_ADDRESS", g_addr);
        assert_true(messenger_unix_uid(raw, sender) >= 1000);
        set_key("SIM7600_BUS_ADDRESS", g_addr);
        set_key("SIM7600_ASSUME_UID", "1000");
        assert_int_equal(messenger_unix_uid(raw, ":1.99999"), 1000);
    }
    assert_true(messenger_messages(client, "", messages, 4) >= 0);
    assert_true(messenger_messages_tail(client, "+15551212", messages, 4) >= 0);
    assert_true(messenger_contacts(client, contacts, 4) >= 0);
    assert_true(messenger_calls(client, calls, 4) >= 0);
    assert_int_equal(messenger_search(client, messages, 4), -1);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEARCH;
    sim_copy(req.text, sizeof req.text, "hello");
    assert_int_equal(messenger_request(client, &req, err, sizeof err), SIM_OK);
    pump_n(svc, 40);
    assert_true(messenger_search(client, messages, 1) >= 0);
    assert_int_equal(messenger_payload(client, &payload, &n), SIM_OK);
    g_free(payload);
    payload = NULL;
    assert_int_equal(messenger_socket_log(client, &payload, &n), SIM_OK);
    g_free(payload);
    assert_int_equal(messenger_payload(client, NULL, NULL), SIM_OK);
    modem->db = NULL;
    assert_int_equal(messenger_messages(client, "+1", messages, 4), -1);
    assert_int_equal(messenger_messages_tail(client, "+1", messages, 4), -1);
    assert_int_equal(messenger_contacts(client, contacts, 4), -1);
    assert_int_equal(messenger_calls(client, calls, 4), -1);
    assert_int_equal(messenger_search(client, messages, 4), -1);
    modem->db = db;
    sim_alloc_fail_from(0);
    assert_int_equal(messenger_messages(client, "+1", messages, 4), -1);
    sim_alloc_reset();
    sim_alloc_fail_from(0);
    assert_int_equal(messenger_messages_tail(client, "+1", messages, 4), -1);
    sim_alloc_reset();
    sim_alloc_fail_from(0);
    assert_int_equal(messenger_contacts(client, contacts, 4), -1);
    sim_alloc_reset();
    sim_alloc_fail_from(0);
    assert_int_equal(messenger_calls(client, calls, 4), -1);
    sim_alloc_reset();
    sim_alloc_fail_from(0);
    assert_int_equal(messenger_search(client, messages, 4), -1);
    sim_alloc_reset();
    prop = g_dbus_connection_call_sync(raw, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, "org.freedesktop.DBus.Properties", "Get",
                                       g_variant_new("(ss)", MESSENGER_BUS_IFACE, "AudioRoute"), G_VARIANT_TYPE("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &gerr);
    g_clear_error(&gerr);
    assert_non_null(prop);
    g_variant_get(prop, "(v)", &inner);
    route = g_variant_get_string(inner, NULL);
    assert_string_equal(route, "hat");
    g_variant_unref(inner);
    g_variant_unref(prop);
    modem->cfg.audio_pi = 1;
    prop = g_dbus_connection_call_sync(raw, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, "org.freedesktop.DBus.Properties", "Get",
                                       g_variant_new("(ss)", MESSENGER_BUS_IFACE, "AudioRoute"), G_VARIANT_TYPE("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &gerr);
    assert_non_null(prop);
    g_variant_get(prop, "(v)", &inner);
    route = g_variant_get_string(inner, NULL);
    assert_string_equal(route, "pi");
    g_variant_unref(inner);
    g_variant_unref(prop);
    prop = g_dbus_connection_call_sync(raw, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, "org.freedesktop.DBus.Properties", "Get",
                                       g_variant_new("(ss)", MESSENGER_BUS_IFACE, "Voicemail"), G_VARIANT_TYPE("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &gerr);
    assert_non_null(prop);
    g_variant_unref(prop);
    prop = g_dbus_connection_call_sync(raw, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, "org.freedesktop.DBus.Properties", "Get",
                                       g_variant_new("(ss)", MESSENGER_BUS_IFACE, "Unread"), G_VARIANT_TYPE("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &gerr);
    assert_non_null(prop);
    g_variant_unref(prop);
    prop = g_dbus_connection_call_sync(raw, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, "org.freedesktop.DBus.Properties", "Get",
                                       g_variant_new("(ss)", MESSENGER_BUS_IFACE, "Rev"), G_VARIANT_TYPE("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &gerr);
    assert_non_null(prop);
    g_variant_unref(prop);
    prop = g_dbus_connection_call_sync(raw, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, "org.freedesktop.DBus.Properties", "Set",
                                       g_variant_new("(ssv)", MESSENGER_BUS_IFACE, "Rev", g_variant_new_uint32(1)), NULL,
                                       G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &gerr);
    assert_null(prop);
    assert_non_null(gerr);
    assert_non_null(strstr(gerr->message, "read-only"));
    g_clear_error(&gerr);
    set_key("SIM7600_ASSUME_UID", "0");
    prop = g_dbus_connection_call_sync(raw, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, "org.freedesktop.DBus.Properties", "Get",
                                       g_variant_new("(ss)", MESSENGER_BUS_IFACE, "Info"), G_VARIANT_TYPE("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &gerr);
    assert_null(prop);
    g_clear_error(&gerr);
    set_key("SIM7600_ASSUME_UID", "1000");
    snprintf(blob, sizeof blob, "%s/voicemail/clip.wav", dir);
    snprintf(image, sizeof image, "%s/pic.bin", dir);
    snprintf(empty, sizeof empty, "%s/empty.bin", dir);
    assert_int_equal(g_mkdir_with_parents(blob, 0700) == 0 || errno == EEXIST, 1);
    rmdir(blob);
    assert_int_equal(mkdir(dir, 0700) == 0 || errno == EEXIST, 1);
    {
        char vm[320];
        snprintf(vm, sizeof vm, "%s/voicemail", dir);
        assert_int_equal(mkdir(vm, 0700) == 0 || errno == EEXIST, 1);
    }
    write_text(blob, "wav");
    write_text(image, "img");
    write_text(empty, "");
    {
        int64_t id = 0;
        int64_t iid = 0;
        int64_t eid = 0;
        assert_int_equal(store_add_voicemail(db, "+1555", blob, "2026-01-09T00:00:00Z", &id), SIM_OK);
        assert_int_equal(store_add_message(db, "+1555", "in", "pic", "2026-01-09T00:00:01Z", "received", 1, "", &iid), SIM_OK);
        {
            sqlite3 *sql = NULL;
            char q[700];
            assert_int_equal(sqlite3_open(db_path, &sql), SQLITE_OK);
            snprintf(q, sizeof q, "UPDATE messages SET image='%s' WHERE id=%lld", image, (long long)iid);
            assert_int_equal(sqlite3_exec(sql, q, NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(sql);
        }
        assert_int_equal(store_add_message(db, "+1555", "in", "empty", "2026-01-09T00:00:02Z", "received", 1, "", &eid), SIM_OK);
        {
            sqlite3 *sql = NULL;
            char q[700];
            assert_int_equal(sqlite3_open(db_path, &sql), SQLITE_OK);
            snprintf(q, sizeof q, "UPDATE messages SET image='%s' WHERE id=%lld", empty, (long long)eid);
            assert_int_equal(sqlite3_exec(sql, q, NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(sql);
        }
        sim_copy(g_type, sizeof g_type, "tty");
        assert_int_equal(messenger_read_blob(client, id, &bytes, &n, err, sizeof err), SIM_ERR);
        assert_string_equal(err, MESSENGER_SEAT_DENY);
        sim_copy(g_type, sizeof g_type, "x11");
        assert_int_equal(messenger_read_blob(client, id, &bytes, &n, err, sizeof err), SIM_OK);
        assert_int_equal(n, 3);
        assert_memory_equal(bytes, "wav", 3);
        g_free(bytes);
        bytes = NULL;
        sim_copy(g_type, sizeof g_type, "tty");
        assert_int_equal(messenger_read_blob(client, iid, &bytes, &n, err, sizeof err), SIM_OK);
        assert_memory_equal(bytes, "img", 3);
        g_free(bytes);
        bytes = NULL;
        assert_int_equal(messenger_read_blob(client, eid, &bytes, &n, err, sizeof err), SIM_OK);
        assert_int_equal(n, 0);
        g_free(bytes);
        bytes = NULL;
        assert_int_equal(messenger_read_blob(client, 999999, NULL, NULL, err, sizeof err), SIM_ERR);
        {
            sqlite3 *sql = NULL;
            char q[700];
            int64_t mid = 0;
            assert_int_equal(store_add_message(db, "+1555", "in", "gone", "2026-01-09T00:00:03Z", "received", 1, "", &mid), SIM_OK);
            assert_int_equal(sqlite3_open(db_path, &sql), SQLITE_OK);
            snprintf(q, sizeof q, "UPDATE messages SET image='%s/no-such' WHERE id=%lld", dir, (long long)mid);
            assert_int_equal(sqlite3_exec(sql, q, NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(sql);
            assert_int_equal(messenger_read_blob(client, mid, &bytes, &n, err, sizeof err), SIM_ERR);
            assert_string_equal(err, "missing");
        }
        snprintf(big, sizeof big, "%s/big.bin", dir);
        {
            FILE *f = fopen(big, "w");
            int k;
            assert_non_null(f);
            for (k = 0; k < (8 * 1024 * 1024) + 2; k++) {
                fputc('z', f);
            }
            fclose(f);
        }
        {
            sqlite3 *sql = NULL;
            char q[700];
            int64_t mid = 0;
            assert_int_equal(store_add_message(db, "+1555", "in", "big", "2026-01-09T00:00:04Z", "received", 1, "", &mid), SIM_OK);
            assert_int_equal(sqlite3_open(db_path, &sql), SQLITE_OK);
            snprintf(q, sizeof q, "UPDATE messages SET image='%s' WHERE id=%lld", big, (long long)mid);
            assert_int_equal(sqlite3_exec(sql, q, NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(sql);
            assert_int_equal(messenger_read_blob(client, mid, &bytes, &n, err, sizeof err), SIM_ERR);
            assert_string_equal(err, "too large");
        }
        {
            sqlite3 *sql = NULL;
            char q[700];
            int64_t mid = 0;
            assert_int_equal(store_add_message(db, "+1555", "in", "dir", "2026-01-09T00:00:05Z", "received", 1, "", &mid), SIM_OK);
            assert_int_equal(sqlite3_open(db_path, &sql), SQLITE_OK);
            snprintf(q, sizeof q, "UPDATE messages SET image='%s' WHERE id=%lld", dir, (long long)mid);
            assert_int_equal(sqlite3_exec(sql, q, NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(sql);
            assert_int_equal(messenger_read_blob(client, mid, &bytes, &n, err, sizeof err), SIM_ERR);
        }
        {
            sqlite3 *sql = NULL;
            char q[400];
            int64_t mid = 0;
            assert_int_equal(store_add_message(db, "+1555", "in", "none", "2026-01-09T00:00:06Z", "received", 1, "", &mid), SIM_OK);
            assert_int_equal(sqlite3_open(db_path, &sql), SQLITE_OK);
            snprintf(q, sizeof q, "UPDATE messages SET image='', audio='' WHERE id=%lld", (long long)mid);
            assert_int_equal(sqlite3_exec(sql, q, NULL, NULL, NULL), SQLITE_OK);
            sqlite3_close(sql);
            assert_int_equal(messenger_read_blob(client, mid, &bytes, &n, err, sizeof err), SIM_ERR);
            assert_string_equal(err, "missing");
        }
    }
    messenger_client_free(client);
    fake.inject[0] = '\0';
    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n");
    pump_svc(svc);
    sim_copy(fake.inject, sizeof fake.inject, "\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    pump_svc(svc);
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    session_request(modem, &req);
    pump_svc(svc);
    g_main_loop_quit(g_svc_loop);
    g_thread_join(daemon);
    memset(&other, 0, sizeof other);
    arm_platform(&io2, &other);
    io2.mono_ms = fast_now;
    io2.serial_close = count_close;
    io2.read_file = fake_read_file;
    set_key("SIM7600_NO_START", NULL);
    set_key("SIM7600_PUMP_LIMIT", NULL);
    set_key("SIM7600_FORCE_BIND_FAIL", NULL);
    set_key("SIM7600_BAD_XML", NULL);
    snprintf(cfg_path, sizeof cfg_path, "%s/config", dir);
    write_text(cfg_path, "port=/dev/ttyUSB2\nbaud=115200\n");
    g_closes = 0;
    daemon = g_thread_new("hold", run_io, &io2);
    for (i = 0; i < 200 && !messengerd_running(); i++) {
        g_usleep(10000);
    }
    assert_int_equal(messengerd_running(), 1);
    client = NULL;
    for (i = 0; i < 200; i++) {
        session_info snap;
        messenger_client *probe = messenger_client_new();
        if (messenger_client_up(probe)) {
            messenger_snapshot(probe, &snap, NULL);
            if (snap.registered) {
                client = probe;
                break;
            }
        }
        messenger_client_free(probe);
        g_usleep(20000);
    }
    assert_non_null(client);
    messenger_client_free(client);
    client = messenger_client_new();
    assert_int_equal(messenger_client_up(client), 1);
    messenger_snapshot(client, &info, NULL);
    assert_int_equal(info.registered, 1);
    assert_string_equal(other.saved_port, "/dev/ttyUSB2");
    assert_int_equal(g_closes, 0);
    messenger_client_free(client);
    memset(&fake, 0, sizeof fake);
    arm_platform(&io, &fake);
    assert_int_equal(messengerd_main_io(0, NULL, &io), 1);
    assert_int_equal(fake.saved_port[0], '\0');
    messengerd_request_stop();
    rc = g_thread_join(daemon);
    assert_int_equal(GPOINTER_TO_INT(rc), 0);
    session_free(modem);
    store_close(db);
    g_object_unref(raw);
    remove(big);
    bus_down();
    (void)blob;
    (void)image;
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_local),
        cmocka_unit_test(test_parts),
        cmocka_unit_test(test_live),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
