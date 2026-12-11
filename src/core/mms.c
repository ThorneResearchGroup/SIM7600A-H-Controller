#include "sim7600/mms.h"

#include "sim7600/str.h"
#include "sim7600/text.h"

#include <string.h>

static int read_uintvar(const uint8_t *b, size_t n, size_t *pos, size_t *out) {
    size_t value = 0;
    int i;
    for (i = 0; i < 5; i++) {
        uint8_t c;
        if (*pos >= n) {
            return -1;
        }
        c = b[(*pos)++];
        value = (value << 7) | (size_t)(c & 0x7f);
        if ((c & 0x80) == 0) {
            *out = value;
            return 0;
        }
    }
    return -1;
}

static int read_vlen(const uint8_t *b, size_t n, size_t *pos, size_t *len) {
    if (*pos >= n) {
        return -1;
    }
    if (b[*pos] < 31) {
        *len = b[*pos];
        (*pos)++;
        return 0;
    }
    if (b[*pos] == 31) {
        (*pos)++;
        return read_uintvar(b, n, pos, len);
    }
    return -1;
}

static int read_text(const uint8_t *b, size_t n, size_t *pos, char *out, size_t out_n) {
    size_t start;
    size_t len;
    if (*pos >= n) {
        return -1;
    }
    if (b[*pos] == 0x7f) {
        (*pos)++;
    }
    start = *pos;
    while (*pos < n && b[*pos] != 0) {
        (*pos)++;
    }
    if (*pos >= n) {
        return -1;
    }
    len = *pos - start;
    (*pos)++;
    if (out != NULL && out_n > 0) {
        if (len >= out_n) {
            len = out_n - 1;
        }
        memcpy(out, b + start, len);
        out[len] = '\0';
    }
    return 0;
}

static int read_encoded(const uint8_t *b, size_t n, size_t *pos, char *out, size_t out_n) {
    size_t len;
    size_t end;
    size_t inner;
    if (*pos >= n) {
        return -1;
    }
    if (b[*pos] >= 32) {
        return read_text(b, n, pos, out, out_n);
    }
    if (read_vlen(b, n, pos, &len) != 0 || *pos + len > n) {
        return -1;
    }
    end = *pos + len;
    inner = *pos;
    if (inner < end && b[inner] >= 0x80) {
        inner++;
    } else if (inner < end && read_text(b, end, &inner, NULL, 0) != 0) {
        *pos = end;
        return -1;
    }
    if (inner < end && read_text(b, end, &inner, out, out_n) != 0) {
        size_t copy = end - inner;
        if (out != NULL && out_n > 0) {
            if (copy >= out_n) {
                copy = out_n - 1;
            }
            memcpy(out, b + inner, copy);
            out[copy] = '\0';
        }
    }
    *pos = end;
    return 0;
}

static void strip_type(char *from) {
    char *mark;
    if (from == NULL) {
        return;
    }
    mark = strstr(from, "/TYPE=PLMN");
    if (mark != NULL) {
        *mark = '\0';
    }
}

static int read_from(const uint8_t *b, size_t n, size_t *pos, char *out, size_t out_n) {
    size_t len;
    size_t end;
    if (read_vlen(b, n, pos, &len) != 0 || *pos + len > n) {
        return -1;
    }
    end = *pos + len;
    if (out != NULL && out_n > 0) {
        out[0] = '\0';
    }
    if (*pos < end && b[*pos] == 0x81) {
        *pos = end;
        return 0;
    }
    if (*pos < end && b[*pos] == 0x80) {
        (*pos)++;
    }
    if (*pos < end && read_encoded(b, end, pos, out, out_n) != 0) {
        *pos = end;
        return -1;
    }
    *pos = end;
    strip_type(out);
    return 0;
}

static int skip_value(const uint8_t *b, size_t n, size_t *pos) {
    size_t len;
    if (*pos >= n) {
        return -1;
    }
    if (b[*pos] < 32) {
        if (read_vlen(b, n, pos, &len) != 0 || *pos + len > n) {
            return -1;
        }
        *pos += len;
        return 0;
    }
    if (b[*pos] >= 0x80) {
        (*pos)++;
        return 0;
    }
    return read_text(b, n, pos, NULL, 0);
}

