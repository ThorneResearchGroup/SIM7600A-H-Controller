#include "sim7600/session.h"

#include "session_internal.h"
#include "sim7600/alloc.h"
#include "sim7600/str.h"

#include <gio/gio.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define BLOB_MAX (8 * 1024 * 1024)
#define READ_MAX 64
#define REMOTE_MAX 8
#define PCM_N 320

struct remote_slot {
    GDBusConnection *bus;
    guint reg;
    int auth;
};

static const char *k_xml =
    "<node>"
    "  <interface name='org.thorne.sim7600.Messenger'>"
    "    <method name='Request'>"
    "      <arg type='i' name='kind' direction='in'/>"
    "      <arg type='s' name='text' direction='in'/>"
    "      <arg type='s' name='extra' direction='in'/>"
    "      <arg type='s' name='name' direction='in'/>"
    "      <arg type='s' name='path' direction='in'/>"
    "      <arg type='i' name='n1' direction='in'/>"
    "      <arg type='i' name='n2' direction='in'/>"
    "      <arg type='i' name='n3' direction='in'/>"
    "      <arg type='i' name='status' direction='out'/>"
    "      <arg type='s' name='message' direction='out'/>"
    "    </method>"
    "    <method name='ReadMessages'>"
    "      <arg type='s' name='peer' direction='in'/>"
    "      <arg type='a(xsssssisss)' name='rows' direction='out'/>"
    "    </method>"
    "    <method name='ReadTail'>"
    "      <arg type='s' name='peer' direction='in'/>"
    "      <arg type='a(xsssssisss)' name='rows' direction='out'/>"
    "    </method>"
    "    <method name='ReadContacts'>"
    "      <arg type='a(ssiss)' name='rows' direction='out'/>"
    "    </method>"
    "    <method name='ReadCalls'>"
    "      <arg type='a(xsssss)' name='rows' direction='out'/>"
    "    </method>"
    "    <method name='ReadSearch'>"
    "      <arg type='a(xsssssisss)' name='rows' direction='out'/>"
    "    </method>"
    "    <method name='ReadPayload'>"
    "      <arg type='ay' name='data' direction='out'/>"
    "    </method>"
    "    <method name='ReadSocket'>"
    "      <arg type='ay' name='data' direction='out'/>"
    "    </method>"
    "    <method name='ReadBlob'>"
    "      <arg type='x' name='id' direction='in'/>"
    "      <arg type='ay' name='data' direction='out'/>"
    "    </method>"
    "    <method name='Password'>"
    "      <arg type='s' name='password' direction='in'/>"
    "      <arg type='i' name='status' direction='out'/>"
    "      <arg type='s' name='message' direction='out'/>"
    "    </method>"
    "    <method name='HasPassword'>"
    "      <arg type='b' name='has' direction='out'/>"
    "    </method>"
    "    <method name='CheckPassword'>"
    "      <arg type='s' name='password' direction='in'/>"
    "      <arg type='i' name='status' direction='out'/>"
    "      <arg type='s' name='message' direction='out'/>"
    "    </method>"
    "    <method name='Pcm'>"
    "      <arg type='ay' name='frame' direction='in'/>"
    "      <arg type='i' name='status' direction='out'/>"
    "      <arg type='s' name='message' direction='out'/>"
    "    </method>"
    "    <signal name='Pcm'>"
    "      <arg type='ay' name='frame'/>"
    "    </signal>"
    "    <signal name='Event'>"
    "      <arg type='i' name='kind'/>"
    "      <arg type='s' name='text'/>"
    "      <arg type='s' name='extra'/>"
    "      <arg type='i' name='code'/>"
    "      <arg type='i' name='n1'/>"
    "      <arg type='x' name='id'/>"
    "    </signal>"
    "    <property name='Info' type='ay' access='readwrite'/>"
    "    <property name='Unread' type='i' access='readwrite'/>"
    "    <property name='AudioRoute' type='s' access='readwrite'/>"
    "    <property name='Voicemail' type='i' access='readwrite'/>"
    "    <property name='Rev' type='u' access='readwrite'/>"
    "  </interface>"
    "</node>";

struct messenger_service {
    session *sess;
    GDBusConnection *bus;
    guint reg;
    guint owner;
    GDBusNodeInfo *info;
    char config_dir[SIM_PATH_MAX];
    struct remote_slot remotes[REMOTE_MAX];
};

