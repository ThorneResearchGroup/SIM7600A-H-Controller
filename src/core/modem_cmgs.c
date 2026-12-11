#include "sim7600/modem.h"

#include <string.h>

int cmgs_tpdu_len(const char *hex) {
    size_t n;
    if (hex == NULL) {
        return -1;
    }
    n = strlen(hex);
    if (n < 4 || (n % 2) != 0) {
        return -1;
    }
    return (int)(n / 2) - 1;
}
