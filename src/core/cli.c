#include "sim7600/cli.h"

#include "sim7600/str.h"
#include "sim7600/text.h"

#include <string.h>

int chat_status_changed(const char *previous, const char *current) {
    if (previous == NULL || current == NULL) {
        return previous != current;
    }
    return strcmp(previous, current) != 0;
}

int call_hold_chld(const char *waiting) {
    if (waiting != NULL && waiting[0] != '\0') {
        return -1;
    }
    return 2;
}

int cli_sms_row_matches(const char *direction, const char *row_peer, const char *row_body, const char *want_peer,
                        const char *want_body) {
    if (!sim_eq(direction, "out")) {
        return 0;
    }
    if (!numbers_same(row_peer, want_peer)) {
        return 0;
    }
    if (!sim_eq(row_body, want_body)) {
        return 0;
    }
    return 1;
}

static void fail(cli_opts *out, const char *message) {
    sim_copy(out->error, sizeof out->error, message);
}

static int parse_baud(const char *text, int *baud) {
    long value = 0;
    size_t i;
    if (text[0] == '\0') {
        return -1;
    }
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] < '0') {
            return -1;
        }
        if (text[i] > '9') {
            return -1;
        }
        value = value * 10 + (text[i] - '0');
        if (value > 4000000) {
            return -1;
        }
    }
    if (value <= 0) {
        return -1;
    }
    *baud = (int)value;
    return 0;
}

static int bad_port(const char *text) {
    size_t n = strlen(text);
    size_t i;
    if (n == 0) {
        return 1;
    }
    if (n >= SIM_PATH_MAX) {
        return 1;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c < 0x20) {
            return 1;
        }
        if (c == 0x7f) {
            return 1;
        }
    }
    return 0;
}

static int has_prefix(const char *arg, const char *prefix, const char **rest) {
    size_t n = strlen(prefix);
    size_t i;
    for (i = 0; i < n; i++) {
        if (arg[i] != prefix[i]) {
            return 0;
        }
    }
    *rest = arg + n;
    return 1;
}

static const struct {
    const char *name;
    int id;
} command_table[] = {
    {"status", CLI_STATUS},
    {"send", CLI_SEND},
    {"picture", CLI_PICTURE},
    {"messages", CLI_MESSAGES},
    {"sync", CLI_SYNC},
    {"delete-messages", CLI_DELETE_MESSAGES},
    {"contacts", CLI_CONTACTS},
    {"save-contact", CLI_SAVE_CONTACT},
    {"seen", CLI_SEEN},
    {"calls", CLI_CALLS},
    {"dial", CLI_DIAL},
    {"answer", CLI_ANSWER},
    {"voicemail", CLI_VOICEMAIL},
    {"hangup", CLI_HANGUP},
    {"dtmf", CLI_DTMF},
    {"mute", CLI_MUTE},
    {"speaker", CLI_SPEAKER},
    {"hold", CLI_HOLD},
    {"join", CLI_JOIN},
    {"reject-waiting", CLI_REJECT_WAITING},
    {"transfer", CLI_TRANSFER},
    {"decline", CLI_DECLINE},
    {"pin", CLI_PIN},
    {"puk", CLI_PUK},
    {"phonebook-import", CLI_IMPORT_PB},
    {"phonebook-write", CLI_WRITE_PB},
    {"phonebook-delete", CLI_DELETE_PB},
    {"data-up", CLI_DATA_UP},
    {"data-down", CLI_DATA_DOWN},
    {"gps-start", CLI_GPS_START},
    {"gps-stop", CLI_GPS_STOP},
    {"ussd", CLI_USSD},
    {"ussd-cancel", CLI_USSD_CANCEL},
    {"http", CLI_HTTP},
    {"http-console", CLI_HTTP_CONSOLE},
    {"ftp", CLI_FTP},
    {"mail-send", CLI_MAIL_SEND},
    {"mail-list", CLI_MAIL_LIST},
    {"mail-read", CLI_MAIL_READ},
    {"mail-delete", CLI_MAIL_DELETE},
    {"socket-open", CLI_SOCKET_OPEN},
    {"socket-listen", CLI_SOCKET_LISTEN},
    {"socket-send", CLI_SOCKET_SEND},
    {"socket-close", CLI_SOCKET_CLOSE},
    {"socket-escape", CLI_SOCKET_ESCAPE},
    {"audio", CLI_AUDIO},
    {"volume", CLI_VOLUME},
    {"forward", CLI_FORWARD},
    {"caller-id", CLI_CALLER_ID},
    {"call-waiting", CLI_CALL_WAITING},
    {"barring", CLI_BARRING},
    {"search", CLI_SEARCH},
    {"airplane", CLI_AIRPLANE},
    {"network", CLI_NETWORK},
    {"operator", CLI_OPERATOR},
    {"retry", CLI_RETRY},
    {"handset", CLI_HANDSET},
    {"identity", CLI_IDENTITY},
    {"manual", CLI_MANUAL},
};