int messenger_introspect_ok(const char *xml) {
    GDBusNodeInfo *info;
    if (xml == NULL || xml[0] == '\0') {
        return 0;
    }
    info = g_dbus_node_info_new_for_xml(xml, NULL);
    if (info == NULL) {
        return 0;
    }
    g_dbus_node_info_unref(info);
    return 1;
}

static GDBusConnection *open_query_bus(void) {
    const char *addr = getenv("SIM7600_BUS_ADDRESS"); /* NOLINT(concurrency-mt-unsafe): process bus */
    GError *err = NULL;
    GDBusConnection *conn;
    if (addr == NULL || addr[0] == '\0') {
        addr = getenv("DBUS_SYSTEM_BUS_ADDRESS"); /* NOLINT(concurrency-mt-unsafe): process bus */
    }
    if (addr != NULL && addr[0] != '\0') {
        conn = g_dbus_connection_new_for_address_sync(
            addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL,
            NULL, &err);
        g_clear_error(&err);
        return conn;
    }
    conn = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &err);
    g_clear_error(&err);
    return conn;
}

static int with_query(int (*fn)(GDBusConnection *conn, void *user), void *user) {
    GMainContext *ctx;
    GDBusConnection *conn;
    int rc;
    ctx = g_main_context_new();
    g_main_context_push_thread_default(ctx);
    conn = open_query_bus();
    if (conn == NULL) {
        rc = -1;
    } else {
        rc = fn(conn, user);
        g_object_unref(conn);
    }
    g_main_context_pop_thread_default(ctx);
    g_main_context_unref(ctx);
    return rc;
}

struct uid_query {
    const char *sender;
    unsigned uid;
};

static int uid_on_bus(GDBusConnection *conn, void *user) {
    struct uid_query *q = user;
    GError *err = NULL;
    GVariant *ret;
    guint32 uid = 0;
    ret = g_dbus_connection_call_sync(conn, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                      "GetConnectionUnixUser", g_variant_new("(s)", q->sender), G_VARIANT_TYPE("(u)"),
                                      G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &err);
    if (ret == NULL) {
        g_clear_error(&err);
        return -1;
    }
    g_variant_get(ret, "(u)", &uid);
    g_variant_unref(ret);
    q->uid = (unsigned)uid;
    return 0;
}

unsigned messenger_unix_uid(void *bus, const char *sender) {
    const char *force = getenv("SIM7600_ASSUME_UID"); /* NOLINT(concurrency-mt-unsafe): test override */
    struct uid_query q;
    if (force != NULL && force[0] != '\0') {
        return (unsigned)strtoul(force, NULL, 10);
    }
    if (bus == NULL || sender == NULL || sender[0] == '\0') {
        return 0;
    }
    q.sender = sender;
    q.uid = 0;
    if (with_query(uid_on_bus, &q) != 0) {
        return 0;
    }
    return q.uid;
}

static int prop_text(GDBusConnection *bus, const char *path, const char *name, int *active, char *type, size_t type_n) {
    GError *err = NULL;
    GVariant *ret;
    GVariant *inner = NULL;
    const char *got;
    ret = g_dbus_connection_call_sync(bus, "org.freedesktop.login1", path, "org.freedesktop.DBus.Properties", "Get",
                                      g_variant_new("(ss)", "org.freedesktop.login1.Session", name), G_VARIANT_TYPE("(v)"),
                                      G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &err);
    if (ret == NULL) {
        if (err != NULL) {
            g_error_free(err);
        }
        return -1;
    }
    g_variant_get(ret, "(v)", &inner);
    g_variant_unref(ret);
    if (strcmp(name, "Active") == 0) {
        if (!g_variant_is_of_type(inner, G_VARIANT_TYPE_BOOLEAN)) {
            g_variant_unref(inner);
            return -1;
        }
        *active = g_variant_get_boolean(inner) ? 1 : 0;
        g_variant_unref(inner);
        return 0;
    }
    if (!g_variant_is_of_type(inner, G_VARIANT_TYPE_STRING)) {
        g_variant_unref(inner);
        return -1;
    }
    got = g_variant_get_string(inner, NULL);
    sim_copy(type, type_n, got);
    g_variant_unref(inner);
    return 0;
}

struct seat_query {
    unsigned uid;
    int ok;
};

