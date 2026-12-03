#include "regions.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REGION_BYTES (64u * 1024u * 1024u)

static unsigned char g_region[REGION_BYTES];
static size_t g_used;

void *kr_alloc(size_t n) {
  n = (n + 15u) & ~15u;
  if (n > REGION_BYTES || g_used + n > REGION_BYTES) {
    fputs("k language: object region exhausted\n", stderr);
    exit(1);
  }
  void *p = g_region + g_used;
  g_used += n;
  memset(p, 0, n);
  return p;
}

char *kr_strdup(const char *s) {
  size_t n = strlen(s);
  char *p = kr_alloc(n + 1);
  memcpy(p, s, n + 1);
  return p;
}

size_t kr_used(void) {
  return g_used;
}
