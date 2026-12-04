#include "sim7600/pdu.h"

#include "sim7600/text.h"

#include <string.h>

static int alphabet_of(uint8_t dcs, int *cls) {
    *cls = -1;
    if ((dcs & 0xf0) == 0xf0) {
        if ((dcs & 0x04) != 0) {
            return 8;
        }
        *cls = dcs & 0x03;
        return 7;
    }
    if ((dcs & 0xc0) == 0x00 || (dcs & 0xc0) == 0x40) {
        int alpha = (dcs >> 2) & 0x03;
        if ((dcs & 0x10) != 0) {
            *cls = dcs & 0x03;
        }
        if (alpha == 0) {
            return 7;
        }
        if (alpha == 1) {
            return 8;
        }
        if (alpha == 2) {
            return 16;
        }
        return -1;
    }
    return -1;
}

sim_status sms_compose(const char *utf8, sms_plan *out) {
    uint8_t septets[1600];
    uint8_t units_buf[1600];
    size_t count = 0;
    int gsm;
    int per;
    int limit;
    if (utf8 == NULL || out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof(*out));
    gsm = gsm7_can(utf8);
    if (gsm) {
        if (gsm7_from_utf8(utf8, septets, sizeof septets, &count) != SIM_OK) {
            return SIM_ERR;
        }
        out->alphabet = 7;
        per = count <= 160 ? 160 : 153;
        limit = 153;
    } else {
        if (utf16be_from_utf8(utf8, units_buf, sizeof units_buf, &count) != SIM_OK) {
            return SIM_DENIED;
        }
        out->alphabet = 16;
        per = count <= 70 ? 70 : 67;
        limit = 67;
    }
    out->units = (int)count;
    out->per_part = per;
    if (count == 0) {
        out->parts = 0;
        out->left_in_last = per;
        return SIM_OK;
    }
    if (gsm && count <= 160) {
        out->parts = 1;
        out->used_in_last = (int)count;
        out->left_in_last = 160 - (int)count;
        return SIM_OK;
    }
    if (!gsm && count <= 70) {
        out->parts = 1;
        out->used_in_last = (int)count;
        out->left_in_last = 70 - (int)count;
        return SIM_OK;
    }
    out->parts = (int)((count + (size_t)limit - 1) / (size_t)limit);
    out->used_in_last = (int)(count % (size_t)limit);
    if (out->used_in_last == 0) {
        out->used_in_last = limit;
    }
    out->left_in_last = limit - out->used_in_last;
    out->too_long = out->parts > SIM_PARTS_MAX;
    return SIM_OK;
}

static sim_status put_hex_byte(char *out, size_t cap, size_t *used, uint8_t value) {
    char tmp[3];
    if (hex_encode(&value, 1, tmp, sizeof tmp) != SIM_OK || *used + 2 >= cap) {
        return SIM_TRUNCATED;
    }
    out[(*used)++] = tmp[0];
    out[(*used)++] = tmp[1];
    out[*used] = '\0';
    return SIM_OK;
}

static sim_status encode_number(const char *number, uint8_t *out, size_t cap, size_t *used) {
    size_t i = 0;
    size_t digits = 0;
    const char *body = number;
    if (number == NULL || out == NULL || used == NULL) {
        return SIM_ERR;
    }
    if (number[0] == '+') {
        body = number + 1;
    }
    digits = strlen(body);
    if (digits < 4 || digits > 15 || cap < 2 + (digits + 1) / 2) {
        return SIM_ERR;
    }
    out[0] = (uint8_t)digits;
    out[1] = number[0] == '+' ? 0x91 : 0x81;
    *used = 2;
    for (i = 0; i < digits; i += 2) {
        uint8_t lo = (uint8_t)(body[i] - '0');
        uint8_t hi = 0x0f;
        if (i + 1 < digits) {
            hi = (uint8_t)(body[i + 1] - '0');
        }
        out[(*used)++] = (uint8_t)(lo | (hi << 4));
    }
    return SIM_OK;
}

static sim_status append_bytes_hex(char *hex, size_t cap, size_t *used, const uint8_t *bytes, size_t n) {
    size_t i;
    for (i = 0; i < n; i++) {
        if (put_hex_byte(hex, cap, used, bytes[i]) != SIM_OK) {
            return SIM_TRUNCATED;
        }
    }
    return SIM_OK;
}

