#define _XOPEN_SOURCE 700

#include <cmocka.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/pdu.h"
#include "sim7600/session.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include "session_fake.h"
#include "../src/core/session_internal.h"

static int wait_negative(void *ctx, int fd, int timeout_ms) {
    (void)ctx;
    (void)fd;
    (void)timeout_ms;
    return -1;
}

static void print_log(const char *path) {
    FILE *in = fopen(path, "r");
    char buf[512];
    if (in == NULL) {
        return;
    }
    while (fgets(buf, sizeof buf, in) != NULL) {
        fputs(buf, stderr);
    }
    fclose(in);
}

static int repo_root(char *out, size_t n) {
    char path[512];
    char *slash;
    if (__FILE__[0] == '/') {
        snprintf(path, sizeof path, "%s", __FILE__);
    } else {
        char cwd[256];
        if (getcwd(cwd, sizeof cwd) == NULL) {
            return -1;
        }
        snprintf(path, sizeof path, "%s/%s", cwd, __FILE__);
    }
    slash = strrchr(path, '/');
    if (slash == NULL) {
        return -1;
    }
    *slash = '\0';
    slash = strrchr(path, '/');
    if (slash == NULL) {
        return -1;
    }
    *slash = '\0';
    if (strlen(path) + 1 > n) {
        return -1;
    }
    memcpy(out, path, strlen(path) + 1);
    return 0;
}

