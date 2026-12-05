#include "lexer.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "safe.h"
#include "util.h"

typedef struct {
  const char *word;
  TokenKind kind;
} Keyword;

static const Keyword keywords[] = {
  {"def", TK_DEF}, {"class", TK_CLASS}, {"if", TK_IF}, {"elif", TK_ELIF},
  {"else", TK_ELSE}, {"while", TK_WHILE}, {"for", TK_FOR}, {"in", TK_IN},
  {"return", TK_RETURN}, {"break", TK_BREAK}, {"continue", TK_CONTINUE},
  {"and", TK_AND}, {"or", TK_OR}, {"not", TK_NOT}, {"True", TK_TRUE},
  {"False", TK_FALSE}, {"None", TK_NONE}, {"import", TK_IMPORT},
  {"from", TK_FROM}, {"as", TK_AS}, {"lambda", TK_LAMBDA}, {"pass", TK_PASS},
  {"struct", TK_STRUCT}, {"enum", TK_ENUM},
  {"null", TK_NONE}, {"true", TK_TRUE}, {"false", TK_FALSE},
  {"new", TK_NEW}, {"public", TK_PUBLIC}, {"private", TK_PRIVATE},
  {"final", TK_FINAL}, {"static", TK_STATIC},
  {"nil", TK_NONE}, {"elsif", TK_ELIF},
  {"unless", TK_UNLESS}, {"until", TK_UNTIL},
  {"require", TK_REQUIRE}, {"end", TK_END},
  {"then", TK_COLON}, {"do", TK_COLON}
};

const char *token_name(TokenKind kind) {
  switch (kind) {
    case TK_EOF: return "end of file";
    case TK_NEWLINE: return "newline";
    case TK_INDENT: return "indent";
    case TK_DEDENT: return "dedent";
    case TK_IDENT: return "identifier";
    case TK_NUMBER: return "number";
    case TK_FLOAT: return "number";
    case TK_STRING: return "string";
    default: return "token";
  }
}

static void fail(Lexer *l, int line, int col, const char *fmt, ...) {
  if (l->error) return;
  va_list ap;
  char buf[512];
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  l->error = xstrdup(buf);
  l->error_line = line;
  l->error_col = col;
}

static void push(Lexer *l, TokenKind kind) {
  if (l->len == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 128;
    l->items = xrealloc(l->items, l->cap * sizeof(Token));
  }
  Token *t = &l->items[l->len++];
  memset(t, 0, sizeof(*t));
  t->kind = kind;
  t->line = l->line;
  t->col = l->col;
}

static void push_text(Lexer *l, TokenKind kind, const char *s, size_t n) {
  push(l, kind);
  l->items[l->len - 1].text = xstrndup(s, n);
}

static void advance(Lexer *l) {
  if (l->src[l->pos] == '\n') {
    l->line++;
    l->col = 1;
  } else {
    l->col++;
  }
  l->pos++;
}

static char peek_at(Lexer *l, size_t off) {
  size_t p = l->pos + off;
  return p < l->srclen ? l->src[p] : 0;
}

static void read_string(Lexer *l) {
  char quote = l->src[l->pos];
  int line = l->line;
  int col = l->col;
  advance(l);
  Str buf;
  str_init(&buf);
  while (l->pos < l->srclen && l->src[l->pos] != quote) {
    char c = l->src[l->pos];
    if (c == '\n') {
      fail(l, line, col, "unterminated string literal");
      break;
    }
    if (c == '\\') {
      advance(l);
      if (l->pos >= l->srclen) break;
      char e = l->src[l->pos];
      switch (e) {
        case 'n': str_putc(&buf, '\n'); break;
        case 't': str_putc(&buf, '\t'); break;
        case 'r': str_putc(&buf, '\r'); break;
        case '0': str_putc(&buf, 0); break;
        case '\\': str_putc(&buf, '\\'); break;
        case '\'': str_putc(&buf, '\''); break;
        case '"': str_putc(&buf, '"'); break;
        default: str_putc(&buf, e); break;
      }
      advance(l);
    } else {
      str_putc(&buf, c);
      advance(l);
    }
  }
  if (l->pos < l->srclen && l->src[l->pos] == quote) advance(l);
  else if (!l->error) fail(l, line, col, "unterminated string literal");
  push(l, TK_STRING);
  l->items[l->len - 1].text = str_take(&buf);
  l->items[l->len - 1].line = line;
  l->items[l->len - 1].col = col;
}