static int consume_content_type(const uint8_t *b, size_t n, size_t *pos, int *short_type, char *lit, size_t lit_n) {
    size_t len;
    size_t end;
    if (short_type != NULL) {
        *short_type = -1;
    }
    if (lit != NULL && lit_n > 0) {
        lit[0] = '\0';
    }
    if (*pos >= n) {
        return -1;
    }
    if (b[*pos] >= 0x80) {
        if (short_type != NULL) {
            *short_type = b[*pos];
        }
        (*pos)++;
        return 0;
    }
    if (b[*pos] >= 32) {
        return read_text(b, n, pos, lit, lit_n);
    }
    if (read_vlen(b, n, pos, &len) != 0 || *pos + len > n) {
        return -1;
    }
    end = *pos + len;
    if (*pos < end && b[*pos] >= 0x80) {
        if (short_type != NULL) {
            *short_type = b[*pos];
        }
        (*pos)++;
    } else if (*pos < end && read_text(b, end, pos, lit, lit_n) != 0) {
        *pos = end;
        return -1;
    }
    *pos = end;
    return 0;
}

static const uint8_t *mms_start(const uint8_t *b, size_t n, size_t *out_n) {
    size_t hlen = 0;
    size_t pos;
    if (b == NULL) {
        *out_n = 0;
        return NULL;
    }
    if (n >= 2 && b[0] > 0 && b[0] < 40 && b[1] == 0x05 && (size_t)b[0] + 1 < n) {
        size_t off = (size_t)b[0] + 1;
        b += off;
        n -= off;
    }
    if (n >= 3 && b[0] < 0x80 && b[1] == 0x06) {
        pos = 2;
        if (read_uintvar(b, n, &pos, &hlen) == 0 && pos + hlen <= n) {
            b += pos + hlen;
            n -= pos + hlen;
        }
    }
    *out_n = n;
    return b;
}

static int has_literal(const uint8_t *b, size_t n, const char *lit) {
    size_t ln;
    size_t i;
    if (b == NULL || lit == NULL) {
        return 0;
    }
    ln = strlen(lit);
    if (ln == 0 || n < ln) {
        return 0;
    }
    for (i = 0; i + ln <= n; i++) {
        if (memcmp(b + i, lit, ln) == 0) {
            return 1;
        }
    }
    return 0;
}

int mms_is_notification(const uint8_t *bytes, size_t n, int dest_port) {
    const uint8_t *body;
    size_t bn = 0;
    (void)dest_port;
    if (bytes == NULL || n < 2) {
        return 0;
    }
    if (bytes[0] == 0x8c && bytes[1] == 0x82) {
        return 1;
    }
    if (has_literal(bytes, n, "application/vnd.wap.mms-message")) {
        return 1;
    }
    body = mms_start(bytes, n, &bn);
    return body != NULL && bn >= 2 && body[0] == 0x8c && body[1] == 0x82;
}

static int walk_headers(const uint8_t *b, size_t n, size_t *pos, int *msg_type, char *url, size_t url_n, char *from,
                        size_t from_n, char *subject, size_t subject_n, int *ct_short, char *ct_lit, size_t ct_n) {
    if (msg_type != NULL) {
        *msg_type = 0;
    }
    while (*pos < n) {
        uint8_t field;
        if (b[*pos] < 0x80) {
            break;
        }
        field = b[(*pos)++];
        if (field == 0x8c) {
            if (*pos >= n) {
                return -1;
            }
            if (msg_type != NULL) {
                *msg_type = b[*pos];
            }
            (*pos)++;
            continue;
        }
        if (field == 0x89) {
            if (read_from(b, n, pos, from, from_n) != 0) {
                return -1;
            }
            continue;
        }
        if (field == 0x83) {
            if (*pos >= n) {
                return -1;
            }
            if (b[*pos] < 32) {
                if (read_encoded(b, n, pos, url, url_n) != 0) {
                    return -1;
                }
            } else if (read_text(b, n, pos, url, url_n) != 0) {
                return -1;
            }
            continue;
        }
        if (field == 0x96) {
            if (read_encoded(b, n, pos, subject, subject_n) != 0) {
                return -1;
            }
            continue;
        }
        if (field == 0x84) {
            if (consume_content_type(b, n, pos, ct_short, ct_lit, ct_n) != 0) {
                return -1;
            }
            return 1;
        }
        if (skip_value(b, n, pos) != 0) {
            return -1;
        }
    }
    return 0;
}