static int command_id(const char *name) {
    size_t i;
    for (i = 0; i < sizeof command_table / sizeof command_table[0]; i++) {
        if (sim_eq(name, command_table[i].name)) {
            return command_table[i].id;
        }
    }
    return -1;
}

const char *cli_command_name(int command) {
    size_t i;
    if (command == CLI_GUI) {
        return "window";
    }
    for (i = 0; i < sizeof command_table / sizeof command_table[0]; i++) {
        if (command_table[i].id == command) {
            return command_table[i].name;
        }
    }
    return "unknown";
}

void cli_usage(char *dst, size_t n) {
    static const char text[] =
        "Usage: sim7600-messenger [-v] [--port PATH] [--baud RATE] [--help] [--version] [<command> [args...]]\n"
        "\n"
        "SMS, calls, and modem tools for the Waveshare SIM7600A-H.\n"
        "This is not an emergency telephone.\n"
        "Global options stay in front of the command.\n"
        "-v and --verbose print one command line, one request line when a request is sent, and one done line on stderr.\n"
        "\n"
        "Commands:\n"
        "  status\n"
        "  send <number> <text...>\n"
        "  picture <number> <path> [text...]\n"
        "  messages [number]\n"
        "  sync\n"
        "  delete-messages <number>\n"
        "  contacts\n"
        "  save-contact <number> <name...>\n"
        "  seen <number>\n"
        "  calls\n"
        "  dial <number>\n"
        "  answer\n"
        "  voicemail\n"
        "  hangup\n"
        "  dtmf <key>\n"
        "  mute <on|off>\n"
        "  speaker <on|off>\n"
        "  hold\n"
        "  join\n"
        "  reject-waiting\n"
        "  transfer\n"
        "  decline\n"
        "  pin <pin>\n"
        "  puk <puk> <new-pin>\n"
        "  phonebook-import\n"
        "  phonebook-write <number> <name...>\n"
        "  phonebook-delete <number>\n"
        "  data-up\n"
        "  data-down\n"
        "  gps-start\n"
        "  gps-stop\n"
        "  ussd <code>\n"
        "  ussd-cancel\n"
        "  http <url> [body]\n"
        "  http-console <command...>\n"
        "  ftp <list|get|put> <remote> [local]\n"
        "  mail-send <to> <subject> <body> [attachment]\n"
        "  mail-list\n"
        "  mail-read <index>\n"
        "  mail-delete <index>\n"
        "  socket-open <link> <host> <port>\n"
        "  socket-listen <link> <port>\n"
        "  socket-send <link> <text...>\n"
        "  socket-close <link>\n"
        "  socket-escape\n"
        "  audio <hat|pi> [playback capture]\n"
        "  volume <0-5>\n"
        "  forward <all|busy|unanswered> <on|off> [number]\n"
        "  caller-id <hide|show|default>\n"
        "  call-waiting <on|off>\n"
        "  barring <out|in|intl> <on|off> <password>\n"
        "  search <text...>\n"
        "  airplane <on|off>\n"
        "  network <auto|lte|3g|2g>\n"
        "  operator <auto|plmn>\n"
        "  retry\n"
        "  handset\n"
        "  identity\n"
        "  manual <family> [command...]\n";
    sim_copy(dst, n, text);
}

static int no_more(int argc, int at, cli_opts *out) {
    if (at < argc) {
        fail(out, "unexpected argument");
        return -1;
    }
    return 0;
}

static int need_tok(int argc, char **argv, int at, cli_opts *out, const char *missing, const char **tok) {
    if (at >= argc || argv[at] == NULL || argv[at][0] == '\0') {
        fail(out, missing);
        return -1;
    }
    *tok = argv[at];
    return 0;
}

