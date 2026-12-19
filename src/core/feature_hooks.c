#include "sim7600/session.h"

#include "sim7600/str.h"

#include <string.h>

__attribute__((weak)) void alerts_play(int kind) {
    (void)kind;
}

__attribute__((weak)) sim_status manual_family(const char *family, const char *text, int confirmed, char *out, size_t n) {
    (void)family;
    (void)text;
    (void)confirmed;
    if (out != NULL && n > 0) {
        out[0] = '\0';
    }
    return SIM_UNSUPPORTED;
}

__attribute__((weak)) int notify_action_request(const char *action, int is_call, int call_alive, sim_request *out) {
    if (out == NULL) {
        return 0;
    }
    memset(out, 0, sizeof *out);
    if (action == NULL) {
        return 0;
    }
    if (!sim_eq(action, "default") && !sim_eq(action, "Open")) {
        return 0;
    }
    if (is_call) {
        if (!call_alive) {
            return 0;
        }
        return 1;
    }
    return 2;
}