static void udh_to_septets(const uint8_t *udh, size_t udh_len, uint8_t *sept, size_t *n) {
    size_t bits = udh_len * 8;
    size_t ns = (bits + 6) / 7;
    size_t i;
    for (i = 0; i < ns; i++) {
        unsigned value = 0;
        int b;
        for (b = 0; b < 7; b++) {
            size_t bit = i * 7 + (size_t)b;
            unsigned bitv = 0;
            if (bit < bits) {
                bitv = (udh[bit / 8] >> (bit % 8)) & 1;
            }
            value |= bitv << b;
        }
        sept[i] = (uint8_t)value;
    }
    *n = ns;
}

static sim_status one_submit(const char *number, int report, int udhi, int alphabet, const uint8_t *ud,
                             size_t ud_octets, int udl, char *hex, size_t cap) {
    uint8_t addr[16];
    size_t addr_n = 0;
    size_t used = 0;
    uint8_t type = 0x01;
    if (encode_number(number, addr, sizeof addr, &addr_n) != SIM_OK) {
        return SIM_ERR;
    }
    if (report) {
        type |= 0x20;
    }
    if (udhi) {
        type |= 0x40;
    }
    if (put_hex_byte(hex, cap, &used, 0x00) != SIM_OK ||
        put_hex_byte(hex, cap, &used, type) != SIM_OK ||
        put_hex_byte(hex, cap, &used, 0x00) != SIM_OK ||
        append_bytes_hex(hex, cap, &used, addr, addr_n) != SIM_OK ||
        put_hex_byte(hex, cap, &used, 0x00) != SIM_OK ||
        put_hex_byte(hex, cap, &used, alphabet == 16 ? 0x08 : (alphabet == 8 ? 0x04 : 0x00)) != SIM_OK ||
        put_hex_byte(hex, cap, &used, (uint8_t)udl) != SIM_OK ||
        append_bytes_hex(hex, cap, &used, ud, ud_octets) != SIM_OK) {
        return SIM_TRUNCATED;
    }
    return SIM_OK;
}

