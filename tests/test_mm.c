#include <ModemManager.h>
#include <cmocka.h>
#include <string.h>

#include "sim7600/mm.h"

#pragma message "mm glib"
#pragma message "mm root inhibit released"

typedef struct {
    const char *chunks[40];
    int nchunks;
    int chunk_i;
    int spawn_rc[8];
    int spawn_pid[8];
    int spawn_fd[8];
    int spawn_i;
    char seen[8][SIM_PATH_MAX];
    int signals[8];
    int nsignals;
    int fail_signal_pid;
    int waits[8];
    int nwaits;
    int wait_i;
    int wait_ms[8];
    int nwait_ms;
    int closes;
    int last_fd;
} box;

static void join_argv(char *dst, size_t n, char *const argv[]) {
    size_t used = 0;
    int i;
    dst[0] = '\0';
    for (i = 0; argv[i] != NULL && i < 6; i++) {
        size_t len = strlen(argv[i]);
        if (used != 0 && used + 1 < n) {
            dst[used++] = ' ';
        }
        if (used + len >= n) {
            dst[n - 1] = '\0';
            return;
        }
        memcpy(dst + used, argv[i], len);
        used += len;
        dst[used] = '\0';
    }
}

static int fake_spawn(void *ctx, char *const argv[], int *pid, int *fd) {
    box *b = ctx;
    int i = b->spawn_i;
    if (i >= 8) {
        return -1;
    }
    join_argv(b->seen[i], sizeof b->seen[i], argv);
    *pid = b->spawn_pid[i];
    *fd = b->spawn_fd[i];
    b->spawn_i++;
    return b->spawn_rc[i];
}

static int fake_read(void *ctx, int fd, char *buf, size_t n) {
    box *b = ctx;
    const char *chunk;
    size_t len;
    (void)fd;
    if (b->chunk_i >= b->nchunks) {
        return 0;
    }
    chunk = b->chunks[b->chunk_i++];
    if (chunk == NULL || chunk[0] == '\0') {
        return 0;
    }
    if (strcmp(chunk, "HUGE") == 0) {
        return (int)n + 5;
    }
    if (strcmp(chunk, "FAIL") == 0) {
        return -1;
    }
    if (strcmp(chunk, "FILL") == 0) {
        memset(buf, 'x', n);
        return (int)n;
    }
    len = strlen(chunk);
    if (len > n) {
        len = n;
    }
    memcpy(buf, chunk, len);
    return (int)len;
}

static int fake_signal(void *ctx, int pid, int sig) {
    box *b = ctx;
    if (b->nsignals < 8) {
        b->signals[b->nsignals++] = sig;
    }
    if (b->fail_signal_pid != 0 && pid == b->fail_signal_pid) {
        return -1;
    }
    return 0;
}

static int fake_wait(void *ctx, int pid, int timeout_ms, int *status) {
    box *b = ctx;
    (void)pid;
    if (status != NULL) {
        *status = 0;
    }
    if (b->nwait_ms < 8) {
        b->wait_ms[b->nwait_ms++] = timeout_ms;
    }
    if (b->wait_i >= b->nwaits) {
        return -1;
    }
    return b->waits[b->wait_i++];
}

static void fake_close(void *ctx, int fd) {
    box *b = ctx;
    b->closes++;
    b->last_fd = fd;
}

static void bind(box *b, platform *io) {
    memset(io, 0, sizeof *io);
    io->ctx = b;
    io->spawn = fake_spawn;
    io->read_fd = fake_read;
    io->signal_pid = fake_signal;
    io->wait_pid = fake_wait;
    io->close_fd = fake_close;
}

static void reset_box(box *b) {
    memset(b, 0, sizeof *b);
    b->spawn_pid[0] = 10;
    b->spawn_pid[1] = 11;
    b->spawn_pid[2] = 12;
    b->spawn_pid[3] = 13;
    b->spawn_fd[0] = 3;
    b->spawn_fd[1] = 4;
    b->spawn_fd[2] = 5;
    b->spawn_fd[3] = 6;
    b->waits[0] = 0;
    b->nwaits = 1;
}

