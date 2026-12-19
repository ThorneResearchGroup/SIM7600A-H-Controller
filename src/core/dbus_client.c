#include "sim7600/session.h"

#include "sim7600/alloc.h"
#include "sim7600/str.h"

#include <gio/gio.h>
#include <string.h>

#define CLIENT_Q 8

struct messenger_client {
    GDBusConnection *bus;
    guint sub;
    int up;
    session_event q[CLIENT_Q];
    int head;
    int n;
    char error[160];
};

static void on_signal(GDBusConnection *connection, const gchar *sender, const gchar *object_path, const gchar *interface_name,
                      const gchar *signal_name, GVariant *parameters, gpointer user_data) {
    messenger_client *c = user_data;
    session_event ev;
    const char *text = "";
    const char *extra = "";
    (void)connection;
    (void)sender;
    (void)object_path;
    (void)interface_name;
    (void)signal_name;
    memset(&ev, 0, sizeof ev);
    if (parameters != NULL) {
        g_variant_get(parameters, "(i&s&siiix)", &ev.kind, &text, &extra, &ev.code, &ev.n1, &ev.id);
        sim_copy(ev.text, sizeof ev.text, text);
        sim_copy(ev.extra, sizeof ev.extra, extra);
    }
    if (c->n == CLIENT_Q) {
        c->head = (c->head + 1) % CLIENT_Q;
        c->n--;
    }
    c->q[(c->head + c->n) % CLIENT_Q] = ev;
    c->n++;
}

messenger_client *messenger_client_new(void) {
    messenger_client *c = sim_alloc(sizeof *c);
    GError *err = NULL;
    GVariant *owned = NULL;
    gboolean has = FALSE;
    if (c == NULL) {
        return NULL;
    }
    sim_copy(c->error, sizeof c->error, MESSENGER_DOWN);
    c->bus = messenger_bus_open();
    if (c->bus == NULL) {
        return c;
    }
    owned = g_dbus_connection_call_sync(c->bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                        "NameHasOwner", g_variant_new("(s)", MESSENGER_BUS_NAME), G_VARIANT_TYPE("(b)"),
                                        G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &err);
    if (owned != NULL) {
        g_variant_get(owned, "(b)", &has);
        g_variant_unref(owned);
        c->up = has ? 1 : 0;
    }
    if (err != NULL) {
        g_error_free(err);
        c->up = 0;
    }
    if (c->up) {
        sim_copy(c->error, sizeof c->error, "");
    }
    c->sub = g_dbus_connection_signal_subscribe(c->bus, MESSENGER_BUS_NAME, MESSENGER_BUS_IFACE, "Event", MESSENGER_BUS_PATH,
                                                NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_signal, c, NULL);
    return c;
}

void messenger_client_free(messenger_client *c) {
    if (c == NULL) {
        return;
    }
    if (c->bus != NULL && c->sub != 0) {
        g_dbus_connection_signal_unsubscribe(c->bus, c->sub);
    }
    if (c->bus != NULL) {
        g_object_unref(c->bus);
    }
    sim_free(c);
}

int messenger_client_up(messenger_client *c) {
    if (c == NULL) {
        return 0;
    }
    return c->up;
}

static GVariant *call_method(messenger_client *c, const char *method, GVariant *args, const GVariantType *reply, char *err,
                             size_t err_n) {
    GError *gerr = NULL;
    GVariant *ret;
    if (c == NULL || !c->up || c->bus == NULL) {
        if (err != NULL && err_n > 0) {
            sim_copy(err, err_n, MESSENGER_DOWN);
        }
        if (args != NULL) {
            g_variant_unref(args);
        }
        return NULL;
    }
    ret = g_dbus_connection_call_sync(c->bus, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, MESSENGER_BUS_IFACE, method, args,
                                      reply, G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &gerr);
    if (ret == NULL) {
        if (err != NULL && err_n > 0) {
            const char *text = "read failed";
            const char *mark;
            if (gerr != NULL && gerr->message != NULL) {
                text = gerr->message;
                mark = strrchr(text, ':');
                if (mark != NULL && mark[1] == ' ') {
                    text = mark + 2;
                }
            }
            sim_copy(err, err_n, text);
        }
        if (gerr != NULL) {
            g_error_free(gerr);
        }
    }
    return ret;
}

