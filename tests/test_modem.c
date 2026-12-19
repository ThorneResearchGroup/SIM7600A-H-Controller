#define _XOPEN_SOURCE 700

#include <cmocka.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#pragma message "gpsd client"
#pragma message "libcurl fetch"

#include "sim7600/modem.h"
#include "sim7600/str.h"

int field_int(const char *text, int *out);

static void finish_nmea(char *sentence) {
    unsigned checksum = 0;
    char *cursor;
    for (cursor = sentence + 1; *cursor != '\0'; cursor++) {
        checksum ^= (unsigned char)*cursor;
    }
    sprintf(cursor, "*%02X", checksum);
}

static void test_modem_commands(void **state) {
    char cmd[SIM_CMD_LEN];
    char number[SIM_NUM_MAX];
    char name[SIM_NAME_MAX];
    int index = 0;
    int truncated = 0;
    int left = -1;
    int right = -1;
    int rssi = -1;
    int stat = -1;
    modem_caps caps;
    cmd_list list;
    gps_fix fix;
    host_plan host;
    host_argv dhcp;
    app_config cfg;
    sock_request sock;
    char other[160];
    (void)state;

    caps_init(&caps);
    assert_int_equal(caps.links, MODEM_LINKS_DEFAULT);
    caps_apply(&caps, "AT+CGPS=?", 0);
    assert_int_equal(caps.gps, 0);
    caps_apply(&caps, "AT+CGPS=?", 1);
    caps_apply(&caps, "AT+HTTPINIT=?", 1);
    caps_apply(&caps, "AT+CFTPSSTART=?", 1);
    caps_apply(&caps, "AT+SMTPSRV=?", 1);
    caps_apply(&caps, "AT$QCRMCALL=?", 1);
    caps_apply(&caps, "AT+CIPMUX?", 1);
    assert_int_equal(caps.gps, 1);
    assert_int_equal(caps.http, 1);
    assert_int_equal(caps.ftp, 1);
    assert_int_equal(caps.mail, 1);
    assert_int_equal(caps.data, 1);
    assert_int_equal(caps.socket, 1);
    assert_int_equal(caps.links, 10);

    assert_int_equal(pin_command("1234", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CPIN=\"1234\"");
    assert_int_equal(pin_command("12", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(pin_command("12ab", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(puk_command("12345678", "4321", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CPIN=\"12345678\",\"4321\"");
    assert_int_equal(puk_command("1234", "4321", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(pin_kind("+CPIN: READY"), SIM_OK);
    assert_int_equal(pin_kind("+CPIN: SIM PUK"), SIM_PUK);
    assert_int_equal(pin_kind("+CPIN: SIM PIN"), SIM_PIN);
    assert_int_equal(pin_attempts("+SPIC: 3,10", &left, &right), SIM_OK);
    assert_int_equal(left, 3);
    assert_int_equal(right, 10);
    assert_int_equal(pin_attempts("+SPIC: 11,1", &left, &right), SIM_ERR);

    assert_int_equal(dial_command("+15551212", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "ATD+15551212;");
    assert_int_equal(dial_command("12", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(answer_command(cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "ATA");
    assert_int_equal(hangup_command(cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CHUP");
    assert_int_equal(dtmf_command("5", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+VTS=\"5\"");
    assert_int_equal(dtmf_command("*", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+VTS=\"*\"");
    assert_int_equal(dtmf_command("#", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+VTS=\"#\"");
    assert_int_equal(dtmf_command("", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(dtmf_command("A", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(dtmf_command("55", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(dtmf_command(NULL, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(dtmf_command("5", NULL, sizeof cmd), SIM_ERR);
    assert_int_equal(dtmf_command("5", cmd, 4), SIM_ERR);
    printf("dtmf AT+VTS=\"5\"\n");
    assert_int_equal(call_is_ring("RING"), 1);
    assert_int_equal(call_is_ring("+CRING: VOICE"), 1);
    assert_int_equal(call_is_ring("OK"), 0);
    assert_int_equal(call_voice("VOICE CALL: BEGIN"), 1);
    assert_int_equal(call_voice("VOICE CALL: END"), 2);
    assert_int_equal(call_voice("RING"), 0);
    assert_int_equal(call_voice(NULL), 0);
    printf("voice begin\n");
    assert_int_equal(call_clip("+CLIP: \"+15551212\",145,,,,0", number, sizeof number), SIM_OK);
    assert_string_equal(number, "+15551212");
    assert_int_equal(call_clip("+CLIP:", number, sizeof number), SIM_ERR);
    assert_int_equal(call_clip("+CLIP:0", number, sizeof number), SIM_DENIED);
    assert_int_equal(call_result("BUSY", name, sizeof name), 1);
    assert_string_equal(name, "busy");
    assert_int_equal(call_result("NO ANSWER", name, sizeof name), 1);
    assert_string_equal(name, "no-answer");
    assert_int_equal(call_result("NO CARRIER", name, sizeof name), 1);
    assert_string_equal(name, "ended");
    assert_int_equal(call_result("NO DIALTONE", name, sizeof name), 1);
    assert_string_equal(name, "failed");
    assert_int_equal(call_result("OK", name, sizeof name), 0);

    assert_int_equal(pb_select_command("SM", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CPBS=\"SM\"");
    assert_int_equal(pb_select_command("XX", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(pb_read_command(cmd, sizeof cmd), SIM_OK);
    assert_int_equal(pb_write_command(0, "+15551212", "ABCDEFGHIJKLMNOP", &truncated, cmd, sizeof cmd), SIM_OK);
    assert_int_equal(truncated, 1);
    assert_non_null(strstr(cmd, "ABCDEFGHIJKLMN"));
    assert_int_equal(pb_delete_command(4, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CPBW=4");
    assert_int_equal(pb_parse("+CPBR: 3,\"+15551212\",145,\"Ada\"", &index, number, sizeof number, name, sizeof name),
                     SIM_OK);
    assert_int_equal(pb_parse("", &index, number, sizeof number, name, sizeof name), SIM_ERR);
    assert_int_equal(index, 3);
    assert_string_equal(number, "+15551212");
    assert_string_equal(name, "Ada");

    assert_int_equal(notify_should(1), 0);
    assert_int_equal(notify_should(0), 1);

    assert_int_equal(audio_plan(1, 0, 4, &list, other, sizeof other), SIM_OK);
    assert_string_equal(other, "PCM node is missing; leaving the headset jack");
    assert_string_equal(list.cmd[0], "AT+CSDVC=1");
    assert_int_equal(audio_plan(1, 1, 3, &list, other, sizeof other), SIM_OK);
    assert_int_equal(list.n, 1);
    assert_string_equal(list.cmd[0], "AT+CLVL=3");
    assert_null(strstr(list.cmd[0], "CPCMREG"));
    assert_int_equal(audio_plan(0, 1, 4, &list, other, sizeof other), SIM_OK);
    assert_string_equal(list.cmd[0], "AT+CSDVC=1");
    assert_string_equal(list.cmd[1], "AT+CLVL=4");
    assert_int_equal(audio_plan(0, 1, 9, &list, other, sizeof other), SIM_DENIED);
    assert_string_equal(pcm_reg_command(1), "AT+CPCMREG=1");
    assert_string_equal(pcm_reg_command(0), "AT+CPCMREG=0");
    {
        char level[80];
        unsigned char quiet[2];
        unsigned char loud[2];
        assert_int_equal(pcm_level_line(level, sizeof level, 320, 3, 640, 32768), 0);
        assert_string_equal(level, "pcm down=320 peak=3 up=640 peak=32768");
        assert_int_equal(pcm_level_line(NULL, 8, 0, 0, 0, 0), -1);
        quiet[0] = 0x00;
        quiet[1] = 0x00;
        loud[0] = 0x00;
        loud[1] = 0x80;
        assert_int_equal(pcm_sample_peak(quiet, 2), 0);
        assert_int_equal(pcm_sample_peak(loud, 2), 32768);
    }
    assert_int_equal(pcm_uplink_deadline(1000, 1020), 1020);
    assert_int_equal(pcm_uplink_deadline(1000, 1015), 1015);
    assert_int_equal(pcm_uplink_deadline(1000, 1002), 1020);
    assert_int_equal(pcm_uplink_deadline(1000, 1014), 1020);
    printf("pcm idle CLVL\n");

    config_init(&cfg);
    sim_copy(cfg.apn, sizeof cfg.apn, "internet");
    assert_int_equal(data_up_plan(&cfg, 0, &list), SIM_OK);
    assert_non_null(strstr(list.cmd[list.n - 1], "QCRMCALL=1,1"));
    assert_int_equal(data_up_plan(&cfg, 1, &list), SIM_OK);
    assert_string_equal(list.cmd[list.n - 1], "AT+CGPADDR=1");
    sim_copy(cfg.apn, sizeof cfg.apn, "\n");
    assert_int_equal(data_up_plan(&cfg, 0, &list), SIM_DENIED);
    sim_copy(cfg.apn, sizeof cfg.apn, "internet");
    assert_int_equal(data_down_plan(1, &list), SIM_OK);
    assert_string_equal(list.cmd[0], "AT+NETCLOSE");
    assert_int_equal(data_host_plan("wwan0", 1, &host), SIM_OK);
    assert_int_equal(host.n, 4);
    assert_int_equal(host.metric, 50);
    assert_int_equal(host.never_default, 0);
    assert_int_equal(data_host_plan("wwan0", 0, &host), SIM_OK);
    assert_int_equal(host.metric, 700);
    assert_int_equal(data_host_plan("wwan0", 2, &host), SIM_OK);
    assert_int_equal(host.never_default, 1);
    assert_int_equal(data_host_plan("wwan0", 3, &host), SIM_DENIED);
    assert_int_equal(data_dhcp_plan("wwan0", 0, &dhcp), SIM_OK);
    assert_string_equal(dhcp.arg[0], "dhcpcd");
    assert_int_equal(data_dhcp_plan("wwan0", 1, &dhcp), SIM_OK);
    assert_string_equal(dhcp.arg[0], "udhcpc");
    assert_int_equal(data_dhcp_plan("wwan0", 2, &dhcp), SIM_DENIED);
    assert_int_equal(data_registered(1), 1);
    assert_int_equal(data_registered(5), 1);
    assert_int_equal(data_registered(2), 0);
    assert_string_equal(data_ipv6_note(), "IPv6 was not configured");

    assert_int_equal(gps_power_command(1, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CGPS=1");
    assert_int_equal(gps_query_command(cmd, sizeof cmd), SIM_OK);
    assert_int_equal(gps_parse_info("+CGPSINFO: ,,,,,,,,", &fix), SIM_OK);
    assert_int_equal(fix.valid, 0);
    assert_int_equal(gps_parse_info("+CGPSINFO: 5321.6802,N,00630.3372,W,250311,072809.0,61.7,0.0,0", &fix), SIM_OK);
    assert_int_equal(gps_parse_info("", &fix), SIM_ERR);
    assert_int_equal(fix.valid, 1);
    assert_true(fix.lat > 53.3 && fix.lat < 53.4);
    assert_true(fix.lon < -6.5 && fix.lon > -6.51);

    assert_int_equal(nmea_parse("$GPGGA,092750.000,5321.6802,N,00630.3372,W,1,08,1.03,61.7,M,55.2,M,,*46", &fix), SIM_OK);
    assert_int_equal(fix.valid, 1);
    assert_int_equal(fix.sats, 8);
    assert_true(fix.lon < 0);
    assert_int_equal(nmea_parse("$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A", &fix), SIM_OK);
    assert_int_equal(fix.valid, 1);
    assert_true(fix.lon > 11.0 && fix.lon < 12.0);
    assert_int_equal(nmea_parse("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47", &fix), SIM_OK);
    assert_true(fix.alt > 500.0);
    assert_int_equal(nmea_parse("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*00", &fix), SIM_ERR);
    strcpy(other, "$GPGSV,1,1,00");
    finish_nmea(other);
    assert_int_equal(nmea_parse(other, &fix), SIM_UNSUPPORTED);
    assert_int_equal(gps_fix_from_tpv("{\"class\":\"TPV\",\"mode\":3,\"lat\":45.5,\"lon\":-73.5,\"alt\":12.25,\"speed\":1.5,\"track\":90.0}",
                                      &fix),
                     SIM_OK);
    assert_int_equal(fix.valid, 1);
    assert_true(fix.lat > 45.49 && fix.lat < 45.51);
    assert_true(fix.lon < -73.49 && fix.lon > -73.51);
    fix.valid = 1;
    assert_int_equal(gps_fix_from_tpv("{\"class\":\"TPV\",\"mode\":0}", &fix), SIM_ERR);
    assert_int_equal(fix.valid, 0);
    fix.valid = 1;
    assert_int_equal(gps_fix_from_tpv("", &fix), SIM_ERR);
    assert_int_equal(fix.valid, 0);

    assert_int_equal(ussd_command("*100#", cmd, sizeof cmd), SIM_OK);
    assert_non_null(strstr(cmd, "AT+CUSD=1,"));
    assert_int_equal(ussd_command("\n", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(ussd_cancel_command(cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CUSD=2");
    assert_int_equal(ussd_parse("+CUSD: 1,\"Hello\",15", name, sizeof name, &left), SIM_OK);
    assert_int_equal(ussd_parse("", name, sizeof name, &left), SIM_ERR);
    assert_string_equal(name, "Hello");
    assert_int_equal(left, 1);
    assert_int_equal(ussd_parse("+CUSD: 0,\"0041\",72", name, sizeof name, &left), SIM_OK);
    assert_string_equal(name, "A");

    assert_int_equal(http_allowed("AT+HTTPINIT"), 1);
    assert_int_equal(http_allowed("+HTTPREAD"), 1);
    assert_int_equal(http_allowed("HTTPTERM"), 1);
    assert_int_equal(http_allowed("AT+CFUN=1"), 0);
    assert_int_equal(http_allowed("at+HTTPINIT"), 0);
    assert_int_equal(http_allowed("AT+HTTPINIT\r"), 0);
    assert_int_equal(http_allowed("AT+HTTPPARA=\"URL\",\"http://example.com\";+CFUN=4"), 0);
    assert_int_equal(http_form("GET", "https://example.com", NULL, NULL, &list), SIM_OK);
    assert_string_equal(list.cmd[0], "AT+HTTPINIT");
    assert_int_equal(http_form("POST", "https://example.com", "X-Test: 1", "hi", &list), SIM_OK);
    assert_int_equal(list.payload_len, 2);
    assert_true(list.prompt >= 0);
    assert_int_equal(http_form_body("POST", "https://example.com", "application/vnd.wap.mms-message", NULL, 3, NULL, &list),
                     SIM_ERR);
    assert_int_equal(http_form_body("POST", "https://example.com", "application/vnd.wap.mms-message", "abc", -1, NULL, &list),
                     SIM_ERR);
    assert_int_equal(http_form_body("POST", "https://mmsc.example", "application/vnd.wap.mms-message", "abc", 3, NULL, &list),
                     SIM_OK);
    assert_int_equal(list.n, 7);
    assert_string_equal(list.cmd[0], "AT+HTTPINIT");
    assert_string_equal(list.cmd[1], "AT+HTTPPARA=\"URL\",\"https://mmsc.example\"");
    assert_string_equal(list.cmd[2], "AT+HTTPPARA=\"CONTENT\",\"application/vnd.wap.mms-message\"");
    assert_string_equal(list.cmd[3], "AT+HTTPDATA=3,10000");
    assert_int_equal(list.prompt, 3);
    assert_string_equal(list.cmd[4], "AT+HTTPACTION=1");
    assert_string_equal(list.cmd[5], "AT+HTTPREAD");
    assert_string_equal(list.cmd[6], "AT+HTTPTERM");
    assert_int_equal(list.payload_len, 0);
    assert_int_equal(
        http_form_body("POST", "https://mmsc.example", "application/vnd.wap.mms-message", "abc", 3, "10.0.0.1:8080", &list),
        SIM_OK);
    assert_string_equal(list.cmd[3], "AT+HTTPPARA=\"PROIP\",\"10.0.0.1\"");
    assert_string_equal(list.cmd[4], "AT+HTTPPARA=\"PROPORT\",\"8080\"");
    assert_string_equal(list.cmd[5], "AT+HTTPDATA=3,10000");
    assert_int_equal(list.prompt, 5);
    assert_int_equal(list.payload_len, 0);
    assert_int_equal(
        http_form_body("POST", "https://mmsc.example", "application/vnd.wap.mms-message", "abc", 3, "not-a-proxy", &list),
        SIM_DENIED);
    assert_int_equal(http_form("POST", "https://example.com", "X-Test: 1", "hi", &list), SIM_OK);
    assert_int_equal(list.payload_len, 2);
    assert_true(list.prompt >= 0);
    assert_int_equal(http_form("PUT", "https://example.com", NULL, NULL, &list), SIM_DENIED);
    {
        char url[366];
        int i;
        int parsed = 42;
        memset(url, 'a', 365);
        url[365] = '\0';
        assert_int_equal(http_form("GET", url, NULL, NULL, &list), SIM_TRUNCATED);
        for (i = 0; i < list.n; i++) {
            assert_true(strstr(list.cmd[i], "AT+HTTPPARA=\"URL\"") == NULL);
        }
        assert_int_equal(http_form_body("POST", url, "text/plain", "abc", 3, NULL, &list), SIM_TRUNCATED);
        for (i = 0; i < list.n; i++) {
            assert_true(strstr(list.cmd[i], "AT+HTTPPARA=\"URL\"") == NULL);
        }
        assert_int_equal(field_int("2147483648", &parsed), 0);
        assert_int_equal(parsed, 42);
    }
    assert_int_equal(cmgs_tpdu_len("001122"), 2);
    assert_int_equal(cmgs_tpdu_len("00"), -1);

    assert_string_equal(ftp_active_note(),
                        "Active mode asks the server to connect back to the modem. Carrier NAT often blocks that.");
    assert_int_equal(ftp_plan(&cfg, FTP_LIST, 0, 0, NULL, &list), SIM_ERR);
    sim_copy(cfg.ftp_host, sizeof cfg.ftp_host, "ftp.example.com");
    cfg.ftp_port = 21;
    assert_int_equal(ftp_plan(&cfg, 3, 0, 0, NULL, &list), SIM_DENIED);
    assert_int_equal(ftp_plan(&cfg, FTP_LIST, 1, 0, NULL, &list), SIM_OK);
    assert_string_equal(list.cmd[0], "AT+CFTPSSTART");
    assert_string_equal(list.cmd[1], "AT+CFTPSLOGIN=\"ftp.example.com\",21,\"\",\"\",0");
    assert_int_equal(ftp_plan(&cfg, FTP_GET, 1, 0, "note.txt", &list), SIM_OK);
    assert_string_equal(list.cmd[2], "AT+CFTPSGETFILE=\"note.txt\",1");
    assert_int_equal(ftp_plan(&cfg, FTP_GET, 1, 1, "note.txt", &list), SIM_OK);
    assert_string_equal(list.cmd[1], "AT+CFTPSLOGIN=\"ftp.example.com\",21,\"\",\"\",0");
    assert_string_equal(list.cmd[2], "AT+CFTPSGETFILE=\"note.txt\",1");
    assert_int_equal(ftp_plan(&cfg, FTP_PUT, 0, 0, "note.txt", &list), SIM_OK);
    assert_string_equal(list.cmd[2], "AT+CFTPSPUTFILE=\"note.txt\",1");
    assert_int_equal(ftp_plan(&cfg, FTP_PUT, 1, 1, "note.txt", &list), SIM_OK);
    assert_string_equal(list.cmd[1], "AT+CFTPSLOGIN=\"ftp.example.com\",21,\"\",\"\",0");
    assert_string_equal(list.cmd[2], "AT+CFTPSPUTFILE=\"note.txt\",1");

    assert_int_equal(mail_send_plan(&cfg, "a@b.c", "Hi", "body", NULL, &list), SIM_ERR);
    sim_copy(cfg.mail_smtp, sizeof cfg.mail_smtp, "smtp.example.com");
    cfg.mail_smtp_port = 465;
    sim_copy(cfg.mail_from, sizeof cfg.mail_from, "me@example.com");
    assert_int_equal(mail_send_plan(&cfg, "a@b.c", "Hi", "body", NULL, &list), SIM_OK);
    assert_non_null(strstr(list.cmd[list.n - 1], "SMTPSEND"));
    assert_int_equal(mail_send_plan(&cfg, "\n", "Hi", "body", NULL, &list), SIM_DENIED);
    sim_copy(cfg.mail_pop, sizeof cfg.mail_pop, "pop.example.com");
    cfg.mail_pop_port = 995;
    assert_int_equal(mail_list_plan(&cfg, &list), SIM_OK);
    assert_int_equal(mail_read_plan(&cfg, 2, &list), SIM_OK);
    assert_int_equal(mail_delete_plan(&cfg, 2, &list), SIM_OK);
    assert_int_equal(mail_read_plan(&cfg, 0, &list), SIM_ERR);
    assert_int_equal(mail_delete_plan(&cfg, 0, &list), SIM_ERR);

    memset(&sock, 0, sizeof sock);
    sock.link = 10;
    assert_int_equal(sock_open_plan(&sock, &list), SIM_DENIED);
    sock.link = 1;
    sock.port = 80;
    sim_copy(sock.host, sizeof sock.host, "example.com");
    assert_int_equal(sock_open_plan(&sock, &list), SIM_OK);
    assert_non_null(strstr(list.cmd[list.n - 1], "CIPOPEN"));
    sock.listen = 1;
    assert_int_equal(sock_open_plan(&sock, &list), SIM_OK);
    assert_non_null(strstr(list.cmd[list.n - 1], "CIPSERVER"));
    sock.port = 0;
    assert_int_equal(sock_open_plan(&sock, &list), SIM_DENIED);
    sock.port = 70000;
    assert_int_equal(sock_open_plan(&sock, &list), SIM_DENIED);
    sock.port = 80;
    sock.tls = 1;
    assert_int_equal(sock_open_plan(&sock, &list), SIM_DENIED);
    sock.tls = 0;
    assert_int_equal(sock_open_plan(&sock, &list), SIM_OK);
    assert_non_null(strstr(list.cmd[list.n - 1], "AT+CIPSERVER"));
    assert_string_equal(sock_cgnat_note(),
                        "This listens on the modem address. Carrier NAT often blocks inbound connections.");
    assert_int_equal(sock_send_plan(1, 4, &list), SIM_OK);
    assert_int_equal(list.prompt, 0);
    assert_int_equal(sock_close_plan(1, &list), SIM_OK);
    {
        FILE *fp;
        char url[128];
        uint8_t raw[32];
        size_t got = 0;
        const char *path = "/tmp/sim7600-libcurl-fetch.txt";
        app_config net;
        sock_request closed;
        fp = fopen(path, "wb");
        assert_non_null(fp);
        assert_int_equal(fwrite("hello\nworld", 1, 11, fp), 11);
        fclose(fp);
        snprintf(url, sizeof url, "file://%s", path);
        assert_int_equal(http_fetch("HEAD", url, NULL, raw, sizeof raw, &got), SIM_DENIED);
        assert_int_equal(http_fetch("GET", url, NULL, raw, sizeof raw, &got), SIM_OK);
        assert_int_equal(got, 11);
        assert_memory_equal(raw, "hello\nworld", 11);
        unlink(path);
        config_init(&net);
        assert_int_equal(mail_deliver(&net, MAIL_OP_LIST, NULL, NULL, NULL, NULL, 0, raw, sizeof raw, &got), SIM_ERR);
        sim_copy(net.ftp_host, sizeof net.ftp_host, "127.0.0.1");
        net.ftp_port = 1;
        assert_int_equal(ftp_fetch(&net, FTP_LIST, 0, NULL, NULL, raw, sizeof raw, &got), SIM_ERR);
        sim_copy(net.mail_smtp, sizeof net.mail_smtp, "127.0.0.1");
        net.mail_smtp_port = 1;
        sim_copy(net.mail_from, sizeof net.mail_from, "me@example.com");
        assert_int_equal(mail_deliver(&net, MAIL_OP_SEND, "a@b.c", "Hi", "body", NULL, 0, raw, sizeof raw, NULL), SIM_ERR);
        assert_int_equal(mail_deliver(NULL, MAIL_OP_SEND, "a@b.c", "Hi", "body", NULL, 0, raw, sizeof raw, &got), SIM_ERR);
        assert_int_equal(mail_deliver(&net, MAIL_OP_LIST, NULL, NULL, NULL, NULL, 0, NULL, 0, &got), SIM_ERR);
        assert_int_equal(mail_deliver(&net, 9, "a@b.c", "Hi", "body", NULL, 0, raw, sizeof raw, &got), SIM_DENIED);
        assert_int_equal(mail_deliver(&net, MAIL_OP_SEND, "a@b.c", "Hi", "bad\nbody", NULL, 0, raw, sizeof raw, &got),
                         SIM_DENIED);
        {
            char long_body[SIM_BODY_MAX + 1];
            const char *missing = "/tmp/sim7600-mail-missing.bin";
            const char *huge = "/tmp/sim7600-mail-huge.bin";
            int huge_fd;
            memset(long_body, 'A', SIM_BODY_MAX);
            long_body[SIM_BODY_MAX] = '\0';
            assert_int_equal(mail_deliver(&net, MAIL_OP_SEND, "a@b.c", "Hi", long_body, NULL, 0, raw, sizeof raw, &got),
                             SIM_TRUNCATED);
            assert_int_equal(mail_deliver(&net, MAIL_OP_SEND, "a@b.c", "Hi", "body", missing, 0, raw, sizeof raw, &got),
                             SIM_ERR);
            huge_fd = open(huge, O_CREAT | O_TRUNC | O_WRONLY, 0600);
            assert_true(huge_fd >= 0);
            assert_int_equal(ftruncate(huge_fd, 5242881), 0);
            close(huge_fd);
            assert_int_equal(mail_deliver(&net, MAIL_OP_SEND, "a@b.c", "Hi", "body", huge, 0, raw, sizeof raw, &got),
                             SIM_TRUNCATED);
            unlink(huge);
        }
        assert_int_equal(mail_deliver(&net, MAIL_OP_SEND, "a@b.c", "Hi", "body", NULL, 0, raw, sizeof raw, &got), SIM_ERR);
        sim_copy(net.mail_pop, sizeof net.mail_pop, "127.0.0.1");
        net.mail_pop_port = 1;
        assert_int_equal(mail_deliver(&net, MAIL_OP_READ, NULL, NULL, NULL, NULL, 0, raw, sizeof raw, &got), SIM_ERR);
        assert_int_equal(mail_deliver(&net, MAIL_OP_DELETE, NULL, NULL, NULL, NULL, 0, raw, sizeof raw, &got), SIM_ERR);
        assert_int_equal(mail_deliver(&net, MAIL_OP_READ, NULL, NULL, NULL, NULL, -1, raw, sizeof raw, &got), SIM_ERR);
        assert_int_equal(mail_deliver(&net, MAIL_OP_LIST, NULL, NULL, NULL, NULL, 0, raw, sizeof raw, &got), SIM_ERR);
        memset(&closed, 0, sizeof closed);
        closed.port = 1;
        sim_copy(closed.host, sizeof closed.host, "127.0.0.1");
        assert_int_equal(tcp_exchange(SOCK_OP_OPEN, &closed, NULL, 0, NULL, 0, NULL), SIM_ERR);
        closed.transparent = 1;
        assert_int_equal(tcp_exchange(SOCK_OP_OPEN, &closed, NULL, 0, NULL, 0, NULL), SIM_DENIED);
        closed.transparent = 0;
        closed.link = 10;
        assert_int_equal(tcp_exchange(SOCK_OP_OPEN, &closed, NULL, 0, NULL, 0, NULL), SIM_DENIED);
    }

    assert_int_equal(parse_csq("+CSQ: 18,0", &rssi), SIM_OK);
    assert_int_equal(rssi, 18);
    assert_int_equal(parse_csq("+CSQ: 100,0", &rssi), SIM_ERR);
    assert_int_equal(parse_cops("+COPS: 0,0,\"TestNet\",7", name, sizeof name), SIM_OK);
    assert_string_equal(name, "TestNet");
    assert_int_equal(parse_reg("+CEREG: 0,1", &stat), SIM_OK);
    assert_int_equal(stat, 1);
    assert_int_equal(parse_reg("+CREG: 5", &stat), SIM_OK);
    assert_int_equal(stat, 5);
    assert_int_equal(parse_reg("", &stat), SIM_ERR);
    assert_int_equal(parse_cnum("+CNUM: \"\",\"+15551212\",145", number, sizeof number), SIM_OK);
    assert_string_equal(number, "+15551212");
    assert_int_equal(parse_cnum("", number, sizeof number), SIM_ERR);
    assert_int_equal(parse_cgpaddr("+CGPADDR: 1,\"10.0.0.2\"", name, sizeof name), SIM_OK);
    assert_string_equal(name, "10.0.0.2");
    assert_int_equal(parse_cgpaddr("+IPADDR: 10.1.1.1", name, sizeof name), SIM_OK);
    assert_string_equal(name, "10.1.1.1");
    assert_int_equal(parse_cgpaddr("", name, sizeof name), SIM_ERR);

    assert_int_equal(mute_command(1, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CMUT=1");
    assert_int_equal(mute_command(0, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CMUT=0");
    assert_int_equal(mute_command(2, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(mute_command(-1, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(speaker_mute_command(1, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+VMUTE=1");
    assert_int_equal(speaker_mute_command(0, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+VMUTE=0");
    assert_int_equal(speaker_mute_command(3, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(hold_command(0, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CHLD=0");
    assert_int_equal(hold_command(1, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CHLD=1");
    assert_int_equal(hold_command(2, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CHLD=2");
    assert_int_equal(hold_command(3, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CHLD=3");
    assert_int_equal(hold_command(4, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CHLD=4");
    assert_int_equal(hold_command(5, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(hold_command(-1, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(call_waiting_line("+CCWA: \"+15551212\",145,1", number, sizeof number), SIM_OK);
    assert_string_equal(number, "+15551212");
    assert_int_equal(call_waiting_line("+CCWA:", number, sizeof number), SIM_ERR);
    assert_int_equal(call_waiting_line("+CCWA:0", number, sizeof number), SIM_DENIED);
    stat = -1;
    assert_int_equal(call_list_line("+CLCC: 1,0,1,0,0,\"+15550099\",145", &stat, number, sizeof number), SIM_OK);
    assert_int_equal(stat, 1);
    assert_string_equal(number, "+15550099");
    stat = -1;
    sim_copy(number, sizeof number, "x");
    assert_int_equal(call_list_line("+CLCC: 1,0,0,0,0,\"\",129", &stat, number, sizeof number), SIM_OK);
    assert_int_equal(call_list_line("", &stat, number, sizeof number), SIM_ERR);
    assert_int_equal(stat, 0);
    assert_string_equal(number, "");
    assert_int_equal(call_error_line("+CEER: \"Normal call clearing\"", name, sizeof name), SIM_OK);
    assert_int_equal(call_error_line("", name, sizeof name), SIM_ERR);
    assert_non_null(strstr(name, "Normal"));
    assert_string_equal(name, "Normal call clearing");
    printf("call mute hold\n");

    assert_int_equal(ccfc_command(0, 3, "+15551212", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CCFC=0,3,\"+15551212\",145");
    assert_int_equal(ccfc_command(1, 0, NULL, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CCFC=1,0");
    assert_int_equal(ccfc_command(0, 3, "15551212", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CCFC=0,3,\"15551212\",129");
    assert_int_equal(ccfc_command(2, 2, NULL, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CCFC=2,2");
    assert_int_equal(ccfc_command(3, 0, NULL, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CCFC=3,0");
    assert_int_equal(ccfc_command(3, 2, NULL, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CCFC=3,2");
    assert_int_equal(ccfc_command(3, 3, "+15551212", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CCFC=3,3,\"+15551212\",145");
    assert_int_equal(ccfc_command(4, 0, NULL, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(ccfc_command(-1, 0, NULL, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(ccfc_command(0, 1, NULL, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(ccfc_command(0, 3, NULL, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(ccfc_command(0, 3, "", cmd, sizeof cmd), SIM_DENIED);
    stat = -1;
    number[0] = '\0';
    assert_int_equal(ccfc_line("+CCFC: 1,1,\"+15551212\"", &stat, number, sizeof number), SIM_OK);
    assert_int_equal(ccfc_line("", &stat, number, sizeof number), SIM_ERR);
    assert_int_equal(stat, 1);
    assert_string_equal(number, "+15551212");
    assert_int_equal(clck_command("AO", 1, "1234", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CLCK=\"AO\",1,\"1234\"");
    assert_int_equal(clck_command("AO", 2, NULL, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CLCK=\"AO\",2");
    assert_int_equal(clck_command("XX", 1, "1234", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(clck_command("AO", 1, "12", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(clck_command("OI", 0, "123456789", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(clck_line("+CLCK: 0", &stat), SIM_OK);
    assert_int_equal(clck_line("", &stat), SIM_ERR);
    assert_int_equal(stat, 0);
    assert_int_equal(clir_command(1, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CLIR=1");
    assert_int_equal(clir_command(0, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CLIR=0");
    assert_int_equal(clir_command(2, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CLIR=2");
    assert_int_equal(clir_command(3, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(clir_line("+CLIR: 1,4", &stat), SIM_OK);
    assert_int_equal(clir_line("", &stat), SIM_ERR);
    assert_int_equal(stat, 1);
    assert_int_equal(ccwa_service_command(1, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CCWA=1,1,1");
    assert_int_equal(ccwa_service_command(0, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CCWA=1,0,1");
    assert_int_equal(ccwa_service_command(2, cmd, sizeof cmd), SIM_DENIED);
    {
        int cls = -1;
        assert_int_equal(ccwa_status_line("+CCWA: 1,7", &stat, &cls), SIM_OK);
        assert_int_equal(stat, 1);
        assert_int_equal(cls, 7);
        assert_int_equal(ccwa_status_line("+CCWA: \"+15551212\",145,1", &stat, &cls), SIM_ERR);
    }
    {
        app_config round;
        char text[4096];
        config_init(&cfg);
        sim_copy(cfg.mailbox, sizeof cfg.mailbox, "+15551212");
        assert_int_equal(config_format(&cfg, text, sizeof text), SIM_OK);
        config_init(&round);
        assert_int_equal(config_parse(&round, text), SIM_OK);
        assert_string_equal(round.mailbox, "+15551212");
        config_init(&round);
        assert_int_equal(config_parse(&round, "baud=9600\n"), SIM_OK);
        assert_string_equal(round.mailbox, "");
        assert_int_equal(round.baud, 9600);
    }
    assert_int_equal(cfun_command(0, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CFUN=4");
    assert_int_equal(cfun_command(1, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CFUN=1");
    assert_int_equal(cfun_command(2, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(cfun_line("+CFUN: 4", &stat), SIM_OK);
    assert_int_equal(stat, 4);
    assert_int_equal(cnmp_command(38, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CNMP=38");
    assert_int_equal(cnmp_command(2, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CNMP=2");
    assert_int_equal(cnmp_command(14, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CNMP=14");
    assert_int_equal(cnmp_command(13, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+CNMP=13");
    assert_int_equal(cnmp_command(7, cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(cnmp_line("+CNMP: 38", &stat), SIM_OK);
    assert_int_equal(stat, 38);
    assert_int_equal(cops_command("302720", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+COPS=1,2,\"302720\"");
    assert_int_equal(cops_command("30272", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+COPS=1,2,\"30272\"");
    assert_int_equal(cops_command(NULL, cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+COPS=0");
    assert_int_equal(cops_command("", cmd, sizeof cmd), SIM_OK);
    assert_string_equal(cmd, "AT+COPS=0");
    assert_int_equal(cops_command("3027", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(cops_command("3027201", cmd, sizeof cmd), SIM_DENIED);
    assert_int_equal(cops_command("30272a", cmd, sizeof cmd), SIM_DENIED);
    {
        const char *cpsi = "+CPSI: LTE,Online,310-260,0x1234,12345,12";
        assert_int_equal(cpsi_line(cpsi, other, sizeof other), SIM_OK);
        assert_string_equal(other, "LTE,Online,310-260,0x1234,12345,12");
        assert_non_null(strstr(cpsi, other));
    }
    assert_int_equal(cgsn_line("356789012345678", other, sizeof other), SIM_OK);
    assert_string_equal(other, "356789012345678");
    assert_int_equal(cgsn_line("35678901234567", other, sizeof other), SIM_ERR);
    assert_int_equal(cgsn_line("+CGSN: 356789012345678", other, sizeof other), SIM_ERR);
    assert_int_equal(ciccid_line("+CICCID: 89014103211118510720", other, sizeof other), SIM_OK);
    assert_string_equal(other, "89014103211118510720");
    assert_int_equal(ciccid_line("89014103211118510720", other, sizeof other), SIM_OK);
    assert_string_equal(other, "89014103211118510720");
    assert_int_equal(ciccid_line("8901410321111851", other, sizeof other), SIM_ERR);
    assert_int_equal(cclk_line("+CCLK: \"24/12/05,12:00:00-20\"", other, sizeof other), SIM_OK);
    assert_string_equal(other, "24/12/05,12:00:00-20");

    {
        char apn[64];
        char mmsc[256];
        char proxy[128];
        char box[SIM_NUM_MAX];
        assert_int_equal(cimi_line("302500123456789", other, sizeof other), SIM_OK);
        assert_string_equal(other, "302500123456789");
        assert_int_equal(cimi_line("001010123456789", other, sizeof other), SIM_OK);
        assert_int_equal(cimi_line("+CIMI: 302500123456789", other, sizeof other), SIM_ERR);
        assert_int_equal(cimi_line("30250012345678", other, sizeof other), SIM_ERR);
        assert_int_equal(carrier_lookup("Fizz", "302500123456789", apn, sizeof apn, mmsc, sizeof mmsc, proxy, sizeof proxy),
                         SIM_OK);
        assert_string_equal(apn, "mobile.bm");
        assert_string_equal(mmsc, "http://mms.mobile.bm");
        assert_string_equal(proxy, "mmsproxy.mobile.bm:80");
        assert_int_equal(carrier_lookup("Koodo", "302220123456789", apn, sizeof apn, mmsc, sizeof mmsc, proxy, sizeof proxy),
                         SIM_OK);
        assert_string_equal(apn, "sp.koodo.com");
        assert_int_equal(carrier_lookup("", "302220123456789", apn, sizeof apn, mmsc, sizeof mmsc, proxy, sizeof proxy),
                         SIM_OK);
        assert_string_equal(apn, "sp.telus.com");
        assert_int_equal(carrier_lookup("videotron", "302720123456789", apn, sizeof apn, mmsc, sizeof mmsc, proxy, sizeof proxy),
                         SIM_OK);
        assert_string_equal(apn, "media.ng");
        assert_string_equal(mmsc, "http://media.videotron.com");
        assert_string_equal(proxy, "");
        assert_int_equal(carrier_lookup("Freedom", "001010123456789", apn, sizeof apn, mmsc, sizeof mmsc, proxy, sizeof proxy),
                         SIM_OK);
        assert_string_equal(apn, "internet.freedommobile.ca");
        assert_string_equal(mmsc, "http://mms.freedommobile.ca");
        assert_string_equal(proxy, "74.115.197.70:8080");
        assert_int_equal(carrier_lookup("", "302720123456789", apn, sizeof apn, mmsc, sizeof mmsc, proxy, sizeof proxy), SIM_OK);
        assert_string_equal(apn, "ltemobile.apn");
        assert_string_equal(mmsc, "http://mms.gprs.rogers.com");
        assert_string_equal(proxy, "mmsproxy.rogers.com:80");
        assert_int_equal(csvm_line("+CSVM: 1,\"+15551212\",145", box, sizeof box), SIM_OK);
        assert_string_equal(box, "+15551212");
        assert_int_equal(csvm_line("+CSVM: 0,\"+15551212\",145", box, sizeof box), SIM_ERR);
        assert_string_equal(box, "");
        assert_int_equal(carrier_lookup("Other", "001010123456789", apn, sizeof apn, mmsc, sizeof mmsc, proxy, sizeof proxy),
                         SIM_OK);
        assert_string_equal(apn, "");
        assert_string_equal(mmsc, "");
        assert_string_equal(proxy, "");
    }
}

static void test_pcm_desktop_pace(void **state) {
    enum { SUPPLIES = 32, UPLINKS = 50, CHUNK = 512, FRAME = 320 };
    pcm_desktop *desk;
    pcm_desktop *play;
    uint8_t stream[SUPPLIES * CHUNK];
    uint8_t copied[UPLINKS * FRAME];
    uint8_t frame[FRAME];
    uint8_t marker[256];
    uint8_t queued[FRAME];
    size_t copied_n = 0;
    size_t tail_at;
    int supplies = 0;
    int uplinks = 0;
    int hits = 0;
    int misses = 0;
    int i;
    int sample;
    (void)state;

    for (i = 0; i < SUPPLIES * CHUNK; i++) {
        stream[i] = (uint8_t)((i * 3 + 1) & 0xff);
    }
    desk = pcm_desktop_open(320);
    assert_non_null(desk);
    while (supplies < SUPPLIES || uplinks < UPLINKS) {
        int supply_at = supplies < SUPPLIES ? supplies * 32 : 1000000;
        int uplink_at = uplinks < UPLINKS ? uplinks * 20 : 1000000;
        if (supply_at <= uplink_at) {
            assert_int_equal(pcm_desktop_capture(desk, stream + supplies * CHUNK, CHUNK), 0);
            supplies++;
            continue;
        }
        {
            int rc = pcm_desktop_uplink(desk, frame, sizeof frame);
            if (rc == 0) {
                misses++;
            } else {
                assert_int_equal(rc, FRAME);
                memcpy(copied + copied_n, frame, FRAME);
                copied_n += FRAME;
                hits++;
            }
        }
        uplinks++;
    }
    assert_int_equal(supplies, SUPPLIES);
    assert_int_equal(uplinks, UPLINKS);
    assert_int_equal(hits + misses, 50);
    assert_int_equal(misses, 1);
    assert_int_equal(hits, 49);
    assert_int_equal(copied_n, 49u * FRAME);
    assert_memory_equal(copied, stream, copied_n);
    tail_at = copied_n;
    for (i = 0; i < 2; i++) {
        assert_int_equal(pcm_desktop_uplink(desk, frame, sizeof frame), FRAME);
        assert_memory_equal(frame, stream + tail_at, FRAME);
        tail_at += FRAME;
    }
    assert_int_equal(tail_at, (49u + 2u) * FRAME);
    assert_int_equal((int)(sizeof stream - tail_at), 64);
    memset(marker, 0xa5, sizeof marker);
    assert_int_equal(pcm_desktop_capture(desk, marker, sizeof marker), 0);
    assert_int_equal(pcm_desktop_uplink(desk, frame, sizeof frame), FRAME);
    assert_memory_equal(frame, stream + tail_at, 64);
    assert_memory_equal(frame + 64, marker, 256);
    assert_int_equal(pcm_desktop_uplink(desk, frame, sizeof frame), 0);
    pcm_desktop_close(desk);

    play = pcm_desktop_open(320);
    assert_non_null(play);
    for (i = 0; i < 10; i++) {
        memset(queued, (int)(i + 1), sizeof queued);
        assert_int_equal(pcm_desktop_play(play, queued, sizeof queued), FRAME);
    }
    for (i = 0; i < 8; i++) {
        memset(frame, 0, sizeof frame);
        assert_int_equal(pcm_desktop_speaker(play, frame, sizeof frame), FRAME);
        for (sample = 0; sample < FRAME; sample++) {
            assert_int_equal(frame[sample], i + 3);
        }
    }
    assert_int_equal(pcm_desktop_speaker(play, frame, sizeof frame), 0);
    memset(queued, 4, sizeof queued);
    assert_int_equal(pcm_desktop_play(play, queued, sizeof queued), FRAME);
    pcm_desktop_close(play);
    pcm_desktop_close(NULL);
    printf("pcm desktop pace\n");
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_modem_commands),
        cmocka_unit_test(test_pcm_desktop_pace),
    };
    int rc = cmocka_run_group_tests(tests, NULL, NULL);
    printf("airplane lte\n");
    return rc;
}
