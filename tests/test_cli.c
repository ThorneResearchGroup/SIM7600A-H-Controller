#include <cmocka.h>
#include <stdio.h>
#include <string.h>

#include "sim7600/cli.h"

static void test_cli(void **state) {
    cli_opts opt;
    char *help[] = {"prog", "--help", NULL};
    char *both[] = {"prog", "--version", "--help", NULL};
    char *only[] = {"prog", NULL};
    char *missing[] = {"prog", NULL};
    char *null_opt[] = {"prog", NULL};
    char *port_missing[] = {"prog", "--port", NULL};
    char *port_null[] = {"prog", "--port", NULL};
    char *baud_missing[] = {"prog", "--baud", NULL};
    char *baud_null[] = {"prog", "--baud", NULL};
    char *empty_eq[] = {"prog", "--port=", NULL};
    char *baud_eq_empty[] = {"prog", "--baud=", NULL};
    char *newline[] = {"prog", "--port", "/dev/tty\nUSB0", NULL};
    char delport[] = {'/', 'd', 'e', 'v', '/', 0x7f, '\0'};
    char *del_args[] = {"prog", "--port", delport, NULL};
    char long_port[SIM_PATH_MAX + 1];
    char ok_port[SIM_PATH_MAX];
    char ok_arg[8 + SIM_PATH_MAX];
    char *long_args[] = {"prog", "--port", long_port, NULL};
    char *ok_args[] = {"prog", ok_arg, NULL};
    char *unknown[] = {"prog", "--help", "--foo", NULL};
    char *empty_arg[] = {"prog", "", NULL};
    char *slash[] = {"prog", "--baud=/1", NULL};
    char *colon[] = {"prog", "--baud=:1", NULL};
    char *letter[] = {"prog", "--baud=12a", NULL};
    char *zero[] = {"prog", "--baud=0", NULL};
    char *zero_word[] = {"prog", "--baud", "0", NULL};
    char *too_big[] = {"prog", "--baud=4000001", NULL};
    char *top[] = {"prog", "--baud=4000000", NULL};
    char *all[] = {
        "prog", "--help", "--version", "--port", "/dev/a", "--port=/dev/b", "--baud", "9600", "--baud=115200", NULL
    };
    (void)state;

    assert_int_equal(cli_parse(1, help, 1000, NULL), SIM_ERR);

    assert_int_equal(cli_parse(2, help, 0, &opt), SIM_ERR);
    assert_string_equal(opt.error, "refusing to run as root");
    assert_int_equal(opt.help, 0);

    assert_int_equal(cli_parse(1, NULL, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "missing arguments");

    assert_int_equal(cli_parse(0, missing, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "missing arguments");

    assert_int_equal(cli_parse(1, only, 1000, &opt), SIM_OK);
    assert_int_equal(opt.help, 0);
    assert_int_equal(opt.version, 0);
    assert_int_equal(opt.baud, 0);
    assert_int_equal(opt.port[0], 0);
    assert_int_equal(opt.error[0], 0);

    assert_int_equal(cli_parse(2, null_opt, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "missing arguments");

    assert_int_equal(cli_parse(3, both, 1000, &opt), SIM_OK);
    assert_int_equal(opt.help, 1);
    assert_int_equal(opt.version, 1);

    assert_int_equal(cli_parse(2, port_missing, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "missing port");
    port_null[2] = NULL;
    assert_int_equal(cli_parse(3, port_null, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid port");
    assert_int_equal(cli_parse(2, empty_eq, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid port");
    assert_int_equal(cli_parse(4, newline, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid port");
    assert_int_equal(cli_parse(3, del_args, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid port");

    memset(long_port, 'a', SIM_PATH_MAX);
    long_port[SIM_PATH_MAX] = '\0';
    assert_int_equal(cli_parse(3, long_args, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid port");
    memset(ok_port, 'b', SIM_PATH_MAX - 1);
    ok_port[SIM_PATH_MAX - 1] = '\0';
    memcpy(ok_arg, "--port=", 7);
    memcpy(ok_arg + 7, ok_port, SIM_PATH_MAX);
    assert_int_equal(cli_parse(2, ok_args, 1000, &opt), SIM_OK);
    assert_string_equal(opt.port, ok_port);

    assert_int_equal(cli_parse(2, baud_missing, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "missing baud");
    baud_null[2] = NULL;
    assert_int_equal(cli_parse(3, baud_null, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid baud");
    assert_int_equal(cli_parse(2, baud_eq_empty, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid baud");
    assert_int_equal(cli_parse(2, slash, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid baud");
    assert_int_equal(cli_parse(2, colon, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid baud");
    assert_int_equal(cli_parse(2, letter, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid baud");
    assert_int_equal(cli_parse(2, zero, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid baud");
    assert_int_equal(cli_parse(3, zero_word, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid baud");
    assert_int_equal(cli_parse(2, too_big, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "invalid baud");
    assert_int_equal(cli_parse(2, top, 1000, &opt), SIM_OK);
    assert_int_equal(opt.baud, 4000000);

    assert_int_equal(cli_parse(3, unknown, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "unknown argument");
    assert_int_equal(opt.help, 1);
    assert_int_equal(cli_parse(2, empty_arg, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "unknown argument");

    assert_int_equal(cli_parse(9, all, 1000, &opt), SIM_OK);
    assert_int_equal(opt.help, 1);
    assert_int_equal(opt.version, 1);
    assert_string_equal(opt.port, "/dev/b");
    assert_int_equal(opt.baud, 115200);
    assert_int_equal(opt.error[0], 0);

    assert_int_equal(chat_status_changed("1:sent", "1:delivered"), 1);
    assert_int_equal(chat_status_changed("1:sent", "1:sent"), 0);
    assert_int_equal(chat_status_changed("1:delivered", "1:delivered"), 0);
    assert_int_equal(call_hold_chld(""), 2);
    assert_int_equal(call_hold_chld("+15551212"), -1);
    assert_int_equal(cli_sms_row_matches("out", "+15551212", "hello", "+1 555 1212", "hello"), 1);
    assert_int_equal(cli_sms_row_matches("out", "+15551212", "hello", "+1 555 1212", "goodbye"), 0);
    assert_int_equal(cli_sms_row_matches("out", "+15551212", "hello", "+19995550000", "hello"), 0);
    assert_int_equal(cli_sms_row_matches("in", "+15551212", "hello", "+15551212", "hello"), 0);
}

static void assert_cmd(int argc, char **argv, int command, int kind, const char *text, const char *extra,
                       const char *name, const char *path, int n1, int n2) {
    cli_opts opt;
    sim_request req;
    assert_int_equal(cli_parse(argc, argv, 1000, &opt), SIM_OK);
    assert_int_equal(opt.command, command);
    assert_int_not_equal(opt.command, CLI_GUI);
    assert_int_equal(cli_request(&opt, &req), SIM_OK);
    assert_int_equal(req.kind, kind);
    assert_string_equal(req.text, text);
    assert_string_equal(req.extra, extra);
    assert_string_equal(req.name, name);
    assert_string_equal(req.path, path);
    assert_int_equal(req.n1, n1);
    assert_int_equal(req.n2, n2);
}

#define CHECK(command, kind, text, extra, name, path, n1, n2, ...)                                                     \
    do {                                                                                                               \
        char *av[] = {"prog", __VA_ARGS__, NULL};                                                                      \
        int ac = (int)(sizeof av / sizeof av[0]) - 1;                                                                  \
        assert_cmd(ac, av, command, kind, text, extra, name, path, n1, n2);                                            \
    } while (0)

static void test_cli_send(void **state) {
    cli_opts opt;
    sim_request req;
    char *send[] = {"prog", "send", "4164537757", "hello", "there", NULL};
    char *full[] = {"prog", "--port", "/dev/ttyUSB0", "--baud", "9600", "send", "4164537757", "hello", "there", NULL};
    char *none[] = {"prog", NULL};
    char *bad[] = {"prog", "nope", NULL};
    (void)state;

    assert_int_equal(cli_parse(5, send, 1000, &opt), SIM_OK);
    assert_int_not_equal(opt.command, CLI_GUI);
    assert_int_equal(cli_request(&opt, &req), SIM_OK);
    assert_int_equal(req.kind, REQ_SEND_SMS);
    assert_string_equal(req.extra, "4164537757");
    assert_string_equal(req.text, "hello there");

    assert_int_equal(cli_parse(9, full, 1000, &opt), SIM_OK);
    assert_string_equal(opt.port, "/dev/ttyUSB0");
    assert_int_equal(opt.baud, 9600);
    assert_int_equal(cli_request(&opt, &req), SIM_OK);
    assert_int_equal(req.kind, REQ_SEND_SMS);
    assert_string_equal(req.extra, "4164537757");
    assert_string_equal(req.text, "hello there");

    assert_int_equal(cli_parse(1, none, 1000, &opt), SIM_OK);
    assert_int_equal(opt.command, CLI_GUI);
    assert_int_equal(cli_request(&opt, &req), SIM_ERR);

    assert_int_equal(cli_parse(2, bad, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "unknown command");

    CHECK(CLI_PICTURE, REQ_SEND_MMS, "hello there", "+15551212", "", "/tmp/a.gif", 0, 0, "picture", "+15551212",
          "/tmp/a.gif", "hello", "there");
    CHECK(CLI_PICTURE, REQ_SEND_MMS, "", "+15551212", "", "/tmp/a.gif", 0, 0, "picture", "+15551212", "/tmp/a.gif");
    CHECK(CLI_STATUS, 0, "", "", "", "", 0, 0, "status");
    CHECK(CLI_MESSAGES, 0, "", "", "", "", 0, 0, "messages");
    CHECK(CLI_MESSAGES, 0, "", "", "", "", 0, 0, "messages", "4164537757");
    CHECK(CLI_SYNC, REQ_SYNC_SMS, "", "", "", "", 0, 0, "sync");
    CHECK(CLI_DELETE_MESSAGES, REQ_DELETE_MESSAGES, "4164537757", "", "", "", 0, 0, "delete-messages", "4164537757");
    CHECK(CLI_CONTACTS, 0, "", "", "", "", 0, 0, "contacts");
    CHECK(CLI_SAVE_CONTACT, REQ_SAVE_CONTACT, "4164537757", "", "Ada Lovelace", "", 0, 0, "save-contact", "4164537757",
          "Ada", "Lovelace");
    CHECK(CLI_SEEN, REQ_SEEN, "4164537757", "", "", "", 0, 0, "seen", "4164537757");
    CHECK(CLI_CALLS, 0, "", "", "", "", 0, 0, "calls");
    CHECK(CLI_DIAL, REQ_DIAL, "4164537757", "", "", "", 0, 0, "dial", "4164537757");
    CHECK(CLI_ANSWER, REQ_ANSWER, "", "", "", "", 0, 0, "answer");
    CHECK(CLI_VOICEMAIL, REQ_VOICEMAIL, "", "", "", "", 0, 0, "voicemail");
    CHECK(CLI_HANGUP, REQ_HANGUP, "", "", "", "", 0, 0, "hangup");
    CHECK(CLI_DTMF, REQ_DTMF, "5", "", "", "", 0, 0, "dtmf", "5");
    CHECK(CLI_DECLINE, REQ_DECLINE, "", "", "", "", 0, 0, "decline");
    CHECK(CLI_MUTE, REQ_MUTE, "", "", "", "", 1, 0, "mute", "on");
    CHECK(CLI_MUTE, REQ_MUTE, "", "", "", "", 0, 0, "mute", "off");
    CHECK(CLI_SPEAKER, REQ_SPEAKER_MUTE, "", "", "", "", 1, 0, "speaker", "off");
    CHECK(CLI_SPEAKER, REQ_SPEAKER_MUTE, "", "", "", "", 0, 0, "speaker", "on");
    CHECK(CLI_HOLD, REQ_HOLD, "", "", "", "", 2, 0, "hold");
    CHECK(CLI_JOIN, REQ_HOLD, "", "", "", "", 3, 0, "join");
    CHECK(CLI_REJECT_WAITING, REQ_HOLD, "", "", "", "", 0, 0, "reject-waiting");
    CHECK(CLI_TRANSFER, REQ_HOLD, "", "", "", "", 4, 0, "transfer");
    CHECK(CLI_PIN, REQ_PIN, "1234", "", "", "", 0, 0, "pin", "1234");
    CHECK(CLI_PUK, REQ_PUK, "12345678", "4321", "", "", 0, 0, "puk", "12345678", "4321");
    CHECK(CLI_IMPORT_PB, REQ_IMPORT_PB, "", "", "", "", 0, 0, "phonebook-import");
    CHECK(CLI_WRITE_PB, REQ_WRITE_PB, "4164537757", "", "Ada Lovelace", "", 0, 0, "phonebook-write", "4164537757", "Ada",
          "Lovelace");
    CHECK(CLI_DELETE_PB, REQ_DELETE_PB, "4164537757", "", "", "", 0, 0, "phonebook-delete", "4164537757");
    CHECK(CLI_DATA_UP, REQ_DATA_UP, "", "", "", "", 0, 0, "data-up");
    CHECK(CLI_DATA_DOWN, REQ_DATA_DOWN, "", "", "", "", 0, 0, "data-down");
    CHECK(CLI_GPS_START, REQ_GPS_START, "", "", "", "", 0, 0, "gps-start");
    CHECK(CLI_GPS_STOP, REQ_GPS_STOP, "", "", "", "", 0, 0, "gps-stop");
    CHECK(CLI_USSD, REQ_USSD, "*100#", "", "", "", 0, 0, "ussd", "*100#");
    CHECK(CLI_USSD_CANCEL, REQ_USSD_CANCEL, "", "", "", "", 0, 0, "ussd-cancel");
    CHECK(CLI_HTTP, REQ_HTTP, "", "https://example.com", "GET", "", 0, 0, "http", "https://example.com");
    CHECK(CLI_HTTP, REQ_HTTP, "hi", "https://example.com", "POST", "", 0, 0, "http", "https://example.com", "hi");
    CHECK(CLI_HTTP_CONSOLE, REQ_HTTP_CONSOLE, "AT+HTTPINIT now", "", "", "", 0, 0, "http-console", "AT+HTTPINIT", "now");
    CHECK(CLI_FTP, REQ_FTP, "", "/remote", "", "", FTP_LIST, 0, "ftp", "list", "/remote");
    CHECK(CLI_FTP, REQ_FTP, "", "/remote", "", "/tmp/a", FTP_GET, 0, "ftp", "get", "/remote", "/tmp/a");
    CHECK(CLI_FTP, REQ_FTP, "", "/remote", "", "/tmp/a", FTP_PUT, 0, "ftp", "put", "/remote", "/tmp/a");
    CHECK(CLI_MAIL_SEND, REQ_MAIL_SEND, "Body", "a@b.c", "Sub", "", 0, 0, "mail-send", "a@b.c", "Sub", "Body");
    CHECK(CLI_MAIL_SEND, REQ_MAIL_SEND, "Body", "a@b.c", "Sub", "/tmp/f", 0, 0, "mail-send", "a@b.c", "Sub", "Body",
          "/tmp/f");
    CHECK(CLI_MAIL_LIST, REQ_MAIL_LIST, "", "", "", "", 0, 0, "mail-list");
    CHECK(CLI_MAIL_READ, REQ_MAIL_READ, "", "", "", "", 3, 0, "mail-read", "3");
    CHECK(CLI_MAIL_DELETE, REQ_MAIL_DELETE, "", "", "", "", 4, 0, "mail-delete", "4");
    CHECK(CLI_SOCKET_OPEN, REQ_SOCKET_OPEN, "", "host", "", "", 1, 80, "socket-open", "1", "host", "80");
    CHECK(CLI_SOCKET_LISTEN, REQ_SOCKET_LISTEN, "", "", "", "", 2, 9000, "socket-listen", "2", "9000");
    CHECK(CLI_SOCKET_SEND, REQ_SOCKET_SEND, "hello there", "", "", "", 1, 0, "socket-send", "1", "hello", "there");
    CHECK(CLI_SOCKET_CLOSE, REQ_SOCKET_CLOSE, "", "", "", "", 1, 0, "socket-close", "1");
    CHECK(CLI_SOCKET_ESCAPE, REQ_SOCKET_ESCAPE, "", "", "", "", 0, 0, "socket-escape");
    CHECK(CLI_AUDIO, REQ_AUDIO, "", "", "", "", 0, 0, "audio", "hat");
    CHECK(CLI_AUDIO, REQ_AUDIO, "", "", "", "", 1, 0, "audio", "pi");
    CHECK(CLI_AUDIO, REQ_AUDIO, "bluez_output.test", "alsa_input.test", "", "", 1, 0, "audio", "pi", "bluez_output.test",
          "alsa_input.test");
    CHECK(CLI_VOLUME, REQ_VOLUME, "", "", "", "", 0, 0, "volume", "0");
    CHECK(CLI_VOLUME, REQ_VOLUME, "", "", "", "", 5, 0, "volume", "5");
    CHECK(CLI_SEARCH, REQ_SEARCH, "hello there", "", "", "", 0, 0, "search", "hello", "there");
    CHECK(CLI_FORWARD, REQ_FORWARD, "+15551212", "", "", "", 0, 3, "forward", "all", "on", "+15551212");
    CHECK(CLI_FORWARD, REQ_FORWARD, "", "", "", "", 0, 0, "forward", "all", "off");
    CHECK(CLI_FORWARD, REQ_FORWARD, "+15551212", "", "", "", 1, 3, "forward", "busy", "on", "+15551212");
    CHECK(CLI_FORWARD, REQ_FORWARD, "", "", "", "", 1, 0, "forward", "busy", "off");
    CHECK(CLI_FORWARD, REQ_FORWARD, "15551212", "", "", "", 2, 3, "forward", "unanswered", "on", "15551212");
    CHECK(CLI_FORWARD, REQ_FORWARD, "", "", "", "", 2, 0, "forward", "unanswered", "off");
    CHECK(CLI_CALLER_ID, REQ_CALLER_ID, "", "", "", "", 1, 0, "caller-id", "hide");
    CHECK(CLI_CALLER_ID, REQ_CALLER_ID, "", "", "", "", 2, 0, "caller-id", "show");
    CHECK(CLI_CALLER_ID, REQ_CALLER_ID, "", "", "", "", 0, 0, "caller-id", "default");
    CHECK(CLI_CALL_WAITING, REQ_CALL_WAITING, "", "", "", "", 1, 0, "call-waiting", "on");
    CHECK(CLI_CALL_WAITING, REQ_CALL_WAITING, "", "", "", "", 0, 0, "call-waiting", "off");
    CHECK(CLI_BARRING, REQ_BARRING, "1234", "", "", "", 0, 1, "barring", "out", "on", "1234");
    CHECK(CLI_BARRING, REQ_BARRING, "1234", "", "", "", 0, 0, "barring", "out", "off", "1234");
    CHECK(CLI_BARRING, REQ_BARRING, "1234", "", "", "", 1, 1, "barring", "in", "on", "1234");
    CHECK(CLI_BARRING, REQ_BARRING, "1234", "", "", "", 1, 0, "barring", "in", "off", "1234");
    CHECK(CLI_BARRING, REQ_BARRING, "1234", "", "", "", 2, 1, "barring", "intl", "on", "1234");
    CHECK(CLI_BARRING, REQ_BARRING, "1234", "", "", "", 2, 0, "barring", "intl", "off", "1234");
    CHECK(CLI_AIRPLANE, REQ_AIRPLANE, "", "", "", "", 1, 0, "airplane", "on");
    CHECK(CLI_AIRPLANE, REQ_AIRPLANE, "", "", "", "", 0, 0, "airplane", "off");
    CHECK(CLI_NETWORK, REQ_NETWORK, "", "", "", "", 2, 0, "network", "auto");
    CHECK(CLI_NETWORK, REQ_NETWORK, "", "", "", "", 38, 0, "network", "lte");
    CHECK(CLI_NETWORK, REQ_NETWORK, "", "", "", "", 14, 0, "network", "3g");
    CHECK(CLI_NETWORK, REQ_NETWORK, "", "", "", "", 13, 0, "network", "2g");
    CHECK(CLI_OPERATOR, REQ_OPERATOR, "", "", "", "", 0, 0, "operator", "auto");
    CHECK(CLI_OPERATOR, REQ_OPERATOR, "302720", "", "", "", 0, 0, "operator", "302720");
    CHECK(CLI_OPERATOR, REQ_OPERATOR, "30272", "", "", "", 0, 0, "operator", "30272");
}

#undef CHECK

static void test_verbose_cli(void **state) {
    cli_opts opt;
    sim_request req;
    char usage[4096];
    char *retry[] = {"prog", "-v", "retry", NULL};
    char *identity[] = {"prog", "--verbose", "identity", NULL};
    char *handset[] = {"prog", "handset", NULL};
    char *manual[] = {"prog", "manual", "stk", "AT+STK=1", NULL};
    char *manual_none[] = {"prog", "manual", NULL};
    (void)state;

    assert_int_equal(cli_parse(3, retry, 1000, &opt), SIM_OK);
    assert_int_equal(opt.verbose, 1);
    assert_int_equal(opt.command, CLI_RETRY);
    assert_int_equal(cli_request(&opt, &req), SIM_OK);
    assert_int_equal(req.kind, REQ_RETRY);
    assert_string_equal(req.text, "");
    assert_string_equal(req.extra, "");
    assert_int_equal(req.n1, 0);

    assert_int_equal(cli_parse(3, identity, 1000, &opt), SIM_OK);
    assert_int_equal(opt.verbose, 1);
    assert_int_equal(opt.command, CLI_IDENTITY);
    assert_int_equal(cli_request(&opt, &req), SIM_OK);
    assert_int_equal(req.kind, REQ_IDENTITY);

    assert_int_equal(cli_parse(2, handset, 1000, &opt), SIM_OK);
    assert_int_equal(opt.command, CLI_HANDSET);
    assert_int_equal(cli_request(&opt, &req), SIM_OK);
    assert_int_equal(req.kind, REQ_HANDSET);

    assert_int_equal(cli_parse(4, manual, 1000, &opt), SIM_OK);
    assert_int_equal(opt.command, CLI_MANUAL);
    assert_int_equal(cli_request(&opt, &req), SIM_OK);
    assert_int_equal(req.kind, REQ_MANUAL);
    assert_string_equal(req.text, "stk");
    assert_string_equal(req.extra, "AT+STK=1");
    assert_int_equal(req.n1, 0);

    assert_int_equal(cli_parse(2, manual_none, 1000, &opt), SIM_ERR);
    assert_string_equal(opt.error, "missing family");

    cli_usage(usage, sizeof usage);
    assert_non_null(strstr(usage, "-v"));
    assert_non_null(strstr(usage, "manual <family>"));
    printf("verbose cli\n");
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_cli),
        cmocka_unit_test(test_cli_send),
        cmocka_unit_test(test_verbose_cli),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
