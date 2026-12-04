#include <cmocka.h>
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
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_cli),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