sim_status mms_notification(const uint8_t *bytes, size_t n, char *url, size_t url_n, char *from, size_t from_n) {
    const uint8_t *body;
    size_t bn = 0;
    size_t pos = 0;
    int msg_type = 0;
    int ct = -1;
    char subject[8];
    char lit[8];
    if (url == NULL || url_n < 2 || from == NULL || from_n < 2) {
        return SIM_ERR;
    }
    url[0] = '\0';
    from[0] = '\0';
    body = mms_start(bytes, n, &bn);
    if (body == NULL || bn == 0) {
        return SIM_ERR;
    }
    if (walk_headers(body, bn, &pos, &msg_type, url, url_n, from, from_n, subject, sizeof subject, &ct, lit,
                     sizeof lit) < 0) {
        return SIM_ERR;
    }
    if (url[0] == '\0') {
        return SIM_ERR;
    }
    if (msg_type != 0 && msg_type != 0x82) {
        return SIM_ERR;
    }
    return SIM_OK;
}

static int is_multipart(int short_type, const char *lit) {
    if (short_type == 0xa3 || short_type == 0xb3 || short_type == 0xa2) {
        return 1;
    }
    return lit != NULL && strstr(lit, "multipart") != NULL;
}

static int image_kind_of(int short_type, const char *lit) {
    if (short_type == 0x9d) {
        return MMS_IMG_GIF;
    }
    if (short_type == 0x9e) {
        return MMS_IMG_JPEG;
    }
    if (short_type == 0xa0) {
        return MMS_IMG_PNG;
    }
    if (lit == NULL) {
        return MMS_IMG_NONE;
    }
    if (sim_eq(lit, "image/gif")) {
        return MMS_IMG_GIF;
    }
    if (sim_eq(lit, "image/jpeg") || sim_eq(lit, "image/jpg")) {
        return MMS_IMG_JPEG;
    }
    if (sim_eq(lit, "image/png")) {
        return MMS_IMG_PNG;
    }
    return MMS_IMG_NONE;
}

static int is_plain(int short_type, const char *lit) {
    if (short_type == 0x83) {
        return 1;
    }
    return lit != NULL && sim_eq(lit, "text/plain");
}

static void take_plain(char *dst, size_t cap, const uint8_t *data, size_t n) {
    size_t i;
    size_t o = 0;
    if (dst == NULL || cap < 2 || dst[0] != '\0' || data == NULL) {
        return;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = data[i];
        if (c == 0) {
            break;
        }
        if (c < 32 && c != '\t' && c != '\n' && c != '\r') {
            return;
        }
    }
    for (i = 0; i < n && data[i] != 0 && o + 1 < cap; i++) {
        dst[o++] = (char)data[i];
    }
    dst[o] = '\0';
}

static void finish_caption(mms_picture *out, const char *plain, const char *subject) {
    if (plain[0] != '\0') {
        sim_copy(out->text, sizeof out->text, plain);
        return;
    }
    if (subject[0] != '\0') {
        sim_copy(out->text, sizeof out->text, subject);
        return;
    }
    sim_copy(out->text, sizeof out->text, "Picture");
}

static int take_part(const uint8_t *b, size_t n, size_t *pos, mms_picture *out, char *plain) {
    size_t hlen = 0;
    size_t dlen = 0;
    size_t header;
    int short_type = -1;
    char lit[64];
    const uint8_t *data;
    int kind;
    lit[0] = '\0';
    if (read_uintvar(b, n, pos, &hlen) != 0 || read_uintvar(b, n, pos, &dlen) != 0) {
        return -1;
    }
    if (*pos + hlen + dlen > n) {
        return -1;
    }
    header = *pos;
    if (hlen > 0) {
        size_t hp = header;
        if (consume_content_type(b, header + hlen, &hp, &short_type, lit, sizeof lit) != 0) {
            return -1;
        }
    }
    data = b + header + hlen;
    if (is_plain(short_type, lit)) {
        take_plain(plain, SIM_BODY_MAX, data, dlen);
    } else {
        kind = image_kind_of(short_type, lit);
        if (kind != MMS_IMG_NONE && out->image == NULL) {
            out->image = data;
            out->image_len = dlen;
            out->image_kind = kind;
        }
    }
    *pos = header + hlen + dlen;
    return 0;
}

