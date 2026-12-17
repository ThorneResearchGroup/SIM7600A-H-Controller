#include "app_internal.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

void present_call(Ui *ui) {
    (void)ui;
}

void open_chat(Ui *ui, const char *number) {
    (void)ui;
    (void)number;
}

static void test_queue_notice(void) {
    Ui ui;
    sim_request req;

    memset(&ui, 0, sizeof ui);
    g_mutex_init(&ui.req_mu);
    g_mutex_init(&ui.model_mu);
    memset(&req, 0, sizeof req);
    ui.req_n = UI_REQ;
    assert(push_req(&ui, &req) == 0);
    assert(strcmp(ui.notice, "Could not queue that request") == 0);
    ui.req_n = 0;
    sim_copy(ui.notice, sizeof ui.notice, "kept");
    assert(push_req(&ui, &req) == 1);
    assert(strcmp(ui.notice, "kept") == 0);
    g_mutex_clear(&ui.req_mu);
    g_mutex_clear(&ui.model_mu);
}

int main(void) {
    if (app_realize_outgoing_photo_row() != 0) {
        return 1;
    }
    test_queue_notice();
    printf("photo row\n");
    return 0;
}
