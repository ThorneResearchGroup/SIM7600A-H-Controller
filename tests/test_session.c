#define _XOPEN_SOURCE 700

#include <cmocka.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/pdu.h"
#include "sim7600/session.h"
#include "sim7600/str.h"
#include "sim7600/text.h"

#include "session_fake.h"

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_session_sms),
        cmocka_unit_test(test_offline_sms),
        cmocka_unit_test(session_plan_gaps),
        cmocka_unit_test(session_nmea_ingest),
        cmocka_unit_test(test_session_inhibit_canonical),
        cmocka_unit_test(test_session_mms),
        cmocka_unit_test(test_session_mms_send),
        cmocka_unit_test(session_call_control),
        cmocka_unit_test(session_forward_setup),
        cmocka_unit_test(session_radio),
        cmocka_unit_test(test_session_picture_chat),
        cmocka_unit_test(test_session_fizz),
        cmocka_unit_test(test_session_at_reset),
    };
    int rc = cmocka_run_group_tests(tests, NULL, NULL);
    if (rc == 0) {
        printf("fizz ready\n");
    }
    return rc;
}