static int seat_on_bus(GDBusConnection *conn, void *user) {
    struct seat_query *q = user;
    GError *err = NULL;
    GVariant *ret;
    GVariant *list;
    gsize i;
    gsize n;
    ret = g_dbus_connection_call_sync(conn, "org.freedesktop.login1", "/org/freedesktop/login1",
                                      "org.freedesktop.login1.Manager", "ListSessions", NULL, G_VARIANT_TYPE("(a(susso))"),
                                      G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &err);
    if (ret == NULL) {
        g_clear_error(&err);
        return 0;
    }
    list = g_variant_get_child_value(ret, 0);
    n = g_variant_n_children(list);
    for (i = 0; i < n; i++) {
        GVariant *row = g_variant_get_child_value(list, i);
        const char *id = NULL;
        const char *user_name = NULL;
        const char *seat = NULL;
        const char *path = NULL;
        guint32 suid = 0;
        int active = 0;
        char type[32];
        int pr;
        type[0] = '\0';
        g_variant_get(row, "(&su&s&s&o)", &id, &suid, &user_name, &seat, &path);
        if (suid == q->uid) {
            pr = prop_text(conn, path, "Active", &active, type, sizeof type);
            if (pr == 0) {
                pr = prop_text(conn, path, "Type", &active, type, sizeof type);
            }
            if (pr == 0 && messenger_seat_ok(active, type, seat)) {
                q->ok = 1;
            }
        }
        g_variant_unref(row);
    }
    g_variant_unref(list);
    g_variant_unref(ret);
    return 0;
}

int messenger_logind_graphical(void *bus, unsigned uid) {
    struct seat_query q;
    if (bus == NULL) {
        return 0;
    }
    q.uid = uid;
    q.ok = 0;
    if (with_query(seat_on_bus, &q) != 0) {
        return 0;
    }
    return q.ok;
}

static int caller_ok(GDBusConnection *bus, const char *sender) {
    return messenger_uid_allowed(messenger_unix_uid(bus, sender));
}

static void finish_is(GDBusMethodInvocation *inv, int status, const char *message) {
    g_dbus_method_invocation_return_value(inv, g_variant_new("(is)", status, message != NULL ? message : ""));
}

static void finish_error(GDBusMethodInvocation *inv, const char *message) {
    g_dbus_method_invocation_return_error_literal(inv, G_IO_ERROR, G_IO_ERROR_FAILED,
                                                  message != NULL ? message : "refused");
}

static void add_message(GVariantBuilder *b, const store_message *m) {
    g_variant_builder_add(b, "(xsssssisss)", (gint64)m->id, m->peer, m->direction, m->body, m->created, m->status,
                          m->segments, m->refs, m->audio, m->image);
}

static void reply_messages(GDBusMethodInvocation *inv, const store_message *rows, int n) {
    GVariantBuilder b;
    int i;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a(xsssssisss)"));
    for (i = 0; i < n; i++) {
        add_message(&b, &rows[i]);
    }
    g_dbus_method_invocation_return_value(inv, g_variant_new("(a(xsssssisss))", &b));
}

static const char *peer_arg(GVariant *params) {
    const char *peer = NULL;
    g_variant_get(params, "(&s)", &peer);
    if (peer != NULL && peer[0] == '\0') {
        return NULL;
    }
    return peer;
}

static int read_file_bytes(const char *path, unsigned char **out, size_t *out_n, const char **err) {
    FILE *f;
    struct stat st;
    long sz;
    unsigned char *buf;
    *out = NULL;
    *out_n = 0;
    f = fopen(path, "rb");
    if (f == NULL) {
        *err = "missing";
        return -1;
    }
    memset(&st, 0, sizeof st);
    (void)fstat(fileno(f), &st);
    if (!S_ISREG(st.st_mode)) {
        fclose(f);
        *err = "missing";
        return -1;
    }
    if ((uint64_t)st.st_size > BLOB_MAX) {
        fclose(f);
        *err = "too large";
        return -1;
    }
    sz = (long)st.st_size;
    buf = g_malloc((size_t)sz + 1u);
    if (sz > 0) {
        (void)fread(buf, 1, (size_t)sz, f);
    }
    fclose(f);
    buf[sz] = 0;
    *out = buf;
    *out_n = (size_t)sz;
    return 0;
}

