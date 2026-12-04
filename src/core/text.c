#include "sim7600/text.h"

#include "sim7600/str.h"

#include <string.h>

sim_status at_quote(const char *in, char *out, size_t out_n) {
    size_t i;
    size_t o = 0;
    if (in == NULL || out == NULL || out_n < 3) {
        return SIM_ERR;
    }
    out[o++] = '"';
    for (i = 0; in[i] != '\0'; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c < 0x20 || c == 0x7f) {
            return SIM_DENIED;
        }
        if (c == '"' || c == '\\') {
            if (o + 2 >= out_n) {
                return SIM_TRUNCATED;
            }
            out[o++] = '\\';
        }
        if (o + 1 >= out_n) {
            return SIM_TRUNCATED;
        }
        out[o++] = (char)c;
    }
    if (o + 1 >= out_n) {
        return SIM_TRUNCATED;
    }
    out[o++] = '"';
    out[o] = '\0';
    return SIM_OK;
}

sim_status at_number(const char *in, char *out, size_t out_n) {
    size_t i = 0;
    size_t digits = 0;
    if (in == NULL || out == NULL || out_n < 2) {
        return SIM_ERR;
    }
    if (in[0] == '+') {
        if (out_n < 3) {
            return SIM_ERR;
        }
        out[0] = '+';
        i = 1;
    }
    for (; in[i] != '\0'; i++) {
        if (in[i] < '0' || in[i] > '9') {
            return SIM_DENIED;
        }
        digits++;
        if (digits > 15 || i + 1 >= out_n) {
            return SIM_DENIED;
        }
        out[i] = in[i];
    }
    if (digits < 4) {
        return SIM_DENIED;
    }
    out[i] = '\0';
    return SIM_OK;
}

sim_status number_normalize(const char *in, char *out, size_t out_n) {
    char tmp[SIM_NUM_MAX + 8];
    size_t o = 0;
    size_t i;
    if (in == NULL) {
        return SIM_ERR;
    }
    for (i = 0; in[i] != '\0'; i++) {
        char c = in[i];
        if (c == ' ' || c == '-' || c == '(' || c == ')' || c == '.') {
            continue;
        }
        if (o + 1 >= sizeof tmp) {
            return SIM_DENIED;
        }
        tmp[o++] = c;
    }
    tmp[o] = '\0';
    return at_number(tmp, out, out_n);
}

static int nanp_national(const char *digits) {
    return strlen(digits) == 10 && digits[0] >= '2' && digits[0] <= '9' && digits[3] >= '2' && digits[3] <= '9';
}

static int nanp_pair(const char *longer, const char *shorter) {
    if (strlen(longer) != 11 || longer[0] != '1' || !nanp_national(shorter)) {
        return 0;
    }
    return strcmp(longer + 1, shorter) == 0;
}

int numbers_same(const char *a, const char *b) {
    char na[SIM_NUM_MAX];
    char nb[SIM_NUM_MAX];
    const char *da;
    const char *db;
    size_t la;
    size_t lb;
    if (a == NULL || b == NULL) {
        return 0;
    }
    if (sim_eq(a, b)) {
        return 1;
    }
    if (number_normalize(a, na, sizeof na) != SIM_OK || number_normalize(b, nb, sizeof nb) != SIM_OK) {
        return 0;
    }
    if (sim_eq(na, nb)) {
        return 1;
    }
    da = na[0] == '+' ? na + 1 : na;
    db = nb[0] == '+' ? nb + 1 : nb;
    if (sim_eq(da, db)) {
        return 1;
    }
    la = strlen(da);
    lb = strlen(db);
    if (la == lb + 1) {
        return nanp_pair(da, db);
    }
    if (lb == la + 1) {
        return nanp_pair(db, da);
    }
    return 0;
}