static void test_inhibited(void **state) {
    (void)state;
    assert_int_equal(mm_inhibited(NULL), 0);
    assert_int_equal(mm_inhibited(""), 0);
    assert_int_equal(mm_inhibited("nope"), 0);
    assert_int_equal(mm_inhibited("["), 0);
    assert_int_equal(mm_inhibited("successfully"), 0);
    assert_int_equal(mm_inhibited("successfully inhibited"), 1);
    assert_int_equal(mm_inhibited("xx Successfully Inhibited\n"), 1);
    assert_int_equal(mm_inhibited("sxxx successfully inhibited"), 1);
}

static void test_argv(void **state) {
    char arg[64];
    char *argv[5];
    char big[513];
    (void)state;
    assert_int_equal(mm_argv(0, "/sys/1-2", NULL, 64, argv, 5), SIM_ERR);
    assert_int_equal(mm_argv(0, "/sys/1-2", arg, 64, NULL, 5), SIM_ERR);
    assert_int_equal(mm_argv(0, "/sys/1-2", arg, 0, argv, 5), SIM_ERR);
    assert_int_equal(mm_argv(0, NULL, arg, 64, argv, 5), SIM_ERR);
    assert_int_equal(mm_argv(0, "", arg, 64, argv, 5), SIM_ERR);
    assert_int_equal(mm_argv(2, "/sys/1-2", arg, 64, argv, 5), SIM_ERR);
    assert_int_equal(mm_argv(-1, "/sys/1-2", arg, 64, argv, 5), SIM_ERR);
    assert_int_equal(mm_argv(0, "/sys/1-2", arg, 64, argv, 2), SIM_ERR);
    assert_int_equal(mm_argv(1, "/sys/1-2", arg, 64, argv, 4), SIM_ERR);
    assert_int_equal(mm_argv(0, "/sys/1-2", arg, 8, argv, 5), SIM_ERR);
    memset(big, 'p', 512);
    big[512] = '\0';
    assert_int_equal(mm_argv(0, big, arg, sizeof arg, argv, 5), SIM_ERR);
    assert_int_equal(mm_argv(0, "/sys/1-2", arg, sizeof arg, argv, 3), SIM_OK);
    assert_string_equal(argv[0], "mmcli");
    assert_string_equal(argv[1], "--inhibit-device=/sys/1-2");
    assert_null(argv[2]);
    assert_int_equal(mm_argv(1, "/sys/1-2", arg, sizeof arg, argv, 5), SIM_OK);
    assert_string_equal(argv[0], "sudo");
    assert_string_equal(argv[1], "-n");
    assert_string_equal(argv[2], "mmcli");
    assert_string_equal(argv[3], "--inhibit-device=/sys/1-2");
    assert_null(argv[4]);
}