sim_status pdu_build_submits(const char *number, const char *utf8, int report, char hex[][400], int *count) {
    sms_plan info;
    char normalized[SIM_NUM_MAX];
    uint8_t septets[1700];
    uint8_t ucs[1700];
    size_t total = 0;
    int parts;
    int limit;
    int i;
    if (number == NULL || utf8 == NULL || hex == NULL || count == NULL || utf8[0] == '\0') {
        return SIM_ERR;
    }
    *count = 0;
    if (at_number(number, normalized, sizeof normalized) != SIM_OK) {
        return SIM_DENIED;
    }
    if (sms_compose(utf8, &info) != SIM_OK) {
        return SIM_DENIED;
    }
    if (info.too_long || info.parts < 1) {
        return SIM_DENIED;
    }
    parts = info.parts;
    if (info.alphabet == 7) {
        if (gsm7_from_utf8(utf8, septets, sizeof septets, &total) != SIM_OK) {
            return SIM_ERR;
        }
        limit = parts == 1 ? 160 : 153;
    } else {
        if (utf16be_from_utf8(utf8, ucs, sizeof ucs, &total) != SIM_OK) {
            return SIM_ERR;
        }
        limit = parts == 1 ? 70 : 67;
    }
    for (i = 0; i < parts; i++) {
        size_t offset = (size_t)i * (size_t)limit;
        size_t chunk = total - offset;
        uint8_t ud[200];
        size_t ud_n = 0;
        int udl;
        int udhi = parts > 1;
        if (chunk > (size_t)limit) {
            chunk = (size_t)limit;
        }
        if (udhi && info.alphabet == 7) {
            uint8_t udh[6];
            uint8_t head[8];
            size_t head_n = 0;
            uint8_t all[180];
            size_t all_n;
            udh[0] = 0x05;
            udh[1] = 0x00;
            udh[2] = 0x03;
            udh[3] = 0x42;
            udh[4] = (uint8_t)parts;
            udh[5] = (uint8_t)(i + 1);
            udh_to_septets(udh, 6, head, &head_n);
            if (head_n + chunk > sizeof all) {
                return SIM_ERR;
            }
            memcpy(all, head, head_n);
            memcpy(all + head_n, septets + offset, chunk);
            all_n = head_n + chunk;
            if (gsm7_pack(all, all_n, ud, sizeof ud, &ud_n) != SIM_OK) {
                return SIM_ERR;
            }
            udl = (int)all_n;
        } else if (udhi) {
            size_t bytes = chunk * 2;
            ud[0] = 0x05;
            ud[1] = 0x00;
            ud[2] = 0x03;
            ud[3] = 0x42;
            ud[4] = (uint8_t)parts;
            ud[5] = (uint8_t)(i + 1);
            memcpy(ud + 6, ucs + offset * 2, bytes);
            ud_n = 6 + bytes;
            udl = (int)ud_n;
        } else if (info.alphabet == 7) {
            if (gsm7_pack(septets, chunk, ud, sizeof ud, &ud_n) != SIM_OK) {
                return SIM_ERR;
            }
            udl = (int)chunk;
        } else {
            ud_n = chunk * 2;
            memcpy(ud, ucs, ud_n);
            udl = (int)ud_n;
        }
        if (one_submit(normalized, report, udhi, info.alphabet, ud, ud_n, udl, hex[i], 400) != SIM_OK) {
            return SIM_ERR;
        }
    }
    *count = parts;
    return SIM_OK;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static sim_status take(const char *hex, size_t len, size_t *pos, uint8_t *out, size_t n) {
    size_t i;
    if (*pos + n * 2 > len) {
        return SIM_TRUNCATED;
    }
    for (i = 0; i < n; i++) {
        int hi = hex_val(hex[*pos]);
        int lo = hex_val(hex[*pos + 1]);
        if (hi < 0 || lo < 0) {
            return SIM_DENIED;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
        *pos += 2;
    }
    return SIM_OK;
}

static sim_status decode_number(const uint8_t *raw, size_t raw_n, size_t *used, char *number, size_t number_n) {
    size_t digits;
    size_t octets;
    size_t i;
    size_t o = 0;
    uint8_t type;
    if (raw_n < 2 || used == NULL) {
        return SIM_TRUNCATED;
    }
    digits = raw[0];
    type = raw[1];
    octets = (digits + 1) / 2;
    if (2 + octets > raw_n || digits > 15) {
        return SIM_TRUNCATED;
    }
    if (type == 0x91) {
        if (o + 1 >= number_n) {
            return SIM_TRUNCATED;
        }
        number[o++] = '+';
    }
    for (i = 0; i < octets; i++) {
        uint8_t b = raw[2 + i];
        char lo = (char)('0' + (b & 0x0f));
        char hi = (char)('0' + ((b >> 4) & 0x0f));
        if ((b & 0x0f) <= 9) {
            if (o + 1 >= number_n) {
                return SIM_TRUNCATED;
            }
            number[o++] = lo;
        }
        if (i * 2 + 1 < digits) {
            if (((b >> 4) & 0x0f) > 9 || o + 1 >= number_n) {
                return SIM_DENIED;
            }
            number[o++] = hi;
        }
    }
    number[o] = '\0';
    *used = 2 + octets;
    return SIM_OK;
}

static void parse_udh(const uint8_t *ud, size_t ud_n, pdu_message *out, size_t *skip_octets, size_t *skip_septets) {
    size_t i;
    size_t header;
    *skip_octets = 0;
    *skip_septets = 0;
    out->has_concat = 0;
    if (ud_n == 0) {
        return;
    }
    header = (size_t)ud[0] + 1;
    if (header > ud_n) {
        return;
    }
    i = 1;
    while (i + 1 < header) {
        uint8_t iei = ud[i];
        uint8_t ielen = ud[i + 1];
        if (i + 2 + ielen > header) {
            break;
        }
        if (iei == 0x00 && ielen == 3) {
            out->has_concat = 1;
            out->ref = ud[i + 2];
            out->total = ud[i + 3];
            out->seq = ud[i + 4];
        } else if (iei == 0x08 && ielen == 4) {
            out->has_concat = 1;
            out->ref = (ud[i + 2] << 8) | ud[i + 3];
            out->total = ud[i + 4];
            out->seq = ud[i + 5];
        }
        i += 2 + ielen;
    }
    *skip_octets = header;
    *skip_septets = (header * 8 + 6) / 7;
}

sim_status pdu_decode(const char *hex, pdu_message *out) {
    uint8_t raw[400];
    size_t raw_n = 0;
    size_t pos = 0;
    size_t hex_len;
    uint8_t sca_len = 0;
    uint8_t first = 0;
    int mti;
    int udhi;
    size_t addr_used = 0;
    uint8_t pid = 0;
    uint8_t dcs = 0;
    uint8_t udl = 0;
    int alpha;
    int cls = -1;
    const uint8_t *ud;
    size_t ud_octets;
    size_t skip_oct = 0;
    size_t skip_sep = 0;
    if (hex == NULL || out == NULL) {
        return SIM_ERR;
    }
    memset(out, 0, sizeof(*out));
    out->cls = -1;
    hex_len = strlen(hex);
    if (hex_len == 0 || (hex_len % 2) != 0 || hex_len / 2 > sizeof raw) {
        return SIM_DENIED;
    }
    if (take(hex, hex_len, &pos, raw, hex_len / 2) != SIM_OK) {
        return SIM_DENIED;
    }
    raw_n = hex_len / 2;
    pos = 0;
    sca_len = raw[0];
    if ((size_t)sca_len + 1 >= raw_n) {
        return SIM_TRUNCATED;
    }
    pos = 1 + sca_len;
    first = raw[pos++];
    mti = first & 0x03;
    udhi = (first & 0x40) != 0;
    if (mti == 0x02) {
        uint8_t status;
        out->kind = 1;
        out->mr = raw[pos++];
        if (decode_number(raw + pos, raw_n - pos, &addr_used, out->number, sizeof out->number) != SIM_OK) {
            return SIM_TRUNCATED;
        }
        pos += addr_used;
        if (pos + 7 + 7 + 1 > raw_n) {
            return SIM_TRUNCATED;
        }
        pos += 14;
        status = raw[pos];
        out->status_code = status;
        out->status_ok = status == 0;
        return SIM_OK;
    }
    if (mti != 0x00 && mti != 0x01) {
        out->kind = 2;
        return SIM_OK;
    }
    out->kind = 0;
    if (mti == 0x01) {
        if (pos >= raw_n) {
            return SIM_TRUNCATED;
        }
        out->mr = raw[pos++];
    }
    if (decode_number(raw + pos, raw_n - pos, &addr_used, out->number, sizeof out->number) != SIM_OK) {
        return SIM_TRUNCATED;
    }
    pos += addr_used;
    if (pos + 2 > raw_n) {
        return SIM_TRUNCATED;
    }
    pid = raw[pos++];
    (void)pid;
    dcs = raw[pos++];
    if (mti == 0x00) {
        if (pos + 7 > raw_n) {
            return SIM_TRUNCATED;
        }
        pos += 7;
    }
    if (pos >= raw_n) {
        return SIM_TRUNCATED;
    }
    udl = raw[pos++];
    ud = raw + pos;
    ud_octets = raw_n - pos;
    alpha = alphabet_of(dcs, &cls);
    out->alphabet = alpha < 0 ? 0 : alpha;
    out->cls = cls;
    if (alpha < 0) {
        return SIM_DENIED;
    }
    if (udhi) {
        parse_udh(ud, ud_octets, out, &skip_oct, &skip_sep);
    }
    if (alpha == 7) {
        uint8_t sept[200];
        if (udl > 160 || gsm7_unpack(ud, ud_octets, udl, sept, sizeof sept) != SIM_OK) {
            return SIM_TRUNCATED;
        }
        if (skip_sep > udl) {
            return SIM_TRUNCATED;
        }
        return gsm7_to_utf8(sept + skip_sep, udl - skip_sep, out->text, sizeof out->text);
    }
    if (alpha == 16) {
        if (skip_oct > udl || udl > ud_octets) {
            return SIM_TRUNCATED;
        }
        return utf8_from_utf16be(ud + skip_oct, udl - skip_oct, out->text, sizeof out->text);
    }
    if (skip_oct > udl || udl > ud_octets) {
        return SIM_TRUNCATED;
    }
    return hex_encode(ud + skip_oct, udl - skip_oct, out->text, sizeof out->text);
}
