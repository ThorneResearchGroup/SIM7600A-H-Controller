#include <gio/gio.h>
#include <string.h>

/* Ubuntu AppIndicators shows this KDE item. GTK 4 has no tray widget. */
static const char k_xml[] =
    "<node>"
    "  <interface name='org.kde.StatusNotifierItem'>"
    "    <method name='Activate'>"
    "      <arg type='i' name='x' direction='in'/>"
    "      <arg type='i' name='y' direction='in'/>"
    "    </method>"
    "    <method name='SecondaryActivate'>"
    "      <arg type='i' name='x' direction='in'/>"
    "      <arg type='i' name='y' direction='in'/>"
    "    </method>"
    "    <method name='ContextMenu'>"
    "      <arg type='i' name='x' direction='in'/>"
    "      <arg type='i' name='y' direction='in'/>"
    "    </method>"
    "    <method name='Scroll'>"
    "      <arg type='i' name='delta' direction='in'/>"
    "      <arg type='s' name='orientation' direction='in'/>"
    "    </method>"
    "    <property name='Category' type='s' access='read'/>"
    "    <property name='Id' type='s' access='read'/>"
    "    <property name='Title' type='s' access='read'/>"
    "    <property name='Status' type='s' access='read'/>"
    "    <property name='WindowId' type='i' access='read'/>"
    "    <property name='IconName' type='s' access='read'/>"
    "    <property name='IconPixmap' type='a(iiay)' access='read'/>"
    "    <property name='ItemIsMenu' type='b' access='read'/>"
    "    <property name='Menu' type='o' access='read'/>"
    "    <property name='ToolTip' type='(sa(iiay)ss)' access='read'/>"
    "  </interface>"
    "</node>";

#define TRAY_BUS "org.kde.StatusNotifierWatcher"
#define TRAY_WATCH_PATH "/StatusNotifierWatcher"
#define TRAY_PATH "/StatusNotifierItem"
#define TRAY_IFACE "org.kde.StatusNotifierItem"
/* Watcher drops the item when Menu is missing or /NO_DBUSMENU. */
#define TRAY_MENU "/StatusNotifierItem/Menu"

typedef struct {
    GDBusConnection *bus;
    GDBusNodeInfo *info;
    guint id;
    int registered;
    void (*present)(void *user);
    void *user;
} TrayState;

static TrayState g_tray;

static GVariant *empty_pixmap(void) {
    return g_variant_new_array(G_VARIANT_TYPE("(iiay)"), NULL, 0);
}

static GVariant *tray_property(const char *name) {
    if (strcmp(name, "Category") == 0) {
        return g_variant_new_string("ApplicationStatus");
    }
    if (strcmp(name, "Id") == 0) {
        return g_variant_new_string("sim7600-messenger");
    }
    if (strcmp(name, "Title") == 0) {
        return g_variant_new_string("SIM7600 Messenger");
    }
    if (strcmp(name, "Status") == 0) {
        return g_variant_new_string("Active");
    }
    if (strcmp(name, "WindowId") == 0) {
        return g_variant_new_int32(0);
    }
    if (strcmp(name, "IconName") == 0) {
        return g_variant_new_string("phone");
    }
    if (strcmp(name, "IconPixmap") == 0) {
        return empty_pixmap();
    }
    if (strcmp(name, "ItemIsMenu") == 0) {
        return g_variant_new_boolean(FALSE);
    }
    if (strcmp(name, "Menu") == 0) {
        return g_variant_new_object_path(TRAY_MENU);
    }
    if (strcmp(name, "ToolTip") == 0) {
        return g_variant_new("(s@a(iiay)ss)", "phone", empty_pixmap(), "SIM7600 Messenger", "SIM7600 Messenger");
    }
    return NULL;
}

void tray_set_present(void (*present)(void *user), void *user) {
    g_tray.present = present;
    g_tray.user = user;
}

void tray_activate(void) {
    if (g_tray.present != NULL) {
        g_tray.present(g_tray.user);
    }
}

int tray_hides_on_close(void) {
    return g_tray.registered;
}

