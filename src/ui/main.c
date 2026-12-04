#define _DEFAULT_SOURCE

#include "app.h"

#include "sim7600/cli.h"
#include "sim7600/log.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { CLI_WAIT_MS = 90000, CLI_POLL_US = 20000, CLI_SPIN_MAX = 4500, CLI_LIST_MAX = 512 };

typedef struct {
    int kind;
    char text[512];
    char extra[256];
    char error[160];
} cli_outcome;

static void print_help(const char *argv0) {
    const char *name = (argv0 != NULL && argv0[0] != '\0') ? argv0 : "sim7600-messenger";
    printf("%s %s\n", name, SIM_APP_VERSION);
    printf("Usage: sim7600-messenger [--port PATH] [--baud RATE] [--help] [--version] [<command> [args...]]\n\n");
    printf("SMS, calls, and modem tools for the Waveshare SIM7600A-H.\n");
    printf("This is not an emergency telephone.\n");
    printf("Global options stay in front of the command.\n\n");
    printf("Commands:\n");
    printf("  status\n");
    printf("  send <number> <text...>\n");
    printf("  messages [number]\n");
    printf("  sync\n");
    printf("  delete-messages <number>\n");
    printf("  contacts\n");
    printf("  save-contact <number> <name...>\n");
    printf("  seen <number>\n");
    printf("  calls\n");
    printf("  dial <number>\n");
    printf("  answer\n");
    printf("  hangup\n");
    printf("  decline\n");
    printf("  pin <pin>\n");
    printf("  puk <puk> <new-pin>\n");
    printf("  phonebook-import\n");
    printf("  phonebook-write <number> <name...>\n");
    printf("  phonebook-delete <number>\n");
    printf("  data-up\n");
    printf("  data-down\n");
    printf("  gps-start\n");
    printf("  gps-stop\n");
    printf("  ussd <code>\n");
    printf("  ussd-cancel\n");
    printf("  http <url> [body]\n");
    printf("  http-console <command...>\n");
    printf("  ftp <list|get|put> <remote> [local]\n");
    printf("  mail-send <to> <subject> <body> [attachment]\n");
    printf("  mail-list\n");
    printf("  mail-read <index>\n");
    printf("  mail-delete <index>\n");
    printf("  socket-open <link> <host> <port>\n");
    printf("  socket-listen <link> <port>\n");
    printf("  socket-send <link> <text...>\n");
    printf("  socket-close <link>\n");
    printf("  socket-escape\n");
    printf("  audio <hat|pi>\n");
    printf("  volume <0-5>\n");
    printf("  search <text...>\n");
}

static int64_t mono_now(const platform *io) {
    int64_t now;
    if (io != NULL && io->mono_ms != NULL) {
        now = io->mono_ms(io->ctx);
        if (now > 0) {
            return now;
        }
    }
    return 0;
}

static int wait_expired(int64_t t0, const platform *io, int spins) {
    int64_t now = mono_now(io);
    if (t0 > 0 && now > 0 && now - t0 >= CLI_WAIT_MS) {
        return 1;
    }
    if (spins >= CLI_SPIN_MAX) {
        return 1;
    }
    return 0;
}

static void print_field(const char *text) {
    const char *s = text != NULL ? text : "";
    while (*s != '\0') {
        unsigned char c = (unsigned char)*s++;
        if (c == '\t' || c == '\n' || c == '\r') {
            c = ' ';
        }
        fputc((int)c, stdout);
    }
}

static void print_record(const char *a, const char *b, const char *c, const char *d, int n) {
    const char *fields[4];
    int i;
    fields[0] = a;
    fields[1] = b;
    fields[2] = c;
    fields[3] = d;
    for (i = 0; i < n; i++) {
        if (i > 0) {
            fputc('\t', stdout);
        }
        print_field(fields[i]);
    }
    fputc('\n', stdout);
}

static void print_lines(const char *text) {
    const char *p;
    if (text == NULL || text[0] == '\0') {
        return;
    }
    p = text;
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t n;
        char buf[1024];
        if (nl == NULL) {
            print_record(p, NULL, NULL, NULL, 1);
            return;
        }
        n = (size_t)(nl - p);
        if (n >= sizeof buf) {
            n = sizeof buf - 1;
        }
        memcpy(buf, p, n);
        buf[n] = '\0';
        if (buf[0] != '\0') {
            print_record(buf, NULL, NULL, NULL, 1);
        }
        p = nl + 1;
    }
}