static int is_digit(char c) {
  return c >= '0' && c <= '9';
}

static void read_number(Lexer *l) {
  size_t start = l->pos;
  int is_float = 0;
  if (l->src[l->pos] == '.') {
    is_float = 1;
    advance(l);
  }
  while (l->pos < l->srclen && is_digit(l->src[l->pos])) advance(l);
  if (!is_float && l->pos < l->srclen && l->src[l->pos] == '.' &&
      !(l->pos + 1 < l->srclen && l->src[l->pos + 1] == '.')) {
    is_float = 1;
    advance(l);
    while (l->pos < l->srclen && is_digit(l->src[l->pos])) advance(l);
  }
  if (l->pos < l->srclen && (l->src[l->pos] == 'e' || l->src[l->pos] == 'E')) {
    size_t q = l->pos + 1;
    if (q < l->srclen && (l->src[q] == '+' || l->src[q] == '-')) q++;
    if (q < l->srclen && is_digit(l->src[q])) {
      while (l->pos <= q) advance(l);
      while (l->pos < l->srclen && is_digit(l->src[l->pos])) advance(l);
      is_float = 1;
    }
  }
  char *text = xstrndup(l->src + start, l->pos - start);
  if (!is_float) {
    /* A literal past 2^63 - 1 has no integer form; keep the float value
       instead of letting strtoll saturate into a different number. */
    errno = 0;
    long long probe = strtoll(text, NULL, 10);
    if (errno == ERANGE) is_float = 1;
    else if (!pyrel_int_fits((int64_t)probe)) is_float = 1;
  }
  push(l, is_float ? TK_FLOAT : TK_NUMBER);
  Token *t = &l->items[l->len - 1];
  t->text = text;
  if (is_float) t->fval = strtod(text, NULL);
  else t->ival = strtoll(text, NULL, 10);
}

static void read_ident(Lexer *l) {
  size_t start = l->pos;
  while (l->pos < l->srclen) {
    char c = l->src[l->pos];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
        (c >= '0' && c <= '9')) {
      advance(l);
    } else {
      break;
    }
  }
  size_t n = l->pos - start;
  char *word = xstrndup(l->src + start, n);
  TokenKind kind = TK_IDENT;
  for (size_t i = 0; i < sizeof(keywords) / sizeof(keywords[0]); i++) {
    if (!strcmp(word, keywords[i].word)) {
      kind = keywords[i].kind;
      break;
    }
  }
  if (kind == TK_IDENT && !strcmp(word, "this")) {
    push_text(l, TK_IDENT, "self", 4);
    free(word);
    return;
  }
  push_text(l, kind, word, n);
  free(word);
}