static void on_method(GDBusConnection *connection, const gchar *sender, const gchar *object_path,
                      const gchar *interface_name, const gchar *method_name, GVariant *parameters,
                      GDBusMethodInvocation *invocation, gpointer user_data) {
    (void)connection;
    (void)sender;
    (void)object_path;
    (void)interface_name;
    (void)parameters;
    (void)user_data;
    if (strcmp(method_name, "Activate") == 0) {
        tray_activate();
    }
    g_dbus_method_invocation_return_value(invocation, NULL);
}

static GVariant *on_get(GDBusConnection *connection, const gchar *sender, const gchar *object_path,
                        const gchar *interface_name, const gchar *property_name, GError **error, gpointer user_data) {
    GVariant *value;
    (void)connection;
    (void)sender;
    (void)object_path;
    (void)interface_name;
    (void)user_data;
    value = tray_property(property_name);
    if (value == NULL) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "unknown property");
    }
    return value;
}

static gboolean on_set(GDBusConnection *connection, const gchar *sender, const gchar *object_path,
                       const gchar *interface_name, const gchar *property_name, GVariant *value, GError **error,
                       gpointer user_data) {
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

static void tray_release(void) {
    if (g_tray.id != 0 && g_tray.bus != NULL) {
        g_dbus_connection_unregister_object(g_tray.bus, g_tray.id);
    }
    g_tray.id = 0;
    if (g_tray.info != NULL) {
        g_dbus_node_info_unref(g_tray.info);
        g_tray.info = NULL;
    }
    if (g_tray.bus != NULL) {
        g_object_unref(g_tray.bus);
        g_tray.bus = NULL;
    }
    g_tray.registered = 0;
}

void tray_detach(void) {
    tray_release();
}

typedef struct {
    int done;
    int ok;
} TrayReply;

static void on_register_done(GObject *source, GAsyncResult *result, gpointer user) {
    TrayReply *wait = user;
    GError *err = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &err);
    wait->ok = reply != NULL;
    if (reply != NULL) {
        g_variant_unref(reply);
    }
    g_clear_error(&err);
    wait->done = 1;
}

/* call_sync does not dispatch the watcher connection, so wait on the shared context. */
static int register_item(GDBusConnection *bus, const char *unique) {
    TrayReply wait;
    wait.done = 0;
    wait.ok = 0;
    g_dbus_connection_call(bus, TRAY_BUS, TRAY_WATCH_PATH, TRAY_BUS, "RegisterStatusNotifierItem",
                           g_variant_new("(s)", unique), NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, on_register_done, &wait);
    while (!wait.done) {
        g_main_context_iteration(NULL, TRUE);
    }
    return wait.ok;
}

static int watcher_present(GDBusConnection *bus) {
    GError *err = NULL;
    GVariant *reply;
    gboolean owned = FALSE;
    reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                       "NameHasOwner", g_variant_new("(s)", TRAY_BUS), G_VARIANT_TYPE("(b)"),
                                       G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &err);
    if (reply == NULL) {
        g_clear_error(&err);
        return 0;
    }
    g_variant_get(reply, "(b)", &owned);
    g_variant_unref(reply);
    return owned ? 1 : 0;
}

int tray_attach(GDBusConnection *bus) {
    GError *err = NULL;
    const char *unique;
    if (g_tray.registered) {
        return 1;
    }
    if (bus == NULL || !watcher_present(bus)) {
        return 0;
    }
    g_tray.info = g_dbus_node_info_new_for_xml(k_xml, &err);
    if (g_tray.info == NULL) {
        g_clear_error(&err);
        return 0;
    }
    g_tray.bus = g_object_ref(bus);
    g_tray.id = g_dbus_connection_register_object(g_tray.bus, TRAY_PATH, g_tray.info->interfaces[0], &k_vtable, NULL, NULL,
                                                  &err);
    if (g_tray.id == 0) {
        g_clear_error(&err);
        tray_release();
        return 0;
    }
    unique = g_dbus_connection_get_unique_name(g_tray.bus);
    if (unique == NULL || !register_item(g_tray.bus, unique)) {
        tray_release();
        return 0;
    }
    g_tray.registered = 1;
    return 1;
}