static int peers_match(const char *stored, const char *typed) {
    char norm_stored[SIM_NUM_MAX];
    char norm_typed[SIM_NUM_MAX];
    if (stored == NULL || typed == NULL) {
        return 0;
    }
    if (sim_eq(stored, typed)) {
        return 1;
    }
    if (number_normalize(stored, norm_stored, sizeof norm_stored) != SIM_OK) {
        return 0;
    }
    if (number_normalize(typed, norm_typed, sizeof norm_typed) != SIM_OK) {
        return 0;
    }
    return sim_eq(norm_stored, norm_typed);
}

static const char *filter_peer(const char *typed, char *buf, size_t n) {
    if (typed == NULL || typed[0] == '\0') {
        return NULL;
    }
    if (number_normalize(typed, buf, n) == SIM_OK) {
        return buf;
    }
    return typed;
}

static int64_t latest_message_id(session *sess) {
    store_message row;
    int n;
    if (sess == NULL || session_db(sess) == NULL) {
        return 0;
    }
    n = store_messages_tail(session_db(sess), NULL, &row, 1);
    if (n <= 0) {
        return 0;
    }
    return row.id;
}

static int sms_terminal(session *sess, const cli_opts *opt, int64_t before, char *status, size_t status_n) {
    store_message rows[32];
    int n;
    int i;
    int found = 0;
    if (status != NULL && status_n > 0) {
        status[0] = '\0';
    }
    if (sess == NULL || session_db(sess) == NULL) {
        return 0;
    }
    n = store_messages_tail(session_db(sess), NULL, rows, 32);
    if (n < 0) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (rows[i].id <= before) {
            continue;
        }
        if (!sim_eq(rows[i].direction, "out")) {
            continue;
        }
        if (!peers_match(rows[i].peer, opt->extra) && !sim_eq(rows[i].body, opt->text)) {
            continue;
        }
        found = 1;
        if (status != NULL) {
            sim_copy(status, status_n, rows[i].status);
        }
    }
    if (!found) {
        return 0;
    }
    if (sim_eq(status, "sending")) {
        return 0;
    }
    return 1;
}

static int command_finished(int command, const session_event *ev) {
    switch (command) {
    case CLI_SYNC:
        return ev->kind == EV_REFRESH && sim_eq(ev->text, "SMS sync finished");
    case CLI_DELETE_MESSAGES:
    case CLI_SAVE_CONTACT:
    case CLI_SEEN:
    case CLI_SEARCH:
    case CLI_AUDIO:
    case CLI_VOLUME:
    case CLI_IMPORT_PB:
    case CLI_WRITE_PB:
    case CLI_DELETE_PB:
        return ev->kind == EV_REFRESH;
    case CLI_PIN:
    case CLI_PUK:
        return ev->kind == EV_READY;
    case CLI_DIAL:
    case CLI_ANSWER:
        return ev->kind == EV_CALL && (ev->n1 == 2 || ev->n1 == 0);
    case CLI_HANGUP:
    case CLI_DECLINE:
        return ev->kind == EV_CALL && ev->n1 == 0;
    case CLI_DATA_UP:
    case CLI_DATA_DOWN:
        return ev->kind == EV_DATA;
    case CLI_GPS_START:
    case CLI_GPS_STOP:
        return ev->kind == EV_GPS;
    case CLI_USSD:
    case CLI_USSD_CANCEL:
        return ev->kind == EV_USSD;
    case CLI_HTTP:
    case CLI_HTTP_CONSOLE:
        return ev->kind == EV_HTTP;
    case CLI_FTP:
        return ev->kind == EV_FTP;
    case CLI_MAIL_SEND:
    case CLI_MAIL_LIST:
    case CLI_MAIL_READ:
    case CLI_MAIL_DELETE:
        return ev->kind == EV_MAIL;
    case CLI_SOCKET_OPEN:
    case CLI_SOCKET_LISTEN:
    case CLI_SOCKET_SEND:
    case CLI_SOCKET_CLOSE:
        return ev->kind == EV_SOCKET || ev->kind == EV_PAUSED;
    case CLI_SOCKET_ESCAPE:
        return ev->kind == EV_PAUSED;
    default:
        return 0;
    }
}