static void test_claim(void **state) {
    box b;
    platform io;
    mm_lease claim;
    char huge[513];
    int i;
    (void)state;
    reset_box(&b);
    bind(&b, &io);
    assert_int_equal(mm_claim(&io, "/sys/1-2", NULL), SIM_ERR);
    assert_int_equal(mm_claim(NULL, "/sys/1-2", &claim), SIM_ERR);
    assert_int_equal(claim.held, 0);
    assert_int_equal(claim.pid, -1);
    assert_int_equal(mm_claim(&io, NULL, &claim), SIM_ERR);
    assert_int_equal(mm_claim(&io, "", &claim), SIM_ERR);
    io.spawn = NULL;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_ERR);
    io.spawn = fake_spawn;
    io.read_fd = NULL;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_ERR);
    io.read_fd = fake_read;
    io.signal_pid = NULL;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_ERR);
    io.signal_pid = fake_signal;
    io.wait_pid = NULL;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_ERR);
    io.wait_pid = fake_wait;

    memset(huge, 'u', 512);
    huge[512] = '\0';
    assert_int_equal(mm_claim(&io, huge, &claim), SIM_ERR);
    assert_int_equal(claim.held, 0);
    assert_int_equal(b.spawn_i, 0);
    assert_int_equal(b.nsignals, 0);

    reset_box(&b);
    bind(&b, &io);
    b.spawn_rc[0] = -1;
    b.spawn_pid[0] = 40;
    b.spawn_fd[0] = 7;
    b.chunks[0] = "successfully inhibited";
    b.nchunks = 1;
    assert_int_equal(mm_claim(&io, "/sys/devices/1-2", &claim), SIM_OK);
    assert_int_equal(claim.held, 1);
    assert_int_equal(claim.pid, 11);
    assert_int_equal(claim.fd, 4);
    assert_string_equal(b.seen[0], "mmcli --inhibit-device=/sys/devices/1-2");
    assert_string_equal(b.seen[1], "sudo -n mmcli --inhibit-device=/sys/devices/1-2");
    assert_int_equal(b.signals[0], 2);
    assert_int_equal(b.closes, 1);
    assert_int_equal(b.last_fd, 7);
    assert_int_equal(b.spawn_i, 2);

    reset_box(&b);
    bind(&b, &io);
    b.spawn_pid[0] = -1;
    b.chunks[0] = "successfully inhibited";
    b.nchunks = 1;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_OK);
    assert_int_equal(claim.pid, 11);
    assert_int_equal(b.nsignals, 0);

    reset_box(&b);
    bind(&b, &io);
    b.spawn_fd[0] = -1;
    b.chunks[0] = "successfully inhibited";
    b.nchunks = 1;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_OK);
    assert_int_equal(claim.fd, 4);
    assert_int_equal(b.closes, 0);
    assert_int_equal(b.signals[0], 2);

    reset_box(&b);
    bind(&b, &io);
    b.chunks[0] = "nope";
    b.chunks[1] = "";
    b.chunks[2] = "nope";
    b.chunks[3] = "";
    b.chunks[4] = "nope";
    b.chunks[5] = "";
    b.nchunks = 6;
    b.waits[0] = 0;
    b.waits[1] = 0;
    b.waits[2] = 0;
    b.waits[3] = 0;
    b.nwaits = 4;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_ERR);
    assert_int_equal(claim.held, 0);
    assert_int_equal(b.spawn_i, 4);
    assert_string_equal(b.seen[0], "mmcli --inhibit-device=/sys/1-2");
    assert_string_equal(b.seen[1], "sudo -n mmcli --inhibit-device=/sys/1-2");
    assert_string_equal(b.seen[2], "sudo -n pkill -f --inhibit-device=/sys/1-2");
    assert_string_equal(b.seen[3], "sudo -n mmcli --inhibit-device=/sys/1-2");

    reset_box(&b);
    bind(&b, &io);
    b.chunks[0] = "nope";
    b.chunks[1] = "";
    b.chunks[2] = "nope";
    b.chunks[3] = "";
    b.chunks[4] = "successfully inhibited";
    b.nchunks = 5;
    b.waits[0] = 0;
    b.waits[1] = 0;
    b.waits[2] = 0;
    b.nwaits = 3;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_OK);
    assert_int_equal(claim.held, 1);
    assert_int_equal(claim.pid, 13);
    assert_int_equal(claim.fd, 6);
    assert_int_equal(b.spawn_i, 4);
    assert_string_equal(b.seen[0], "mmcli --inhibit-device=/sys/1-2");
    assert_string_equal(b.seen[1], "sudo -n mmcli --inhibit-device=/sys/1-2");
    assert_string_equal(b.seen[2], "sudo -n pkill -f --inhibit-device=/sys/1-2");
    assert_string_equal(b.seen[3], "sudo -n mmcli --inhibit-device=/sys/1-2");

    reset_box(&b);
    bind(&b, &io);
    b.chunks[0] = "successfully ";
    b.chunks[1] = "inhibited";
    b.nchunks = 2;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_OK);
    assert_int_equal(claim.pid, 10);
    assert_int_equal(claim.fd, 3);
    assert_int_equal(b.spawn_i, 1);
    assert_int_equal(b.nsignals, 0);
    mm_release(&io, &claim);
    assert_int_equal(claim.held, 0);
    assert_int_equal(b.closes, 1);
    assert_int_equal(b.last_fd, 3);
    assert_int_equal(b.signals[0], 2);
    assert_int_equal(b.spawn_i, 1);
    mm_release(&io, &claim);
    assert_int_equal(b.nsignals, 1);

    reset_box(&b);
    bind(&b, &io);
    b.chunks[0] = "FILL";
    b.chunks[1] = "successfully inhibited";
    b.nchunks = 2;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_OK);
    assert_int_equal(claim.pid, 11);
    assert_int_equal(b.spawn_i, 2);

    reset_box(&b);
    bind(&b, &io);
    b.chunks[0] = "HUGE";
    b.chunks[1] = "successfully inhibited";
    b.nchunks = 2;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_OK);
    assert_int_equal(b.spawn_i, 2);

    reset_box(&b);
    bind(&b, &io);
    b.chunks[0] = "FAIL";
    b.chunks[1] = "successfully inhibited";
    b.nchunks = 2;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_OK);
    assert_int_equal(b.spawn_i, 2);

    reset_box(&b);
    bind(&b, &io);
    for (i = 0; i < 32; i++) {
        b.chunks[i] = "x";
    }
    b.chunks[32] = "successfully inhibited";
    b.nchunks = 33;
    assert_int_equal(mm_claim(&io, "/sys/1-2", &claim), SIM_OK);
    assert_int_equal(claim.pid, 11);
    assert_int_equal(b.spawn_i, 2);
}

