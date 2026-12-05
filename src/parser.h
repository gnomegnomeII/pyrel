#ifndef PYREL_PARSER_H
#define PYREL_PARSER_H

#include <setjmp.h>

#include "ast.h"
#include "lexer.h"

typedef struct {
  Lexer lx;
  Token *toks;
  int n;
  int pos;
  Arena *arena;
  int next_fn_id;
  int depth;
  char *error;
  int error_line;
  int error_col;
  jmp_buf error_jmp;
  const char *src;
} Parser;

int parse(Parser *p, const char *src, Arena *arena, Program **out);
void parser_report(const Parser *p, const char *path);

#endif
