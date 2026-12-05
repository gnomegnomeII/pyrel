#include "analyze.h"

#include <stdio.h>
#include <string.h>

typedef struct {
  const char *path;
  int count;
} Analyzer;

static void warn(Analyzer *an, int line, const char *message) {
  fprintf(stderr, "%s:%d: warning: %s\n", an->path, line, message);
  an->count++;
}

static int is_zero(Expr *e) {
  return e && e->kind == EX_INT && e->as.i == 0;
}

static int is_literal_bool(Expr *e, int value) {
  return e && e->kind == EX_BOOL && e->as.b == value;
}

static void check_expr(Analyzer *an, Expr *e);

static void check_block(Analyzer *an, Block *b);

static void check_stmt(Analyzer *an, Stmt *s) {
  switch (s->kind) {
    case S_EXPR:
      check_expr(an, s->as.expr);
      break;
    case S_ASSIGN:
      if (s->as.assign.value && s->as.assign.value->kind == EX_VAR &&
          !strcmp(s->as.assign.value->as.s, s->as.assign.name)) {
        warn(an, s->line, "self-assignment has no effect");
      }
      check_expr(an, s->as.assign.value);
      break;
    case S_SETATTR:
      check_expr(an, s->as.setattr.base);
      check_expr(an, s->as.setattr.value);
      break;
    case S_SETITEM:
      check_expr(an, s->as.setitem.base);
      check_expr(an, s->as.setitem.index);
      check_expr(an, s->as.setitem.value);
      break;
    case S_IF:
      if (is_literal_bool(s->as.cond.cond, 1)) warn(an, s->line, "condition is always true");
      if (is_literal_bool(s->as.cond.cond, 0)) warn(an, s->line, "condition is always false");
      check_expr(an, s->as.cond.cond);
      check_block(an, s->as.cond.body);
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        check_expr(an, s->as.cond.elifs[i].cond);
        check_block(an, s->as.cond.elifs[i].body);
      }
      if (s->as.cond.otherwise) check_block(an, s->as.cond.otherwise);
      break;
    case S_WHILE:
      if (is_literal_bool(s->as.loop.cond, 0)) warn(an, s->line, "loop never executes");
      check_expr(an, s->as.loop.cond);
      check_block(an, s->as.loop.body);
      break;
    case S_FOR:
      check_expr(an, s->as.forloop.iter);
      check_block(an, s->as.forloop.body);
      break;
    case S_DEF:
      check_block(an, s->as.def.body);
      break;
    case S_CLASS:
      check_block(an, s->as.cls.body);
      break;
    case S_BLOCK:
      check_block(an, s->as.block);
      break;
    case S_RETURN:
      check_expr(an, s->as.expr);
      break;
    default:
      break;
  }
}

static void check_block(Analyzer *an, Block *b) {
  int terminated = 0;
  for (int i = 0; i < b->n; i++) {
    Stmt *s = b->items[i];
    if (terminated) {
      warn(an, s->line, "unreachable statement");
    }
    check_stmt(an, s);
    if (s->kind == S_RETURN || s->kind == S_BREAK || s->kind == S_CONTINUE) terminated = 1;
  }
}

static void check_expr(Analyzer *an, Expr *e) {
  if (!e) return;
  switch (e->kind) {
    case EX_BIN:
      if ((e->as.bin.op == OP_DIV || e->as.bin.op == OP_MOD ||
           e->as.bin.op == OP_FLOORDIV) && is_zero(e->as.bin.right)) {
        warn(an, e->line, "division by literal zero");
      }
      check_expr(an, e->as.bin.left);
      check_expr(an, e->as.bin.right);
      break;
    case EX_UN:
      check_expr(an, e->as.un.value);
      break;
    case EX_CALL:
      check_expr(an, e->as.call.callee);
      for (int i = 0; i < e->as.call.argc; i++) check_expr(an, e->as.call.args[i]);
      break;
    case EX_INDEX:
      check_expr(an, e->as.index.base);
      check_expr(an, e->as.index.index);
      break;
    case EX_SLICE:
      check_expr(an, e->as.slice.base);
      check_expr(an, e->as.slice.start);
      check_expr(an, e->as.slice.end);
      break;
    case EX_LIST:
      for (int i = 0; i < e->as.list.n; i++) check_expr(an, e->as.list.items[i]);
      break;
    case EX_DICT:
      for (int i = 0; i < e->as.dict.n; i++) {
        check_expr(an, e->as.dict.keys[i]);
        check_expr(an, e->as.dict.values[i]);
      }
      break;
    case EX_ATTR:
      check_expr(an, e->as.attr.base);
      break;
    case EX_LAMBDA:
      check_expr(an, e->as.lambda.body);
      break;
    default:
      break;
  }
}

int analyze_program(Program *p, const char *path) {
  Analyzer an;
  an.path = path;
  an.count = 0;
  check_block(&an, p->body);
  return an.count;
}