sim_status mms_retrieve(const uint8_t *bytes, size_t n, mms_picture *out) {
    const uint8_t *body;
    size_t bn = 0;
    size_t pos = 0;
    size_t count = 0;
    size_t i;
    int msg_type = 0;
    int ct = -1;
    int walked;
    char url[4];
    char from[4];
    char subject[SIM_BODY_MAX];
    char plain[SIM_BODY_MAX];
    char lit[64];
    if (out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof(*out));
    subject[0] = '\0';
    plain[0] = '\0';
    lit[0] = '\0';
    body = mms_start(bytes, n, &bn);
    if (body == NULL || bn == 0) {
        return SIM_ERR;
    }
    walked = walk_headers(body, bn, &pos, &msg_type, url, sizeof url, from, sizeof from, subject, sizeof subject, &ct,
                          lit, sizeof lit);
    if (walked < 0 || msg_type != 0x84) {
        return SIM_ERR;
    }
    if (is_multipart(ct, lit)) {
        if (read_uintvar(body, bn, &pos, &count) != 0) {
            return SIM_ERR;
        }
        for (i = 0; i < count; i++) {
            if (take_part(body, bn, &pos, out, plain) != 0) {
                return SIM_ERR;
            }
        }
    } else {
        int kind = image_kind_of(ct, lit);
        if (kind != MMS_IMG_NONE && pos < bn) {
            out->image = body + pos;
            out->image_len = bn - pos;
            out->image_kind = kind;
        }
    }
    finish_caption(out, plain, subject);
    return SIM_OK;
}

static int put_u8(uint8_t *out, size_t cap, size_t *used, uint8_t value) {
    if (*used >= cap) {
        return -1;
    }
    out[(*used)++] = value;
    return 0;
}

static int put_mem(uint8_t *out, size_t cap, size_t *used, const void *data, size_t n) {
    if (n > cap - *used) {
        return -1;
    }
    if (n > 0 && data != NULL) {
        memcpy(out + *used, data, n);
    }
    *used += n;
    return 0;
}

static int put_uintvar(uint8_t *out, size_t cap, size_t *used, size_t value) {
    size_t n = 1;
    size_t rest = value;
    size_t i;
    while (rest >= 128 && n < 5) {
        rest >>= 7;
        n++;
    }
    if (*used + n > cap) {
        return -1;
    }
    for (i = 0; i < n; i++) {
        size_t shift = (n - 1 - i) * 7;
        uint8_t byte = (uint8_t)((value >> shift) & 0x7f);
        if (i + 1 < n) {
            byte |= 0x80;
        }
        out[(*used)++] = byte;
    }
    return 0;
}

static int put_part(uint8_t *out, size_t cap, size_t *used, const uint8_t *hdr, size_t hlen, const uint8_t *data,
                    size_t dlen) {
    if (put_uintvar(out, cap, used, hlen) != 0 || put_uintvar(out, cap, used, dlen) != 0) {
        return -1;
    }
    if (put_mem(out, cap, used, hdr, hlen) != 0 || put_mem(out, cap, used, data, dlen) != 0) {
        return -1;
    }
    return 0;
}