static int conn_remote(GDBusConnection *bus) {
    return g_object_get_data(G_OBJECT(bus), "sim-remote") != NULL;
}

static int conn_auth(GDBusConnection *bus) {
    return g_object_get_data(G_OBJECT(bus), "sim-auth") != NULL;
}

static int auth_windows(const messenger_service *svc) {
    int i;
    int n = 0;
    if (svc == NULL) {
        return 0;
    }
    for (i = 0; i < REMOTE_MAX; i++) {
        if (svc->remotes[i].bus != NULL && svc->remotes[i].auth) {
            n++;
        }
    }
    return n;
}

static void on_remote_closed(GDBusConnection *bus, gboolean remote_peer, GError *error, gpointer user) {
    messenger_service *svc = user;
    int i;
    (void)remote_peer;
    (void)error;
    for (i = 0; i < REMOTE_MAX; i++) {
        if (svc->remotes[i].bus == bus) {
            g_dbus_connection_unregister_object(bus, svc->remotes[i].reg);
            g_object_unref(bus);
            svc->remotes[i].bus = NULL;
            svc->remotes[i].reg = 0;
            svc->remotes[i].auth = 0;
        }
    }
}

static void drop_remotes(messenger_service *svc) {
    int i;
    for (i = 0; i < REMOTE_MAX; i++) {
        GDBusConnection *bus = svc->remotes[i].bus;
        guint reg = svc->remotes[i].reg;
        svc->remotes[i].bus = NULL;
        svc->remotes[i].reg = 0;
        svc->remotes[i].auth = 0;
        if (bus == NULL) {
            continue;
        }
        g_dbus_connection_unregister_object(bus, reg);
        g_dbus_connection_close_sync(bus, NULL, NULL);
        g_object_unref(bus);
    }
}

static void mark_auth(messenger_service *svc, GDBusConnection *bus) {
    int i;
    g_object_set_data(G_OBJECT(bus), "sim-auth", GINT_TO_POINTER(1));
    for (i = 0; i < REMOTE_MAX; i++) {
        if (svc->remotes[i].bus == bus) {
            svc->remotes[i].auth = 1;
        }
    }
}

static void emit_down(session *s, const void *frame, size_t n) {
    GDBusConnection *bus = call_owner_conn(s);
    GVariant *ay;
    if (bus == NULL) {
        return;
    }
    ay = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, frame, n, 1);
    (void)g_dbus_connection_emit_signal(bus, NULL, MESSENGER_BUS_PATH, MESSENGER_BUS_IFACE, "Pcm", g_variant_new("(@ay)", ay),
                                       NULL);
}

static void emit_event(GDBusConnection *bus, const session_event *ev) {
    if (bus == NULL) {
        return;
    }
    (void)g_dbus_connection_emit_signal(bus, NULL, MESSENGER_BUS_PATH, MESSENGER_BUS_IFACE, "Event",
                                        g_variant_new("(issiix)", ev->kind, ev->text, ev->extra, ev->code, ev->n1, (gint64)ev->id),
                                        NULL);
}

static void on_password(messenger_service *svc, GDBusConnection *bus, GVariant *params, GDBusMethodInvocation *inv) {
    const char *password = "";
    int saved;
    g_variant_get(params, "(&s)", &password);
    if (!conn_remote(bus)) {
        if (password[0] == '\0') {
            finish_is(inv, SIM_OK, "");
            return;
        }
        saved = remote_gate_save(svc->config_dir, password);
        if (saved > 0) {
            drop_remotes(svc);
            remote_listen_boot(svc, svc->config_dir);
        }
        finish_is(inv, SIM_OK, "");
        return;
    }
    if (remote_gate_check(svc->config_dir, password)) {
        mark_auth(svc, bus);
        finish_is(inv, SIM_OK, "");
        return;
    }
    finish_is(inv, SIM_DENIED, "refused");
}

/* A TLS peer is refused here. The account file is not read or written. */
static void on_has_password(messenger_service *svc, GDBusConnection *bus, GDBusMethodInvocation *inv) {
    gboolean has;
    if (conn_remote(bus)) {
        finish_error(inv, "refused");
        return;
    }
    has = remote_gate_has(svc->config_dir) ? TRUE : FALSE;
    g_dbus_method_invocation_return_value(inv, g_variant_new("(b)", has));
}

