#include <cmocka.h>

#include "main_gate/main_gate.h"

static void test_may_present(void **state) {
    (void)state;
    assert_int_equal(messenger_may_present_main(0, 0), 0);
    assert_int_equal(messenger_may_present_main(0, 1), 0);
    assert_int_equal(messenger_may_present_main(1, 1), 0);
    assert_int_equal(messenger_may_present_main(1, 0), 1);
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_may_present),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
