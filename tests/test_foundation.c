#define _XOPEN_SOURCE 700

#include <cmocka.h>

#include "foundation_fake.h"

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_strings),
        cmocka_unit_test(test_text),
        cmocka_unit_test(test_config_and_log),
        cmocka_unit_test(test_pdu_and_sms),
        cmocka_unit_test(test_store),
        cmocka_unit_test(foundation_plan_gaps),
        cmocka_unit_test(foundation_branch_cover),
        cmocka_unit_test(foundation_store_edges),
        cmocka_unit_test(test_same_number),
        cmocka_unit_test(test_voicemail_wav),
        cmocka_unit_test(test_chime_and_audio_default),
        cmocka_unit_test(test_mms_picture),
        cmocka_unit_test(test_mms_send),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
