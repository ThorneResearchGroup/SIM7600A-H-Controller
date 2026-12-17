#include "sim7600/pdu.h"

#include "sim7600/text.h"

#include <osmocom/gsm/gsm_utils.h>

#include <string.h>

/* libosmogsm 1.11.0 does not round-trip these GSM 03.38 code points. */
static int forced_septets(uint32_t cp, uint8_t out[2]) {
    switch (cp) {
    case 0x000C:
        out[0] = 0x1B;
        out[1] = 0x0A;
        return 2;
    case 0x00A4:
        out[0] = 0x24;
        return 1;
    case 0x00A7:
        out[0] = 0x5F;
        return 1;
    case 0x00BF:
        out[0] = 0x60;
        return 1;
    case 0x0394:
        out[0] = 0x10;
        return 1;
    case 0x0393:
        out[0] = 0x13;
        return 1;
    case 0x039B:
        out[0] = 0x14;
        return 1;
    case 0x0398:
        out[0] = 0x19;
        return 1;
    case 0x039E:
        out[0] = 0x1A;
        return 1;
    case 0x03A0:
        out[0] = 0x16;
        return 1;
    case 0x03A3:
        out[0] = 0x18;
        return 1;
    case 0x03A6:
        out[0] = 0x12;
        return 1;
    case 0x03A8:
        out[0] = 0x17;
        return 1;
    case 0x03A9:
        out[0] = 0x15;
        return 1;
    case 0x20AC:
        out[0] = 0x1B;
        out[1] = 0x65;
        return 2;
    default:
        return 0;
    }
}

static uint32_t basic_override(uint8_t sept) {
    switch (sept) {
    case 0x0C:
        return 0x00F8;
    case 0x10:
        return 0x0394;
    case 0x12:
        return 0x03A6;
    case 0x13:
        return 0x0393;
    case 0x14:
        return 0x039B;
    case 0x15:
        return 0x03A9;
    case 0x16:
        return 0x03A0;
    case 0x17:
        return 0x03A8;
    case 0x18:
        return 0x03A3;
    case 0x19:
        return 0x0398;
    case 0x1A:
        return 0x039E;
    case 0x24:
        return 0x00A4;
    case 0x40:
        return 0x00A1;
    case 0x5B:
        return 0x00C4;
    case 0x5C:
        return 0x00D6;
    case 0x5D:
        return 0x00D1;
    case 0x5E:
        return 0x00DC;
    case 0x5F:
        return 0x00A7;
    case 0x60:
        return 0x00BF;
    case 0x7B:
        return 0x00E4;
    case 0x7C:
        return 0x00F6;
    case 0x7D:
        return 0x00F1;
    case 0x7E:
        return 0x00FC;
    default:
        return 0;
    }
}

static uint32_t basic_cp(uint8_t sept) {
    uint8_t packed[2];
    char latin[4];
    int decoded;
    uint32_t over = basic_override(sept);
    if (gsm_septet_pack(packed, &sept, 1, 0) < 1) {
        return over != 0 ? over : 0xFFFD;
    }
    decoded = gsm_7bit_decode_n(latin, sizeof latin, packed, 1);
    if (over != 0) {
        return over;
    }
    if (decoded != 1) {
        return 0xFFFD;
    }
    return (unsigned char)latin[0];
}

static int extension_cp(uint8_t sept, uint32_t *cp) {
    uint8_t pair[2];
    uint8_t packed[4];
    char latin[4];
    int decoded;
    pair[0] = 0x1B;
    pair[1] = sept;
    if (gsm_septet_pack(packed, pair, 2, 0) < 1) {
        return 0;
    }
    decoded = gsm_7bit_decode_n(latin, sizeof latin, packed, 2);
    if (sept == 0x65) {
        *cp = 0x20AC;
        return 1;
    }
    if (decoded != 1 || (unsigned char)latin[0] == 0xFF) {
        return 0;
    }
    *cp = (unsigned char)latin[0];
    return 1;
}

static int push_septets(uint8_t *septets, size_t cap, size_t *n, const uint8_t *raw, size_t raw_n) {
    if (*n + raw_n > cap) {
        return -1;
    }
    if (raw_n > 0) {
        memcpy(septets + *n, raw, raw_n);
    }
    *n += raw_n;
    return 0;
}

