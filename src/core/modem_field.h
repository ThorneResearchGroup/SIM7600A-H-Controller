#ifndef SIM7600_MODEM_FIELD_H
#define SIM7600_MODEM_FIELD_H

#include <stddef.h>

const char *after_colon(const char *line);
int next_field(const char **cursor, char *out, size_t n);
int quoted_copy(const char *in, char *out, size_t n);
int copy_cmd(const char *cmd, char *out, size_t n);
int digits_span(const char *text, size_t min_n, size_t max_n);
int field_int(const char *text, int *out);

#endif