static void test_reset(void **state) {
    box b;
    platform io;
    (void)state;
    assert_int_equal(mm_reset_ok(NULL), 0);
    assert_int_equal(mm_reset_ok(""), 0);
    assert_int_equal(mm_reset_ok("nope"), 0);
    assert_int_equal(mm_reset_ok("successfully inhibited"), 0);
    assert_int_equal(mm_reset_ok("successfully reset"), 1);
    assert_int_equal(mm_reset_ok("successfully reseted the modem\n"), 1);
    assert_int_equal(mm_reset_ok("xx Successfully Reset\n"), 1);

    reset_box(&b);
    bind(&b, &io);
    assert_int_equal(mm_reset(NULL), SIM_ERR);
    io.spawn = NULL;
    assert_int_equal(mm_reset(&io), SIM_ERR);
    io.spawn = fake_spawn;
    io.read_fd = NULL;
    assert_int_equal(mm_reset(&io), SIM_ERR);
    io.read_fd = fake_read;
    io.signal_pid = NULL;
    assert_int_equal(mm_reset(&io), SIM_ERR);
    io.signal_pid = fake_signal;
    io.wait_pid = NULL;
    assert_int_equal(mm_reset(&io), SIM_ERR);

    reset_box(&b);
    bind(&b, &io);
    b.chunks[0] = "successfully reseted the modem\n";
    b.nchunks = 1;
    assert_int_equal(mm_reset(&io), SIM_OK);
    assert_int_equal(b.spawn_i, 1);
    assert_string_equal(b.seen[0], "mmcli -m any --reset");
    assert_int_equal(b.signals[0], 2);
    assert_int_equal(b.closes, 1);
    assert_int_equal(b.last_fd, 3);

    reset_box(&b);
    bind(&b, &io);
    b.spawn_rc[0] = -1;
    b.chunks[0] = "successfully reset";
    b.nchunks = 1;
    assert_int_equal(mm_reset(&io), SIM_OK);
    assert_int_equal(b.spawn_i, 2);
    assert_string_equal(b.seen[0], "mmcli -m any --reset");
    assert_string_equal(b.seen[1], "sudo -n mmcli -m any --reset");

    reset_box(&b);
    bind(&b, &io);
    b.spawn_pid[0] = -1;
    b.chunks[0] = "successfully ";
    b.chunks[1] = "reset";
    b.nchunks = 2;
    assert_int_equal(mm_reset(&io), SIM_OK);
    assert_int_equal(b.spawn_i, 2);
    assert_string_equal(b.seen[1], "sudo -n mmcli -m any --reset");
    assert_int_equal(b.nsignals, 1);

    reset_box(&b);
    bind(&b, &io);
    b.chunks[0] = "nope";
    b.chunks[1] = "";
    b.chunks[2] = "nope";
    b.chunks[3] = "";
    b.nchunks = 4;
    b.waits[0] = 0;
    b.waits[1] = 0;
    b.nwaits = 2;
    assert_int_equal(mm_reset(&io), SIM_ERR);
    assert_int_equal(b.spawn_i, 2);
    assert_string_equal(b.seen[1], "sudo -n mmcli -m any --reset");
}

