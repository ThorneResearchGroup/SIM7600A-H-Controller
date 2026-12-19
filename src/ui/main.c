#define _DEFAULT_SOURCE

#include "app.h"

#include "sim7600/cli.h"
#include "sim7600/log.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

__attribute__((weak)) int audio_helper_main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    return 0;
}

enum { CLI_WAIT_MS = 90000, CLI_POLL_US = 20000, CLI_SPIN_MAX = 4500, CLI_LIST_MAX = 512 };

typedef struct {
    int kind;
    char text[512];
    char extra[256];
    char error[160];
} cli_outcome;

static void print_help(const char *argv0) {
    char text[4096];
    const char *name = (argv0 != NULL && argv0[0] != '\0') ? argv0 : "sim7600-messenger";
    cli_usage(text, sizeof text);
    printf("%s %s\n%s", name, SIM_APP_VERSION, text);
}

static void show_fail(const cli_opts *opt, char *fail, size_t fail_n, const char *message) {
    if (fail != NULL && fail_n > 0) {
        sim_copy(fail, fail_n, message != NULL ? message : "");
    }
    if (opt == NULL || !opt->verbose) {
        fprintf(stderr, "%s\n", message != NULL ? message : "");
    }
}

static int finish_ok(const cli_opts *opt) {
    fflush(stdout);
    if (opt != NULL && opt->verbose) {
        fprintf(stderr, "done ok\n");
    }
    return 0;
}