int lex(Lexer *lx, const char *src) {
  memset(lx, 0, sizeof(*lx));
  lx->src = src;
  lx->srclen = strlen(src);
  lx->line = 1;
  lx->col = 1;
  lx->at_line_start = 1;
  lx->indents = xmalloc(sizeof(int) * 16);
  lx->indents[0] = 0;
  lx->nindents = 1;
  lx->capindents = 16;

  while (lx->pos < lx->srclen) {
    if (lx->at_line_start && lx->paren == 0) {
      int indent = 0;
      while (lx->pos < lx->srclen) {
        char c = lx->src[lx->pos];
        if (c == ' ') indent++;
        else if (c == '\t') indent += 4;
        else if (c == '\r') (void)0;
        else break;
        advance(lx);
      }
      if (lx->pos >= lx->srclen) break;
      char c = lx->src[lx->pos];
      if (c == '#' || c == '\n') {
        while (lx->pos < lx->srclen && lx->src[lx->pos] != '\n') advance(lx);
        if (lx->pos < lx->srclen) advance(lx);
        continue;
      }
      int cur = lx->indents[lx->nindents - 1];
      if (indent > cur) {
        if (lx->nindents == lx->capindents) {
          lx->capindents *= 2;
          lx->indents = xrealloc(lx->indents, lx->capindents * sizeof(int));
        }
        lx->indents[lx->nindents++] = indent;
        push(lx, TK_INDENT);
      } else if (indent < cur) {
        while (lx->nindents > 1 && lx->indents[lx->nindents - 1] > indent) {
          lx->nindents--;
          push(lx, TK_DEDENT);
        }
        if (lx->indents[lx->nindents - 1] != indent) {
          fail(lx, lx->line, lx->col, "inconsistent indentation");
          return 0;
        }
      }
      lx->at_line_start = 0;
    }

    char c = lx->src[lx->pos];
    if (c == ' ' || c == '\t' || c == '\r') {
      advance(lx);
      continue;
    }
    if (c == '\n') {
      if (lx->paren == 0) push(lx, TK_NEWLINE);
      advance(lx);
      lx->at_line_start = 1;
      continue;
    }
    if (c == '#') {
      while (lx->pos < lx->srclen && lx->src[lx->pos] != '\n') advance(lx);
      continue;
    }
    if (c == '\'' || c == '"') {
      read_string(lx);
      continue;
    }
    if (c == '.' && peek_at(lx, 1) == '.' && peek_at(lx, 2) == '.') {
      push_text(lx, TK_DOTDOTDOT, "...", 3); advance(lx); advance(lx); advance(lx); continue;
    }
    if (c == '.' && peek_at(lx, 1) == '.') {
      push_text(lx, TK_DOTDOT, "..", 2); advance(lx); advance(lx); continue;
    }
    if (c >= '0' && c <= '9') {
      read_number(lx);
      continue;
    }
    if (c == '.' && is_digit(peek_at(lx, 1))) {
      read_number(lx);
      continue;
    }
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
      read_ident(lx);
      continue;
    }

    char n = peek_at(lx, 1);
    if (c == '|' && n == '|' && peek_at(lx, 2) == '=') {
      push_text(lx, TK_ORASSIGN, "||=", 3); advance(lx); advance(lx); advance(lx); continue;
    }
    TokenKind prev = lx->len ? lx->items[lx->len - 1].kind : TK_EOF;
    int after_value = prev == TK_IDENT || prev == TK_NUMBER || prev == TK_FLOAT ||
                      prev == TK_STRING || prev == TK_RBRACK || prev == TK_RPAREN ||
                      prev == TK_RBRACE;
    if (c == ':' && !after_value &&
        ((n >= 'a' && n <= 'z') || (n >= 'A' && n <= 'Z') || n == '_')) {
      advance(lx);
      read_ident(lx);
      if (lx->len) lx->items[lx->len - 1].kind = TK_STRING;
      continue;
    }
    if (c == '%' && n == 'w' && peek_at(lx, 2) == '[') {
      advance(lx); advance(lx); advance(lx);
      push(lx, TK_LBRACK);
      for (;;) {
        while (lx->pos < lx->srclen && (lx->src[lx->pos] == ' ' || lx->src[lx->pos] == '\t')) advance(lx);
        if (lx->pos >= lx->srclen || lx->src[lx->pos] == ']') break;
        Str word;
        str_init(&word);
        while (lx->pos < lx->srclen && lx->src[lx->pos] != ' ' && lx->src[lx->pos] != '\t' && lx->src[lx->pos] != ']') {
          str_putc(&word, lx->src[lx->pos]);
          advance(lx);
        }
        push_text(lx, TK_STRING, word.data, word.len);
        free(word.data);
        while (lx->pos < lx->srclen && (lx->src[lx->pos] == ' ' || lx->src[lx->pos] == '\t')) advance(lx);
        if (lx->pos < lx->srclen && lx->src[lx->pos] != ']') push(lx, TK_COMMA);
      }
      if (lx->pos < lx->srclen) advance(lx);
      push(lx, TK_RBRACK);
      continue;
    }
    if (c == '&' && n == '&') {
      push_text(lx, TK_AND, "&&", 2); advance(lx); advance(lx); continue;
    }
    if (c == '|' && n == '|') {
      push_text(lx, TK_OR, "||", 2); advance(lx); advance(lx); continue;
    }
    if (c == '=' && n == '=') {
      push_text(lx, TK_EQEQ, "==", 2); advance(lx); advance(lx); continue;
    }
    if (c == '!' && n == '=') {
      push_text(lx, TK_NE, "!=", 2); advance(lx); advance(lx); continue;
    }
    if (c == '<' && n == '=') {
      push_text(lx, TK_LE, "<=", 2); advance(lx); advance(lx); continue;
    }
    if (c == '>' && n == '=') {
      push_text(lx, TK_GE, ">=", 2); advance(lx); advance(lx); continue;
    }
    if (c == '-' && n == '>') {
      push_text(lx, TK_ARROW, "->", 2); advance(lx); advance(lx); continue;
    }
    if (c == '+' && n == '+') {
      push_text(lx, TK_PLUSPLUS, "++", 2); advance(lx); advance(lx); continue;
    }
    if (c == '-' && n == '-') {
      push_text(lx, TK_MINUSMINUS, "--", 2); advance(lx); advance(lx); continue;
    }
    if (c == '+' && n == '=') {
      push_text(lx, TK_PLUSEQ, "+=", 2); advance(lx); advance(lx); continue;
    }
    if (c == '-' && n == '=') {
      push_text(lx, TK_MINUSEQ, "-=", 2); advance(lx); advance(lx); continue;
    }
    if (c == '*' && n == '=') {
      push_text(lx, TK_STAREQ, "*=", 2); advance(lx); advance(lx); continue;
    }
    if (c == '/' && n == '=') {
      push_text(lx, TK_SLASHEQ, "/=", 2); advance(lx); advance(lx); continue;
    }
    if (c == '*' && n == '*' && peek_at(lx, 2) == '=') {
      push_text(lx, TK_POWEREQ, "**=", 3); advance(lx); advance(lx); advance(lx); continue;
    }
    if (c == '/' && n == '/' && peek_at(lx, 2) == '=') {
      push_text(lx, TK_FLOOREQ, "//=", 3); advance(lx); advance(lx); advance(lx); continue;
    }
    if (c == '%' && n == '=') {
      push_text(lx, TK_MODEQ, "%=", 2); advance(lx); advance(lx); continue;
    }
    if (c == '*' && n == '*') {
      push_text(lx, TK_POWER, "**", 2); advance(lx); advance(lx); continue;
    }
    if (c == '/' && n == '/') {
      push_text(lx, TK_FLOORDIV, "//", 2); advance(lx); advance(lx); continue;
    }
    if (c == '<' && n == '<') {
      push_text(lx, TK_SHL, "<<", 2); advance(lx); advance(lx); continue;
    }
    if (c == '>' && n == '>') {
      push_text(lx, TK_SHR, ">>", 2); advance(lx); advance(lx); continue;
    }

    TokenKind kind = TK_EOF;
    switch (c) {
      case '+': kind = TK_PLUS; break;
      case '-': kind = TK_MINUS; break;
      case '*': kind = TK_STAR; break;
      case '/': kind = TK_SLASH; break;
      case '%': kind = TK_PERCENT; break;
      case '=': kind = TK_ASSIGN; break;
      case '<': kind = TK_LT; break;
      case '>': kind = TK_GT; break;
      case '(': kind = TK_LPAREN; lx->paren++; break;
      case ')': kind = TK_RPAREN; if (lx->paren > 0) lx->paren--; break;
      case '[': kind = TK_LBRACK; lx->paren++; break;
      case ']': kind = TK_RBRACK; if (lx->paren > 0) lx->paren--; break;
      case '{': kind = TK_LBRACE; lx->paren++; break;
      case '}': kind = TK_RBRACE; if (lx->paren > 0) lx->paren--; break;
      case ',': kind = TK_COMMA; break;
      case ':': kind = TK_COLON; break;
      case ';': kind = TK_SEMICOLON; break;
      case '.': kind = TK_DOT; break;
      case '!': kind = TK_NOT; break;
      case '&': kind = TK_AMP; break;
      case '|': kind = TK_PIPE; break;
      case '^': kind = TK_CARET; break;
      case '~': kind = TK_TILDE; break;
      default:
        fail(lx, lx->line, lx->col, "unexpected character '%c'", c);
        return 0;
    }
    char text[2] = {c, 0};
    push_text(lx, kind, text, 1);
    advance(lx);
  }

  if (lx->error) return 0;
  while (lx->nindents > 1) {
    lx->nindents--;
    push(lx, TK_DEDENT);
  }
  push(lx, TK_EOF);
  return 1;
}