sim_status messenger_request(messenger_client *c, const sim_request *req, char *err, size_t err_n) {
    GVariant *ret;
    gint status = SIM_ERR;
    const char *message = "";
    if (req == NULL) {
        if (err != NULL && err_n > 0) {
            sim_copy(err, err_n, "refused");
        }
        return SIM_ERR;
    }
    ret = call_method(c, "Request",
                      g_variant_new("(issssiii)", req->kind, req->text, req->extra, req->name, req->path, req->n1, req->n2, req->n3),
                      G_VARIANT_TYPE("(is)"), err, err_n);
    if (ret == NULL) {
        return SIM_ERR;
    }
    g_variant_get(ret, "(i&s)", &status, &message);
    if (err != NULL && err_n > 0) {
        sim_copy(err, err_n, message);
    }
    g_variant_unref(ret);
    return (sim_status)status;
}

int messenger_poll(messenger_client *c, session_event *ev) {
    if (c == NULL || ev == NULL) {
        return 0;
    }
    if (c->bus != NULL) {
        while (g_main_context_pending(NULL)) {
            g_main_context_iteration(NULL, FALSE);
        }
    }
    if (c->n <= 0) {
        return 0;
    }
    *ev = c->q[c->head];
    c->head = (c->head + 1) % CLIENT_Q;
    c->n--;
    return 1;
}

static GVariant *get_prop(messenger_client *c, const char *name, const GVariantType *type) {
    GError *err = NULL;
    GVariant *ret;
    if (c == NULL || !c->up || c->bus == NULL) {
        return NULL;
    }
    ret = g_dbus_connection_call_sync(c->bus, MESSENGER_BUS_NAME, MESSENGER_BUS_PATH, "org.freedesktop.DBus.Properties", "Get",
                                      g_variant_new("(ss)", MESSENGER_BUS_IFACE, name), G_VARIANT_TYPE("(v)"),
                                      G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &err);
    if (ret == NULL) {
        if (err != NULL) {
            g_error_free(err);
        }
        return NULL;
    }
    (void)type;
    return ret;
}

void messenger_snapshot(messenger_client *c, session_info *info, unsigned *rev) {
    GVariant *ret;
    GVariant *inner = NULL;
    gsize n = 0;
    if (info != NULL) {
        memset(info, 0, sizeof *info);
    }
    if (rev != NULL) {
        *rev = 0;
    }
    if (c == NULL || !c->up) {
        if (info != NULL) {
            sim_copy(info->error, sizeof info->error, c != NULL ? c->error : MESSENGER_DOWN);
        }
        return;
    }
    ret = get_prop(c, "Info", G_VARIANT_TYPE("ay"));
    if (ret != NULL && info != NULL) {
        const guchar *bytes;
        g_variant_get(ret, "(v)", &inner);
        if (inner != NULL && g_variant_is_of_type(inner, G_VARIANT_TYPE_BYTESTRING)) {
            bytes = g_variant_get_fixed_array(inner, &n, 1);
            if (bytes != NULL && n == sizeof *info) {
                memcpy(info, bytes, sizeof *info);
            }
        } else if (inner != NULL) {
            g_variant_unref(inner);
            inner = NULL;
        }
        if (inner != NULL) {
            g_variant_unref(inner);
        }
        g_variant_unref(ret);
    } else if (ret != NULL) {
        g_variant_unref(ret);
    }
    ret = get_prop(c, "Rev", G_VARIANT_TYPE("u"));
    if (ret != NULL) {
        guint32 value = 0;
        inner = NULL;
        g_variant_get(ret, "(v)", &inner);
        if (inner != NULL && g_variant_is_of_type(inner, G_VARIANT_TYPE_UINT32) && rev != NULL) {
            value = g_variant_get_uint32(inner);
            *rev = value;
        }
        if (inner != NULL) {
            g_variant_unref(inner);
        }
        g_variant_unref(ret);
    }
}

