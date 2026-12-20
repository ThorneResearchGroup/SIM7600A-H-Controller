#define _GNU_SOURCE

#include "sim7600/session.h"

#include "sim7600/config.h"
#include "sim7600/log.h"
#include "sim7600/platform.h"
#include "sim7600/str.h"

#include <gio/gio.h>

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop;
static volatile sig_atomic_t g_running;
static void (*g_remote_boot)(messenger_service *svc, const char *dir);
static void (*g_remote_close)(void);

void remote_listen_install(void (*boot)(messenger_service *svc, const char *dir), void (*shutdown_fn)(void)) {
    g_remote_boot = boot;
    g_remote_close = shutdown_fn;
}

void remote_listen_boot(messenger_service *svc, const char *dir) {
    if (g_remote_boot != NULL) {
        g_remote_boot(svc, dir);
    }
}

void remote_listen_close(void) {
    if (g_remote_close != NULL) {
        g_remote_close();
    }
}

static const char *env_or(const char *key, const char *fallback) {
    const char *value = getenv(key); /* NOLINT(concurrency-mt-unsafe): read once on the daemon thread */
    if (value == NULL || value[0] == '\0') {
        return fallback;
    }
    return value;
}

static int ensure_dir(const char *path) {
    struct stat st;
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    if (mkdir(path, 0700) != 0) {
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
            return -1;
        }
    }
    if (chmod(path, 0700) != 0) {
        return -1;
    }
    return 0;
}

int messenger_lock(const char *path) {
    int fd;
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    fd = open(path, O_RDWR | O_CREAT, 0600);
    if (fd < 0) {
        return -1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

void messenger_system_paths(app_config *cfg) {
    const char *state;
    const char *conf;
    if (cfg == NULL) {
        return;
    }
    config_init(cfg);
    state = env_or("SIM7600_STATE_DIR", MESSENGER_STATE_DIR);
    conf = env_or("SIM7600_CONFIG_DIR", MESSENGER_CONFIG_DIR);
    sim_copy(cfg->data_dir, sizeof cfg->data_dir, state);
    sim_copy(cfg->config_dir, sizeof cfg->config_dir, conf);
    sim_fmt(cfg->db_path, sizeof cfg->db_path, "%s/messenger.sqlite3", state);
    sim_fmt(cfg->log_path, sizeof cfg->log_path, "%s/app.log", state);
    sim_fmt(cfg->config_path, sizeof cfg->config_path, "%s/config", conf);
}

int messenger_prepare_dirs(const app_config *cfg) {
    if (cfg == NULL) {
        return -1;
    }
    if (ensure_dir(cfg->data_dir) != 0 || ensure_dir(cfg->config_dir) != 0) {
        return -1;
    }
    return 0;
}

int messenger_uid_allowed(unsigned uid) {
    return uid >= 1000u;
}

int messenger_needs_seat(int kind) {
    if (kind == REQ_DIAL || kind == REQ_ANSWER || kind == REQ_DECLINE || kind == REQ_HANGUP || kind == REQ_DTMF) {
        return 1;
    }
    return 0;
}

int messenger_seat_ok(int active, const char *type, const char *seat) {
    if (!active || type == NULL || seat == NULL || seat[0] == '\0') {
        return 0;
    }
    if (strcmp(type, "x11") == 0 || strcmp(type, "wayland") == 0 || strcmp(type, "mir") == 0) {
        return 1;
    }
    return 0;
}

void messengerd_request_stop(void) {
    g_stop = 1;
}

int messengerd_running(void) {
    return g_running ? 1 : 0;
}

void messengerd_on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static void release_all(int lock_fd, session *sess, store *db, posix_state *st, void *bus) {
    if (sess != NULL) {
        session_free(sess);
    }
    if (db != NULL) {
        store_close(db);
    }
    if (st != NULL) {
        posix_state_free(st);
    }
    if (bus != NULL) {
        g_object_unref(bus);
    }
    if (lock_fd >= 0) {
        close(lock_fd);
    }
    g_running = 0;
}

int messengerd_main_io(int argc, char **argv, const platform *injected) {
    app_config cfg;
    platform io;
    posix_state *st = NULL;
    store *db = NULL;
    session *sess = NULL;
    messenger_service *svc = NULL;
    void *bus = NULL;
    int lock_fd;
    int pumps = 0;
    int limit = -1;
    const char *lim;
    const char *no_start;
    const char *catch_sig;
    (void)argc;
    (void)argv;
    lock_fd = messenger_lock(env_or("SIM7600_LOCK_PATH", MESSENGER_LOCK_PATH));
    if (lock_fd < 0) {
        return 1;
    }
    g_stop = 0;
    messenger_system_paths(&cfg);
    if (messenger_prepare_dirs(&cfg) != 0) {
        release_all(lock_fd, NULL, NULL, NULL, NULL);
        return 1;
    }
    if (injected != NULL) {
        io = *injected;
    } else {
        st = posix_state_new();
        platform_posix_init(&io, st);
    }
    (void)config_load(&cfg, &io, cfg.config_path);
    db = store_open(cfg.db_path);
    if (db == NULL) {
        release_all(lock_fd, NULL, NULL, st, NULL);
        return 1;
    }
    sess = session_new(&io, &cfg, db);
    if (sess == NULL) {
        release_all(lock_fd, NULL, db, st, NULL);
        return 1;
    }
    session_load_sms_parts(sess);
    log_bind(&io, cfg.log_path);
    bus = messenger_bus_open();
    if (bus == NULL) {
        release_all(lock_fd, sess, db, st, NULL);
        return 1;
    }
    svc = messenger_service_new(sess);
    if (messenger_service_bind(svc, bus) != 0) {
        messenger_service_free(svc);
        release_all(lock_fd, sess, db, st, bus);
        return 1;
    }
    messenger_service_set_config(svc, cfg.config_dir);
    remote_listen_boot(svc, cfg.config_dir);
    no_start = getenv("SIM7600_NO_START"); /* NOLINT(concurrency-mt-unsafe): daemon start */
    if (no_start == NULL || no_start[0] == '\0') {
        sim_request req;
        memset(&req, 0, sizeof req);
        req.kind = REQ_START;
        (void)session_request(sess, &req);
    }
    catch_sig = getenv("SIM7600_CATCH_SIGNALS"); /* NOLINT(concurrency-mt-unsafe): daemon start */
    if (catch_sig != NULL && catch_sig[0] != '\0') {
        signal(SIGINT, messengerd_on_signal);
        signal(SIGTERM, messengerd_on_signal);
    }
    lim = getenv("SIM7600_PUMP_LIMIT"); /* NOLINT(concurrency-mt-unsafe): daemon start */
    if (lim != NULL && lim[0] != '\0') {
        limit = atoi(lim);
    }
    g_running = 1;
    while (!g_stop) {
        int batch = limit > 0 ? 1 : 32;
        int step;
        for (step = 0; step < batch; step++) {
            messenger_service_pump(svc);
        }
        while (g_main_context_pending(NULL)) {
            g_main_context_iteration(NULL, FALSE);
        }
        if (limit > 0) {
            pumps++;
            if (pumps >= limit) {
                break;
            }
        } else if (session_wait(sess, 20) == 0) {
            /* No AT fd yet. Match the window's idle wait instead of spinning. */
            usleep(20000);
        }
    }
    remote_listen_close();
    messenger_service_free(svc);
    release_all(lock_fd, sess, db, st, bus);
    return 0;
}

int messengerd_main(int argc, char **argv) {
    return messengerd_main_io(argc, argv, NULL);
}
