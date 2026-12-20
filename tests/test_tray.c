#include <gio/gio.h>
#include <stdio.h>
#include <string.h>

void tray_set_present(void (*present)(void *user), void *user);
int tray_attach(GDBusConnection *bus);
void tray_activate(void);
int tray_hides_on_close(void);
void tray_detach(void);

static int registrations;
static int presents;

static const char k_watch_xml[] =
    "<node>"
    "  <interface name='org.kde.StatusNotifierWatcher'>"
    "    <method name='RegisterStatusNotifierItem'>"
    "      <arg type='s' name='service' direction='in'/>"
    "    </method>"
    "  </interface>"
    "</node>";

static const char k_block_xml[] =
    "<node>"
    "  <interface name='org.kde.StatusNotifierItem'>"
    "    <method name='Activate'>"
    "      <arg type='i' name='x' direction='in'/>"
    "      <arg type='i' name='y' direction='in'/>"
    "    </method>"
    "  </interface>"
    "</node>";

static void on_present(void *user) {
    int *count = user;
    (*count)++;
    presents++;
}

static void on_watch(GDBusConnection *connection, const gchar *sender, const gchar *object_path,
                     const gchar *interface_name, const gchar *method_name, GVariant *parameters,
                     GDBusMethodInvocation *invocation, gpointer user_data) {
    const char *service = NULL;
    (void)connection;
    (void)sender;
    (void)object_path;
    (void)interface_name;
    (void)user_data;
    if (g_strcmp0(method_name, "RegisterStatusNotifierItem") != 0) {
        g_dbus_method_invocation_return_error_literal(invocation, G_IO_ERROR, G_IO_ERROR_FAILED, "no");
        return;
    }
    g_variant_get(parameters, "(&s)", &service);
    if (service != NULL && service[0] == ':') {
        registrations++;
    }
    g_dbus_method_invocation_return_value(invocation, NULL);
}

static const GDBusInterfaceVTable k_watch_vtable = {
    on_watch, NULL, NULL, {NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL}};

static int fail(const char *why) {
    fprintf(stderr, "tray test: %s\n", why);
    return 1;
}

static GDBusConnection *bus_open(const char *address, GError **err) {
    return g_dbus_connection_new_for_address_sync(
        address, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL,
        NULL, err);
}

static int request_watcher(GDBusConnection *bus) {
    GError *err = NULL;
    GVariant *reply;
    guint32 result = 0;
    reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                       "RequestName", g_variant_new("(su)", "org.kde.StatusNotifierWatcher", 0),
                                       G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &err);
    if (reply == NULL) {
        g_clear_error(&err);
        return 0;
    }
    g_variant_get(reply, "(u)", &result);
    g_variant_unref(reply);
    return result == 1;
}

typedef struct {
    int done;
    int ok;
    GVariant *reply;
} CallWait;

static void on_call(GObject *source, GAsyncResult *result, gpointer user) {
    CallWait *wait = user;
    GError *err = NULL;
    wait->reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &err);
    wait->ok = wait->reply != NULL;
    g_clear_error(&err);
    wait->done = 1;
}

static int call_wait(GDBusConnection *bus, const char *dest, const char *path, const char *iface, const char *name,
                     GVariant *args, const GVariantType *reply_type, GVariant **out) {
    CallWait wait;
    wait.done = 0;
    wait.ok = 0;
    wait.reply = NULL;
    g_dbus_connection_call(bus, dest, path, iface, name, args, reply_type, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, on_call,
                           &wait);
    while (!wait.done) {
        g_main_context_iteration(NULL, TRUE);
    }
    if (out != NULL) {
        *out = wait.reply;
    } else if (wait.reply != NULL) {
        g_variant_unref(wait.reply);
    }
    return wait.ok;
}

static int call_method(GDBusConnection *bus, const char *dest, const char *name, GVariant *args) {
    return call_wait(bus, dest, "/StatusNotifierItem", "org.kde.StatusNotifierItem", name, args, NULL, NULL);
}

