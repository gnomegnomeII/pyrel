#ifndef PYREL_EMIT_H
#define PYREL_EMIT_H

#include "util.h"

typedef struct {
  Str out;
  Vec strings;
  Vec floats;
  int next_label;
} Emit;

void emit_init(Emit *e);
void emit_line(Emit *e, const char *fmt, ...);
int emit_label(Emit *e);
void emit_mark(Emit *e, int id);
int emit_string(Emit *e, const char *s);
int emit_float(Emit *e, double d);
char *emit_take(Emit *e);

#endif