static void on_check_password(messenger_service *svc, GDBusConnection *bus, GVariant *params, GDBusMethodInvocation *inv) {
    const char *password = "";
    if (conn_remote(bus)) {
        finish_is(inv, SIM_DENIED, "refused");
        return;
    }
    g_variant_get(params, "(&s)", &password);
    if (remote_gate_check(svc->config_dir, password)) {
        finish_is(inv, SIM_OK, "");
        return;
    }
    finish_is(inv, SIM_DENIED, "refused");
}

static void on_pcm_method(messenger_service *svc, GDBusConnection *bus, GVariant *params, GDBusMethodInvocation *inv) {
    GVariant *ay = NULL;
    gsize n = 0;
    const guchar *bytes = NULL;
    if (!conn_remote(bus)) {
        finish_is(inv, SIM_DENIED, "refused");
        return;
    }
    if (call_owner_conn(svc->sess) != (void *)bus) {
        finish_is(inv, SIM_DENIED, "refused");
        return;
    }
    g_variant_get(params, "(@ay)", &ay);
    bytes = g_variant_get_fixed_array(ay, &n, 1);
    if (!call_owner_push_up(svc->sess, bytes, n)) {
        g_variant_unref(ay);
        finish_is(inv, SIM_DENIED, "refused");
        return;
    }
    g_variant_unref(ay);
    finish_is(inv, SIM_OK, "");
}

static void on_request(messenger_service *svc, GDBusConnection *bus, const char *sender, GVariant *params,
                       GDBusMethodInvocation *inv) {
    sim_request req;
    gint kind = 0;
    gint n1 = 0;
    gint n2 = 0;
    gint n3 = 0;
    const char *text = "";
    const char *extra = "";
    const char *name = "";
    const char *path = "";
    unsigned uid = 0;
    int remote;
    memset(&req, 0, sizeof req);
    g_variant_get(params, "(i&s&s&s&siii)", &kind, &text, &extra, &name, &path, &n1, &n2, &n3);
    remote = conn_remote(bus);
    if (!remote) {
        uid = messenger_unix_uid(bus, sender);
        if (!messenger_uid_allowed(uid)) {
            finish_is(inv, SIM_DENIED, "refused");
            return;
        }
    }
    req.kind = (int)kind;
    sim_copy(req.text, sizeof req.text, text);
    sim_copy(req.extra, sizeof req.extra, extra);
    sim_copy(req.name, sizeof req.name, name);
    sim_copy(req.path, sizeof req.path, path);
    req.n1 = (int)n1;
    req.n2 = (int)n2;
    req.n3 = (int)n3;
    if (req.kind == REQ_MANUAL) {
        char buf[64];
        sim_status st = manual_family(req.text, req.extra, req.n1, buf, sizeof buf);
        finish_is(inv, (int)st, buf);
        return;
    }
    if (!remote && messenger_needs_seat(req.kind) && !messenger_logind_graphical(bus, uid)) {
        finish_is(inv, SIM_DENIED, MESSENGER_SEAT_DENY);
        return;
    }
    if (!call_owner_allows(svc->sess, bus, remote, auth_windows(svc) > 0, req.kind, svc->sess->info.call_state,
                           svc->sess->info.call_answered)) {
        finish_is(inv, SIM_DENIED, "refused");
        return;
    }
    if (remote && req.kind == REQ_DIAL && svc->sess->info.call_state == 0) {
        call_owner_claim(svc->sess, bus, 1);
    } else if (remote && (req.kind == REQ_ANSWER || req.kind == REQ_VOICEMAIL)) {
        call_owner_claim(svc->sess, bus, 1);
    } else if (!remote && req.kind == REQ_DIAL) {
        call_owner_claim(svc->sess, NULL, 0);
    }
    finish_is(inv, (int)session_request(svc->sess, &req), "");
}