sim_status mms_build_send(const char *to, const char *text, const uint8_t *image, size_t image_len, int image_kind,
                          uint8_t *out, size_t cap, size_t *out_len) {
    char norm[SIM_NUM_MAX];
    char addr[SIM_NUM_MAX + 16];
    size_t used = 0;
    size_t text_n = 0;
    size_t parts = 0;
    uint8_t img_hdr[16];
    size_t img_hlen = 0;
    int have_text;
    int have_image;
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (to == NULL || out == NULL || out_len == NULL || cap == 0) {
        return SIM_ERR;
    }
    if (text == NULL) {
        text = "";
    }
    text_n = strlen(text);
    have_text = text_n > 0;
    have_image = image_len > 0;
    if (!have_text && !have_image) {
        return SIM_ERR;
    }
    if (have_image && image == NULL) {
        return SIM_ERR;
    }
    if (have_image) {
        if (image_kind == MMS_IMG_GIF) {
            img_hdr[0] = 0x9d;
            img_hlen = 1;
        } else if (image_kind == MMS_IMG_JPEG) {
            img_hdr[0] = 0x9e;
            img_hlen = 1;
        } else if (image_kind == MMS_IMG_PNG) {
            memcpy(img_hdr, "image/png", 10);
            img_hlen = 10;
        } else {
            return SIM_ERR;
        }
    }
    if (number_normalize(to, norm, sizeof norm) != SIM_OK) {
        return SIM_ERR;
    }
    if (strlen(norm) + 11 >= sizeof addr) {
        return SIM_ERR;
    }
    memcpy(addr, norm, strlen(norm));
    memcpy(addr + strlen(norm), "/TYPE=PLMN", 11);
    if (put_u8(out, cap, &used, 0x8c) != 0 || put_u8(out, cap, &used, 0x80) != 0) {
        return SIM_TRUNCATED;
    }
    if (put_u8(out, cap, &used, 0x98) != 0 || put_u8(out, cap, &used, 0x31) != 0 || put_u8(out, cap, &used, 0x00) != 0) {
        return SIM_TRUNCATED;
    }
    if (put_u8(out, cap, &used, 0x8d) != 0 || put_u8(out, cap, &used, 0x90) != 0) {
        return SIM_TRUNCATED;
    }
    if (put_u8(out, cap, &used, 0x97) != 0 || put_mem(out, cap, &used, addr, strlen(addr) + 1) != 0) {
        return SIM_TRUNCATED;
    }
    parts = (have_text ? 1u : 0u) + (have_image ? 1u : 0u);
    if (put_u8(out, cap, &used, 0x84) != 0 || put_u8(out, cap, &used, 0xa3) != 0 ||
        put_uintvar(out, cap, &used, parts) != 0) {
        return SIM_TRUNCATED;
    }
    if (have_text) {
        uint8_t plain = 0x83;
        if (put_part(out, cap, &used, &plain, 1, (const uint8_t *)text, text_n) != 0) {
            return SIM_TRUNCATED;
        }
    }
    if (have_image && put_part(out, cap, &used, img_hdr, img_hlen, image, image_len) != 0) {
        return SIM_TRUNCATED;
    }
    *out_len = used;
    return SIM_OK;
}

static sim_status put_name(char *dst, size_t n, const char *src) {
    size_t len;
    if (dst == NULL || src == NULL) {
        return SIM_ERR;
    }
    len = strlen(src);
    if (n <= len) {
        return SIM_ERR;
    }
    memcpy(dst, src, len + 1);
    return SIM_OK;
}

sim_status mms_send_request(const char *to, const char *text, const char *image_path, char *service, size_t service_n,
                            char *interface, size_t interface_n, char *method, size_t method_n) {
    if (to == NULL || to[0] == '\0') {
        return SIM_ERR;
    }
    if (text == NULL) {
        text = "";
    }
    if (image_path == NULL) {
        image_path = "";
    }
    (void)text;
    (void)image_path;
    if (put_name(service, service_n, "org.ofono.mms") != SIM_OK) {
        return SIM_ERR;
    }
    if (put_name(interface, interface_n, "org.ofono.mms.Service") != SIM_OK) {
        return SIM_ERR;
    }
    return put_name(method, method_n, "SendMessage");
}

sim_status mms_send_status(const uint8_t *bytes, size_t n) {
    size_t pos = 0;
    int saw_type = 0;
    int saw_status = 0;
    int status = -1;
    if (bytes == NULL || n < 2) {
        return SIM_ERR;
    }
    while (pos < n) {
        uint8_t field;
        if (bytes[pos] < 0x80) {
            break;
        }
        field = bytes[pos++];
        if (pos >= n) {
            return SIM_ERR;
        }
        if (field == 0x8c) {
            if (bytes[pos] != 0x81) {
                return SIM_ERR;
            }
            saw_type = 1;
            pos++;
            continue;
        }
        if (field == 0x92) {
            status = bytes[pos];
            saw_status = 1;
            pos++;
            continue;
        }
        if (skip_value(bytes, n, &pos) != 0) {
            return SIM_ERR;
        }
    }
    if (!saw_type || !saw_status || status != 0x80) {
        return SIM_ERR;
    }
    return SIM_OK;
}
