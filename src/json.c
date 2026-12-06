#include "json.h"
#include "safe.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const char *p;
  int depth;
} Parser;

static void skip_ws(Parser *ps) {
  while (*ps->p && isspace((unsigned char)*ps->p)) ps->p++;
}

static Value parse_string(Parser *ps) {
  if (*ps->p != '"') rt_fatal("expected JSON string");
  ps->p++;
  Str out;
  str_init(&out);
  while (*ps->p && *ps->p != '"') {
    char c = *ps->p++;
    if (c == '\\') {
      if (!*ps->p) rt_fatal("unterminated JSON escape");
      char e = *ps->p++;
      switch (e) {
        case '"': str_putc(&out, '"'); break;
        case '\\': str_putc(&out, '\\'); break;
        case '/': str_putc(&out, '/'); break;
        case 'b': str_putc(&out, '\b'); break;
        case 'f': str_putc(&out, '\f'); break;
        case 'n': str_putc(&out, '\n'); break;
        case 'r': str_putc(&out, '\r'); break;
        case 't': str_putc(&out, '\t'); break;
        case 'u': {
          if (strlen(ps->p) < 4) rt_fatal("bad unicode escape");
          int code = 0;
          for (int i = 0; i < 4; i++) {
            char h = ps->p[i];
            int d = 0;
            if (h >= '0' && h <= '9') d = h - '0';
            else if (h >= 'a' && h <= 'f') d = h - 'a' + 10;
            else if (h >= 'A' && h <= 'F') d = h - 'A' + 10;
            else rt_fatal("bad unicode escape");
            code = code * 16 + d;
          }
          ps->p += 4;
          str_putc(&out, (char)(code & 0x7f));
          break;
        }
        default: rt_fatal("unknown JSON escape");
      }
    } else {
      str_putc(&out, c);
    }
  }
  if (*ps->p != '"') rt_fatal("unterminated JSON string");
  ps->p++;
  Value v = rt_string_make(out.data, out.len);
  free(out.data);
  return v;
}

static Value parse_value(Parser *ps);

static Value parse_array(Parser *ps) {
  ps->p++;
  if (++ps->depth > 64) rt_fatal("JSON nesting too deep");
  Value *items = NULL;
  int n = 0;
  int cap = 0;
  skip_ws(ps);
  if (*ps->p == ']') {
    ps->p++;
    ps->depth--;
    return rt_list(NULL, 0);
  }
  for (;;) {
    Value v = parse_value(ps);
    if (n == cap) {
      cap = cap ? cap * 2 : 8;
      items = xrealloc(items, sizeof(Value) * cap);
    }
    items[n++] = v;
    skip_ws(ps);
    if (*ps->p == ',') {
      ps->p++;
      continue;
    }
    if (*ps->p == ']') {
      ps->p++;
      break;
    }
    rt_fatal("expected ',' or ']' in JSON array");
  }
  Value r = rt_list(items, n);
  free(items);
  ps->depth--;
  return r;
}

static Value parse_object(Parser *ps) {
  ps->p++;
  if (++ps->depth > 64) rt_fatal("JSON nesting too deep");
  Value *pairs = NULL;
  int n = 0;
  int cap = 0;
  skip_ws(ps);
  if (*ps->p == '}') {
    ps->p++;
    ps->depth--;
    return rt_dict_pairs(NULL, 0);
  }
  for (;;) {
    skip_ws(ps);
    Value key = parse_string(ps);
    skip_ws(ps);
    if (*ps->p != ':') rt_fatal("expected ':' in JSON object");
    ps->p++;
    Value value = parse_value(ps);
    if (n + 2 > cap) {
      cap = cap ? cap * 2 : 16;
      pairs = xrealloc(pairs, sizeof(Value) * cap);
    }
    pairs[n++] = key;
    pairs[n++] = value;
    skip_ws(ps);
    if (*ps->p == ',') {
      ps->p++;
      continue;
    }
    if (*ps->p == '}') {
      ps->p++;
      break;
    }
    rt_fatal("expected ',' or '}' in JSON object");
  }
  Value r = rt_dict_pairs(pairs, n / 2);
  free(pairs);
  ps->depth--;
  return r;
}