/* Compile the call panel and click Take call. The session test does not link the UI. */
static void assert_call_panel_take(void) {
    static const char driver_a[] =
        "#include \"app_internal.h\"\n"
        "#include <stdio.h>\n"
        "#include <string.h>\n"
        "void *call_panel_widget(void *ui);\n"
        "int call_hold_chld(const char *waiting) {\n"
        "    (void)waiting;\n"
        "    return 2;\n"
        "}\n"
        "GtkWidget *vbox_new(void) {\n"
        "    return gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);\n"
        "}\n"
        "gboolean hide_on_close(GtkWindow *win, gpointer user) {\n"
        "    (void)win;\n"
        "    (void)user;\n"
        "    return TRUE;\n"
        "}\n"
        "const char *editable_text(GtkWidget *widget) {\n"
        "    const char *text = gtk_editable_get_text(GTK_EDITABLE(widget));\n"
        "    return text != NULL ? text : \"\";\n"
        "}\n"
        "void open_chat(Ui *ui, const char *number) {\n"
        "    (void)ui;\n"
        "    (void)number;\n"
        "}\n"
        "static int tree_has(GtkWidget *w, const char *want) {\n"
        "    GtkWidget *child;\n"
        "    const char *text = NULL;\n"
        "    if (GTK_IS_BUTTON(w)) {\n"
        "        text = gtk_button_get_label(GTK_BUTTON(w));\n"
        "    } else if (GTK_IS_CHECK_BUTTON(w)) {\n"
        "        text = gtk_check_button_get_label(GTK_CHECK_BUTTON(w));\n"
        "    } else if (GTK_IS_LABEL(w)) {\n"
        "        text = gtk_label_get_text(GTK_LABEL(w));\n"
        "    }\n"
        "    if (text != NULL && strcmp(text, want) == 0) {\n"
        "        return 1;\n"
        "    }\n"
        "    for (child = gtk_widget_get_first_child(w); child != NULL; child = gtk_widget_get_next_sibling(child)) {\n"
        "        if (tree_has(child, want)) {\n"
        "            return 1;\n"
        "        }\n"
        "    }\n"
        "    return 0;\n"
        "}\n"
        "static GtkWidget *find_button(GtkWidget *w, const char *want) {\n"
        "    GtkWidget *child;\n"
        "    if (GTK_IS_BUTTON(w)) {\n"
        "        const char *text = gtk_button_get_label(GTK_BUTTON(w));\n"
        "        if (text != NULL && strcmp(text, want) == 0) {\n"
        "            return w;\n"
        "        }\n"
        "    }\n"
        "    for (child = gtk_widget_get_first_child(w); child != NULL; child = gtk_widget_get_next_sibling(child)) {\n"
        "        GtkWidget *hit = find_button(child, want);\n"
        "        if (hit != NULL) {\n"
        "            return hit;\n"
        "        }\n"
        "    }\n"
        "    return NULL;\n"
        "}\n";
    static const char driver_b[] =
        "static GtkWidget *find_entry(GtkWidget *w) {\n"
        "    GtkWidget *child;\n"
        "    if (GTK_IS_ENTRY(w)) {\n"
        "        return w;\n"
        "    }\n"
        "    for (child = gtk_widget_get_first_child(w); child != NULL; child = gtk_widget_get_next_sibling(child)) {\n"
        "        GtkWidget *hit = find_entry(child);\n"
        "        if (hit != NULL) {\n"
        "            return hit;\n"
        "        }\n"
        "    }\n"
        "    return NULL;\n"
        "}\n"
        "int main(void) {\n"
        "    Ui ui;\n"
        "    GtkWidget *panel;\n"
        "    GtkWidget *take;\n"
        "    GtkWidget *add;\n"
        "    GtkWidget *deflect;\n"
        "    GtkWidget *entry;\n"
        "    static const char *need[] = {\n"
        "        \"Answer\", \"Decline\", \"Hang up\", \"Mute\", \"Speaker mute\", \"DTMF\",\n"
        "        \"Hold\", \"Swap\", \"Add a call\", \"Take call\", \"Audio route\", \"Deflect\"\n"
        "    };\n"
        "    size_t i;\n"
        "    gtk_init();\n"
        "    memset(&ui, 0, sizeof ui);\n"
        "    g_mutex_init(&ui.req_mu);\n"
        "    g_mutex_init(&ui.model_mu);\n"
        "    panel = call_panel_widget(&ui);\n"
        "    if (panel == NULL) {\n"
        "        fprintf(stderr, \"call_panel_widget returned null\\n\");\n"
        "        return 2;\n"
        "    }\n"
        "    for (i = 0; i < sizeof need / sizeof need[0]; i++) {\n"
        "        if (!tree_has(panel, need[i])) {\n"
        "            fprintf(stderr, \"missing %s\\n\", need[i]);\n"
        "            return 3;\n"
        "        }\n"
        "    }\n"
        "    take = find_button(panel, \"Take call\");\n"
        "    if (take == NULL) {\n"
        "        return 4;\n"
        "    }\n"
        "    g_signal_emit_by_name(take, \"clicked\");\n"
        "    if (ui.req_n != 1 || ui.reqs[0].kind != REQ_ANSWER) {\n"
        "        fprintf(stderr, \"Take call requests %d kind %d\\n\", ui.req_n,\n"
        "                ui.req_n > 0 ? ui.reqs[0].kind : -1);\n"
        "        return 5;\n"
        "    }\n"
        "    entry = find_entry(panel);\n"
        "    add = find_button(panel, \"Add a call\");\n"
        "    if (entry == NULL || add == NULL) {\n"
        "        return 6;\n"
        "    }\n"
        "    gtk_editable_set_text(GTK_EDITABLE(entry), \"+15551212\");\n"
        "    g_signal_emit_by_name(add, \"clicked\");\n"
        "    if (ui.req_n != 2 || ui.reqs[1].kind != REQ_DIAL || strcmp(ui.reqs[1].text, \"+15551212\") != 0) {\n"
        "        fprintf(stderr, \"add call did not send REQ_DIAL\\n\");\n"
        "        return 7;\n"
        "    }\n"
        "    deflect = find_button(panel, \"Deflect\");\n"
        "    if (deflect == NULL) {\n"
        "        return 8;\n"
        "    }\n"
        "    g_signal_emit_by_name(deflect, \"clicked\");\n"
        "    if (ui.req_n != 3 || ui.reqs[2].kind != REQ_HOLD || ui.reqs[2].n1 != 4) {\n"
        "        fprintf(stderr, \"deflect did not send REQ_HOLD 4\\n\");\n"
        "        return 9;\n"
        "    }\n"
        "    g_mutex_clear(&ui.req_mu);\n"
        "    g_mutex_clear(&ui.model_mu);\n"
        "    printf(\"panel take call\\n\");\n"
        "    return 0;\n"
        "}\n";
    static const char script[] =
        "#!/bin/sh\n"
        "set -eu\n"
        "root=$1\n"
        "work=$2\n"
        "cd \"$work\"\n"
        "if command -v gcc-14 >/dev/null 2>&1; then cc=gcc-14\n"
        "elif command -v clang >/dev/null 2>&1; then cc=clang\n"
        "else cc=cc\n"
        "fi\n"
        "cflags=$(pkg-config --cflags gtk4)\n"
        "libs=$(pkg-config --libs gtk4)\n"
        "\"$cc\" -std=c11 -ffunction-sections -fdata-sections $cflags "
        "-I \"$root/include\" -I \"$root/src/ui\" -o panel-take driver.c "
        "\"$root/src/ui/app_call.c\" \"$root/src/ui/app_request.c\" \"$root/src/core/str.c\" "
        "-Wl,--gc-sections $libs >compile.log 2>&1\n"
        "./panel-take >run.log 2>&1\n";
    char root[512];
    char dir[] = "/tmp/sim7600-panel-XXXXXX";
    char cmd[1200];
    int status;
    FILE *out;
    assert_int_equal(repo_root(root, sizeof root), 0);
    assert_non_null(mkdtemp(dir));
    snprintf(cmd, sizeof cmd, "%s/driver.c", dir);
    out = fopen(cmd, "w");
    assert_non_null(out);
    assert_int_equal(fwrite(driver_a, 1, sizeof driver_a - 1, out), sizeof driver_a - 1);
    assert_int_equal(fwrite(driver_b, 1, sizeof driver_b - 1, out), sizeof driver_b - 1);
    fclose(out);
    snprintf(cmd, sizeof cmd, "%s/build.sh", dir);
    out = fopen(cmd, "w");
    assert_non_null(out);
    assert_int_equal(fwrite(script, 1, sizeof script - 1, out), sizeof script - 1);
    fclose(out);
    assert_int_equal(chmod(cmd, 0700), 0);
    snprintf(cmd, sizeof cmd, "%s/build.sh '%s' '%s'", dir, root, dir);
    status = system(cmd);
    if (status != 0) {
        char log[512];
        fprintf(stderr, "panel helper build status %d\n", status);
        snprintf(log, sizeof log, "%s/compile.log", dir);
        print_log(log);
        snprintf(log, sizeof log, "%s/run.log", dir);
        print_log(log);
    }
    assert_true(WIFEXITED(status));
    assert_int_equal(WEXITSTATUS(status), 0);
    snprintf(cmd, sizeof cmd, "%s/driver.c", dir);
    unlink(cmd);
    snprintf(cmd, sizeof cmd, "%s/build.sh", dir);
    unlink(cmd);
    snprintf(cmd, sizeof cmd, "%s/panel-take", dir);
    unlink(cmd);
    snprintf(cmd, sizeof cmd, "%s/compile.log", dir);
    unlink(cmd);
    snprintf(cmd, sizeof cmd, "%s/run.log", dir);
    unlink(cmd);
    rmdir(dir);
}