static int copy_fit(char *dst, size_t n, const char *src, cli_opts *out) {
    if (src == NULL || strlen(src) >= n) {
        fail(out, "argument is too long");
        return -1;
    }
    sim_copy(dst, n, src);
    return 0;
}

static int join_from(int argc, char **argv, int at, char *dst, size_t n, cli_opts *out, const char *missing) {
    size_t used = 0;
    int i;
    if (at >= argc) {
        fail(out, missing);
        return -1;
    }
    dst[0] = '\0';
    for (i = at; i < argc; i++) {
        size_t len;
        if (argv[i] == NULL) {
            fail(out, missing);
            return -1;
        }
        len = strlen(argv[i]);
        if (used > 0) {
            if (used + 1 >= n) {
                fail(out, "argument is too long");
                return -1;
            }
            dst[used++] = ' ';
            dst[used] = '\0';
        }
        if (used + len >= n) {
            fail(out, "argument is too long");
            return -1;
        }
        memcpy(dst + used, argv[i], len);
        used += len;
        dst[used] = '\0';
    }
    if (dst[0] == '\0') {
        fail(out, missing);
        return -1;
    }
    return 0;
}

static int digit_span(const char *text, size_t min_n, size_t max_n) {
    size_t i;
    if (text == NULL) {
        return 0;
    }
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
        if (i >= max_n) {
            return 0;
        }
    }
    return i >= min_n;
}

static int parse_span(const char *text, int min_v, int max_v, int *out) {
    long value = 0;
    size_t i;
    if (text == NULL || text[0] == '\0') {
        return -1;
    }
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return -1;
        }
        value = value * 10 + (long)(text[i] - '0');
        if (value > max_v) {
            return -1;
        }
    }
    if (value < (long)min_v) {
        return -1;
    }
    *out = (int)value;
    return 0;
}

static int one_text(int argc, char **argv, int at, cli_opts *out, const char *missing) {
    const char *tok = NULL;
    if (need_tok(argc, argv, at, out, missing, &tok) != 0) {
        return -1;
    }
    if (copy_fit(out->text, sizeof out->text, tok, out) != 0) {
        return -1;
    }
    return no_more(argc, at + 1, out);
}

static int read_span(int argc, char **argv, int at, cli_opts *out, const char *missing, const char *invalid, int min_v,
                     int max_v, int *dest) {
    const char *tok = NULL;
    int value = 0;
    if (need_tok(argc, argv, at, out, missing, &tok) != 0) {
        return -1;
    }
    if (parse_span(tok, min_v, max_v, &value) != 0) {
        fail(out, invalid);
        return -1;
    }
    *dest = value;
    return 0;
}

static int one_span(int argc, char **argv, int at, cli_opts *out, const char *missing, const char *invalid, int min_v,
                    int max_v, int *dest) {
    if (read_span(argc, argv, at, out, missing, invalid, min_v, max_v, dest) != 0) {
        return -1;
    }
    return no_more(argc, at + 1, out);
}

static int number_then_join(int argc, char **argv, int at, cli_opts *out, char *number, size_t number_n, char *rest,
                            size_t rest_n, const char *missing_rest) {
    const char *tok = NULL;
    if (need_tok(argc, argv, at, out, "missing number", &tok) != 0) {
        return -1;
    }
    if (copy_fit(number, number_n, tok, out) != 0) {
        return -1;
    }
    return join_from(argc, argv, at + 1, rest, rest_n, out, missing_rest);
}

