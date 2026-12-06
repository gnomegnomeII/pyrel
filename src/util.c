#include "util.h"
#include "safe.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void oom(void) {
  fputs("pyrel: out of memory\n", stderr);
  exit(1);
}

void *xmalloc(size_t n) {
  void *p = malloc(n ? n : 1);
  if (!p) oom();
  return p;
}

void *xcalloc(size_t n, size_t sz) {
  size_t total = 0;
  if (pyrel_size_ovf(n, sz, 1, &total)) oom();
  void *p = calloc(total, 1);
  if (!p) oom();
  return p;
}

void *xrealloc(void *p, size_t n) {
  void *q = realloc(p, n ? n : 1);
  if (!q) oom();
  return q;
}

char *xstrdup(const char *s) {
  size_t n = strlen(s);
  char *p = xmalloc(n + 1);
  memcpy(p, s, n + 1);
  return p;
}

char *xstrndup(const char *s, size_t n) {
  char *p = xmalloc(n + 1);
  memcpy(p, s, n);
  p[n] = 0;
  return p;
}

char *xstrfmt(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  char *p = xmalloc((size_t)n + 1);
  va_start(ap, fmt);
  vsnprintf(p, (size_t)n + 1, fmt, ap);
  va_end(ap);
  return p;
}

void str_init(Str *s) {
  s->cap = 64;
  s->len = 0;
  s->data = xmalloc(s->cap);
  s->data[0] = 0;
}

static void str_grow(Str *s, size_t need) {
  size_t required = 0;
  if (__builtin_add_overflow(s->len, need, &required) ||
      __builtin_add_overflow(required, (size_t)1, &required)) oom();
  if (required <= s->cap) return;
  while (required > s->cap) {
    if (s->cap > SIZE_MAX / 2) oom();
    s->cap *= 2;
  }
  s->data = xrealloc(s->data, s->cap);
}

void str_putc(Str *s, char c) {
  str_grow(s, 1);
  s->data[s->len++] = c;
  s->data[s->len] = 0;
}

void str_write(Str *s, const char *p, size_t n) {
  str_grow(s, n);
  memcpy(s->data + s->len, p, n);
  s->len += n;
  s->data[s->len] = 0;
}

void str_puts(Str *s, const char *p) {
  str_write(s, p, strlen(p));
}

void str_printf(Str *s, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  str_grow(s, (size_t)n);
  va_start(ap, fmt);
  vsnprintf(s->data + s->len, (size_t)n + 1, fmt, ap);
  va_end(ap);
  s->len += (size_t)n;
}

char *str_take(Str *s) {
  char *p = s->data;
  str_init(s);
  return p;
}

void vec_push(Vec *v, void *p) {
  if (v->len == v->cap) {
    v->cap = v->cap ? v->cap * 2 : 8;
    v->data = xrealloc(v->data, v->cap * sizeof(void *));
  }
  v->data[v->len++] = p;
}

void *vec_pop(Vec *v) {
  if (!v->len) return NULL;
  return v->data[--v->len];
}

void *arena_alloc(Arena *a, size_t n) {
  n = (n + 15u) & ~15u;
  ArenaBlock *b = a->head;
  if (!b || b->used + n > b->cap) {
    size_t cap = n > (1u << 16) ? n : (1u << 16);
    b = xmalloc(sizeof(*b));
    b->next = a->head;
    b->data = xmalloc(cap);
    b->used = 0;
    b->cap = cap;
    a->head = b;
  }
  void *p = b->data + b->used;
  b->used += n;
  memset(p, 0, n);
  return p;
}