static void submit_quit(session *sess, const platform *io) {
    sim_request req;
    int64_t t0;
    int spins = 0;
    memset(&req, 0, sizeof req);
    req.kind = REQ_QUIT;
    if (session_request(sess, &req) != SIM_OK) {
        return;
    }
    t0 = mono_now(io);
    while (!wait_expired(t0, io, spins)) {
        session_event ev;
        int rc = session_poll(sess, &ev);
        if (rc == 1 && ev.kind == EV_QUIT) {
            return;
        }
        if (rc == 0) {
            usleep(CLI_POLL_US);
            spins++;
        }
    }
}

static int wait_connected(const cli_opts *opt, session *sess, const platform *io) {
    sim_request req;
    int64_t t0;
    int spins = 0;
    int pin_gate = opt->command == CLI_PIN || opt->command == CLI_PUK;
    memset(&req, 0, sizeof req);
    req.kind = REQ_START;
    if (session_request(sess, &req) != SIM_OK) {
        fprintf(stderr, "Could not start the modem\n");
        return -1;
    }
    t0 = mono_now(io);
    while (!wait_expired(t0, io, spins)) {
        session_event ev;
        session_info info;
        int rc = session_poll(sess, &ev);
        session_info_copy(sess, &info);
        if (info.connected) {
            return 0;
        }
        if (info.error[0] != '\0') {
            fprintf(stderr, "%s\n", info.error);
            return -1;
        }
        if (rc == 1 && (ev.kind == EV_PIN || ev.kind == EV_PUK)) {
            if (pin_gate) {
                return 0;
            }
            fprintf(stderr, "%s\n", ev.text[0] != '\0' ? ev.text : "SIM PIN required");
            return -1;
        }
        if (rc == 0) {
            usleep(CLI_POLL_US);
            spins++;
        }
    }
    fprintf(stderr, "timed out\n");
    return -1;
}

static int wait_command(const cli_opts *opt, session *sess, const platform *io, int64_t before, cli_outcome *out) {
    int64_t t0 = mono_now(io);
    int spins = 0;
    memset(out, 0, sizeof *out);
    while (!wait_expired(t0, io, spins)) {
        session_event ev;
        session_info info;
        int rc = session_poll(sess, &ev);
        if (rc == 1 && (ev.kind == EV_ERROR || ev.kind == EV_DISCONNECTED || ev.kind == EV_PIN || ev.kind == EV_PUK)) {
            sim_copy(out->error, sizeof out->error, ev.text[0] != '\0' ? ev.text : "modem error");
            fprintf(stderr, "%s\n", out->error);
            return -1;
        }
        if (opt->command == CLI_SEND) {
            char status[16];
            if (sms_terminal(sess, opt, before, status, sizeof status)) {
                if (!sim_eq(status, "sent")) {
                    fprintf(stderr, "%s\n", status[0] != '\0' ? status : "SMS was not sent");
                    return -1;
                }
                return 0;
            }
        } else if (rc == 1 && command_finished(opt->command, &ev)) {
            out->kind = ev.kind;
            sim_copy(out->text, sizeof out->text, ev.text);
            sim_copy(out->extra, sizeof out->extra, ev.extra);
            return 0;
        }
        if (opt->command == CLI_PIN || opt->command == CLI_PUK) {
            session_info_copy(sess, &info);
            if (info.connected) {
                return 0;
            }
        }
        if (rc == 0) {
            usleep(CLI_POLL_US);
            spins++;
        }
    }
    fprintf(stderr, "timed out\n");
    return -1;
}

static int print_messages(session *sess, const char *peer) {
    store_message *rows;
    char norm[SIM_NUM_MAX];
    int n;
    int i;
    rows = calloc((size_t)CLI_LIST_MAX, sizeof *rows);
    if (rows == NULL) {
        fprintf(stderr, "out of memory\n");
        return -1;
    }
    n = session_messages(sess, filter_peer(peer, norm, sizeof norm), rows, CLI_LIST_MAX);
    if (n < 0) {
        fprintf(stderr, "Could not read messages\n");
        free(rows);
        return -1;
    }
    for (i = 0; i < n; i++) {
        print_record(rows[i].direction, rows[i].peer, rows[i].status, rows[i].body, 4);
    }
    free(rows);
    return 0;
}

