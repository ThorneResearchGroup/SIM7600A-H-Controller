#ifndef SIM7600_TEXT_H
#define SIM7600_TEXT_H

#include <stddef.h>
#include <stdint.h>

#include "sim7600/types.h"

sim_status at_quote(const char *in, char *out, size_t out_n);
sim_status at_number(const char *in, char *out, size_t out_n);
sim_status number_normalize(const char *in, char *out, size_t out_n);
int numbers_same(const char *a, const char *b);
sim_status ussd_text(const char *in, char *out, size_t out_n);

sim_status hex_encode(const uint8_t *in, size_t n, char *out, size_t out_n);
sim_status hex_decode(const char *in, uint8_t *out, size_t out_n, size_t *written);

int utf8_next(const char *s, size_t n, uint32_t *cp, size_t *adv);
int utf8_encode(uint32_t cp, char *out, size_t out_n);
sim_status utf16be_from_utf8(const char *s, uint8_t *out, size_t out_n, size_t *units);
sim_status utf8_from_utf16be(const uint8_t *in, size_t n, char *out, size_t out_n);

void search_like(const char *in, char *out, size_t out_n);
int contact_visible(const char *name, const char *number, const char *query);

#endif