static void test_release(void **state) {
    box b;
    platform io;
    mm_lease claim;
    (void)state;
    reset_box(&b);
    bind(&b, &io);
    mm_release(&io, NULL);
    claim.pid = 5;
    claim.fd = 6;
    claim.held = 0;
    mm_release(&io, &claim);
    assert_int_equal(b.nsignals, 0);

    claim.held = 1;
    claim.pid = 5;
    claim.fd = 6;
    mm_release(NULL, &claim);
    assert_int_equal(claim.held, 0);
    assert_int_equal(b.nsignals, 0);

    claim.held = 1;
    claim.pid = 5;
    claim.fd = 6;
    io.close_fd = NULL;
    mm_release(&io, &claim);
    assert_int_equal(b.closes, 0);
    assert_int_equal(b.signals[0], 2);
    assert_int_equal(b.spawn_i, 0);

    reset_box(&b);
    bind(&b, &io);
    claim.held = 1;
    claim.pid = -1;
    claim.fd = 6;
    mm_release(&io, &claim);
    assert_int_equal(b.closes, 1);
    assert_int_equal(b.nsignals, 0);
    assert_int_equal(b.spawn_i, 0);

    reset_box(&b);
    bind(&b, &io);
    claim.held = 1;
    claim.pid = 5;
    claim.fd = 6;
    io.signal_pid = NULL;
    mm_release(&io, &claim);
    assert_int_equal(b.closes, 1);
    assert_int_equal(b.nsignals, 0);
    assert_int_equal(b.spawn_i, 0);

    reset_box(&b);
    bind(&b, &io);
    claim.held = 1;
    claim.pid = 5;
    claim.fd = 6;
    io.wait_pid = NULL;
    mm_release(&io, &claim);
    assert_int_equal(b.nsignals, 1);
    assert_int_equal(b.signals[0], 2);
    assert_int_equal(b.nwait_ms, 0);
    assert_int_equal(b.spawn_i, 0);

    reset_box(&b);
    bind(&b, &io);
    claim.held = 1;
    claim.pid = 8;
    claim.fd = 9;
    b.waits[0] = -1;
    b.waits[1] = 0;
    b.nwaits = 2;
    mm_release(&io, &claim);
    assert_int_equal(b.nsignals, 2);
    assert_int_equal(b.signals[0], 2);
    assert_int_equal(b.signals[1], 15);
    assert_int_equal(b.spawn_i, 0);
    assert_int_equal(claim.held, 0);

    reset_box(&b);
    bind(&b, &io);
    claim.held = 1;
    claim.pid = 8;
    claim.fd = 9;
    b.waits[0] = -1;
    b.waits[1] = -1;
    b.waits[2] = 0;
    b.nwaits = 3;
    mm_release(&io, &claim);
    assert_int_equal(b.nsignals, 3);
    assert_int_equal(b.signals[0], 2);
    assert_int_equal(b.signals[1], 15);
    assert_int_equal(b.signals[2], 9);
    assert_int_equal(b.nwait_ms, 3);
    assert_int_equal(b.wait_ms[0], 2000);
    assert_int_equal(b.wait_ms[1], 1000);
    assert_int_equal(b.wait_ms[2], 1000);
    assert_int_equal(b.last_fd, 9);
    assert_int_equal(b.spawn_i, 0);
    assert_int_equal(claim.held, 0);

    reset_box(&b);
    bind(&b, &io);
    claim.held = 1;
    claim.pid = 8;
    claim.fd = 9;
    b.fail_signal_pid = 8;
    b.waits[0] = -1;
    b.waits[1] = 0;
    b.nwaits = 2;
    mm_release(&io, &claim);
    assert_string_equal(b.seen[0], "sudo -n kill -s INT 8");
    assert_int_equal(b.spawn_i, 1);
    assert_int_equal(b.nsignals, 1);
    assert_int_equal(b.signals[0], 2);
    assert_int_equal(claim.held, 0);
    assert_int_equal(claim.pid, -1);
}

