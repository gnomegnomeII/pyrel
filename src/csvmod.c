#include "csvmod.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Value parse_field(const char **pp) {
  const char *p = *pp;
  Str out;
  str_init(&out);
  if (*p == '"') {
    p++;
    while (*p) {
      if (*p == '"') {
        if (p[1] == '"') {
          str_putc(&out, '"');
          p += 2;
        } else {
          p++;
          break;
        }
      } else {
        str_putc(&out, *p++);
      }
    }
  } else {
    while (*p && *p != ',' && *p != '\n' && *p != '\r') str_putc(&out, *p++);
  }
  *pp = p;
  Value v = rt_string_make(out.data, out.len);
  free(out.data);
  return v;
}

static Value bi_csv_parse(int argc, Value *args) {
  if (argc != 1) rt_fatal("csv_parse() takes a string");
  char *text = rt_to_cstr(args[0]);
  Value *rows = NULL;
  int nrows = 0;
  int caprows = 0;
  const char *p = text;
  while (*p) {
    Value *fields = NULL;
    int nfields = 0;
    int capfields = 0;
    for (;;) {
      Value field = parse_field(&p);
      if (nfields == capfields) {
        capfields = capfields ? capfields * 2 : 8;
        fields = xrealloc(fields, sizeof(Value) * capfields);
      }
      fields[nfields++] = field;
      if (*p == ',') {
        p++;
        continue;
      }
      break;
    }
    if (*p == '\r') p++;
    if (*p == '\n') p++;
    if (nrows == caprows) {
      caprows = caprows ? caprows * 2 : 16;
      rows = xrealloc(rows, sizeof(Value) * caprows);
    }
    rows[nrows++] = rt_list(fields, nfields);
    free(fields);
  }
  Value r = rt_list(rows, nrows);
  free(rows);
  free(text);
  return r;
}

static void write_field(Str *out, Value v) {
  char *text = rt_to_cstr(v);
  int quote = 0;
  for (char *p = text; *p; p++) {
    if (*p == ',' || *p == '\n' || *p == '\r' || *p == '"') {
      quote = 1;
      break;
    }
  }
  if (quote) {
    str_putc(out, '"');
    for (char *p = text; *p; p++) {
      if (*p == '"') str_puts(out, "\"\"");
      else str_putc(out, *p);
    }
    str_putc(out, '"');
  } else {
    str_puts(out, text);
  }
  free(text);
}

static Value bi_csv_stringify(int argc, Value *args) {
  if (argc != 1) rt_fatal("csv_stringify() takes a list of rows");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST) {
    rt_fatal("csv_stringify() expects a list of rows");
  }
  ListObj *rows = (ListObj *)(uintptr_t)args[0];
  Str out;
  str_init(&out);
  for (size_t i = 0; i < rows->len; i++) {
    if (i) str_putc(&out, '\n');
    Value row = rows->items[i];
    if (!V_IS_OBJ(row) || ((Obj *)(uintptr_t)row)->type != OBJ_LIST) {
      rt_fatal("csv_stringify() expects each row to be a list");
    }
    ListObj *fields = (ListObj *)(uintptr_t)row;
    for (size_t j = 0; j < fields->len; j++) {
      if (j) str_putc(&out, ',');
      write_field(&out, fields->items[j]);
    }
  }
  Value r = rt_string_make(out.data, out.len);
  free(out.data);
  return r;
}

void csv_install(void) {
  rt_global_set("csv_parse", rt_builtin("csv_parse", bi_csv_parse));
  rt_global_set("csv_stringify", rt_builtin("csv_stringify", bi_csv_stringify));
}
