#include "app.h"

#include <stdio.h>

int main(void) {
    if (app_realize_outgoing_photo_row() != 0) {
        return 1;
    }
    printf("photo row\n");
    return 0;
}
