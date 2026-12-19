#include "sim7600/modem.h"

#include "sim7600/session.h"
#include "sim7600/str.h"

#include <string.h>

int notify_should(int related_focused) {
    if (related_focused) {
        return 0;
    }
    return 1;
}

int notify_action_request(const char *action, int is_call, int call_alive, sim_request *out) {
    if (action == NULL || out == NULL) {
        return 0;
    }
    if (sim_eq(action, "reply")) {
        out->kind = REQ_SEND_SMS;
        return 1;
    }
    if (!is_call || !call_alive) {
        return 0;
    }
    if (sim_eq(action, "answer")) {
        out->kind = REQ_ANSWER;
        return 1;
    }
    if (sim_eq(action, "decline")) {
        out->kind = REQ_DECLINE;
        return 1;
    }
    return 0;
}