static int prop_ok(GVariant *val, const char *key) {
    if (strcmp(key, "IconName") == 0) {
        return strcmp(g_variant_get_string(val, NULL), "phone") == 0;
    }
    if (strcmp(key, "Title") == 0 || strcmp(key, "Id") == 0 || strcmp(key, "Category") == 0 || strcmp(key, "Status") == 0) {
        const char *text = g_variant_get_string(val, NULL);
        if (strcmp(key, "Title") == 0) {
            return strcmp(text, "SIM7600 Messenger") == 0;
        }
        if (strcmp(key, "Id") == 0) {
            return strcmp(text, "sim7600-messenger") == 0;
        }
        if (strcmp(key, "Category") == 0) {
            return strcmp(text, "ApplicationStatus") == 0;
        }
        return strcmp(text, "Active") == 0;
    }
    if (strcmp(key, "WindowId") == 0) {
        return g_variant_get_int32(val) == 0;
    }
    if (strcmp(key, "ItemIsMenu") == 0) {
        return g_variant_get_boolean(val) == FALSE;
    }
    if (strcmp(key, "Menu") == 0) {
        const char *path = g_variant_get_string(val, NULL);
        return path[0] == '/' && strcmp(path, "/NO_DBUSMENU") != 0;
    }
    if (strcmp(key, "IconPixmap") == 0) {
        return g_variant_n_children(val) == 0;
    }
    if (strcmp(key, "ToolTip") == 0) {
        GVariant *icon = g_variant_get_child_value(val, 0);
        GVariant *title = g_variant_get_child_value(val, 2);
        int ok = strcmp(g_variant_get_string(icon, NULL), "phone") == 0 &&
                 strcmp(g_variant_get_string(title, NULL), "SIM7600 Messenger") == 0;
        g_variant_unref(icon);
        g_variant_unref(title);
        return ok;
    }
    return 0;
}

static int properties_match(GDBusConnection *bus, const char *dest) {
    GVariant *reply = NULL;
    GVariantIter *iter = NULL;
    const char *key;
    GVariant *val;
    int seen = 0;
    if (!call_wait(bus, dest, "/StatusNotifierItem", "org.freedesktop.DBus.Properties", "GetAll",
                   g_variant_new("(s)", "org.kde.StatusNotifierItem"), G_VARIANT_TYPE("(a{sv})"), &reply)) {
        return 0;
    }
    g_variant_get(reply, "(a{sv})", &iter);
    while (g_variant_iter_next(iter, "{sv}", &key, &val)) {
        int ok = prop_ok(val, key);
        g_free((char *)key);
        g_variant_unref(val);
        if (!ok) {
            g_variant_iter_free(iter);
            g_variant_unref(reply);
            return 0;
        }
        seen++;
    }
    g_variant_iter_free(iter);
    g_variant_unref(reply);
    return seen == 10;
}

static int menu_get_ok(GDBusConnection *bus, const char *dest) {
    GVariant *reply = NULL;
    GVariant *inner = NULL;
    const char *path;
    int ok;
    if (!call_wait(bus, dest, "/StatusNotifierItem", "org.freedesktop.DBus.Properties", "Get",
                   g_variant_new("(ss)", "org.kde.StatusNotifierItem", "Menu"), G_VARIANT_TYPE("(v)"), &reply)) {
        return 0;
    }
    g_variant_get(reply, "(v)", &inner);
    path = g_variant_get_string(inner, NULL);
    ok = path[0] == '/' && strcmp(path, "/NO_DBUSMENU") != 0 && strcmp(path, "/StatusNotifierItem/Menu") == 0;
    g_variant_unref(inner);
    g_variant_unref(reply);
    return ok;
}

static int property_set_rejected(GDBusConnection *bus, const char *dest) {
    GVariant *reply = NULL;
    if (call_wait(bus, dest, "/StatusNotifierItem", "org.freedesktop.DBus.Properties", "Set",
                  g_variant_new("(ssv)", "org.kde.StatusNotifierItem", "Title", g_variant_new_string("other")), NULL,
                  &reply)) {
        g_variant_unref(reply);
        return 0;
    }
    if (call_wait(bus, dest, "/StatusNotifierItem", "org.freedesktop.DBus.Properties", "Get",
                  g_variant_new("(ss)", "org.kde.StatusNotifierItem", "Missing"), G_VARIANT_TYPE("(v)"), &reply)) {
        g_variant_unref(reply);
        return 0;
    }
    return 1;
}

