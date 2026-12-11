#include "sim7600/pdu.h"

#include "sim7600/text.h"

#include <string.h>

static const uint16_t kGsm[128] = {
    0x0040, 0x00A3, 0x0024, 0x00A5, 0x00E8, 0x00E9, 0x00F9, 0x00EC,
    0x00F2, 0x00C7, 0x000A, 0x00D8, 0x00F8, 0x000D, 0x00C5, 0x00E5,
    0x0394, 0x005F, 0x03A6, 0x0393, 0x039B, 0x03A9, 0x03A0, 0x03A8,
    0x03A3, 0x0398, 0x039E, 0x0000, 0x00C6, 0x00E6, 0x00DF, 0x00C9,
    0x0020, 0x0021, 0x0022, 0x0023, 0x00A4, 0x0025, 0x0026, 0x0027,
    0x0028, 0x0029, 0x002A, 0x002B, 0x002C, 0x002D, 0x002E, 0x002F,
    0x0030, 0x0031, 0x0032, 0x0033, 0x0034, 0x0035, 0x0036, 0x0037,
    0x0038, 0x0039, 0x003A, 0x003B, 0x003C, 0x003D, 0x003E, 0x003F,
    0x00A1, 0x0041, 0x0042, 0x0043, 0x0044, 0x0045, 0x0046, 0x0047,
    0x0048, 0x0049, 0x004A, 0x004B, 0x004C, 0x004D, 0x004E, 0x004F,
    0x0050, 0x0051, 0x0052, 0x0053, 0x0054, 0x0055, 0x0056, 0x0057,
    0x0058, 0x0059, 0x005A, 0x00C4, 0x00D6, 0x00D1, 0x00DC, 0x00A7,
    0x00BF, 0x0061, 0x0062, 0x0063, 0x0064, 0x0065, 0x0066, 0x0067,
    0x0068, 0x0069, 0x006A, 0x006B, 0x006C, 0x006D, 0x006E, 0x006F,
    0x0070, 0x0071, 0x0072, 0x0073, 0x0074, 0x0075, 0x0076, 0x0077,
    0x0078, 0x0079, 0x007A, 0x00E4, 0x00F6, 0x00F1, 0x00FC, 0x00E0
};

static const uint8_t kExtSept[10] = {0x0A, 0x14, 0x28, 0x29, 0x2F, 0x3C, 0x3D, 0x3E, 0x40, 0x65};
static const uint16_t kExtUni[10] = {0x000C, 0x005E, 0x007B, 0x007D, 0x005C, 0x005B, 0x007E, 0x005D, 0x007C, 0x20AC};

static int basic_septet(uint32_t cp) {
    int i;
    for (i = 0; i < 128; i++) {
        if (kGsm[i] != 0 && kGsm[i] == cp) {
            return i;
        }
    }
    return -1;
}

static int ext_septet(uint32_t cp) {
    int i;
    for (i = 0; i < 10; i++) {
        if (kExtUni[i] == cp) {
            return kExtSept[i];
        }
    }
    return -1;
}

static int ext_uni(uint8_t sept) {
    int i;
    for (i = 0; i < 10; i++) {
        if (kExtSept[i] == sept) {
            return kExtUni[i];
        }
    }
    return -1;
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
        int basic;
        int ext;
        if (utf8_next(text + i, strlen(text + i), &cp, &adv) != 0) {
            return SIM_DENIED;
        }
        i += adv;
        basic = basic_septet(cp);
        if (basic >= 0) {
            if (n >= cap) {
                return SIM_TRUNCATED;
            }
            septets[n++] = (uint8_t)basic;
            continue;
        }
        ext = ext_septet(cp);
        if (ext < 0) {
            return SIM_DENIED;
        }
        if (n + 2 > cap) {
            return SIM_TRUNCATED;
        }
        septets[n++] = 0x1B;
        septets[n++] = (uint8_t)ext;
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
        if (septets[i] == 0x1B) {
            int uni;
            i++;
            if (i >= count) {
                break;
            }
            uni = ext_uni(septets[i]);
            i++;
            if (uni < 0) {
                continue;
            }
            cp = (uint32_t)uni;
        } else if (septets[i] < 128) {
            cp = kGsm[septets[i]];
            i++;
        } else {
            i++;
            continue;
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
    size_t i;
    size_t o = 0;
    unsigned bitbuf = 0;
    int bits = 0;
    if (out_n == NULL || (septets == NULL && count > 0) || (out == NULL && cap > 0)) {
        return SIM_ERR;
    }
    *out_n = 0;
    for (i = 0; i < count; i++) {
        bitbuf |= (unsigned)(septets[i] & 0x7f) << bits;
        bits += 7;
        while (bits >= 8) {
            if (o >= cap) {
                return SIM_TRUNCATED;
            }
            out[o++] = (uint8_t)(bitbuf & 0xff);
            bitbuf >>= 8;
            bits -= 8;
        }
    }
    if (bits > 0) {
        if ((count % 8) == 7) {
            bitbuf |= (unsigned)0x0d << bits;
        }
        if (o >= cap) {
            return SIM_TRUNCATED;
        }
        out[o++] = (uint8_t)(bitbuf & 0xff);
    }
    *out_n = o;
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
