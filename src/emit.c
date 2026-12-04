#include "emit.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef PYREL_MACOS
#define PYREL_MACOS 0
#endif

static const char *REG64_WIN[] = {"rcx", "rdx", "r8", "r9"};
static const char *REG64_SYS[] = {"rdi", "rsi", "rdx", "rcx"};
static const char *REG32_WIN[] = {"ecx", "edx", "r8d", "r9d"};
static const char *REG32_SYS[] = {"edi", "esi", "edx", "ecx"};

void emit_init(Emit *e) {
  memset(e, 0, sizeof(*e));
  str_init(&e->out);
}

void emit_line(Emit *e, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  char *buf = xmalloc((size_t)n + 2);
  va_start(ap, fmt);
  vsnprintf(buf, (size_t)n + 2, fmt, ap);
  va_end(ap);

  const char **r64 = PYREL_MACOS ? REG64_SYS : REG64_WIN;
  const char **r32 = PYREL_MACOS ? REG32_SYS : REG32_WIN;
  for (char *p = buf; *p;) {
    if (PYREL_MACOS && !strncmp(p, "PYREL_", 2)) {
      str_puts(&e->out, "_K_");
      p += 2;
      continue;
    }
    if (PYREL_MACOS && !strncmp(p, "call rt_", 8)) {
      str_puts(&e->out, "call _rt_");
      p += 8;
      continue;
    }
    if (PYREL_MACOS && !strncmp(p, ".section .rdata", 15)) {
      str_puts(&e->out, ".section __TEXT,__const");
      p += 15;
      continue;
    }
    if (p[0] == '@' && p[1] >= '1' && p[1] <= '4') {
      int i = p[1] - '1';
      if (p[2] == 'd') {
        str_puts(&e->out, r32[i]);
        p += 3;
      } else {
        str_puts(&e->out, r64[i]);
        p += 2;
      }
      continue;
    }
    str_putc(&e->out, *p++);
  }
  str_putc(&e->out, '\n');
  free(buf);
}

int emit_label(Emit *e) {
  return e->next_label++;
}

void emit_mark(Emit *e, int id) {
  emit_line(e, ".L%d:", id);
}

int emit_string(Emit *e, const char *s) {
  for (size_t i = 0; i < e->strings.len; i++) {
    if (!strcmp((char *)e->strings.data[i], s)) return (int)i;
  }
  vec_push(&e->strings, xstrdup(s));
  return (int)e->strings.len - 1;
}

int emit_float(Emit *e, double d) {
  for (size_t i = 0; i < e->floats.len; i++) {
    if (*(double *)e->floats.data[i] == d) return (int)i;
  }
  double *p = xmalloc(sizeof(double));
  *p = d;
  vec_push(&e->floats, p);
  return (int)e->floats.len - 1;
}

char *emit_take(Emit *e) {
  return str_take(&e->out);
}
