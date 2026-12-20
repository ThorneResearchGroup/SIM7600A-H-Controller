#include "main_gate.h"

int messenger_may_present_main(int account_ready, int login_showing) {
    if (account_ready == 0) {
        return 0;
    }
    if (login_showing != 0) {
        return 0;
    }
    return 1;
}
