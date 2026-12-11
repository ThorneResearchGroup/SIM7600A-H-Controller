#include "sim7600/modem.h"

int notify_should(int related_focused) {
    if (related_focused) {
        return 0;
    }
    return 1;
}