void session_plan_gaps(void **state) {
    fake_io fake;
    platform io;
    app_config cfg;
    session *modem;
    store *db;
    sim_request req;
    session_event ev;
    session_info info;
    store_message messages[8];
    store_call calls[16];
    cmd_list list;
    char dir[] = "/tmp/sim7600-gaps-XXXXXX";
    char db_path[256];
    char small_path[256];
    char big_path[256];
    char number[SIM_NUM_MAX];
    char hex[10][400];
    pdu_message decoded;
    const char *payload;
    size_t payload_n = 0;
    int count = 0;
    int saw_data = 0;
    int notifies = 0;
    int i;
    int64_t id = 0;
    char *fsmem;
    char *tran;
    (void)state;
    assert_call_panel_take();
    sim_alloc_reset();
    assert_int_equal(at_number("12", number, sizeof number), SIM_DENIED);
    assert_int_equal(dial_command("12", number, sizeof number), SIM_DENIED);
    assert_int_equal(pdu_build_submits("12", "hello", 0, hex, &count), SIM_DENIED);
    assert_int_equal(call_result("NO CARRIER", number, sizeof number), 1);
    assert_string_equal(number, "ended");

    config_init(&cfg);
    sim_copy(cfg.apn, sizeof cfg.apn, "internet");
    assert_int_equal(data_up_plan(&cfg, 0, &list), SIM_OK);
    assert_non_null(strstr(list.cmd[list.n - 1], "QCRMCALL=1,1"));
    assert_int_equal(data_up_plan(&cfg, 1, &list), SIM_OK);
    assert_string_equal(list.cmd[list.n - 1], "AT+CGPADDR=1");
    assert_int_equal(list_has(&list, "AT+NETOPEN"), 1);
    assert_int_equal(data_up_plan(&cfg, 2, &list), SIM_OK);
    assert_string_equal(list.cmd[list.n - 1], "AT+CGPADDR=1");
    assert_int_equal(list_has(&list, "AT+CGACT=1,1"), 1);
    assert_int_equal(data_down_plan(1, &list), SIM_OK);
    assert_string_equal(list.cmd[0], "AT+NETCLOSE");
    assert_int_equal(data_down_plan(2, &list), SIM_OK);
    assert_string_equal(list.cmd[0], "AT+CGACT=0,1");

    sim_copy(cfg.mail_smtp, sizeof cfg.mail_smtp, "smtp.example.com");
    cfg.mail_smtp_port = 465;
    sim_copy(cfg.mail_from, sizeof cfg.mail_from, "me@example.com");
    cfg.mail_ssl = 0;
    assert_int_equal(mail_send_plan(&cfg, "a@b.c", "Hi", "body", NULL, &list), SIM_OK);
    assert_int_equal(list_has(&list, "AT+EMAILSSL=0"), 1);
    cfg.mail_ssl = 1;
    assert_int_equal(mail_send_plan(&cfg, "a@b.c", "Hi", "body", NULL, &list), SIM_OK);
    assert_int_equal(list_has(&list, "AT+EMAILSSL=1"), 1);
    cfg.mail_ssl = 2;
    assert_int_equal(mail_send_plan(&cfg, "a@b.c", "Hi", "body", NULL, &list), SIM_OK);
    assert_int_equal(list_has(&list, "AT+EMAILSSL=2"), 1);

    assert_non_null(mkdtemp(dir));
    snprintf(db_path, sizeof db_path, "%s/messenger.sqlite3", dir);
    snprintf(small_path, sizeof small_path, "%s/note.txt", dir);
    snprintf(big_path, sizeof big_path, "%s/big.bin", dir);
    db = store_open(db_path);
    assert_non_null(db);
    assert_int_equal(store_add_message(db, "12", "in", "x", "2026-01-01T00:00:00Z", "received", 1, "", &id), SIM_OK);
    assert_int_equal(pdu_build_submits("+15551212", "hello", 0, hex, &count), SIM_OK);
    assert_int_equal(pdu_decode(hex[0], &decoded), SIM_OK);
    assert_string_equal(decoded.number, "+15551212");

    {
        FILE *out = fopen(small_path, "wb");
        int big;
        assert_non_null(out);
        assert_int_equal(fwrite("abc", 1, 3, out), 3);
        fclose(out);
        big = open(big_path, O_CREAT | O_TRUNC | O_WRONLY, 0600);
        assert_true(big >= 0);
        assert_int_equal(ftruncate(big, 5242881), 0);
        close(big);
    }

    memset(&fake, 0, sizeof fake);
    sim_copy(fake.pdu, sizeof fake.pdu, hex[0]);
    fake.plan = 1;
    arm_platform(&io, &fake);
    config_init(&cfg);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    sim_copy(cfg.apn, sizeof cfg.apn, "internet");
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    session_info_copy(modem, &info);
    assert_int_equal(info.caps.links, 10);
    assert_int_equal(info.data_internal, 0);

    {
        char missing[256];
        int (*saved_size)(void *, const char *, int64_t *);
        int (*saved_read)(void *, const char *, char *, size_t, size_t *);
        assert_int_equal(load_stage(modem, ""), SIM_OK);
        snprintf(missing, sizeof missing, "%s/absent.bin", dir);
        assert_int_equal(load_stage(modem, missing), SIM_ERR);
        assert_int_equal(load_stage(modem, big_path), SIM_TRUNCATED);
        assert_int_equal(load_stage(modem, small_path), SIM_OK);
        assert_int_equal(modem->stage_len, 3);
        assert_memory_equal(modem->stage, "abc", 3);
        assert_int_equal(chmod(small_path, 0), 0);
        assert_int_equal(load_stage(modem, small_path), SIM_ERR);
        assert_int_equal(chmod(small_path, 0600), 0);
        saved_size = modem->io.file_size;
        saved_read = modem->io.read_file;
        modem->io.file_size = NULL;
        assert_int_equal(load_stage(modem, small_path), SIM_ERR);
        modem->io.file_size = saved_size;
        modem->io.read_file = NULL;
        assert_int_equal(load_stage(modem, small_path), SIM_ERR);
        modem->io.read_file = saved_read;
        assert_int_equal(load_stage(modem, ""), SIM_OK);
    }

    {
        char chunk[5000];
        http_append_bytes(modem, NULL, 4);
        http_append_bytes(modem, "x", 0);
        assert_int_equal(modem->http_len, 0);
        http_append(modem, NULL);
        http_append(modem, "");
        http_append(modem, "+HTTPREAD: 1");
        assert_int_equal(modem->http_len, 0);
        http_append_bytes(modem, "abc", 3);
        assert_int_equal(modem->http_len, 3);
        assert_memory_equal(modem->http, "abc", 3);
        http_append(modem, "+HTTPREAD: 9");
        assert_int_equal(modem->http_len, 3);
        http_append(modem, "z");
        assert_int_equal(modem->http_len, 5);
        assert_memory_equal(modem->http, "abc\nz", 5);
        while (modem->ev_count > 0) {
            assert_int_equal(session_poll(modem, &ev), 1);
        }
        sim_alloc_fail_from(0);
        memset(chunk, 'C', sizeof chunk);
        http_append_bytes(modem, chunk, sizeof chunk);
        assert_int_equal(session_poll(modem, &ev), 1);
        assert_int_equal(ev.kind, EV_ERROR);
        assert_string_equal(ev.text, "HTTP response could not be stored");
        assert_int_equal(modem->ev_count, 0);
        assert_int_equal(modem->http_len, 5);
        assert_memory_equal(modem->http, "abc\nz", 5);
        sim_alloc_reset();
        http_reset(modem);
    }

    {
        size_t sock_n = 7;
        const char *sock = session_socket_log(NULL, &sock_n);
        assert_string_equal(sock, "");
        assert_int_equal(sock_n, 0);
        transcript_add(NULL, NULL, 2);
        transcript_add(modem, NULL, 2);
        transcript_add(modem, "hi", 0);
        sock_n = 7;
        sock = session_socket_log(modem, &sock_n);
        assert_string_equal(sock, "");
        assert_int_equal(sock_n, 0);
        sim_alloc_fail_from(0);
        transcript_add(modem, "hi", 2);
        sock_n = 7;
        sock = session_socket_log(modem, &sock_n);
        assert_string_equal(sock, "");
        assert_int_equal(sock_n, 0);
        sim_alloc_reset();
        transcript_add(modem, "hi", 2);
        sock = session_socket_log(modem, &sock_n);
        assert_string_equal(sock, "hi");
        assert_int_equal(sock_n, 2);
    }

    memset(&req, 0, sizeof req);
    req.kind = REQ_HTTP;
    sim_copy(req.name, sizeof req.name, "GET");
    sim_copy(req.extra, sizeof req.extra, "https://example.com");
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_HTTP_CONSOLE;
    sim_copy(req.text, sizeof req.text, "AT+HTTPINIT");
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_FTP;
    req.n1 = FTP_LIST;
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_MAIL_SEND;
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_OPEN;
    req.n2 = 80;
    sim_copy(req.extra, sizeof req.extra, "example.com");
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_LISTEN;
    req.n2 = 80;
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_SEND;
    sim_copy(req.text, sizeof req.text, "hi");
    expect_now(modem, &req, "Start the modem data stack first");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SOCKET_CLOSE;
    expect_now(modem, &req, "Start the modem data stack first");

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 80; i++) {
        if (session_poll(modem, &ev) == 1 && strcmp(ev.text, "Disconnect the modem data stack first") == 0) {
            assert_true(0);
        }
        session_info_copy(modem, &info);
        if (info.data_internal) {
            break;
        }
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.data_up, 1);
    assert_int_equal(info.data_internal, 1);
    assert_non_null(strstr(fake.sent, "AT+NETOPEN\n"));
    assert_non_null(strstr(fake.sent, "AT+CGPADDR=1\n"));

    clear_sent(&fake);
    {
        char http_path[256];
        char url[320];
        FILE *fp;
        snprintf(http_path, sizeof http_path, "%s/http.txt", dir);
        fp = fopen(http_path, "wb");
        assert_non_null(fp);
        assert_int_equal(fwrite("hello\nworld", 1, 11, fp), 11);
        fclose(fp);
        snprintf(url, sizeof url, "file://%s", http_path);
        memset(&req, 0, sizeof req);
        req.kind = REQ_HTTP;
        sim_copy(req.name, sizeof req.name, "GET");
        sim_copy(req.extra, sizeof req.extra, url);
        assert_int_equal(session_request(modem, &req), SIM_OK);
        assert_int_equal(pump_some(modem, 40, &ev, EV_HTTP, NULL), 1);
        payload = session_payload(modem, &payload_n);
        assert_non_null(payload);
        assert_int_equal(payload_n, 11);
        assert_memory_equal(payload, "hello\nworld", 11);
        assert_null(strstr(fake.sent, "AT+HTTPINIT\n"));
        unlink(http_path);
    }

    sim_copy(cfg.ftp_host, sizeof cfg.ftp_host, "127.0.0.1");
    cfg.ftp_port = 1;
    sim_copy(cfg.mail_smtp, sizeof cfg.mail_smtp, "127.0.0.1");
    cfg.mail_smtp_port = 1;
    sim_copy(cfg.mail_from, sizeof cfg.mail_from, "me@example.com");
    cfg.mail_ssl = 2;
    session_set_config(modem, &cfg);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_FTP;
    req.n1 = FTP_PUT;
    sim_copy(req.path, sizeof req.path, small_path);
    sim_copy(req.extra, sizeof req.extra, "note.txt");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 40, &ev, EV_ERROR, "FTP transfer failed"), 1);
    assert_null(strstr(fake.sent, "AT+CFTPSSTART\n"));
    assert_null(strstr(fake.sent, "AT+FSMEM\n"));

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_MAIL_SEND;
    sim_copy(req.extra, sizeof req.extra, "a@b.c");
    sim_copy(req.name, sizeof req.name, "Hi");
    sim_copy(req.text, sizeof req.text, "hi");
    sim_copy(req.path, sizeof req.path, small_path);
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 40, &ev, EV_ERROR, "Mail transfer failed"), 1);
    assert_null(strstr(fake.sent, "AT+EMAILSSL=2\n"));
    assert_null(strstr(fake.sent, "AT+FSMEM\n"));

    memset(&req, 0, sizeof req);
    req.kind = REQ_SAVE_CONTACT;
    sim_copy(req.text, sizeof req.text, "+15551212");
    sim_copy(req.name, sizeof req.name, "Ada");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    pump_some(modem, 10, NULL, 0, NULL);

    notifies = 0;
    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_NOTIFY) {
            notifies++;
        }
    }
    assert_int_equal(notifies, 0);

    notifies = 0;
    sim_copy(fake.inject, sizeof fake.inject, "\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    memset(&ev, 0, sizeof ev);
    for (i = 0; i < 30; i++) {
        session_event got;
        if (session_poll(modem, &got) == 1 && got.kind == EV_NOTIFY) {
            notifies++;
            ev = got;
        }
    }
    assert_int_equal(notifies, 1);
    assert_string_equal(ev.text, "Ada");
    assert_string_equal(ev.extra, "");
    session_info_copy(modem, &info);
    assert_string_equal(info.call_peer, "+15551212");

    sim_copy(fake.inject, sizeof fake.inject, "\r\nNO CARRIER\r\n");
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    assert_true(session_calls(modem, calls, 8) >= 1);
    assert_string_equal(calls[0].result, "missed");

    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 2);
    assert_non_null(strstr(fake.sent, "ATA\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
    }
    count = session_calls(modem, calls, 8);
    assert_true(count >= 2);
    assert_string_equal(calls[count - 1].result, "answered");
    assert_non_null(strstr(fake.sent, "AT+CHUP\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));

    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DECLINE;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
    }
    count = session_calls(modem, calls, 8);
    assert_string_equal(calls[count - 1].result, "declined");
    assert_non_null(strstr(fake.sent, "AT+CHUP\n"));
    assert_null(strstr(fake.sent, "AT+CPCMREG"));
    clear_sent(&fake);
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 20; i++) {
        session_poll(modem, &ev);
    }
    assert_null(strstr(fake.sent, "AT+CPCMREG"));

    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    memset(&req, 0, sizeof req);
    req.kind = REQ_ANSWER;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    sim_copy(fake.inject, sizeof fake.inject, "\r\nNO CARRIER\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
    }
    count = session_calls(modem, calls, 8);
    assert_string_equal(calls[count - 1].result, "answered");

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15557777");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "ATD+15557777;\n") != NULL && info.call_state == 3) {
            break;
        }
    }
    assert_int_equal(info.call_state, 3);
    assert_int_equal(info.call_answered, 0);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15558888");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int saw = 0;
        for (i = 0; i < 20; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR &&
                strcmp(ev.text, "A call is already in progress") == 0) {
                saw = 1;
            }
        }
        assert_int_equal(saw, 1);
    }
    assert_null(strstr(fake.sent, "ATD+15558888;"));
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);
    count = session_calls(modem, calls, 16);
    assert_string_equal(calls[count - 1].result, "ended");

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15556666");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (strstr(fake.sent, "ATD+15556666;\n") != NULL && info.call_state == 3) {
            break;
        }
    }
    assert_int_equal(info.call_state, 3);
    queue_text(&fake, "\r\nVOICE CALL: BEGIN\r\n");
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 2) {
            break;
        }
    }
    assert_int_equal(info.call_state, 2);
    assert_int_equal(info.call_answered, 1);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);
    count = session_calls(modem, calls, 16);
    assert_string_equal(calls[count - 1].result, "answered");

    count = session_calls(modem, calls, 16);
    clear_sent(&fake);
    sim_copy(fake.inject, sizeof fake.inject, "\r\nNO CARRIER\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    assert_int_equal(session_calls(modem, calls, 16), count);
    assert_null(strstr(fake.sent, "AT+CEER"));
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 0);
    assert_int_equal(info.connected, 1);

    notifies = 0;
    sim_copy(fake.inject, sizeof fake.inject, "\r\n+CLIP: \"+15550001\",145,,,,0\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    memset(&ev, 0, sizeof ev);
    for (i = 0; i < 30; i++) {
        session_event got;
        if (session_poll(modem, &got) == 1 && got.kind == EV_NOTIFY) {
            notifies++;
            ev = got;
        }
    }
    assert_int_equal(notifies, 1);
    assert_string_equal(ev.text, "+15550001");
    assert_string_equal(ev.extra, "");
    session_info_copy(modem, &info);
    assert_string_equal(info.call_peer, "+15550001");
    assert_int_equal(info.call_state, 1);
    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    session_info_copy(modem, &info);
    assert_string_equal(info.call_peer, "+15550001");
    assert_int_equal(info.call_state, 1);
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);

    clear_sent(&fake);
    fake.next_error = 1;
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15550115");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0 && strstr(fake.sent, "ATD+15550115;\n") != NULL) {
            break;
        }
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 0);
    count = session_calls(modem, calls, 16);
    assert_string_equal(calls[count - 1].result, "failed");
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DIAL;
    sim_copy(req.text, sizeof req.text, "+15550116");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        if (strstr(fake.sent, "ATD+15550116;\n") != NULL) {
            break;
        }
    }
    assert_non_null(strstr(fake.sent, "ATD+15550116;\n"));
    memset(&req, 0, sizeof req);
    req.kind = REQ_HANGUP;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0 && strstr(fake.sent, "AT+CHUP\n") != NULL) {
            break;
        }
    }
    assert_int_equal(info.call_state, 0);

    sim_copy(fake.inject, sizeof fake.inject, "\r\nRING\r\n+CLIP: \"+15551212\",145,,,,0\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 30; i++) {
        session_poll(modem, &ev);
    }
    clear_sent(&fake);
    fake.next_no_carrier = 1;
    memset(&req, 0, sizeof req);
    req.kind = REQ_DECLINE;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.call_state == 0 && strstr(fake.sent, "AT+CHUP\n") != NULL) {
            break;
        }
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.call_state, 0);
    count = session_calls(modem, calls, 16);
    assert_string_equal(calls[count - 1].result, "declined");
    printf("call failure clears\n");

    memset(&req, 0, sizeof req);
    req.kind = REQ_SEEN;
    sim_copy(req.text, sizeof req.text, "+15551212");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    pump_some(modem, 10, NULL, 0, NULL);
    notifies = 0;
    snprintf(fake.inject, sizeof fake.inject, "\r\n+CMT: ,%d\r\n%s\r\n", (int)(strlen(fake.pdu) / 2), fake.pdu);
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        if (session_poll(modem, &ev) == 1 && ev.kind == EV_NOTIFY) {
            notifies++;
        }
    }
    assert_int_equal(notifies, 0);

    memset(&req, 0, sizeof req);
    req.kind = REQ_SEEN;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    pump_some(modem, 10, NULL, 0, NULL);
    notifies = 0;
    snprintf(fake.inject, sizeof fake.inject, "\r\n+CMT: ,%d\r\n%s\r\n", (int)(strlen(fake.pdu) / 2), fake.pdu);
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_event got;
        if (session_poll(modem, &got) == 1 && got.kind == EV_NOTIFY) {
            notifies++;
        }
    }
    assert_int_equal(notifies, 0);

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_SYNC_SMS;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    assert_int_equal(pump_some(modem, 200, &ev, EV_REFRESH, "SMS sync finished"), 1);
    assert_non_null(strstr(fake.sent, "AT+CMGD=4\n"));
    assert_null(strstr(fake.sent, "AT+CMGD=9\n"));
    assert_int_equal(session_messages(modem, "+15551212", messages, 8), 0);

    clear_sent(&fake);
    snprintf(fake.inject, sizeof fake.inject, "\r\n+CMTI: \"ME\",2\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_VOLUME;
    req.n1 = 3;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 80 && strstr(fake.sent, "AT+CMGD=2\n") == NULL; i++) {
        session_poll(modem, &ev);
    }
    assert_non_null(strstr(fake.sent, "AT+CMGD=2\n"));

    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 0;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 100; i++) {
        if (session_poll(modem, &ev) == 1 && strstr(ev.text, "Disconnect") != NULL) {
            assert_string_equal(ev.text, "");
        }
        session_info_copy(modem, &info);
        if (info.data_up && !info.data_internal && strstr(fake.sent, "AT$QCRMCALL=1,1\n") != NULL) {
            break;
        }
    }
    assert_non_null(strstr(fake.sent, "AT+NETCLOSE\n"));
    fsmem = strstr(fake.sent, "AT+NETCLOSE\n");
    tran = strstr(fake.sent, "AT$QCRMCALL=1,1\n");
    assert_non_null(tran);
    assert_true(fsmem < tran);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.cip_mode = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    session_info_copy(modem, &info);
    assert_int_equal(info.caps.links, 5);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.cip_mode = 2;
    fake.cipmux_range = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    session_info_copy(modem, &info);
    assert_int_equal(info.caps.links, 10);
    assert_non_null(strstr(fake.sent, "AT+CIPMUX?"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.stat_mode = 1;
    arm_platform(&io, &fake);
    saw_data = 0;
    modem = boot_modem(&fake, &io, &cfg, db, &saw_data);
    session_info_copy(modem, &info);
    assert_int_equal(saw_data, 1);
    assert_int_equal(info.data_up, 1);
    assert_int_equal(info.data_internal, 0);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.stat_mode = 2;
    arm_platform(&io, &fake);
    saw_data = 0;
    modem = boot_modem(&fake, &io, &cfg, db, &saw_data);
    session_info_copy(modem, &info);
    assert_int_equal(saw_data, 1);
    assert_int_equal(info.data_up, 1);
    assert_int_equal(info.data_internal, 1);
    assert_non_null(strstr(fake.sent, "AT+NETOPEN?\n"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.net_mode = 1;
    fake.stat_mode = 3;
    arm_platform(&io, &fake);
    saw_data = 0;
    modem = boot_modem(&fake, &io, &cfg, db, &saw_data);
    session_info_copy(modem, &info);
    assert_int_equal(info.data_internal, 1);
    assert_non_null(strstr(fake.sent, "AT+CGACT?\n"));
    assert_null(strstr(fake.sent, "AT+NETOPEN?\n"));
    clear_sent(&fake);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
    }
    assert_non_null(strstr(fake.sent, "AT+CGACT=1,1\n"));
    assert_non_null(strstr(fake.sent, "AT+CGPADDR=1\n"));
    assert_null(strstr(fake.sent, "AT+NETOPEN\n"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    fake.net_mode = 2;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    assert_non_null(strstr(fake.sent, "AT$QCRMCALL?\n"));
    assert_null(strstr(fake.sent, "AT+NETOPEN?\n"));
    assert_null(strstr(fake.sent, "AT+CGACT?\n"));
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    expect_now(modem, &req, "This modem does not support that tool");
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 0;
    clear_sent(&fake);
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
    }
    assert_non_null(strstr(fake.sent, "AT$QCRMCALL=1,1\n"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    arm_platform(&io, &fake);
    io.wait_fd = wait_negative;
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    assert_int_equal(session_wait(modem, 20), 0);
    sim_copy(fake.inject, sizeof fake.inject, "cereg5");
    fake.now = 20000;
    for (i = 0; i < 40; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.registered == 5) {
            break;
        }
    }
    assert_int_equal(info.registered, 5);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    clear_sent(&fake);
    sim_copy(fake.inject, sizeof fake.inject, "\r\n+NETOPEN: 1\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int saw_fail = 0;
        for (i = 0; i < 80; i++) {
            if (session_poll(modem, &ev) == 1 && ev.kind == EV_ERROR && strcmp(ev.text, "Data link failed") == 0) {
                saw_fail = 1;
            }
        }
        assert_int_equal(saw_fail, 1);
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.data_up, 0);
    assert_int_equal(info.data_internal, 0);
    assert_non_null(strstr(fake.sent, "AT+NETOPEN\n"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    count = session_calls(modem, calls, 16);
    clear_sent(&fake);
    sim_copy(fake.inject, sizeof fake.inject, "\r\nNO CARRIER\r\n");
    memset(&req, 0, sizeof req);
    req.kind = REQ_SEND_SMS;
    sim_copy(req.text, sizeof req.text, "hello");
    sim_copy(req.extra, sizeof req.extra, "+15550999");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
        if (session_messages(modem, "+15550999", messages, 8) == 1 && modem->act == ACT_SMS_SEND &&
            modem->phase == PH_WAIT && modem->script_n == 0) {
            break;
        }
    }
    assert_int_equal(session_messages(modem, "+15550999", messages, 8), 1);
    assert_string_equal(messages[0].status, "sending");
    assert_string_equal(messages[0].direction, "out");
    assert_int_equal(modem->act, ACT_SMS_SEND);
    drop_link(modem, "Modem link failed");
    assert_int_equal(session_messages(modem, "+15550999", messages, 8), 1);
    assert_string_equal(messages[0].status, "sending");
    assert_int_equal(store_update_message(db, messages[0].id, "sent", ""), SIM_OK);
    assert_int_equal(session_calls(modem, calls, 16), count);
    assert_null(strstr(fake.sent, "AT+CEER\n"));
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    while (pop_event(modem, &ev)) {
    }
    for (i = 0; i < 16; i++) {
        emit(modem, EV_REFRESH, "old", NULL, 0, i, 0);
    }
    {
        int dropped = modem->ev_dropped;
        int saw_notify = 0;
        emit(modem, EV_NOTIFY, "Ping", "", 0, 0, 0);
        assert_int_equal(modem->ev_dropped, dropped);
        assert_int_equal(pop_event(modem, &ev), 1);
        assert_int_equal(ev.kind, EV_REFRESH);
        assert_int_equal(ev.n1, 1);
        while (pop_event(modem, &ev)) {
            if (ev.kind == EV_NOTIFY) {
                saw_notify = 1;
            }
        }
        assert_int_equal(saw_notify, 1);
        for (i = 0; i < 16; i++) {
            emit(modem, EV_ERROR, "full", NULL, 0, 0, 0);
        }
        dropped = modem->ev_dropped;
        emit(modem, EV_NOTIFY, "later", "", 0, 0, 0);
        assert_int_equal(modem->ev_dropped, dropped + 1);
        saw_notify = 0;
        assert_int_equal(pop_event(modem, &ev), 1);
        assert_int_equal(ev.kind, EV_ERROR);
        while (pop_event(modem, &ev)) {
            if (ev.kind == EV_NOTIFY) {
                saw_notify = 1;
            }
        }
        assert_int_equal(saw_notify, 0);
    }
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    arm_platform(&io, &fake);
    sim_copy(cfg.port, sizeof cfg.port, "/dev/ttyUSB2");
    {
        session *probe;
        int armed = 0;
        int ready = 0;
        char err[160];
        err[0] = '\0';
        probe = session_new(&io, &cfg, db);
        assert_non_null(probe);
        memset(&req, 0, sizeof req);
        req.kind = REQ_START;
        assert_int_equal(session_request(probe, &req), SIM_OK);
        for (i = 0; i < 500 && !ready; i++) {
            if (strstr(fake.sent, "AT+CLVL=") != NULL && strstr(fake.sent, "AT+CGPS=?") == NULL) {
                fake.next_error = 1;
                armed = 1;
            }
            if (session_poll(probe, &ev) != 1) {
                continue;
            }
            if (ev.kind == EV_READY) {
                ready = 1;
                assert_non_null(strstr(ev.extra, "AT+CGPS=?"));
            }
            if (ev.kind == EV_ERROR || ev.kind == EV_DISCONNECTED) {
                sim_copy(err, sizeof err, ev.text);
            }
        }
        assert_int_equal(armed, 1);
        assert_int_equal(ready, 1);
        assert_string_equal(err, "");
        session_info_copy(probe, &info);
        assert_non_null(strstr(info.unsupported, "AT+CGPS=?"));
        session_free(probe);
    }

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 0;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int saw_none = 0;
        int saw_up = 0;
        for (i = 0; i < 120; i++) {
            if (session_poll(modem, &ev) != 1) {
                continue;
            }
            if (strcmp(ev.text, "No network interface for the modem") == 0) {
                saw_none++;
            }
            if (strcmp(ev.text, "Pi internet is up") == 0) {
                saw_up++;
            }
        }
        assert_int_equal(saw_none, 1);
        assert_int_equal(saw_up, 0);
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.data_up, 0);
    assert_int_equal(info.data_internal, 0);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.data_internal) {
            break;
        }
    }
    assert_int_equal(info.data_internal, 1);
    assert_int_equal(info.connected, 1);
    fake.next_error = 1;
    memset(&req, 0, sizeof req);
    req.kind = REQ_HTTP_CONSOLE;
    sim_copy(req.text, sizeof req.text, "AT+HTTPREAD");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int saw_err = 0;
        int saw_http = 0;
        for (i = 0; i < 40; i++) {
            if (session_poll(modem, &ev) != 1) {
                continue;
            }
            if (ev.kind == EV_ERROR) {
                saw_err++;
            }
            if (ev.kind == EV_HTTP) {
                saw_http++;
            }
        }
        assert_true(saw_err >= 1);
        assert_int_equal(saw_http, 0);
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    session_free(modem);

    memset(&fake, 0, sizeof fake);
    fake.plan = 1;
    arm_platform(&io, &fake);
    modem = boot_modem(&fake, &io, &cfg, db, NULL);
    memset(&req, 0, sizeof req);
    req.kind = REQ_DATA_UP;
    req.n1 = 1;
    assert_int_equal(session_request(modem, &req), SIM_OK);
    for (i = 0; i < 80; i++) {
        session_poll(modem, &ev);
        session_info_copy(modem, &info);
        if (info.data_internal) {
            break;
        }
    }
    assert_int_equal(info.data_internal, 1);
    fake.http_mode = 2;
    memset(&req, 0, sizeof req);
    req.kind = REQ_HTTP_CONSOLE;
    sim_copy(req.text, sizeof req.text, "AT+HTTPREAD");
    assert_int_equal(session_request(modem, &req), SIM_OK);
    {
        int saw_http = 0;
        for (i = 0; i < 20000; i++) {
            if (session_poll(modem, &ev) != 1) {
                continue;
            }
            if (ev.kind == EV_HTTP) {
                assert_string_equal(ev.text, "Response is larger than 1 MiB. Choose a file. It is not shown here.");
                saw_http++;
            }
        }
        assert_int_equal(saw_http, 1);
    }
    session_info_copy(modem, &info);
    assert_int_equal(info.connected, 1);
    session_free(modem);

    store_close(db);
    unlink(small_path);
    unlink(big_path);
    unlink(db_path);
    rmdir(dir);
}