static void on_blob(messenger_service *svc, GDBusConnection *bus, const char *sender, GVariant *params,
                    GDBusMethodInvocation *inv) {
    gint64 id = 0;
    store_message msg;
    const char *path = NULL;
    unsigned char *data = NULL;
    size_t n = 0;
    const char *err = "missing";
    unsigned uid = 0;
    int remote;
    g_variant_get(params, "(x)", &id);
    remote = conn_remote(bus);
    if (!remote) {
        uid = messenger_unix_uid(bus, sender);
        if (!messenger_uid_allowed(uid)) {
            finish_error(inv, "refused");
            return;
        }
    }
    if (store_message_by_id(session_db(svc->sess), (int64_t)id, &msg) != SIM_OK) {
        finish_error(inv, "missing");
        return;
    }
    if (msg.image[0] != '\0') {
        path = msg.image;
    } else if (msg.audio[0] != '\0') {
        if (!remote && !messenger_logind_graphical(bus, uid)) {
            finish_error(inv, MESSENGER_SEAT_DENY);
            return;
        }
        path = msg.audio;
    } else {
        finish_error(inv, "missing");
        return;
    }
    if (read_file_bytes(path, &data, &n, &err) != 0) {
        finish_error(inv, err);
        return;
    }
    g_dbus_method_invocation_return_value(inv, g_variant_new("(@ay)", g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, data, n, 1)));
    g_free(data);
}

static void on_method(GDBusConnection *connection, const gchar *sender, const gchar *object_path, const gchar *interface_name,
                      const gchar *method_name, GVariant *parameters, GDBusMethodInvocation *invocation, gpointer user_data) {
    messenger_service *svc = user_data;
    (void)object_path;
    (void)interface_name;
    if (strcmp(method_name, "Password") == 0) {
        on_password(svc, connection, parameters, invocation);
        return;
    }
    if (conn_remote(connection) && !conn_auth(connection)) {
        finish_error(invocation, "refused");
        return;
    }
    if (!conn_remote(connection) && !caller_ok(connection, sender) && strcmp(method_name, "Request") != 0 &&
        strcmp(method_name, "ReadBlob") != 0) {
        finish_error(invocation, "refused");
        return;
    }
    if (strcmp(method_name, "HasPassword") == 0) {
        on_has_password(svc, connection, invocation);
        return;
    }
    if (strcmp(method_name, "CheckPassword") == 0) {
        on_check_password(svc, connection, parameters, invocation);
        return;
    }
    if (strcmp(method_name, "Pcm") == 0) {
        on_pcm_method(svc, connection, parameters, invocation);
        return;
    }
    if (strcmp(method_name, "Request") == 0) {
        on_request(svc, connection, sender, parameters, invocation);
    } else if (strcmp(method_name, "ReadMessages") == 0) {
        store_message *rows = sim_alloc(sizeof(*rows) * READ_MAX);
        int n;
        if (rows == NULL) {
            finish_error(invocation, "read failed");
            return;
        }
        n = session_messages(svc->sess, peer_arg(parameters), rows, READ_MAX);
        if (n < 0) {
            sim_free(rows);
            finish_error(invocation, "read failed");
            return;
        }
        reply_messages(invocation, rows, n);
        sim_free(rows);
    } else if (strcmp(method_name, "ReadTail") == 0) {
        store_message *rows = sim_alloc(sizeof(*rows) * READ_MAX);
        int n;
        if (rows == NULL) {
            finish_error(invocation, "read failed");
            return;
        }
        n = store_messages_tail(session_db(svc->sess), peer_arg(parameters), rows, READ_MAX);
        if (n < 0) {
            sim_free(rows);
            finish_error(invocation, "read failed");
            return;
        }
        reply_messages(invocation, rows, n);
        sim_free(rows);
    } else if (strcmp(method_name, "ReadContacts") == 0) {
        store_contact *rows = sim_alloc(sizeof(*rows) * READ_MAX);
        GVariantBuilder b;
        int n;
        int i;
        if (rows == NULL) {
            finish_error(invocation, "read failed");
            return;
        }
        n = session_contacts(svc->sess, rows, READ_MAX);
        if (n < 0) {
            sim_free(rows);
            finish_error(invocation, "read failed");
            return;
        }
        g_variant_builder_init(&b, G_VARIANT_TYPE("a(ssiss)"));
        for (i = 0; i < n; i++) {
            g_variant_builder_add(&b, "(ssiss)", rows[i].number, rows[i].name, rows[i].unread, rows[i].preview, rows[i].updated);
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(a(ssiss))", &b));
        sim_free(rows);
    } else if (strcmp(method_name, "ReadCalls") == 0) {
        store_call *rows = sim_alloc(sizeof(*rows) * READ_MAX);
        GVariantBuilder b;
        int n;
        int i;
        if (rows == NULL) {
            finish_error(invocation, "read failed");
            return;
        }
        n = session_calls(svc->sess, rows, READ_MAX);
        if (n < 0) {
            sim_free(rows);
            finish_error(invocation, "read failed");
            return;
        }
        g_variant_builder_init(&b, G_VARIANT_TYPE("a(xsssss)"));
        for (i = 0; i < n; i++) {
            g_variant_builder_add(&b, "(xsssss)", (gint64)rows[i].id, rows[i].peer, rows[i].direction, rows[i].result,
                                  rows[i].started, rows[i].ended);
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(a(xsssss))", &b));
        sim_free(rows);
    } else if (strcmp(method_name, "ReadSearch") == 0) {
        store_message *rows = sim_alloc(sizeof(*rows) * READ_MAX);
        int n;
        if (rows == NULL) {
            finish_error(invocation, "read failed");
            return;
        }
        n = session_search_results(svc->sess, rows, READ_MAX);
        if (n < 0) {
            sim_free(rows);
            finish_error(invocation, "off");
            return;
        }
        reply_messages(invocation, rows, n);
        sim_free(rows);
    } else if (strcmp(method_name, "ReadPayload") == 0) {
        size_t n = 0;
        const char *p = session_payload(svc->sess, &n);
        g_dbus_method_invocation_return_value(
            invocation, g_variant_new("(@ay)", g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, p, n, 1)));
    } else if (strcmp(method_name, "ReadSocket") == 0) {
        size_t n = 0;
        const char *p = session_socket_log(svc->sess, &n);
        g_dbus_method_invocation_return_value(
            invocation, g_variant_new("(@ay)", g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, p, n, 1)));
    } else {
        on_blob(svc, connection, sender, parameters, invocation);
    }
}

