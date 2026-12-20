#define _GNU_SOURCE

#include "sim7600/session.h"

#include "sim7600/log.h"
#include "sim7600/str.h"

#include <fcntl.h>
#include <gio/gio.h>
#include <stdlib.h>
#include <gnutls/crypto.h>
#include <gnutls/gnutls.h>
#include <gnutls/x509.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static GSocketService *g_service;
static GTlsCertificate *g_cert;

static int file_missing(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        return 1;
    }
    if (!S_ISREG(st.st_mode)) {
        return 1;
    }
    return st.st_size <= 0;
}

static int write_pem(const char *path, const void *data, size_t n) {
    const char *force = getenv("SIM7600_WRITE_FAIL"); /* NOLINT(concurrency-mt-unsafe): process-wide test hook */
    const char *use = path;
    int fd;
    ssize_t w = -1;
    if (force != NULL && force[0] != '\0') {
        if (force[0] == 'a' || (force[0] == 'k' && strstr(path, "key") != NULL)) {
            use = "/dev/full";
        }
    }
    fd = open(use, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        w = write(fd, data, n);
        (void)fchmod(fd, 0600);
        close(fd);
    }
    return fd >= 0 && w == (ssize_t)n ? 0 : -1;
}

static int gen_cert(const char *cert_path, const char *key_path) {
    gnutls_x509_privkey_t key = NULL;
    gnutls_x509_crt_t crt = NULL;
    gnutls_datum_t cdata = {NULL, 0};
    gnutls_datum_t kdata = {NULL, 0};
    unsigned char serial[8];
    time_t now = time(NULL);
    int cert_ok;
    int key_ok;
    gnutls_x509_privkey_init(&key);
    gnutls_x509_privkey_generate(key, GNUTLS_PK_ECDSA, 256, 0);
    gnutls_x509_crt_init(&crt);
    gnutls_x509_crt_set_version(crt, 3);
    gnutls_x509_crt_set_key(crt, key);
    gnutls_x509_crt_set_dn_by_oid(crt, GNUTLS_OID_X520_COMMON_NAME, 0, "sim7600", 7);
    gnutls_rnd(GNUTLS_RND_NONCE, serial, sizeof serial);
    serial[0] = (unsigned char)(serial[0] & 0x7fu);
    gnutls_x509_crt_set_serial(crt, serial, sizeof serial);
    gnutls_x509_crt_set_activation_time(crt, now - 3600);
    gnutls_x509_crt_set_expiration_time(crt, now + (time_t)3600 * 24 * 365 * 10);
    gnutls_x509_crt_set_key_usage(crt, GNUTLS_KEY_DIGITAL_SIGNATURE);
    gnutls_x509_crt_sign2(crt, crt, key, GNUTLS_DIG_SHA256, 0);
    gnutls_x509_crt_export2(crt, GNUTLS_X509_FMT_PEM, &cdata);
    gnutls_x509_privkey_export2(key, GNUTLS_X509_FMT_PEM, &kdata);
    cert_ok = write_pem(cert_path, cdata.data, cdata.size) == 0;
    key_ok = write_pem(key_path, kdata.data, kdata.size) == 0;
    gnutls_free(cdata.data);
    gnutls_free(kdata.data);
    gnutls_x509_crt_deinit(crt);
    gnutls_x509_privkey_deinit(key);
    return cert_ok && key_ok ? 0 : -1;
}

static int ensure_cert(const char *dir) {
    char cert[SIM_PATH_MAX];
    char key[SIM_PATH_MAX];
    GError *err = NULL;
    sim_fmt(cert, sizeof cert, "%s/remote-cert.pem", dir);
    sim_fmt(key, sizeof key, "%s/remote-key.pem", dir);
    if (file_missing(cert) || file_missing(key)) {
        if (gen_cert(cert, key) != 0) {
            return -1;
        }
    }
    {
        GTlsCertificate *next = g_tls_certificate_new_from_files(cert, key, &err);
        if (next == NULL) {
            g_clear_error(&err);
            return -1;
        }
        if (g_cert != NULL) {
            g_object_unref(g_cert);
        }
        g_cert = next;
    }
    return 0;
}

static gboolean on_incoming(GSocketService *service, GSocketConnection *connection, GObject *source, gpointer user) {
    GError *err = NULL;
    GIOStream *tls;
    GDBusConnection *bus = NULL;
    gchar *guid;
    const char *skip;
    (void)service;
    (void)source;
    if (getenv("SIM7600_FAIL_TLS") != NULL) { /* NOLINT(concurrency-mt-unsafe): process-wide test hook */
        return TRUE;
    }
    tls = g_tls_server_connection_new(G_IO_STREAM(connection), g_cert, &err);
    if (!g_tls_connection_handshake(G_TLS_CONNECTION(tls), NULL, &err)) {
        g_clear_error(&err);
        g_object_unref(tls);
        return TRUE;
    }
    skip = getenv("SIM7600_SKIP_BUS"); /* NOLINT(concurrency-mt-unsafe): process-wide test hook */
    guid = g_dbus_generate_guid();
    if (skip == NULL || skip[0] == '\0') {
        bus = g_dbus_connection_new_sync(
            tls, guid, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_SERVER | G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_ALLOW_ANONYMOUS,
            NULL, NULL, &err);
    }
    free(guid);
    g_object_unref(tls);
    if (bus == NULL) {
        g_clear_error(&err);
        g_io_stream_close(G_IO_STREAM(connection), NULL, NULL);
        return TRUE;
    }
    if (messenger_service_add_remote(user, bus) != 0) {
        g_dbus_connection_close_sync(bus, NULL, NULL);
    }
    g_object_unref(bus);
    return TRUE;
}

static int bind_port(messenger_service *svc) {
    GError *err = NULL;
    GInetAddress *any;
    GSocketAddress *addr;
    int rc;
    g_service = g_socket_service_new();
    any = g_inet_address_new_any(G_SOCKET_FAMILY_IPV4);
    addr = g_inet_socket_address_new(any, MESSENGER_REMOTE_PORT);
    rc = g_socket_listener_add_address(G_SOCKET_LISTENER(g_service), addr, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_TCP, NULL,
                                      NULL, &err)
             ? 0
             : -1;
    g_object_unref(addr);
    g_object_unref(any);
    if (rc != 0) {
        g_clear_error(&err);
        g_object_unref(g_service);
        g_service = NULL;
        return -1;
    }
    g_signal_connect(g_service, "incoming", G_CALLBACK(on_incoming), svc);
    g_socket_service_start(g_service);
    return 0;
}

void remote_listen_run(messenger_service *svc, const char *dir) {
    if (g_service != NULL) {
        return;
    }
    if (svc == NULL || dir == NULL || !remote_gate_has(dir)) {
        return;
    }
    if (ensure_cert(dir) != 0) {
        return;
    }
    if (bind_port(svc) != 0) {
        log_debug("listen failed");
    }
}

void remote_listen_shutdown(void) {
    if (g_service != NULL) {
        g_socket_service_stop(g_service);
        g_object_unref(g_service);
        g_service = NULL;
    }
    if (g_cert != NULL) {
        g_object_unref(g_cert);
        g_cert = NULL;
    }
}

__attribute__((constructor)) static void install_remote_listen(void) {
    remote_listen_install(remote_listen_run, remote_listen_shutdown);
}