static int print_contacts(session *sess) {
    store_contact *rows;
    int n;
    int i;
    rows = calloc((size_t)CLI_LIST_MAX, sizeof *rows);
    if (rows == NULL) {
        fprintf(stderr, "out of memory\n");
        return -1;
    }
    n = session_contacts(sess, rows, CLI_LIST_MAX);
    if (n < 0) {
        fprintf(stderr, "Could not read contacts\n");
        free(rows);
        return -1;
    }
    for (i = 0; i < n; i++) {
        print_record(rows[i].number, rows[i].name, NULL, NULL, 2);
    }
    free(rows);
    return 0;
}

static int print_calls(session *sess) {
    store_call *rows;
    int n;
    int i;
    rows = calloc((size_t)CLI_LIST_MAX, sizeof *rows);
    if (rows == NULL) {
        fprintf(stderr, "out of memory\n");
        return -1;
    }
    n = session_calls(sess, rows, CLI_LIST_MAX);
    if (n < 0) {
        fprintf(stderr, "Could not read calls\n");
        free(rows);
        return -1;
    }
    for (i = 0; i < n; i++) {
        print_record(rows[i].peer, rows[i].direction, rows[i].result, NULL, 3);
    }
    free(rows);
    return 0;
}

static void print_status(session *sess) {
    session_info info;
    char connected[16];
    char rssi[16];
    char registered[16];
    session_info_copy(sess, &info);
    sim_fmt(connected, sizeof connected, "%d", info.connected);
    sim_fmt(rssi, sizeof rssi, "%d", info.rssi);
    sim_fmt(registered, sizeof registered, "%d", info.registered);
    print_record(connected, info.own_number, info.operator_name, NULL, 3);
    print_record(rssi, registered, info.data_ip, info.error, 4);
}

static int print_search(session *sess) {
    store_message *rows;
    int n;
    int i;
    rows = calloc((size_t)CLI_LIST_MAX, sizeof *rows);
    if (rows == NULL) {
        fprintf(stderr, "out of memory\n");
        return -1;
    }
    n = session_search_results(sess, rows, CLI_LIST_MAX);
    if (n < 0) {
        fprintf(stderr, "Could not read search results\n");
        free(rows);
        return -1;
    }
    for (i = 0; i < n; i++) {
        print_record(rows[i].direction, rows[i].peer, rows[i].status, rows[i].body, 4);
    }
    free(rows);
    return 0;
}

static void print_tool(session *sess, const cli_outcome *out) {
    session_info info;
    size_t n = 0;
    const char *payload;
    session_info_copy(sess, &info);
    payload = session_payload(sess, &n);
    if (payload != NULL && n > 0) {
        fwrite(payload, 1, n, stdout);
        if (payload[n - 1] != '\n') {
            fputc('\n', stdout);
        }
        return;
    }
    if (info.ussd[0] != '\0') {
        print_lines(info.ussd);
        return;
    }
    if (info.last_tool[0] != '\0') {
        print_lines(info.last_tool);
        return;
    }
    if (out->text[0] != '\0' || out->extra[0] != '\0') {
        print_record(out->text, out->extra, NULL, NULL, out->extra[0] != '\0' ? 2 : 1);
    }
}

static int print_result(const cli_opts *opt, session *sess, const cli_outcome *out) {
    session_info info;
    switch (opt->command) {
    case CLI_STATUS:
        print_status(sess);
        return 0;
    case CLI_SEND:
        printf("sent %s\n", opt->extra);
        return 0;
    case CLI_MESSAGES:
        return print_messages(sess, opt->extra);
    case CLI_CONTACTS:
        return print_contacts(sess);
    case CLI_CALLS:
        return print_calls(sess);
    case CLI_SEARCH:
        return print_search(sess);
    case CLI_GPS_START:
    case CLI_GPS_STOP:
        session_info_copy(sess, &info);
        printf("%d\t%.6f\t%.6f\t%.1f\t%d\t%s\n", info.gps.valid, info.gps.lat, info.gps.lon, info.gps.alt, info.gps.sats,
               info.gps.utc);
        return 0;
    case CLI_DATA_UP:
    case CLI_DATA_DOWN:
        session_info_copy(sess, &info);
        print_record(info.data_up ? "up" : "down", info.data_ip, NULL, NULL, 2);
        return 0;
    default:
        print_tool(sess, out);
        return 0;
    }
}

