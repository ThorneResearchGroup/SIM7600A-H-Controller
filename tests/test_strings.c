#define _XOPEN_SOURCE 700
#include <cmocka.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sim7600/alloc.h"
#include "sim7600/chime.h"
#include "sim7600/config.h"
#include "sim7600/log.h"
#include "sim7600/mms.h"
#include "sim7600/session.h"
#include "sim7600/pdu.h"
#include "sim7600/sms.h"
#include "sim7600/str.h"
#include "sim7600/text.h"
#include "sim7600/store.h"
#include "sim7600/wav.h"

#include "foundation_fake.h"

void test_strings(void **state) {
    char buf[32];
    cmd_list list;
    (void)state;
    sim_copy(NULL, 4, "a");
    sim_copy(buf, 0, "a");
    sim_copy(buf, sizeof buf, NULL);
    assert_string_equal(buf, "");
    sim_copy(buf, 4, "abcd");
    assert_string_equal(buf, "abc");
    sim_fmt(NULL, 4, "%s", "a");
    sim_fmt(buf, 0, "%s", "a");
    sim_fmt(buf, sizeof buf, NULL);
    sim_fmt(buf, sizeof buf, "n=%d", 3);
    assert_string_equal(buf, "n=3");
    sim_fmt(buf, 2, "abcd");
    assert_string_equal(buf, "a");
    assert_int_equal(sim_eq(NULL, "a"), 0);
    assert_int_equal(sim_eq("a", NULL), 0);
    assert_int_equal(sim_eq("a", "a"), 1);
    assert_int_equal(sim_has(NULL, "a"), 0);
    assert_int_equal(sim_has("abc", NULL), 0);
    assert_int_equal(sim_has("abc", "b"), 1);
    sim_lower(NULL);
    sim_copy(buf, sizeof buf, "AbC");
    sim_lower(buf);
    assert_string_equal(buf, "abc");
    cmd_list_init(NULL);
    cmd_list_init(&list);
    assert_int_equal(cmd_add(NULL, "AT"), SIM_ERR);
    assert_int_equal(cmd_add(&list, NULL), SIM_ERR);
    assert_int_equal(cmd_add(&list, ""), SIM_ERR);
    assert_int_equal(cmd_add(&list, "AT"), SIM_OK);
}