int main(void) {
    GTestDBus *dbus;
    GDBusConnection *item_bus;
    GDBusConnection *watch_bus;
    GDBusConnection *closed;
    GDBusNodeInfo *info;
    GDBusNodeInfo *block;
    GError *err = NULL;
    const char *item_name;
    guint blocker = 0;
    guint watcher = 0;
    int clicks = 0;

    tray_activate();
    tray_set_present(on_present, &clicks);
    tray_activate();
    if (clicks != 1 || presents != 1) {
        return fail("activate");
    }
    if (tray_attach(NULL) != 0 || tray_hides_on_close() != 0) {
        return fail("null bus");
    }
    tray_detach();
    if (tray_hides_on_close() != 0) {
        return fail("detach idle");
    }

    dbus = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(dbus);
    item_bus = bus_open(g_test_dbus_get_bus_address(dbus), &err);
    watch_bus = bus_open(g_test_dbus_get_bus_address(dbus), &err);
    if (item_bus == NULL || watch_bus == NULL) {
        return fail(err != NULL ? err->message : "bus");
    }
    if (tray_attach(item_bus) != 0 || tray_hides_on_close() != 0) {
        return fail("missing watcher");
    }
    if (!request_watcher(watch_bus) || tray_attach(item_bus) != 0 || tray_hides_on_close() != 0) {
        return fail("watcher without method");
    }

    info = g_dbus_node_info_new_for_xml(k_watch_xml, &err);
    block = g_dbus_node_info_new_for_xml(k_block_xml, &err);
    if (info == NULL || block == NULL) {
        return fail(err != NULL ? err->message : "xml");
    }
    blocker = g_dbus_connection_register_object(item_bus, "/StatusNotifierItem", block->interfaces[0], &k_watch_vtable, NULL,
                                                NULL, &err);
    watcher = g_dbus_connection_register_object(watch_bus, "/StatusNotifierWatcher", info->interfaces[0], &k_watch_vtable,
                                                NULL, NULL, &err);
    if (blocker == 0 || watcher == 0) {
        return fail(err != NULL ? err->message : "export");
    }
    if (tray_attach(item_bus) != 0 || tray_hides_on_close() != 0) {
        return fail("path taken");
    }
    g_dbus_connection_unregister_object(item_bus, blocker);
    g_dbus_node_info_unref(block);
    blocker = 0;
    if (tray_attach(item_bus) != 1 || tray_hides_on_close() != 1 || registrations != 1) {
        return fail("register");
    }
    if (tray_attach(NULL) != 1) {
        return fail("already registered");
    }

    item_name = g_dbus_connection_get_unique_name(item_bus);
    clicks = 0;
    if (!call_method(watch_bus, item_name, "Activate", g_variant_new("(ii)", 0, 0)) || clicks != 1) {
        return fail("dbus activate");
    }
    if (!call_method(watch_bus, item_name, "SecondaryActivate", g_variant_new("(ii)", 0, 0)) ||
        !call_method(watch_bus, item_name, "ContextMenu", g_variant_new("(ii)", 1, 1)) ||
        !call_method(watch_bus, item_name, "Scroll", g_variant_new("(is)", 1, "vertical"))) {
        return fail("other methods");
    }
    if (call_method(watch_bus, item_name, "Nope", g_variant_new("()"))) {
        return fail("unknown method");
    }
    if (!properties_match(watch_bus, item_name) || !property_set_rejected(watch_bus, item_name) ||
        !menu_get_ok(watch_bus, item_name)) {
        return fail("properties");
    }

    tray_detach();
    if (tray_hides_on_close() != 0) {
        return fail("detach");
    }
    closed = g_object_ref(item_bus);
    g_dbus_connection_close_sync(closed, NULL, NULL);
    if (tray_attach(closed) != 0 || tray_hides_on_close() != 0) {
        return fail("closed bus");
    }
    g_object_unref(closed);
    g_dbus_connection_unregister_object(watch_bus, watcher);
    g_dbus_node_info_unref(info);
    g_object_unref(item_bus);
    g_object_unref(watch_bus);
    g_test_dbus_down(dbus);
    g_object_unref(dbus);
    printf("tray click opens\n");
    return 0;
}