sim_status gsm7_from_utf8(const char *text, uint8_t *septets, size_t cap, size_t *count) {
    size_t i = 0;
    size_t n = 0;
    if (text == NULL || count == NULL || (septets == NULL && cap > 0)) {
        return SIM_ERR;
    }
    *count = 0;
    while (text[i] != '\0') {
        uint32_t cp = 0;
        size_t adv = 0;
        uint8_t forced[2];
        int forced_n;
        uint8_t packed[4];
        uint8_t raw[4];
        int octets = 0;
        int encoded = 0;
        if (utf8_next(text + i, strlen(text + i), &cp, &adv) != 0) {
            return SIM_DENIED;
        }
        i += adv;
        forced_n = forced_septets(cp, forced);
        if (cp <= 0xFF) {
            char latin[2];
            latin[0] = (char)cp;
            latin[1] = '\0';
            encoded = gsm_7bit_encode_n(packed, sizeof packed, latin, &octets);
        }
        if (forced_n > 0) {
            if (push_septets(septets, cap, &n, forced, (size_t)forced_n) != 0) {
                return SIM_TRUNCATED;
            }
            continue;
        }
        if (cp > 0xFF || encoded <= 0 || encoded > 2 || octets <= 0 ||
            gsm7_unpack(packed, (size_t)octets, (size_t)encoded, raw, sizeof raw) != SIM_OK) {
            return SIM_DENIED;
        }
        if (encoded == 1) {
            if (basic_cp(raw[0]) != cp) {
                return SIM_DENIED;
            }
        } else {
            uint32_t ext = 0;
            if (raw[0] != 0x1B || !extension_cp(raw[1], &ext) || ext != cp) {
                return SIM_DENIED;
            }
        }
        if (push_septets(septets, cap, &n, raw, (size_t)encoded) != 0) {
            return SIM_TRUNCATED;
        }
    }
    *count = n;
    return SIM_OK;
}

sim_status gsm7_to_utf8(const uint8_t *septets, size_t count, char *out, size_t out_n) {
    size_t i = 0;
    size_t o = 0;
    if (out == NULL || out_n == 0 || (septets == NULL && count > 0)) {
        return SIM_ERR;
    }
    while (i < count) {
        uint32_t cp;
        int wrote;
        if (septets[i] >= 0x80) {
            i++;
            continue;
        }
        if (septets[i] == 0x1B) {
            i++;
            if (i >= count) {
                break;
            }
            if (!extension_cp(septets[i], &cp)) {
                i++;
                continue;
            }
            i++;
        } else {
            cp = basic_cp(septets[i]);
            i++;
        }
        wrote = utf8_encode(cp, out + o, out_n - o);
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

int gsm7_can(const char *text) {
    uint8_t buf[1600];
    size_t count = 0;
    if (text == NULL) {
        return 0;
    }
    return gsm7_from_utf8(text, buf, sizeof buf, &count) == SIM_OK;
}

sim_status gsm7_pack(const uint8_t *septets, size_t count, uint8_t *out, size_t cap, size_t *out_n) {
    size_t need;
    int wrote;
    if (out_n == NULL || (septets == NULL && count > 0) || (out == NULL && cap > 0)) {
        return SIM_ERR;
    }
    *out_n = 0;
    if (count == 0) {
        return SIM_OK;
    }
    need = (count * 7 + 7) / 8;
    if (need > cap) {
        return SIM_TRUNCATED;
    }
    wrote = gsm_septet_pack(out, septets, count, 0);
    if (wrote < 0 || (size_t)wrote != need) {
        return SIM_ERR;
    }
    if (out == NULL || wrote < 1) {
        return SIM_ERR;
    }
    if ((count % 8) == 7) {
        out[wrote - 1] = (uint8_t)(out[wrote - 1] | (uint8_t)(0x0d << 1));
    }
    *out_n = (size_t)wrote;
    return SIM_OK;
}

sim_status gsm7_unpack(const uint8_t *packed, size_t packed_n, size_t septets, uint8_t *out, size_t cap) {
    size_t produced = 0;
    size_t i = 0;
    unsigned bitbuf = 0;
    int bits = 0;
    if ((packed == NULL && packed_n > 0) || (out == NULL && septets > 0) || septets > cap) {
        return SIM_ERR;
    }
    while (produced < septets) {
        if (bits < 7) {
            if (i >= packed_n) {
                return SIM_TRUNCATED;
            }
            bitbuf |= (unsigned)packed[i++] << bits;
            bits += 8;
        }
        out[produced++] = (uint8_t)(bitbuf & 0x7f);
        bitbuf >>= 7;
        bits -= 7;
    }
    return SIM_OK;
}