static int copy_messages(GVariant *ret, store_message *out, int max) {
    GVariant *arr;
    gsize i;
    gsize n;
    int count = 0;
    arr = g_variant_get_child_value(ret, 0);
    n = g_variant_n_children(arr);
    for (i = 0; i < n && count < max; i++) {
        GVariant *row = g_variant_get_child_value(arr, i);
        gint64 id = 0;
        const char *peer = "";
        const char *direction = "";
        const char *body = "";
        const char *created = "";
        const char *status = "";
        gint segments = 0;
        const char *refs = "";
        const char *audio = "";
        const char *image = "";
        g_variant_get(row, "(x&s&s&s&s&si&s&s&s)", &id, &peer, &direction, &body, &created, &status, &segments, &refs, &audio,
                      &image);
        memset(&out[count], 0, sizeof out[count]);
        out[count].id = (int64_t)id;
        sim_copy(out[count].peer, sizeof out[count].peer, peer);
        sim_copy(out[count].direction, sizeof out[count].direction, direction);
        sim_copy(out[count].body, sizeof out[count].body, body);
        sim_copy(out[count].created, sizeof out[count].created, created);
        sim_copy(out[count].status, sizeof out[count].status, status);
        out[count].segments = (int)segments;
        sim_copy(out[count].refs, sizeof out[count].refs, refs);
        sim_copy(out[count].audio, sizeof out[count].audio, audio);
        sim_copy(out[count].image, sizeof out[count].image, image);
        count++;
        g_variant_unref(row);
    }
    g_variant_unref(arr);
    return count;
}

static int read_rows(messenger_client *c, const char *method, GVariant *args, const GVariantType *reply, store_message *out, int max) {
    GVariant *ret;
    int n;
    if (out == NULL || max <= 0) {
        if (args != NULL) {
            g_variant_unref(args);
        }
        return -1;
    }
    ret = call_method(c, method, args, reply, NULL, 0);
    if (ret == NULL) {
        return -1;
    }
    n = copy_messages(ret, out, max);
    g_variant_unref(ret);
    return n;
}

int messenger_messages(messenger_client *c, const char *peer, store_message *out, int max) {
    return read_rows(c, "ReadMessages", g_variant_new("(s)", peer != NULL ? peer : ""), G_VARIANT_TYPE("(a(xsssssisss))"), out,
                     max);
}

int messenger_messages_tail(messenger_client *c, const char *peer, store_message *out, int max) {
    return read_rows(c, "ReadTail", g_variant_new("(s)", peer != NULL ? peer : ""), G_VARIANT_TYPE("(a(xsssssisss))"), out, max);
}

int messenger_search(messenger_client *c, store_message *out, int max) {
    return read_rows(c, "ReadSearch", NULL, G_VARIANT_TYPE("(a(xsssssisss))"), out, max);
}

int messenger_contacts(messenger_client *c, store_contact *out, int max) {
    GVariant *ret;
    GVariant *arr;
    gsize i;
    gsize n;
    int count = 0;
    if (out == NULL || max <= 0) {
        return -1;
    }
    ret = call_method(c, "ReadContacts", NULL, G_VARIANT_TYPE("(a(ssiss))"), NULL, 0);
    if (ret == NULL) {
        return -1;
    }
    arr = g_variant_get_child_value(ret, 0);
    n = g_variant_n_children(arr);
    for (i = 0; i < n && count < max; i++) {
        GVariant *row = g_variant_get_child_value(arr, i);
        const char *number = "";
        const char *name = "";
        gint unread = 0;
        const char *preview = "";
        const char *updated = "";
        g_variant_get(row, "(&s&si&s&s)", &number, &name, &unread, &preview, &updated);
        memset(&out[count], 0, sizeof out[count]);
        sim_copy(out[count].number, sizeof out[count].number, number);
        sim_copy(out[count].name, sizeof out[count].name, name);
        out[count].unread = (int)unread;
        sim_copy(out[count].preview, sizeof out[count].preview, preview);
        sim_copy(out[count].updated, sizeof out[count].updated, updated);
        count++;
        g_variant_unref(row);
    }
    g_variant_unref(arr);
    g_variant_unref(ret);
    return count;
}