static int parse_rest(int id, int argc, char **argv, int at, cli_opts *out) {
    const char *tok = NULL;
    switch (id) {
    case CLI_STATUS:
    case CLI_SYNC:
    case CLI_CONTACTS:
    case CLI_CALLS:
    case CLI_ANSWER:
    case CLI_VOICEMAIL:
    case CLI_HANGUP:
    case CLI_HOLD:
    case CLI_JOIN:
    case CLI_REJECT_WAITING:
    case CLI_TRANSFER:
    case CLI_DECLINE:
    case CLI_IMPORT_PB:
    case CLI_DATA_UP:
    case CLI_DATA_DOWN:
    case CLI_GPS_START:
    case CLI_GPS_STOP:
    case CLI_USSD_CANCEL:
    case CLI_MAIL_LIST:
    case CLI_SOCKET_ESCAPE:
    case CLI_RETRY:
    case CLI_HANDSET:
    case CLI_IDENTITY:
        return no_more(argc, at, out);
    case CLI_SEND:
        return number_then_join(argc, argv, at, out, out->extra, sizeof out->extra, out->text, sizeof out->text,
                                "missing text");
    case CLI_PICTURE:
        if (need_tok(argc, argv, at, out, "missing number", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->extra, sizeof out->extra, tok, out) != 0) {
            return -1;
        }
        if (need_tok(argc, argv, at + 1, out, "missing path", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->path, sizeof out->path, tok, out) != 0) {
            return -1;
        }
        if (at + 2 >= argc) {
            out->text[0] = '\0';
            return 0;
        }
        return join_from(argc, argv, at + 2, out->text, sizeof out->text, out, "missing text");
    case CLI_MESSAGES:
        if (at >= argc) {
            return 0;
        }
        if (need_tok(argc, argv, at, out, "missing number", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->extra, sizeof out->extra, tok, out) != 0) {
            return -1;
        }
        return no_more(argc, at + 1, out);
    case CLI_DELETE_MESSAGES:
    case CLI_SEEN:
    case CLI_DIAL:
    case CLI_DTMF:
    case CLI_DELETE_PB:
        return one_text(argc, argv, at, out, "missing number");
    case CLI_MUTE:
        if (need_tok(argc, argv, at, out, "missing mute", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "on")) {
            out->n1 = 1;
        } else if (sim_eq(tok, "off")) {
            out->n1 = 0;
        } else {
            fail(out, "invalid mute");
            return -1;
        }
        return no_more(argc, at + 1, out);
    case CLI_SPEAKER:
        if (need_tok(argc, argv, at, out, "missing speaker", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "off")) {
            out->n1 = 1;
        } else if (sim_eq(tok, "on")) {
            out->n1 = 0;
        } else {
            fail(out, "invalid speaker");
            return -1;
        }
        return no_more(argc, at + 1, out);
    case CLI_SAVE_CONTACT:
    case CLI_WRITE_PB:
        return number_then_join(argc, argv, at, out, out->text, sizeof out->text, out->name, sizeof out->name,
                                "missing name");
    case CLI_PIN:
        return one_text(argc, argv, at, out, "missing pin");
    case CLI_PUK:
        if (need_tok(argc, argv, at, out, "missing puk", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->text, sizeof out->text, tok, out) != 0) {
            return -1;
        }
        if (need_tok(argc, argv, at + 1, out, "missing pin", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->extra, sizeof out->extra, tok, out) != 0) {
            return -1;
        }
        return no_more(argc, at + 2, out);
    case CLI_USSD:
        return one_text(argc, argv, at, out, "missing code");
    case CLI_HTTP:
        if (need_tok(argc, argv, at, out, "missing url", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->extra, sizeof out->extra, tok, out) != 0) {
            return -1;
        }
        if (at + 1 >= argc) {
            sim_copy(out->name, sizeof out->name, "GET");
            return 0;
        }
        if (need_tok(argc, argv, at + 1, out, "missing text", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->text, sizeof out->text, tok, out) != 0) {
            return -1;
        }
        sim_copy(out->name, sizeof out->name, "POST");
        return no_more(argc, at + 2, out);
    case CLI_HTTP_CONSOLE:
        return join_from(argc, argv, at, out->text, sizeof out->text, out, "missing command");
    case CLI_FTP:
        if (need_tok(argc, argv, at, out, "missing action", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "list")) {
            out->n1 = FTP_LIST;
        } else if (sim_eq(tok, "get")) {
            out->n1 = FTP_GET;
        } else if (sim_eq(tok, "put")) {
            out->n1 = FTP_PUT;
        } else {
            fail(out, "unknown ftp action");
            return -1;
        }
        if (need_tok(argc, argv, at + 1, out, "missing remote", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->extra, sizeof out->extra, tok, out) != 0) {
            return -1;
        }
        if (at + 2 >= argc) {
            return 0;
        }
        if (need_tok(argc, argv, at + 2, out, "missing path", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->path, sizeof out->path, tok, out) != 0) {
            return -1;
        }
        return no_more(argc, at + 3, out);
    case CLI_MAIL_SEND:
        if (need_tok(argc, argv, at, out, "missing address", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->extra, sizeof out->extra, tok, out) != 0) {
            return -1;
        }
        if (need_tok(argc, argv, at + 1, out, "missing subject", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->name, sizeof out->name, tok, out) != 0) {
            return -1;
        }
        if (need_tok(argc, argv, at + 2, out, "missing text", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->text, sizeof out->text, tok, out) != 0) {
            return -1;
        }
        if (at + 3 >= argc) {
            return 0;
        }
        if (need_tok(argc, argv, at + 3, out, "missing path", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->path, sizeof out->path, tok, out) != 0) {
            return -1;
        }
        return no_more(argc, at + 4, out);
    case CLI_MAIL_READ:
    case CLI_MAIL_DELETE:
        return one_span(argc, argv, at, out, "missing index", "invalid index", 0, 1000000, &out->n1);
    case CLI_SOCKET_OPEN:
        if (read_span(argc, argv, at, out, "missing link", "invalid link", 0, 9, &out->n1) != 0) {
            return -1;
        }
        if (need_tok(argc, argv, at + 1, out, "missing host", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->extra, sizeof out->extra, tok, out) != 0) {
            return -1;
        }
        return one_span(argc, argv, at + 2, out, "missing port", "invalid socket port", 1, 65535, &out->n2);
    case CLI_SOCKET_LISTEN:
        if (read_span(argc, argv, at, out, "missing link", "invalid link", 0, 9, &out->n1) != 0) {
            return -1;
        }
        return one_span(argc, argv, at + 1, out, "missing port", "invalid socket port", 1, 65535, &out->n2);
    case CLI_SOCKET_SEND:
        if (need_tok(argc, argv, at, out, "missing link", &tok) != 0) {
            return -1;
        }
        if (parse_span(tok, 0, 9, &out->n1) != 0) {
            fail(out, "invalid link");
            return -1;
        }
        return join_from(argc, argv, at + 1, out->text, sizeof out->text, out, "missing text");
    case CLI_SOCKET_CLOSE:
        return one_span(argc, argv, at, out, "missing link", "invalid link", 0, 9, &out->n1);
    case CLI_AUDIO:
        if (need_tok(argc, argv, at, out, "missing audio", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "hat")) {
            out->n1 = 0;
        } else if (sim_eq(tok, "pi")) {
            out->n1 = 1;
        } else {
            fail(out, "invalid audio");
            return -1;
        }
        if (at + 1 >= argc) {
            return 0;
        }
        if (need_tok(argc, argv, at + 1, out, "missing playback", &tok) != 0) {
            return -1;
        }
        if (strlen(tok) >= 128 || copy_fit(out->text, sizeof out->text, tok, out) != 0) {
            fail(out, "argument is too long");
            return -1;
        }
        if (need_tok(argc, argv, at + 2, out, "missing capture", &tok) != 0) {
            return -1;
        }
        if (strlen(tok) >= 128 || copy_fit(out->extra, sizeof out->extra, tok, out) != 0) {
            fail(out, "argument is too long");
            return -1;
        }
        return no_more(argc, at + 3, out);
    case CLI_VOLUME:
        return one_span(argc, argv, at, out, "missing volume", "invalid volume", 0, 5, &out->n1);
    case CLI_FORWARD:
        if (need_tok(argc, argv, at, out, "missing forward", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "all")) {
            out->n1 = 0;
        } else if (sim_eq(tok, "busy")) {
            out->n1 = 1;
        } else if (sim_eq(tok, "unanswered")) {
            out->n1 = 2;
        } else {
            fail(out, "invalid forward");
            return -1;
        }
        if (need_tok(argc, argv, at + 1, out, "missing forward", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "off")) {
            out->n2 = 0;
            return no_more(argc, at + 2, out);
        }
        if (!sim_eq(tok, "on")) {
            fail(out, "invalid forward");
            return -1;
        }
        out->n2 = 3;
        return one_text(argc, argv, at + 2, out, "missing number");
    case CLI_CALLER_ID:
        if (need_tok(argc, argv, at, out, "missing caller-id", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "default")) {
            out->n1 = 0;
        } else if (sim_eq(tok, "hide")) {
            out->n1 = 1;
        } else if (sim_eq(tok, "show")) {
            out->n1 = 2;
        } else {
            fail(out, "invalid caller-id");
            return -1;
        }
        return no_more(argc, at + 1, out);
    case CLI_CALL_WAITING:
        if (need_tok(argc, argv, at, out, "missing call-waiting", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "on")) {
            out->n1 = 1;
        } else if (sim_eq(tok, "off")) {
            out->n1 = 0;
        } else {
            fail(out, "invalid call-waiting");
            return -1;
        }
        return no_more(argc, at + 1, out);
    case CLI_BARRING:
        if (need_tok(argc, argv, at, out, "missing barring", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "out")) {
            out->n1 = 0;
        } else if (sim_eq(tok, "in")) {
            out->n1 = 1;
        } else if (sim_eq(tok, "intl")) {
            out->n1 = 2;
        } else {
            fail(out, "invalid barring");
            return -1;
        }
        if (need_tok(argc, argv, at + 1, out, "missing barring", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "on")) {
            out->n2 = 1;
        } else if (sim_eq(tok, "off")) {
            out->n2 = 0;
        } else {
            fail(out, "invalid barring");
            return -1;
        }
        return one_text(argc, argv, at + 2, out, "missing password");
    case CLI_AIRPLANE:
        if (need_tok(argc, argv, at, out, "missing airplane", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "on")) {
            out->n1 = 1;
        } else if (sim_eq(tok, "off")) {
            out->n1 = 0;
        } else {
            fail(out, "invalid airplane");
            return -1;
        }
        return no_more(argc, at + 1, out);
    case CLI_NETWORK:
        if (need_tok(argc, argv, at, out, "missing network", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "auto")) {
            out->n1 = 2;
        } else if (sim_eq(tok, "lte")) {
            out->n1 = 38;
        } else if (sim_eq(tok, "3g")) {
            out->n1 = 14;
        } else if (sim_eq(tok, "2g")) {
            out->n1 = 13;
        } else {
            fail(out, "invalid network");
            return -1;
        }
        return no_more(argc, at + 1, out);
    case CLI_OPERATOR:
        if (need_tok(argc, argv, at, out, "missing operator", &tok) != 0) {
            return -1;
        }
        if (sim_eq(tok, "auto")) {
            out->text[0] = '\0';
            return no_more(argc, at + 1, out);
        }
        if (!digit_span(tok, 5, 6) || copy_fit(out->text, sizeof out->text, tok, out) != 0) {
            fail(out, "invalid operator");
            return -1;
        }
        return no_more(argc, at + 1, out);
    case CLI_SEARCH:
        return join_from(argc, argv, at, out->text, sizeof out->text, out, "missing text");
    case CLI_MANUAL:
        if (need_tok(argc, argv, at, out, "missing family", &tok) != 0) {
            return -1;
        }
        if (copy_fit(out->text, sizeof out->text, tok, out) != 0) {
            return -1;
        }
        if (at + 1 >= argc) {
            out->extra[0] = '\0';
            return 0;
        }
        return join_from(argc, argv, at + 1, out->extra, sizeof out->extra, out, "missing command");
    default:
        fail(out, "unknown command");
        return -1;
    }
}

