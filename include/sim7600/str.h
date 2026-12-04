#ifndef SIM7600_STR_H
#define SIM7600_STR_H

#include <stdarg.h>
#include <stddef.h>

#include "sim7600/types.h"

void sim_copy(char *dst, size_t n, const char *src);
void sim_fmt(char *dst, size_t n, const char *fmt, ...);
int sim_eq(const char *a, const char *b);
int sim_has(const char *hay, const char *needle);
void sim_lower(char *s);
void cmd_list_init(cmd_list *list);
sim_status cmd_add(cmd_list *list, const char *cmd);

#endif