static GVariant *on_get(GDBusConnection *connection, const gchar *sender, const gchar *object_path, const gchar *interface_name,
                        const gchar *property_name, GError **error, gpointer user_data) {
    messenger_service *svc = user_data;
    (void)object_path;
    (void)interface_name;
    if (conn_remote(connection)) {
        if (!conn_auth(connection)) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "refused");
            return NULL;
        }
    } else if (!caller_ok(connection, sender)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "refused");
        return NULL;
    }
    if (strcmp(property_name, "Info") == 0) {
        session_info info;
        session_info_copy(svc->sess, &info);
        info.remote_windows = auth_windows(svc);
        return g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, &info, sizeof info, 1);
    }
    if (strcmp(property_name, "Unread") == 0) {
        store_contact rows[32];
        int n = session_contacts(svc->sess, rows, 32);
        int unread = 0;
        int i;
        if (n > 0) {
            for (i = 0; i < n; i++) {
                unread += rows[i].unread;
            }
        }
        return g_variant_new_int32(unread);
    }
    if (strcmp(property_name, "AudioRoute") == 0) {
        return g_variant_new_string(svc->sess->cfg.audio_pi ? "pi" : "hat");
    }
    if (strcmp(property_name, "Voicemail") == 0) {
        return g_variant_new_int32(svc->sess->vm_on);
    }
    return g_variant_new_uint32(session_rev(svc->sess));
}

static gboolean on_set(GDBusConnection *connection, const gchar *sender, const gchar *object_path, const gchar *interface_name,
                       const gchar *property_name, GVariant *value, GError **error, gpointer user_data) {
    (void)connection;
    (void)sender;
    (void)object_path;
    (void)interface_name;
    (void)property_name;
    (void)value;
    (void)user_data;
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "read-only");
    return FALSE;
}

static const GDBusInterfaceVTable k_vtable = {on_method, on_get, on_set, {NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL}};

messenger_service *messenger_service_new(session *sess) {
    messenger_service *svc;
    if (sess == NULL) {
        return NULL;
    }
    svc = sim_alloc(sizeof *svc);
    if (svc == NULL) {
        return NULL;
    }
    svc->sess = sess;
    return svc;
}

void messenger_service_free(messenger_service *svc) {
    if (svc == NULL) {
        return;
    }
    if (svc->reg != 0 && svc->bus != NULL) {
        g_dbus_connection_unregister_object(svc->bus, svc->reg);
    }
    if (svc->owner != 0) {
        g_bus_unown_name(svc->owner);
    }
    if (svc->info != NULL) {
        g_dbus_node_info_unref(svc->info);
    }
    drop_remotes(svc);
    sim_free(svc);
}