static int finish_fail(const cli_opts *opt, const char *message) {
    fflush(stdout);
    if (opt != NULL && opt->verbose) {
        const char *text = (message != NULL && message[0] != '\0') ? message : "failed";
        fprintf(stderr, "done %s\n", text);
    }
    return 1;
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

static const char *filter_peer(const char *typed, char *buf, size_t n) {
    if (typed == NULL || typed[0] == '\0') {
        return NULL;
    }
    if (number_normalize(typed, buf, n) == SIM_OK) {
        return buf;
    }
    return typed;
}

static int64_t latest_message_id(messenger_client *client) {
    store_message row;
    int n;
    if (client == NULL) {
        return 0;
    }
    n = messenger_messages_tail(client, NULL, &row, 1);
    if (n <= 0) {
        return 0;
    }
    return row.id;
}

static int sms_terminal(messenger_client *client, const cli_opts *opt, int64_t before, char *status, size_t status_n) {
    store_message rows[32];
    int n;
    int i;
    int found = 0;
    if (status != NULL && status_n > 0) {
        status[0] = '\0';
    }
    if (client == NULL) {
        return 0;
    }
    n = messenger_messages_tail(client, NULL, rows, 32);
    if (n < 0) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (rows[i].id <= before) {
            continue;
        }
        if (!cli_sms_row_matches(rows[i].direction, rows[i].peer, rows[i].body, opt->extra, opt->text)) {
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
    case CLI_DTMF:
    case CLI_MUTE:
    case CLI_SPEAKER:
    case CLI_HOLD:
    case CLI_JOIN:
    case CLI_REJECT_WAITING:
    case CLI_TRANSFER:
    case CLI_FORWARD:
    case CLI_CALLER_ID:
    case CLI_CALL_WAITING:
    case CLI_BARRING:
    case CLI_AIRPLANE:
    case CLI_NETWORK:
    case CLI_OPERATOR:
    case CLI_HANDSET:
    case CLI_IDENTITY:
        return ev->kind == EV_REFRESH;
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

static int wait_connected(const cli_opts *opt, messenger_client *client, const platform *io, char *fail, size_t fail_n) {
    int64_t t0;
    int spins = 0;
    int pin_gate = opt->command == CLI_PIN || opt->command == CLI_PUK;
    if (client == NULL || !messenger_client_up(client)) {
        show_fail(opt, fail, fail_n, MESSENGER_DOWN);
        return -1;
    }
    t0 = mono_now(io);
    while (!wait_expired(t0, io, spins)) {
        session_event ev;
        session_info info;
        unsigned rev = 0;
        int rc = messenger_poll(client, &ev);
        messenger_snapshot(client, &info, &rev);
        if (info.connected) {
            return 0;
        }
        if (info.error[0] != '\0') {
            show_fail(opt, fail, fail_n, info.error);
            return -1;
        }
        if (rc == 1 && (ev.kind == EV_PIN || ev.kind == EV_PUK)) {
            if (pin_gate) {
                return 0;
            }
            show_fail(opt, fail, fail_n, ev.text[0] != '\0' ? ev.text : "SIM PIN required");
            return -1;
        }
        if (rc == 0) {
            usleep(CLI_POLL_US);
            spins++;
        }
    }
    show_fail(opt, fail, fail_n, "timed out");
    return -1;
}

static int wait_command(const cli_opts *opt, messenger_client *client, const platform *io, int64_t before, cli_outcome *out,
                       char *fail, size_t fail_n) {
    int64_t t0 = mono_now(io);
    int spins = 0;
    memset(out, 0, sizeof *out);
    while (!wait_expired(t0, io, spins)) {
        session_event ev;
        session_info info;
        unsigned rev = 0;
        int rc = messenger_poll(client, &ev);
        if (rc == 1 && (ev.kind == EV_ERROR || ev.kind == EV_DISCONNECTED || ev.kind == EV_PIN || ev.kind == EV_PUK)) {
            sim_copy(out->error, sizeof out->error, ev.text[0] != '\0' ? ev.text : "modem error");
            show_fail(opt, fail, fail_n, out->error);
            return -1;
        }
        if (opt->command == CLI_SEND) {
            char status[16];
            if (sms_terminal(client, opt, before, status, sizeof status)) {
                if (!sim_eq(status, "sent")) {
                    show_fail(opt, fail, fail_n, status[0] != '\0' ? status : "SMS was not sent");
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
            messenger_snapshot(client, &info, &rev);
            if (info.connected) {
                return 0;
            }
        }
        if (rc == 0) {
            usleep(CLI_POLL_US);
            spins++;
        }
    }
    show_fail(opt, fail, fail_n, "timed out");
    return -1;
}

static int print_messages(messenger_client *client, const char *peer, const cli_opts *opt, char *fail, size_t fail_n) {
    store_message *rows;
    char norm[SIM_NUM_MAX];
    int n;
    int i;
    rows = calloc((size_t)CLI_LIST_MAX, sizeof *rows);
    if (rows == NULL) {
        show_fail(opt, fail, fail_n, "out of memory");
        return -1;
    }
    n = messenger_messages(client, filter_peer(peer, norm, sizeof norm), rows, CLI_LIST_MAX);
    if (n < 0) {
        show_fail(opt, fail, fail_n, "Could not read messages");
        free(rows);
        return -1;
    }
    for (i = 0; i < n; i++) {
        print_record(rows[i].direction, rows[i].peer, rows[i].status, rows[i].body, 4);
    }
    free(rows);
    return 0;
}

static int print_contacts(messenger_client *client, const cli_opts *opt, char *fail, size_t fail_n) {
    store_contact *rows;
    int n;
    int i;
    rows = calloc((size_t)CLI_LIST_MAX, sizeof *rows);
    if (rows == NULL) {
        show_fail(opt, fail, fail_n, "out of memory");
        return -1;
    }
    n = messenger_contacts(client, rows, CLI_LIST_MAX);
    if (n < 0) {
        show_fail(opt, fail, fail_n, "Could not read contacts");
        free(rows);
        return -1;
    }
    for (i = 0; i < n; i++) {
        print_record(rows[i].number, rows[i].name, NULL, NULL, 2);
    }
    free(rows);
    return 0;
}

static int print_calls(messenger_client *client, const cli_opts *opt, char *fail, size_t fail_n) {
    store_call *rows;
    int n;
    int i;
    rows = calloc((size_t)CLI_LIST_MAX, sizeof *rows);
    if (rows == NULL) {
        show_fail(opt, fail, fail_n, "out of memory");
        return -1;
    }
    n = messenger_calls(client, rows, CLI_LIST_MAX);
    if (n < 0) {
        show_fail(opt, fail, fail_n, "Could not read calls");
        free(rows);
        return -1;
    }
    for (i = 0; i < n; i++) {
        print_record(rows[i].peer, rows[i].direction, rows[i].result, NULL, 3);
    }
    free(rows);
    return 0;
}

static void print_status(messenger_client *client) {
    session_info info;
    unsigned rev = 0;
    char connected[16];
    char rssi[16];
    char registered[16];
    messenger_snapshot(client, &info, &rev);
    sim_fmt(connected, sizeof connected, "%d", info.connected);
    sim_fmt(rssi, sizeof rssi, "%d", info.rssi);
    sim_fmt(registered, sizeof registered, "%d", info.registered);
    print_record(connected, info.own_number, info.operator_name, NULL, 3);
    print_record(rssi, registered, info.data_ip, info.error, 4);
}

static int print_search(messenger_client *client, const cli_opts *opt, char *fail, size_t fail_n) {
    store_message *rows;
    int n;
    int i;
    rows = calloc((size_t)CLI_LIST_MAX, sizeof *rows);
    if (rows == NULL) {
        show_fail(opt, fail, fail_n, "out of memory");
        return -1;
    }
    n = messenger_search(client, rows, CLI_LIST_MAX);
    if (n < 0) {
        show_fail(opt, fail, fail_n, "Could not read search results");
        free(rows);
        return -1;
    }
    for (i = 0; i < n; i++) {
        print_record(rows[i].direction, rows[i].peer, rows[i].status, rows[i].body, 4);
    }
    free(rows);
    return 0;
}

static void print_tool(messenger_client *client, const cli_outcome *out) {
    session_info info;
    unsigned rev = 0;
    size_t n = 0;
    char *payload = NULL;
    messenger_snapshot(client, &info, &rev);
    if (messenger_payload(client, &payload, &n) != SIM_OK) {
        payload = NULL;
        n = 0;
    }
    if (payload != NULL && n > 0) {
        fwrite(payload, 1, n, stdout);
        if (payload[n - 1] != '\n') {
            fputc('\n', stdout);
        }
        g_free(payload);
        return;
    }
    g_free(payload);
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

static void print_identity(messenger_client *client) {
    session_info info;
    unsigned rev = 0;
    messenger_snapshot(client, &info, &rev);
    printf("imei %s\n", info.imei);
    printf("iccid %s\n", info.iccid);
    printf("clock %s\n", info.clock);
}

static void print_manual_reply(const char *message) {
    size_t n;
    if (message == NULL || message[0] == '\0') {
        fputc('\n', stdout);
        return;
    }
    fputs(message, stdout);
    n = strlen(message);
    if (message[n - 1] != '\n') {
        fputc('\n', stdout);
    }
}

static int print_result(const cli_opts *opt, messenger_client *client, const cli_outcome *out, char *fail, size_t fail_n) {
    session_info info;
    unsigned rev = 0;
    switch (opt->command) {
    case CLI_STATUS:
        print_status(client);
        return 0;
    case CLI_SEND:
        printf("sent %s\n", opt->extra);
        return 0;
    case CLI_MESSAGES:
        return print_messages(client, opt->extra, opt, fail, fail_n);
    case CLI_CONTACTS:
        return print_contacts(client, opt, fail, fail_n);
    case CLI_CALLS:
        return print_calls(client, opt, fail, fail_n);
    case CLI_SEARCH:
        return print_search(client, opt, fail, fail_n);
    case CLI_IDENTITY:
        print_identity(client);
        return 0;
    case CLI_RETRY:
        return 0;
    case CLI_GPS_START:
    case CLI_GPS_STOP:
        messenger_snapshot(client, &info, &rev);
        printf("%d\t%.6f\t%.6f\t%.1f\t%d\t%s\n", info.gps.valid, info.gps.lat, info.gps.lon, info.gps.alt, info.gps.sats,
               info.gps.utc);
        return 0;
    case CLI_DATA_UP:
    case CLI_DATA_DOWN:
        messenger_snapshot(client, &info, &rev);
        print_record(info.data_up ? "up" : "down", info.data_ip, NULL, NULL, 2);
        return 0;
    default:
        print_tool(client, out);
        return 0;
    }
}

static int run_cli(const cli_opts *opt, messenger_client *client, const platform *io) {
    sim_request req;
    cli_outcome outcome;
    char err[160];
    char fail[160];
    int64_t before = 0;
    const char *message;
    memset(&outcome, 0, sizeof outcome);
    fail[0] = '\0';
    if (opt->verbose) {
        fprintf(stderr, "command %s\n", cli_command_name(opt->command));
    }
    if (wait_connected(opt, client, io, fail, sizeof fail) != 0) {
        return finish_fail(opt, fail);
    }
    if (cli_request(opt, &req) != SIM_OK) {
        show_fail(opt, fail, sizeof fail, "invalid command");
        return finish_fail(opt, fail);
    }
    if (opt->command == CLI_SEND) {
        before = latest_message_id(client);
    }
    if (req.kind != 0) {
        if (opt->verbose) {
            fprintf(stderr, "request %s\n", cli_command_name(opt->command));
        }
        err[0] = '\0';
        if (messenger_request(client, &req, err, sizeof err) != SIM_OK) {
            message = err[0] != '\0' ? err : "The modem is busy";
            show_fail(opt, fail, sizeof fail, message);
            return finish_fail(opt, fail);
        }
        if (opt->command == CLI_RETRY) {
            return finish_ok(opt);
        }
        if (opt->command == CLI_MANUAL) {
            print_manual_reply(err);
            return finish_ok(opt);
        }
        if (wait_command(opt, client, io, before, &outcome, fail, sizeof fail) != 0) {
            return finish_fail(opt, fail);
        }
    }
    if (print_result(opt, client, &outcome, fail, sizeof fail) != 0) {
        return finish_fail(opt, fail);
    }
    return finish_ok(opt);
}

int main(int argc, char **argv) {
    cli_opts opt;
    app_config cfg;
    platform io;
    posix_state *state;
    messenger_client *client;
    char *gtk_argv[2];
    const char *home;
    int rc;

    if (argc >= 2 && argv != NULL && argv[1] != NULL && strcmp(argv[1], "--audio-helper") == 0) {
        return audio_helper_main(argc, argv);
    }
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

    home = getenv("HOME"); // NOLINT(concurrency-mt-unsafe): single read before threads start
    if (home == NULL || home[0] == '\0') {
        fprintf(stderr, "HOME is not set\n");
        return 1;
    }
    config_init(&cfg);
    if (config_set_paths(&cfg, home, getenv("XDG_CONFIG_HOME"), // NOLINT(concurrency-mt-unsafe): single read before threads start
                         getenv("XDG_DATA_HOME")) != SIM_OK) {  // NOLINT(concurrency-mt-unsafe): single read before threads start
        fprintf(stderr, "Could not build the configuration paths\n");
        return 1;
    }
    state = posix_state_new();
    if (state == NULL) {
        fprintf(stderr, "Could not start the platform layer\n");
        return 1;
    }
    platform_posix_init(&io, state);
    if (io.mkdirs == NULL || io.mkdirs(io.ctx, cfg.config_dir, 0700) != 0) {
        fprintf(stderr, "Could not create the configuration directory\n");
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

    if (opt.command != CLI_GUI) {
        client = messenger_client_new();
        rc = run_cli(&opt, client, &io);
        messenger_client_free(client);
    } else {
        gtk_argv[0] = (argc > 0 && argv != NULL && argv[0] != NULL) ? argv[0] : "sim7600-messenger";
        gtk_argv[1] = NULL;
        rc = app_run(1, gtk_argv, NULL, &cfg, &io);
    }
    posix_state_free(state);
    return rc;
}