sim_status cli_parse(int argc, char **argv, unsigned uid, cli_opts *out) {
    int i;
    if (out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof *out);
    if (uid == 0) {
        fail(out, "refusing to run as root");
        return SIM_ERR;
    }
    if (argv == NULL) {
        fail(out, "missing arguments");
        return SIM_ERR;
    }
    if (argc < 1) {
        fail(out, "missing arguments");
        return SIM_ERR;
    }
    for (i = 1; i < argc; i++) {
        const char *rest = NULL;
        int id;
        if (argv[i] == NULL) {
            fail(out, "missing arguments");
            return SIM_ERR;
        }
        if (sim_eq(argv[i], "--help")) {
            out->help = 1;
            continue;
        }
        if (sim_eq(argv[i], "--version")) {
            out->version = 1;
            continue;
        }
        if (sim_eq(argv[i], "-v") || sim_eq(argv[i], "--verbose")) {
            out->verbose = 1;
            continue;
        }
        if (sim_eq(argv[i], "--port")) {
            if (i + 1 >= argc) {
                fail(out, "missing port");
                return SIM_ERR;
            }
            i++;
            if (argv[i] == NULL) {
                fail(out, "invalid port");
                return SIM_ERR;
            }
            if (bad_port(argv[i])) {
                fail(out, "invalid port");
                return SIM_ERR;
            }
            sim_copy(out->port, sizeof out->port, argv[i]);
            continue;
        }
        if (has_prefix(argv[i], "--port=", &rest)) {
            if (bad_port(rest)) {
                fail(out, "invalid port");
                return SIM_ERR;
            }
            sim_copy(out->port, sizeof out->port, rest);
            continue;
        }
        if (sim_eq(argv[i], "--baud")) {
            int baud = 0;
            if (i + 1 >= argc) {
                fail(out, "missing baud");
                return SIM_ERR;
            }
            i++;
            if (argv[i] == NULL) {
                fail(out, "invalid baud");
                return SIM_ERR;
            }
            if (parse_baud(argv[i], &baud) != 0) {
                fail(out, "invalid baud");
                return SIM_ERR;
            }
            out->baud = baud;
            continue;
        }
        if (has_prefix(argv[i], "--baud=", &rest)) {
            int baud = 0;
            if (parse_baud(rest, &baud) != 0) {
                fail(out, "invalid baud");
                return SIM_ERR;
            }
            out->baud = baud;
            continue;
        }
        if (argv[i][0] == '-' || argv[i][0] == '\0') {
            fail(out, "unknown argument");
            return SIM_ERR;
        }
        id = command_id(argv[i]);
        if (id < 0) {
            fail(out, "unknown command");
            return SIM_ERR;
        }
        out->command = id;
        if (parse_rest(id, argc, argv, i + 1, out) != 0) {
            return SIM_ERR;
        }
        return SIM_OK;
    }
    return SIM_OK;
}