int messenger_calls(messenger_client *c, store_call *out, int max) {
    GVariant *ret;
    GVariant *arr;
    gsize i;
    gsize n;
    int count = 0;
    if (out == NULL || max <= 0) {
        return -1;
    }
    ret = call_method(c, "ReadCalls", NULL, G_VARIANT_TYPE("(a(xsssss))"), NULL, 0);
    if (ret == NULL) {
        return -1;
    }
    arr = g_variant_get_child_value(ret, 0);
    n = g_variant_n_children(arr);
    for (i = 0; i < n && count < max; i++) {
        GVariant *row = g_variant_get_child_value(arr, i);
        gint64 id = 0;
        const char *peer = "";
        const char *direction = "";
        const char *result = "";
        const char *started = "";
        const char *ended = "";
        g_variant_get(row, "(x&s&s&s&s&s)", &id, &peer, &direction, &result, &started, &ended);
        memset(&out[count], 0, sizeof out[count]);
        out[count].id = (int64_t)id;
        sim_copy(out[count].peer, sizeof out[count].peer, peer);
        sim_copy(out[count].direction, sizeof out[count].direction, direction);
        sim_copy(out[count].result, sizeof out[count].result, result);
        sim_copy(out[count].started, sizeof out[count].started, started);
        sim_copy(out[count].ended, sizeof out[count].ended, ended);
        count++;
        g_variant_unref(row);
    }
    g_variant_unref(arr);
    g_variant_unref(ret);
    return count;
}

static sim_status read_bytes(messenger_client *c, const char *method, GVariant *args, char **data, size_t *len, char *err,
                             size_t err_n) {
    GVariant *ret;
    GVariant *arr;
    gsize n = 0;
    const guchar *bytes;
    if (data != NULL) {
        *data = NULL;
    }
    if (len != NULL) {
        *len = 0;
    }
    ret = call_method(c, method, args, G_VARIANT_TYPE("(ay)"), err, err_n);
    if (ret == NULL) {
        return SIM_ERR;
    }
    arr = g_variant_get_child_value(ret, 0);
    bytes = g_variant_get_fixed_array(arr, &n, 1);
    if (data != NULL) {
        *data = g_malloc(n + 1u);
        if (n > 0 && bytes != NULL) {
            memcpy(*data, bytes, n);
        }
        (*data)[n] = '\0';
    }
    if (len != NULL) {
        *len = n;
    }
    g_variant_unref(arr);
    g_variant_unref(ret);
    return SIM_OK;
}

sim_status messenger_payload(messenger_client *c, char **data, size_t *len) {
    return read_bytes(c, "ReadPayload", NULL, data, len, NULL, 0);
}

sim_status messenger_socket_log(messenger_client *c, char **data, size_t *len) {
    return read_bytes(c, "ReadSocket", NULL, data, len, NULL, 0);
}

sim_status messenger_read_blob(messenger_client *c, int64_t id, unsigned char **data, size_t *len, char *err, size_t err_n) {
    char *raw = NULL;
    size_t n = 0;
    sim_status st = read_bytes(c, "ReadBlob", g_variant_new("(x)", (gint64)id), &raw, &n, err, err_n);
    if (st != SIM_OK) {
        return st;
    }
    if (data != NULL) {
        *data = (unsigned char *)raw;
    } else {
        g_free(raw);
    }
    if (len != NULL) {
        *len = n;
    }
    return SIM_OK;
}