static Value parse_number(Parser *ps) {
  const char *start = ps->p;
  int is_float = 0;
  if (*ps->p == '-') ps->p++;
  while (*ps->p >= '0' && *ps->p <= '9') ps->p++;
  if (*ps->p == '.') {
    is_float = 1;
    ps->p++;
    while (*ps->p >= '0' && *ps->p <= '9') ps->p++;
  }
  if (*ps->p == 'e' || *ps->p == 'E') {
    is_float = 1;
    ps->p++;
    if (*ps->p == '+' || *ps->p == '-') ps->p++;
    while (*ps->p >= '0' && *ps->p <= '9') ps->p++;
  }
  char *text = xstrndup(start, (size_t)(ps->p - start));
  Value v;
  if (is_float) {
    v = rt_float(strtod(text, NULL));
  } else {
    errno = 0;
    long long n = strtoll(text, NULL, 10);
    if (errno == ERANGE || !pyrel_int_fits((int64_t)n))
      rt_fatal("JSON integer out of range");
    v = V_FROM_INT(n);
  }
  free(text);
  return v;
}

static Value parse_value(Parser *ps) {
  skip_ws(ps);
  char c = *ps->p;
  if (c == '"') return parse_string(ps);
  if (c == '[') return parse_array(ps);
  if (c == '{') return parse_object(ps);
  if (c == '-' || (c >= '0' && c <= '9')) return parse_number(ps);
  if (!strncmp(ps->p, "true", 4)) {
    ps->p += 4;
    return PYREL_TRUE;
  }
  if (!strncmp(ps->p, "false", 5)) {
    ps->p += 5;
    return PYREL_FALSE;
  }
  if (!strncmp(ps->p, "null", 4)) {
    ps->p += 4;
    return PYREL_NONE;
  }
  rt_fatal("invalid JSON value");
  return PYREL_NONE;
}

static Value bi_json_parse(int argc, Value *args) {
  if (argc != 1) rt_fatal("json_parse() takes a string");
  char *text = rt_to_cstr(args[0]);
  Parser ps;
  ps.p = text;
  ps.depth = 0;
  Value result = parse_value(&ps);
  skip_ws(&ps);
  if (*ps.p) rt_fatal("trailing data after JSON value");
  free(text);
  return result;
}

static void write_string(Str *out, const char *s, size_t n) {
  str_putc(out, '"');
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    switch (c) {
      case '"': str_puts(out, "\\\""); break;
      case '\\': str_puts(out, "\\\\"); break;
      case '\n': str_puts(out, "\\n"); break;
      case '\r': str_puts(out, "\\r"); break;
      case '\t': str_puts(out, "\\t"); break;
      case '\b': str_puts(out, "\\b"); break;
      case '\f': str_puts(out, "\\f"); break;
      default:
        if (c < 32) str_printf(out, "\\u%04x", c);
        else str_putc(out, (char)c);
    }
  }
  str_putc(out, '"');
}

static void write_value(Str *out, Value v, int depth) {
  if (depth > 64) rt_fatal("JSON nesting too deep");
  if (v == PYREL_NONE) {
    str_puts(out, "null");
  } else if (v == PYREL_TRUE) {
    str_puts(out, "true");
  } else if (v == PYREL_FALSE) {
    str_puts(out, "false");
  } else if (V_IS_INT(v)) {
    str_printf(out, "%lld", (long long)V_INT(v));
  } else if (V_IS_OBJ(v)) {
    Obj *o = (Obj *)(uintptr_t)v;
    if (o->type == OBJ_STRING) {
      StringObj *s = (StringObj *)o;
      write_string(out, s->data, s->len);
    } else if (o->type == OBJ_FLOAT) {
      double d = ((FloatObj *)o)->d;
      str_printf(out, "%.17g", d);
    } else if (o->type == OBJ_LIST) {
      ListObj *l = (ListObj *)o;
      str_putc(out, '[');
      for (size_t i = 0; i < l->len; i++) {
        if (i) str_putc(out, ',');
        write_value(out, l->items[i], depth + 1);
      }
      str_putc(out, ']');
    } else if (o->type == OBJ_DICT) {
      DictObj *d = (DictObj *)o;
      str_putc(out, '{');
      int count = 0;
      for (int i = 0; i < d->entries.nbuckets; i++) {
        for (MapEntry *e = d->entries.buckets[i]; e; e = e->next) {
          if (count++) str_putc(out, ',');
          write_string(out, e->key, strlen(e->key));
          str_putc(out, ':');
          write_value(out, e->val, depth + 1);
        }
      }
      str_putc(out, '}');
    } else {
      rt_fatal("value is not JSON serializable");
    }
  } else {
    rt_fatal("value is not JSON serializable");
  }
}

static Value bi_json_stringify(int argc, Value *args) {
  if (argc != 1) rt_fatal("json_stringify() takes one argument");
  Str out;
  str_init(&out);
  write_value(&out, args[0], 0);
  Value r = rt_string_make(out.data, out.len);
  free(out.data);
  return r;
}

void json_install(void) {
  rt_global_set("json_parse", rt_builtin("json_parse", bi_json_parse));
  rt_global_set("json_stringify", rt_builtin("json_stringify", bi_json_stringify));
}