int messenger_service_bind(messenger_service *svc, void *bus) {
    const char *force = getenv("SIM7600_FORCE_BIND_FAIL"); /* NOLINT(concurrency-mt-unsafe): test hook */
    GError *err = NULL;
    if (svc == NULL || bus == NULL) {
        return -1;
    }
    if (svc->reg != 0) {
        return -1;
    }
    if (force != NULL && force[0] != '\0') {
        return -1;
    }
    svc->bus = bus;
    {
        const char *bad = getenv("SIM7600_BAD_XML"); /* NOLINT(concurrency-mt-unsafe): test hook */
        const char *xml = k_xml;
        if (bad != NULL && bad[0] != '\0') {
            xml = bad;
        }
        svc->info = g_dbus_node_info_new_for_xml(xml, &err);
    }
    if (svc->info == NULL) {
        g_clear_error(&err);
        return -1;
    }
    svc->owner = g_bus_own_name_on_connection(svc->bus, MESSENGER_BUS_NAME, G_BUS_NAME_OWNER_FLAGS_NONE, NULL, NULL, NULL, NULL);
    svc->reg = g_dbus_connection_register_object(svc->bus, MESSENGER_BUS_PATH, svc->info->interfaces[0], &k_vtable, svc, NULL, &err);
    if (svc->reg == 0) {
        g_clear_error(&err);
        return -1;
    }
    call_owner_set_down(emit_down);
    return 0;
}

void messenger_service_set_config(messenger_service *svc, const char *dir) {
    if (svc == NULL) {
        return;
    }
    sim_copy(svc->config_dir, sizeof svc->config_dir, dir);
}

int messenger_service_add_remote(messenger_service *svc, void *bus) {
    GDBusConnection *conn = bus;
    GError *err = NULL;
    int i;
    guint reg;
    if (svc == NULL || conn == NULL || svc->info == NULL) {
        return -1;
    }
    for (i = 0; i < REMOTE_MAX; i++) {
        if (svc->remotes[i].bus == NULL) {
            break;
        }
    }
    if (i >= REMOTE_MAX) {
        return -1;
    }
    g_object_set_data(G_OBJECT(conn), "sim-remote", GINT_TO_POINTER(1));
    reg = g_dbus_connection_register_object(conn, MESSENGER_BUS_PATH, svc->info->interfaces[0], &k_vtable, svc, NULL, &err);
    if (reg == 0) {
        g_clear_error(&err);
        return -1;
    }
    g_object_ref(conn);
    svc->remotes[i].bus = conn;
    svc->remotes[i].reg = reg;
    svc->remotes[i].auth = 0;
    g_signal_connect(conn, "closed", G_CALLBACK(on_remote_closed), svc);
    return 0;
}

void *messenger_service_remote_bus(messenger_service *svc, int index) {
    if (svc == NULL || index < 0 || index >= REMOTE_MAX) {
        return NULL;
    }
    return svc->remotes[index].bus;
}

int messenger_service_remote_windows(messenger_service *svc) {
    return auth_windows(svc);
}

void messenger_service_pump(messenger_service *svc) {
    int i;
    if (svc == NULL) {
        return;
    }
    for (i = 0; i < 4; i++) {
        session_event ev;
        int rc = session_poll(svc->sess, &ev);
        if (rc != 1) {
            break;
        }
        if (ev.kind == EV_CALL && ev.n1 == 1) {
            if (auth_windows(svc) == 0) {
                alerts_play(1);
            }
        } else if (ev.kind == EV_NOTIFY) {
            alerts_play(2);
        }
        emit_event(svc->bus, &ev);
        {
            int slot;
            for (slot = 0; slot < REMOTE_MAX; slot++) {
                if (svc->remotes[slot].bus != NULL && svc->remotes[slot].auth) {
                    emit_event(svc->remotes[slot].bus, &ev);
                }
            }
        }
    }
}

void *messenger_bus_open(void) {
    const char *addr = getenv("SIM7600_BUS_ADDRESS"); /* NOLINT(concurrency-mt-unsafe): process bus */
    GError *err = NULL;
    GDBusConnection *bus;
    if (addr != NULL && addr[0] != '\0') {
        bus = g_dbus_connection_new_for_address_sync(addr,
                                                    G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
                                                    NULL, NULL, &err);
        g_clear_error(&err);
        return bus;
    }
    bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &err);
    g_clear_error(&err);
    return bus;
}
