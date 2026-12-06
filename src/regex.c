#include "regex.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const char *start;
  const char *end;
} Span;

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int is_word(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) || c == '_';
}

static int class_match(const char **pp, char c) {
  const char *p = *pp;
  int negate = 0;
  if (*p == '^') {
    negate = 1;
    p++;
  }
  int matched = 0;
  while (*p && *p != ']') {
    char a = *p++;
    if (*p == '-' && p[1] && p[1] != ']') {
      p++;
      char b = *p++;
      if (c >= a && c <= b) matched = 1;
    } else if (a == '\\' && *p) {
      char e = *p++;
      if (e == 'd') matched = is_digit(c);
      else if (e == 'w') matched = is_word(c);
      else if (e == 's') matched = isspace((unsigned char)c);
      else if (c == e) matched = 1;
    } else if (c == a) {
      matched = 1;
    }
  }
  if (*p == ']') p++;
  else rt_fatal("unterminated character class");
  *pp = p;
  return negate ? !matched : matched;
}

static int atom_match(const char **pp, char c) {
  const char *p = *pp;
  char a = *p;
  if (a == '.') {
    *pp = p + 1;
    return c != 0;
  }
  if (a == '[') {
    return class_match(pp, c);
  }
  if (a == '\\') {
    char e = p[1];
    if (!e) rt_fatal("trailing backslash");
    *pp = p + 2;
    if (e == 'd') return is_digit(c);
    if (e == 'w') return is_word(c);
    if (e == 's') return isspace((unsigned char)c);
    if (e == 'n') return c == '\n';
    if (e == 't') return c == '\t';
    return c == e;
  }
  *pp = p + 1;
  return a == c;
}

static const char *atom_end(const char *p) {
  if (*p == '[') {
    p++;
    if (*p == '^') p++;
    while (*p && *p != ']') {
      if (*p == '\\' && p[1]) p++;
      p++;
    }
    return *p ? p + 1 : p;
  }
  if (*p == '\\' && p[1]) return p + 2;
  return p + 1;
}

static int match_seq(const char *pat, const char *text, const char **end_out);

static int match_from(const char *pat, const char *text, const char **end_out) {
  if (!*pat) {
    *end_out = text;
    return 1;
  }
  if (pat[0] == '$' && !pat[1]) {
    if (*text) return 0;
    *end_out = text;
    return 1;
  }

  const char *after = atom_end(pat);
  char quant = 0;
  if (*after == '*' || *after == '+' || *after == '?') {
    quant = *after;
    after++;
  }

  if (!quant) {
    if (!*text) return 0;
    const char *p = pat;
    if (!atom_match(&p, *text)) return 0;
    return match_seq(after, text + 1, end_out);
  }

  if (quant == '?') {
    if (*text) {
      const char *p = pat;
      if (atom_match(&p, *text) && match_seq(after, text + 1, end_out)) return 1;
    }
    return match_seq(after, text, end_out);
  }

  int min = quant == '+' ? 1 : 0;
  int count = 0;
  const char *cursor = text;
  while (*cursor) {
    const char *p = pat;
    if (!atom_match(&p, *cursor)) break;
    cursor++;
    count++;
  }
  for (int n = count; n >= min; n--) {
    const char *at = text + n;
    if (match_seq(after, at, end_out)) return 1;
  }
  return 0;
}

static int match_seq(const char *pat, const char *text, const char **end_out) {
  const char *bar = strchr(pat, '|');
  if (bar) {
    char *left = xstrndup(pat, (size_t)(bar - pat));
    const char *end = NULL;
    if (match_from(left, text, &end)) {
      free(left);
      *end_out = end;
      return 1;
    }
    free(left);
    return match_from(bar + 1, text, end_out);
  }
  return match_from(pat, text, end_out);
}

static int re_match(const char *pattern, const char *text, Span *span) {
  int anchored = pattern[0] == '^';
  if (anchored) pattern++;
  const char *start = text;
  while (1) {
    const char *end = NULL;
    if (match_seq(pattern, start, &end)) {
      if (!*end) {
        if (span) {
          span->start = start;
          span->end = end;
        }
        return 1;
      }
    }
    if (anchored || !*start) break;
    start++;
  }
  return 0;
}

static Value bi_regex_match(int argc, Value *args) {
  if (argc != 2) rt_fatal("regex_match() takes a pattern and a string");
  char *pattern = rt_to_cstr(args[0]);
  if (strlen(pattern) > 256) rt_fatal("regex pattern too long");
  char *text = rt_to_cstr(args[1]);
  int ok = re_match(pattern, text, NULL);
  free(pattern);
  free(text);
  return ok ? PYREL_TRUE : PYREL_FALSE;
}

static Value bi_regex_find(int argc, Value *args) {
  if (argc != 2) rt_fatal("regex_find() takes a pattern and a string");
  char *pattern = rt_to_cstr(args[0]);
  if (strlen(pattern) > 256) rt_fatal("regex pattern too long");
  char *text = rt_to_cstr(args[1]);
  Span span;
  int anchored = pattern[0] == '^';
  const char *body = anchored ? pattern + 1 : pattern;
  const char *start = text;
  int ok = 0;
  while (1) {
    const char *end = NULL;
    if (match_seq(body, start, &end)) {
      span.start = start;
      span.end = end;
      ok = 1;
      break;
    }
    if (anchored || !*start) break;
    start++;
  }
  Value result = PYREL_NONE;
  if (ok) {
    Value pair[2];
    pair[0] = V_FROM_INT((int64_t)(span.start - text));
    pair[1] = V_FROM_INT((int64_t)(span.end - text));
    result = rt_list(pair, 2);
  }
  free(pattern);
  free(text);
  return result;
}

void regex_install(void) {
  rt_global_set("regex_match", rt_builtin("regex_match", bi_regex_match));
  rt_global_set("regex_find", rt_builtin("regex_find", bi_regex_find));
}
