#ifndef SIM7600_ALLOC_H
#define SIM7600_ALLOC_H

#include <stddef.h>

void sim_alloc_reset(void);
void sim_alloc_fail_from(int index);
void *sim_alloc(size_t bytes);
void sim_free(void *ptr);

#endif
