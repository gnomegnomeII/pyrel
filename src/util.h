#ifndef PYREL_UTIL_H
#define PYREL_UTIL_H

#include <stddef.h>
#include <stdint.h>

void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *xstrfmt(const char *fmt, ...);

typedef struct {
  char *data;
  size_t len;
  size_t cap;
} Str;

void str_init(Str *s);
void str_putc(Str *s, char c);
void str_write(Str *s, const char *p, size_t n);
void str_puts(Str *s, const char *p);
void str_printf(Str *s, const char *fmt, ...);
char *str_take(Str *s);

typedef struct {
  void **data;
  size_t len;
  size_t cap;
} Vec;

void vec_push(Vec *v, void *p);
void *vec_pop(Vec *v);

typedef struct ArenaBlock {
  struct ArenaBlock *next;
  char *data;
  size_t used;
  size_t cap;
} ArenaBlock;

typedef struct {
  ArenaBlock *head;
} Arena;

void *arena_alloc(Arena *a, size_t n);

#endif
