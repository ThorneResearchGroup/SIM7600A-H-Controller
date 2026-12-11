#ifndef SIM7600_MMS_H
#define SIM7600_MMS_H

#include "sim7600/types.h"

enum {
    MMS_IMG_NONE = 0,
    MMS_IMG_GIF = 1,
    MMS_IMG_JPEG = 2,
    MMS_IMG_PNG = 3
};

typedef struct {
    char text[SIM_BODY_MAX];
    const uint8_t *image;
    size_t image_len;
    int image_kind;
} mms_picture;

int mms_is_notification(const uint8_t *bytes, size_t n, int dest_port);
sim_status mms_notification(const uint8_t *bytes, size_t n, char *url, size_t url_n, char *from, size_t from_n);
sim_status mms_retrieve(const uint8_t *bytes, size_t n, mms_picture *out);
sim_status mms_build_send(const char *to, const char *text, const uint8_t *image, size_t image_len, int image_kind,
                          uint8_t *out, size_t cap, size_t *out_len);
sim_status mms_send_request(const char *to, const char *text, const char *image_path, char *service, size_t service_n,
                            char *interface, size_t interface_n, char *method, size_t method_n);
sim_status mms_send_status(const uint8_t *bytes, size_t n);

#endif
