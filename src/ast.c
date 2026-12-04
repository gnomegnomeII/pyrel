#include <string.h>

#include "ast.h"

Expr *expr_new(Arena *a, ExprKind kind, int line, int col) {
  Expr *e = arena_alloc(a, sizeof(*e));
  e->kind = kind;
  e->line = line;
  e->col = col;
  e->slot = -1;
  e->cell = -1;
  return e;
}

Stmt *stmt_new(Arena *a, StmtKind kind, int line, int col) {
  Stmt *s = arena_alloc(a, sizeof(*s));
  s->kind = kind;
  s->line = line;
  s->col = col;
  s->slot = -1;
  s->cell = -1;
  return s;
}

Block *block_new(Arena *a) {
  Block *b = arena_alloc(a, sizeof(*b));
  b->items = arena_alloc(a, sizeof(Stmt *) * 16);
  b->cap = 16;
  return b;
}

void block_add(Block *b, Stmt *s) {
  if (b->n == b->cap) {
    Stmt **items = xmalloc(sizeof(Stmt *) * b->cap * 2);
    memcpy(items, b->items, sizeof(Stmt *) * b->n);
    b->items = items;
    b->cap *= 2;
  }
  b->items[b->n++] = s;
}

Program *program_new(Arena *a, Block *body) {
  Program *p = arena_alloc(a, sizeof(*p));
  p->body = body;
  return p;
}