sim_status ussd_text(const char *in, char *out, size_t out_n) {
    size_t i;
    size_t o = 0;
    if (in == NULL || out == NULL || out_n < 2 || in[0] == '\0') {
        return SIM_ERR;
    }
    for (i = 0; in[i] != '\0'; i++) {
        char c = in[i];
        int ok = (c >= '0' && c <= '9') || c == '*' || c == '#' || c == '+';
        if (!ok) {
            return SIM_DENIED;
        }
        if (o + 1 >= out_n) {
            return SIM_TRUNCATED;
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return SIM_OK;
}

static int hex_nibble(char c) {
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

sim_status hex_encode(const uint8_t *in, size_t n, char *out, size_t out_n) {
    static const char *kHex = "0123456789ABCDEF";
    size_t i;
    if (out == NULL || (in == NULL && n > 0) || out_n < n * 2 + 1) {
        return SIM_ERR;
    }
    for (i = 0; i < n; i++) {
        out[i * 2] = kHex[in[i] >> 4];
        out[i * 2 + 1] = kHex[in[i] & 0x0f];
    }
    out[n * 2] = '\0';
    return SIM_OK;
}

sim_status hex_decode(const char *in, uint8_t *out, size_t out_n, size_t *written) {
    size_t len;
    size_t i;
    if (written == NULL) {
        return SIM_ERR;
    }
    *written = 0;
    if (in == NULL || out == NULL) {
        return SIM_ERR;
    }
    len = strlen(in);
    if (len == 0) {
        return SIM_OK;
    }
    if ((len % 2) != 0) {
        return SIM_DENIED;
    }
    if (len / 2 > out_n) {
        return SIM_TRUNCATED;
    }
    for (i = 0; i < len; i += 2) {
        int hi = hex_nibble(in[i]);
        int lo = hex_nibble(in[i + 1]);
        if (hi < 0 || lo < 0) {
            return SIM_DENIED;
        }
        out[i / 2] = (uint8_t)((hi << 4) | lo);
    }
    *written = len / 2;
    return SIM_OK;
}

int utf8_next(const char *s, size_t n, uint32_t *cp, size_t *adv) {
    unsigned char c;
    uint32_t v;
    size_t need;
    size_t i;
    if (s == NULL || cp == NULL || adv == NULL || n == 0) {
        return -1;
    }
    c = (unsigned char)s[0];
    if (c < 0x80) {
        *cp = c;
        *adv = 1;
        return 0;
    }
    if ((c & 0xe0) == 0xc0) {
        need = 2;
        v = c & 0x1f;
    } else if ((c & 0xf0) == 0xe0) {
        need = 3;
        v = c & 0x0f;
    } else if ((c & 0xf8) == 0xf0) {
        need = 4;
        v = c & 0x07;
    } else {
        return -1;
    }
    if (n < need) {
        return -1;
    }
    for (i = 1; i < need; i++) {
        unsigned char cc = (unsigned char)s[i];
        if ((cc & 0xc0) != 0x80) {
            return -1;
        }
        v = (v << 6) | (cc & 0x3f);
    }
    if ((need == 2 && v < 0x80) || (need == 3 && v < 0x800) || (need == 4 && v < 0x10000)) {
        return -1;
    }
    if (v > 0x10ffff || (v >= 0xd800 && v <= 0xdfff)) {
        return -1;
    }
    *cp = v;
    *adv = need;
    return 0;
}

int utf8_encode(uint32_t cp, char *out, size_t out_n) {
    if (out == NULL) {
        return -1;
    }
    if (cp < 0x80) {
        if (out_n < 1) {
            return -1;
        }
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        if (out_n < 2) {
            return -1;
        }
        out[0] = (char)(0xc0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3f));
        return 2;
    }
    if (cp >= 0xd800 && cp <= 0xdfff) {
        return -1;
    }
    if (cp < 0x10000) {
        if (out_n < 3) {
            return -1;
        }
        out[0] = (char)(0xe0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        out[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    }
    if (cp > 0x10ffff || out_n < 4) {
        return -1;
    }
    out[0] = (char)(0xf0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
    out[3] = (char)(0x80 | (cp & 0x3f));
    return 4;
}

sim_status utf16be_from_utf8(const char *s, uint8_t *out, size_t out_n, size_t *units) {
    size_t i = 0;
    size_t o = 0;
    if (s == NULL || units == NULL || (out == NULL && out_n > 0)) {
        return SIM_ERR;
    }
    *units = 0;
    while (s[i] != '\0') {
        uint32_t cp;
        size_t adv = 0;
        if (utf8_next(s + i, strlen(s + i), &cp, &adv) != 0) {
            return SIM_DENIED;
        }
        i += adv;
        if (cp > 0xffff) {
            uint32_t u = cp - 0x10000;
            uint16_t hi = (uint16_t)(0xd800 + (u >> 10));
            uint16_t lo = (uint16_t)(0xdc00 + (u & 0x3ff));
            if (o + 4 > out_n) {
                return SIM_TRUNCATED;
            }
            out[o++] = (uint8_t)(hi >> 8);
            out[o++] = (uint8_t)(hi & 0xff);
            out[o++] = (uint8_t)(lo >> 8);
            out[o++] = (uint8_t)(lo & 0xff);
            *units += 2;
        } else {
            if (o + 2 > out_n) {
                return SIM_TRUNCATED;
            }
            out[o++] = (uint8_t)(cp >> 8);
            out[o++] = (uint8_t)(cp & 0xff);
            *units += 1;
        }
    }
    return SIM_OK;
}

sim_status utf8_from_utf16be(const uint8_t *in, size_t n, char *out, size_t out_n) {
    size_t i = 0;
    size_t o = 0;
    if (out == NULL || (in == NULL && n > 0)) {
        return SIM_ERR;
    }
    if ((n % 2) != 0) {
        return SIM_DENIED;
    }
    while (i < n) {
        uint16_t cu = (uint16_t)((in[i] << 8) | in[i + 1]);
        uint32_t cp;
        int wrote;
        i += 2;
        if (cu >= 0xdc00 && cu <= 0xdfff) {
            return SIM_DENIED;
        }
        if (cu >= 0xd800 && cu <= 0xdbff) {
            uint16_t lo;
            if (i + 1 >= n) {
                return SIM_DENIED;
            }
            lo = (uint16_t)((in[i] << 8) | in[i + 1]);
            i += 2;
            if (lo < 0xdc00 || lo > 0xdfff) {
                return SIM_DENIED;
            }
            cp = 0x10000 + (((uint32_t)(cu - 0xd800) << 10) | (uint32_t)(lo - 0xdc00));
        } else {
            cp = cu;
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

void search_like(const char *in, char *out, size_t out_n) {
    size_t o = 0;
    size_t i;
    if (out == NULL || out_n == 0) {
        return;
    }
    if (in == NULL) {
        out[0] = '\0';
        return;
    }
    if (o + 1 < out_n) {
        out[o++] = '%';
    }
    for (i = 0; in[i] != '\0' && o + 2 < out_n; i++) {
        char c = in[i];
        if (c == '%' || c == '_' || c == '\\') {
            out[o++] = '\\';
        }
        out[o++] = c;
    }
    if (o + 1 < out_n) {
        out[o++] = '%';
    }
    out[o] = '\0';
}

static int contains_ci(const char *hay, const char *needle) {
    char h[160];
    char n[160];
    if (hay == NULL) {
        return 0;
    }
    sim_copy(h, sizeof h, hay);
    sim_copy(n, sizeof n, needle);
    sim_lower(h);
    sim_lower(n);
    return strstr(h, n) != NULL;
}

int contact_visible(const char *name, const char *number, const char *query) {
    if (query == NULL || query[0] == '\0') {
        return 1;
    }
    if (contains_ci(name, query) || contains_ci(number, query)) {
        return 1;
    }
    return 0;
}