static void test_glib_fields(void **state) {
    const char *number = NULL;
    const char *text = NULL;
    const char *apn = NULL;
    (void)state;
    assert_string_equal(mm_registration_label(MM_MODEM_3GPP_REGISTRATION_STATE_HOME), "home");
    assert_string_equal(mm_registration_label(MM_MODEM_3GPP_REGISTRATION_STATE_ROAMING), "roaming");
    assert_string_equal(mm_registration_label(MM_MODEM_3GPP_REGISTRATION_STATE_IDLE), "unknown");
    assert_string_equal(mm_registration_label(MM_MODEM_3GPP_REGISTRATION_STATE_UNKNOWN), "unknown");
    assert_string_equal(mm_registration_label(MM_MODEM_3GPP_REGISTRATION_STATE_HOME_SMS_ONLY), "unknown");
    assert_string_equal(mm_registration_label(-1), "unknown");
    assert_int_equal(mm_signal_percent(0), 0);
    assert_int_equal(mm_signal_percent(40), 40);
    assert_int_equal(mm_signal_percent(100), 100);
    assert_int_equal(mm_signal_percent(101), 100);
    assert_int_equal(mm_signal_percent(1000), 100);
    assert_int_equal(mm_sms_fields(NULL, "hi", &number, &text), SIM_ERR);
    assert_int_equal(mm_sms_fields("", "hi", &number, &text), SIM_ERR);
    assert_int_equal(mm_sms_fields("+1555", NULL, &number, &text), SIM_ERR);
    assert_int_equal(mm_sms_fields("+1555", "", &number, &text), SIM_ERR);
    assert_int_equal(mm_sms_fields("+1555", "hi", NULL, &text), SIM_ERR);
    assert_int_equal(mm_sms_fields("+1555", "hi", &number, NULL), SIM_ERR);
    assert_int_equal(mm_sms_fields("+15551212", "hello", &number, &text), SIM_OK);
    assert_string_equal(number, "+15551212");
    assert_string_equal(text, "hello");
    assert_int_equal(mm_bearer_apn(NULL, &apn), SIM_ERR);
    assert_int_equal(mm_bearer_apn("", &apn), SIM_ERR);
    assert_int_equal(mm_bearer_apn("internet", NULL), SIM_ERR);
    assert_int_equal(mm_bearer_apn("internet", &apn), SIM_OK);
    assert_string_equal(apn, "internet");
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_inhibited),
        cmocka_unit_test(test_argv),
        cmocka_unit_test(test_claim),
        cmocka_unit_test(test_reset),
        cmocka_unit_test(test_release),
        cmocka_unit_test(test_glib_fields),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