static void fill_text(sim_request *req, const cli_opts *opt) {
    sim_copy(req->text, sizeof req->text, opt->text);
}

static void fill_extra(sim_request *req, const cli_opts *opt) {
    sim_copy(req->extra, sizeof req->extra, opt->extra);
}

static void fill_name(sim_request *req, const cli_opts *opt) {
    sim_copy(req->name, sizeof req->name, opt->name);
}

static void fill_path(sim_request *req, const cli_opts *opt) {
    sim_copy(req->path, sizeof req->path, opt->path);
}

sim_status cli_request(const cli_opts *opt, sim_request *req) {
    if (opt == NULL || req == NULL) {
        return SIM_ERR;
    }
    memset(req, 0, sizeof *req);
    switch (opt->command) {
    case CLI_GUI:
        return SIM_ERR;
    case CLI_STATUS:
    case CLI_MESSAGES:
    case CLI_CONTACTS:
    case CLI_CALLS:
        return SIM_OK;
    case CLI_SEND:
        req->kind = REQ_SEND_SMS;
        fill_extra(req, opt);
        fill_text(req, opt);
        return SIM_OK;
    case CLI_PICTURE:
        req->kind = REQ_SEND_MMS;
        fill_extra(req, opt);
        fill_path(req, opt);
        fill_text(req, opt);
        return SIM_OK;
    case CLI_SYNC:
        req->kind = REQ_SYNC_SMS;
        return SIM_OK;
    case CLI_DELETE_MESSAGES:
        req->kind = REQ_DELETE_MESSAGES;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_SAVE_CONTACT:
        req->kind = REQ_SAVE_CONTACT;
        fill_text(req, opt);
        fill_name(req, opt);
        return SIM_OK;
    case CLI_SEEN:
        req->kind = REQ_SEEN;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_DIAL:
        req->kind = REQ_DIAL;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_ANSWER:
        req->kind = REQ_ANSWER;
        return SIM_OK;
    case CLI_VOICEMAIL:
        req->kind = REQ_VOICEMAIL;
        return SIM_OK;
    case CLI_HANGUP:
        req->kind = REQ_HANGUP;
        return SIM_OK;
    case CLI_DTMF:
        req->kind = REQ_DTMF;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_MUTE:
        req->kind = REQ_MUTE;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_SPEAKER:
        req->kind = REQ_SPEAKER_MUTE;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_HOLD:
        req->kind = REQ_HOLD;
        req->n1 = 2;
        return SIM_OK;
    case CLI_JOIN:
        req->kind = REQ_HOLD;
        req->n1 = 3;
        return SIM_OK;
    case CLI_REJECT_WAITING:
        req->kind = REQ_HOLD;
        req->n1 = 0;
        return SIM_OK;
    case CLI_TRANSFER:
        req->kind = REQ_HOLD;
        req->n1 = 4;
        return SIM_OK;
    case CLI_DECLINE:
        req->kind = REQ_DECLINE;
        return SIM_OK;
    case CLI_PIN:
        req->kind = REQ_PIN;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_PUK:
        req->kind = REQ_PUK;
        fill_text(req, opt);
        fill_extra(req, opt);
        return SIM_OK;
    case CLI_IMPORT_PB:
        req->kind = REQ_IMPORT_PB;
        return SIM_OK;
    case CLI_WRITE_PB:
        req->kind = REQ_WRITE_PB;
        fill_text(req, opt);
        fill_name(req, opt);
        return SIM_OK;
    case CLI_DELETE_PB:
        req->kind = REQ_DELETE_PB;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_DATA_UP:
        req->kind = REQ_DATA_UP;
        return SIM_OK;
    case CLI_DATA_DOWN:
        req->kind = REQ_DATA_DOWN;
        return SIM_OK;
    case CLI_GPS_START:
        req->kind = REQ_GPS_START;
        return SIM_OK;
    case CLI_GPS_STOP:
        req->kind = REQ_GPS_STOP;
        return SIM_OK;
    case CLI_USSD:
        req->kind = REQ_USSD;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_USSD_CANCEL:
        req->kind = REQ_USSD_CANCEL;
        return SIM_OK;
    case CLI_HTTP:
        req->kind = REQ_HTTP;
        fill_name(req, opt);
        fill_extra(req, opt);
        fill_text(req, opt);
        return SIM_OK;
    case CLI_HTTP_CONSOLE:
        req->kind = REQ_HTTP_CONSOLE;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_FTP:
        req->kind = REQ_FTP;
        req->n1 = opt->n1;
        fill_extra(req, opt);
        fill_path(req, opt);
        return SIM_OK;
    case CLI_MAIL_SEND:
        req->kind = REQ_MAIL_SEND;
        fill_extra(req, opt);
        fill_name(req, opt);
        fill_text(req, opt);
        fill_path(req, opt);
        return SIM_OK;
    case CLI_MAIL_LIST:
        req->kind = REQ_MAIL_LIST;
        return SIM_OK;
    case CLI_MAIL_READ:
        req->kind = REQ_MAIL_READ;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_MAIL_DELETE:
        req->kind = REQ_MAIL_DELETE;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_SOCKET_OPEN:
        req->kind = REQ_SOCKET_OPEN;
        req->n1 = opt->n1;
        req->n2 = opt->n2;
        fill_extra(req, opt);
        return SIM_OK;
    case CLI_SOCKET_LISTEN:
        req->kind = REQ_SOCKET_LISTEN;
        req->n1 = opt->n1;
        req->n2 = opt->n2;
        return SIM_OK;
    case CLI_SOCKET_SEND:
        req->kind = REQ_SOCKET_SEND;
        req->n1 = opt->n1;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_SOCKET_CLOSE:
        req->kind = REQ_SOCKET_CLOSE;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_SOCKET_ESCAPE:
        req->kind = REQ_SOCKET_ESCAPE;
        return SIM_OK;
    case CLI_AUDIO:
        req->kind = REQ_AUDIO;
        req->n1 = opt->n1;
        fill_text(req, opt);
        fill_extra(req, opt);
        return SIM_OK;
    case CLI_VOLUME:
        req->kind = REQ_VOLUME;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_FORWARD:
        req->kind = REQ_FORWARD;
        req->n1 = opt->n1;
        req->n2 = opt->n2;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_CALLER_ID:
        req->kind = REQ_CALLER_ID;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_CALL_WAITING:
        req->kind = REQ_CALL_WAITING;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_BARRING:
        req->kind = REQ_BARRING;
        req->n1 = opt->n1;
        req->n2 = opt->n2;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_AIRPLANE:
        req->kind = REQ_AIRPLANE;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_NETWORK:
        req->kind = REQ_NETWORK;
        req->n1 = opt->n1;
        return SIM_OK;
    case CLI_OPERATOR:
        req->kind = REQ_OPERATOR;
        fill_text(req, opt);
        return SIM_OK;
    case CLI_RETRY:
        req->kind = REQ_RETRY;
        return SIM_OK;
    case CLI_HANDSET:
        req->kind = REQ_HANDSET;
        return SIM_OK;
    case CLI_IDENTITY:
        req->kind = REQ_IDENTITY;
        return SIM_OK;
    case CLI_MANUAL:
        req->kind = REQ_MANUAL;
        fill_text(req, opt);
        fill_extra(req, opt);
        req->n1 = 0;
        return SIM_OK;
    case CLI_SEARCH:
        req->kind = REQ_SEARCH;
        fill_text(req, opt);
        return SIM_OK;
    default:
        return SIM_ERR;
    }
}
