#include "sim7600/pdu.h"

#include "sim7600/text.h"

#include <osmocom/gsm/gsm_utils.h>
#include <osmocom/gsm/protocol/gsm_03_40.h>
#include <osmocom/gsm/protocol/gsm_04_11.h>
#include <osmocom/gsm/gsm0411_utils.h>

#include <stdio.h>
#include <string.h>
#include <time.h>

static int alphabet_of(uint8_t dcs, int *cls) {
    int alpha;
    int bits;
    *cls = -1;
    if ((dcs & 0xf0) == 0xf0) {
        if ((dcs & 0x04) == 0) {
            *cls = dcs & 0x03;
        }
    } else if (((dcs & 0xc0) == 0x00 || (dcs & 0xc0) == 0x40) && (dcs & 0x20) == 0 && (dcs & 0x10) != 0) {
        *cls = dcs & 0x03;
    }
    alpha = (int)gsm338_get_sms_alphabet(dcs);
    if (alpha == (int)DCS_7BIT_DEFAULT) {
        return 7;
    }
    if (alpha == (int)DCS_8BIT_DATA) {
        return 8;
    }
    if (alpha == (int)DCS_UCS2) {
        return 16;
    }
    /* 01xx is general data coding here. gsm338_get_sms_alphabet leaves it as DCS_NONE. */
    if ((dcs & 0xc0) == 0x40 && (dcs & 0x20) == 0) {
        bits = (dcs >> 2) & 0x03;
        if (bits == 0) {
            return 7;
        }
        if (bits == 1) {
            return 8;
        }
        if (bits == 2) {
            return 16;
        }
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
        (void)gsm7_from_utf8(utf8, septets, sizeof septets, &count);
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

static void put_hex_byte(char *out, size_t *used, uint8_t value) {
    char tmp[3];
    (void)hex_encode(&value, 1, tmp, sizeof tmp);
    out[(*used)++] = tmp[0];
    out[(*used)++] = tmp[1];
    out[*used] = '\0';
}

static sim_status encode_number(const char *number, uint8_t *out, size_t cap, size_t *used) {
    const char *body = number;
    uint8_t kind = GSM340_TYPE_UNKNOWN;
    int n;
    if (number[0] == '+') {
        body = number + 1;
        kind = GSM340_TYPE_INTERNATIONAL;
    }
    if (cap < 2) {
        return SIM_ERR;
    }
    n = gsm340_gen_oa(out, (unsigned int)cap, kind, GSM340_PLAN_ISDN, body);
    if (n < 2) {
        return SIM_ERR;
    }
    *used = (size_t)n;
    return SIM_OK;
}

static void append_bytes_hex(char *hex, size_t *used, const uint8_t *bytes, size_t n) {
    size_t i;
    for (i = 0; i < n; i++) {
        put_hex_byte(hex, used, bytes[i]);
    }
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

static uint8_t next_concat_ref(void) {
    static uint8_t ref = 0;
    ref++;
    if (ref == 0) {
        ref = 1;
    }
    return ref;
}

static size_t part_chunk(int alphabet, const uint8_t *septets, const uint8_t *ucs, size_t offset, size_t remain,
                         size_t limit, int last) {
    size_t chunk = remain;
    if (!last && chunk > limit) {
        chunk = limit;
        if (alphabet == 7) {
            if (chunk > 0 && septets[offset + chunk - 1] == 0x1b) {
                chunk--;
            }
        } else if (chunk > 0) {
            size_t bi = (offset + chunk - 1) * 2;
            uint16_t cu = (uint16_t)((ucs[bi] << 8) | ucs[bi + 1]);
            if (cu >= 0xd800 && cu <= 0xdbff) {
                chunk--;
            }
        }
    }
    return chunk;
}

static sim_status one_submit(const char *number, int report, int udhi, int alphabet, const uint8_t *ud,
                              size_t ud_octets, int udl, char *hex) {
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
    put_hex_byte(hex, &used, 0x00);
    put_hex_byte(hex, &used, type);
    put_hex_byte(hex, &used, 0x00);
    append_bytes_hex(hex, &used, addr, addr_n);
    put_hex_byte(hex, &used, 0x00);
    put_hex_byte(hex, &used, alphabet == 16 ? 0x08 : 0x00);
    put_hex_byte(hex, &used, (uint8_t)udl);
    append_bytes_hex(hex, &used, ud, ud_octets);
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
    if (info.too_long) {
        return SIM_DENIED;
    }
    parts = info.parts;
    if (info.alphabet == 7) {
        (void)gsm7_from_utf8(utf8, septets, sizeof septets, &total);
        limit = parts == 1 ? 160 : 153;
    } else {
        (void)utf16be_from_utf8(utf8, ucs, sizeof ucs, &total);
        limit = parts == 1 ? 70 : 67;
    }
    {
        uint8_t ref = parts > 1 ? next_concat_ref() : 0;
        size_t offset = 0;
        for (i = 0; i < parts; i++) {
            size_t remain = total - offset;
            size_t chunk = part_chunk(info.alphabet, septets, ucs, offset, remain, (size_t)limit, i + 1 == parts);
            uint8_t ud[200];
            size_t ud_n = 0;
            int udl;
            int udhi = parts > 1;
            if (chunk == 0 || chunk > remain) {
                return SIM_ERR;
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
                udh[3] = ref;
                udh[4] = (uint8_t)parts;
                udh[5] = (uint8_t)(i + 1);
                udh_to_septets(udh, 6, head, &head_n);
                memcpy(all, head, head_n);
                memcpy(all + head_n, septets + offset, chunk);
                all_n = head_n + chunk;
                (void)gsm7_pack(all, all_n, ud, sizeof ud, &ud_n);
                udl = (int)all_n;
            } else if (udhi) {
                size_t bytes = chunk * 2;
                ud[0] = 0x05;
                ud[1] = 0x00;
                ud[2] = 0x03;
                ud[3] = ref;
                ud[4] = (uint8_t)parts;
                ud[5] = (uint8_t)(i + 1);
                memcpy(ud + 6, ucs + offset * 2, bytes);
                ud_n = 6 + bytes;
                udl = (int)ud_n;
            } else if (info.alphabet == 7) {
                (void)gsm7_pack(septets, chunk, ud, sizeof ud, &ud_n);
                udl = (int)chunk;
            } else {
                ud_n = chunk * 2;
                memcpy(ud, ucs + offset * 2, ud_n);
                udl = (int)ud_n;
            }
            if (one_submit(normalized, report, udhi, info.alphabet, ud, ud_n, udl, hex[i]) != SIM_OK) {
                return SIM_ERR;
            }
            offset += chunk;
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

static sim_status take(const char *hex, size_t *pos, uint8_t *out, size_t n) {
    size_t i;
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

static sim_status decode_number(const uint8_t *raw, size_t raw_n, size_t *used, char *number) {
    size_t digits;
    size_t octets;
    size_t i;
    size_t o = 0;
    uint8_t type;
    if (raw_n < 2) {
        return SIM_TRUNCATED;
    }
    digits = raw[0];
    type = raw[1];
    octets = (digits + 1) / 2;
    if (2 + octets > raw_n || digits > 15) {
        return SIM_TRUNCATED;
    }
    if (type == 0xd0) {
        size_t sept_n = (digits * 4) / 7;
        uint8_t sept[32];
        if (sept_n > sizeof sept) {
            return SIM_TRUNCATED;
        }
        if (sept_n > 0 && gsm7_unpack(raw + 2, octets, sept_n, sept, sizeof sept) != SIM_OK) {
            return SIM_TRUNCATED;
        }
        if (gsm7_to_utf8(sept_n == 0 ? NULL : sept, sept_n, number, SIM_NUM_MAX) != SIM_OK) {
            return SIM_DENIED;
        }
        *used = 2 + octets;
        return SIM_OK;
    }
    if (type == 0x91) {
        number[o++] = '+';
    }
    for (i = 0; i < octets; i++) {
        uint8_t b = raw[2 + i];
        char lo = (char)('0' + (b & 0x0f));
        char hi = (char)('0' + ((b >> 4) & 0x0f));
        if ((b & 0x0f) <= 9) {
            number[o++] = lo;
        }
        if (i * 2 + 1 < digits) {
            if (((b >> 4) & 0x0f) > 9) {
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
        } else if (iei == 0x05 && ielen == 4) {
            out->dest_port = (ud[i + 2] << 8) | ud[i + 3];
            out->orig_port = (ud[i + 4] << 8) | ud[i + 5];
        }
        i += 2 + ielen;
    }
    *skip_octets = header;
    *skip_septets = (header * 8 + 6) / 7;
}

static sim_status latin1_to_utf8(const char *latin, size_t n, char *out, size_t out_n) {
    size_t i;
    size_t o = 0;
    if (out == NULL || out_n == 0) {
        return SIM_ERR;
    }
    for (i = 0; i < n; i++) {
        int wrote = utf8_encode((unsigned char)latin[i], out + o, out_n - o);
        if (wrote < 0) {
            return SIM_TRUNCATED;
        }
        o += (size_t)wrote;
    }
    if (o >= out_n) {
        return SIM_TRUNCATED;
    }
    out[o] = '\0';
    return SIM_OK;
}

static void write_scts(const uint8_t ts[7], char *out, size_t n) {
    int fields[6];
    int i;
    int year;
    int qlo;
    int qhi;
    int quarters;
    int tzh;
    int tzm;
    int sign;
    uint8_t copy[8];
    uint8_t generated[7];
    time_t decoded;
    if (out == NULL || n == 0) {
        return;
    }
    out[0] = '\0';
    for (i = 0; i < 6; i++) {
        int lo = ts[i] & 0x0f;
        int hi = (ts[i] >> 4) & 0x0f;
        if (lo > 9 || hi > 9) {
            return;
        }
        fields[i] = gsm411_unbcdify(ts[i]);
    }
    qlo = ts[6] & 0x07;
    qhi = (ts[6] >> 4) & 0x0f;
    if (qlo > 9 || qhi > 9) {
        return;
    }
    sign = (ts[6] & 0x08) != 0 ? -1 : 1;
    quarters = gsm411_unbcdify((uint8_t)((ts[6] & 0x07) | (ts[6] & 0xf0)));
    /* gsm340_scts applies the host zone, so the text keeps the SMSC semi-octets. */
    memcpy(copy, ts, 7);
    copy[7] = 0;
    decoded = gsm340_scts(copy);
    if (decoded != (time_t)-1 && localtime(&decoded) != NULL) {
        gsm340_gen_scts(generated, decoded);
        (void)generated;
    }
    tzh = quarters / 4;
    tzm = (quarters % 4) * 15;
    year = fields[0] + (fields[0] >= 80 ? 1900 : 2000);
    if (sign < 0) {
        snprintf(out, n, "%04d-%02d-%02dT%02d:%02d:%02d-%02d:%02d", year, fields[1], fields[2], fields[3], fields[4],
                 fields[5], tzh, tzm);
    } else if (tzh == 0 && tzm == 0) {
        snprintf(out, n, "%04d-%02d-%02dT%02d:%02d:%02dZ", year, fields[1], fields[2], fields[3], fields[4], fields[5]);
    } else {
        snprintf(out, n, "%04d-%02d-%02dT%02d:%02d:%02d+%02d:%02d", year, fields[1], fields[2], fields[3], fields[4],
                 fields[5], tzh, tzm);
    }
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
    if (take(hex, &pos, raw, hex_len / 2) != SIM_OK) {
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
        if (pos >= raw_n) {
            return SIM_TRUNCATED;
        }
        out->mr = raw[pos++];
        if (pos >= raw_n || decode_number(raw + pos, raw_n - pos, &addr_used, out->number) != SIM_OK) {
            return SIM_TRUNCATED;
        }
        pos += addr_used;
        if (pos > raw_n || raw_n - pos < 15) {
            return SIM_TRUNCATED;
        }
        write_scts(raw + pos, out->service_time, sizeof out->service_time);
        pos += 14;
        status = raw[pos];
        out->status_code = status;
        out->status_ok = status == 0x00;
        out->status_pending = status >= 0x20 && status <= 0x3f;
        return SIM_OK;
    }
    if (mti != 0x00 && mti != 0x01) {
        out->kind = 2;
        return SIM_OK;
    }
    out->kind = mti == 0x01 ? 2 : 0;
    if (mti == 0x01) {
        if (pos >= raw_n) {
            return SIM_TRUNCATED;
        }
        out->mr = raw[pos++];
    }
    if (decode_number(raw + pos, raw_n - pos, &addr_used, out->number) != SIM_OK) {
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
        write_scts(raw + pos, out->service_time, sizeof out->service_time);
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
        size_t need = ((size_t)udl * 7 + 7) / 8;
        if (udl > 160 || ud_octets < need) {
            return SIM_TRUNCATED;
        }
        if (udhi && skip_oct > 0) {
            char latin[161];
            int nchars;
            if (skip_sep > udl) {
                return SIM_TRUNCATED;
            }
            nchars = gsm_7bit_decode_n_hdr(latin, sizeof latin, ud, udl, 1);
            if (nchars < 0) {
                return SIM_TRUNCATED;
            }
            return latin1_to_utf8(latin, (size_t)nchars, out->text, sizeof out->text);
        }
        if (gsm7_unpack(ud, ud_octets, udl, sept, sizeof sept) != SIM_OK) {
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
    {
        size_t ncopy = udl - skip_oct;
        if (ncopy > sizeof out->ud_raw) {
            ncopy = sizeof out->ud_raw;
        }
        if (ncopy > 0) {
            memcpy(out->ud_raw, ud + skip_oct, ncopy);
        }
        out->ud_raw_len = (int)ncopy;
    }
    return hex_encode(ud + skip_oct, udl - skip_oct, out->text, sizeof out->text);
}
