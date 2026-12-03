#ifndef K_REGIONS_H
#define K_REGIONS_H

#include <stddef.h>

void *kr_alloc(size_t n);
char *kr_strdup(const char *s);
size_t kr_used(void);

#endif