static int run_cli(const cli_opts *opt, session *sess, const platform *io) {
    sim_request req;
    cli_outcome outcome;
    int64_t before = 0;
    int rc = 1;
    memset(&outcome, 0, sizeof outcome);
    if (wait_connected(opt, sess, io) != 0) {
        submit_quit(sess, io);
        return 1;
    }
    if (cli_request(opt, &req) != SIM_OK) {
        fprintf(stderr, "invalid command\n");
        submit_quit(sess, io);
        return 1;
    }
    if (opt->command == CLI_SEND) {
        before = latest_message_id(sess);
    }
    if (req.kind != 0) {
        if (session_request(sess, &req) != SIM_OK) {
            fprintf(stderr, "The modem is busy\n");
            submit_quit(sess, io);
            return 1;
        }
        if (wait_command(opt, sess, io, before, &outcome) != 0) {
            submit_quit(sess, io);
            return 1;
        }
    }
    if (print_result(opt, sess, &outcome) == 0) {
        rc = 0;
    }
    submit_quit(sess, io);
    return rc;
}

int main(int argc, char **argv) {
    cli_opts opt;
    app_config cfg;
    platform io;
    posix_state *state;
    store *db;
    session *sess;
    char *gtk_argv[2];
    const char *home;
    int rc;

    if (cli_parse(argc, argv, getuid(), &opt) != SIM_OK) {
        fprintf(stderr, "%s\n", opt.error[0] != '\0' ? opt.error : "invalid arguments");
        return 1;
    }
    if (opt.help) {
        print_help(argc > 0 ? argv[0] : NULL);
        return 0;
    }
    if (opt.version) {
        printf("%s\n", SIM_APP_VERSION);
        return 0;
    }

    home = getenv("HOME");
    if (home == NULL || home[0] == '\0') {
        fprintf(stderr, "HOME is not set\n");
        return 1;
    }
    config_init(&cfg);
    if (config_set_paths(&cfg, home, getenv("XDG_CONFIG_HOME"), getenv("XDG_DATA_HOME")) != SIM_OK) {
        fprintf(stderr, "Could not build the configuration paths\n");
        return 1;
    }
    state = posix_state_new();
    if (state == NULL) {
        fprintf(stderr, "Could not start the platform layer\n");
        return 1;
    }
    platform_posix_init(&io, state);
    log_bind(&io, cfg.log_path);
    fprintf(stderr, "log %s\n", cfg.log_path);
    if (io.mkdirs == NULL || io.mkdirs(io.ctx, cfg.config_dir, 0700) != 0 ||
        io.mkdirs(io.ctx, cfg.data_dir, 0700) != 0) {
        fprintf(stderr, "Could not create the data directory\n");
        posix_state_free(state);
        return 1;
    }
    if (config_load(&cfg, &io, cfg.config_path) != SIM_OK) {
        fprintf(stderr, "Could not read the configuration. Continuing with defaults.\n");
    }
    app_note_file_modem(cfg.port, cfg.baud);
    if (opt.port[0] != '\0') {
        if (strlen(opt.port) >= sizeof cfg.port) {
            fprintf(stderr, "invalid port\n");
            posix_state_free(state);
            return 1;
        }
        sim_copy(cfg.port, sizeof cfg.port, opt.port);
    }
    if (opt.baud > 0) {
        cfg.baud = opt.baud;
    }

    db = store_open(cfg.db_path);
    if (db == NULL) {
        fprintf(stderr, "Could not open the message database\n");
        posix_state_free(state);
        return 1;
    }
    sess = session_new(&io, &cfg, db);
    if (sess == NULL) {
        fprintf(stderr, "Could not start the modem session\n");
        store_close(db);
        posix_state_free(state);
        return 1;
    }

    if (opt.command != CLI_GUI) {
        rc = run_cli(&opt, sess, &io);
    } else {
        gtk_argv[0] = (argc > 0 && argv != NULL && argv[0] != NULL) ? argv[0] : "sim7600-messenger";
        gtk_argv[1] = NULL;
        rc = app_run(1, gtk_argv, sess, &cfg, &io);
    }
    session_free(sess);
    store_close(db);
    posix_state_free(state);
    return rc;
}
