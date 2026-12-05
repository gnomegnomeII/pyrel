#include "resolver.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
  char *name;
  int slot;
} Local;

typedef struct {
  Local *items;
  int n;
  int cap;
  int global;
} Scope;

typedef struct {
  Scope *items;
  int n;
  int cap;
} Resolver;

static void push_scope(Resolver *r, int global) {
  if (r->n == r->cap) {
    r->cap = r->cap ? r->cap * 2 : 8;
    r->items = xrealloc(r->items, sizeof(Scope) * r->cap);
  }
  Scope *s = &r->items[r->n++];
  memset(s, 0, sizeof(*s));
  s->global = global;
}

static Scope *pop_scope(Resolver *r) {
  return &r->items[--r->n];
}

static int add_local(Scope *s, const char *name) {
  if (s->global) return -1;
  for (int i = 0; i < s->n; i++) {
    if (!strcmp(s->items[i].name, name)) return s->items[i].slot;
  }
  if (s->n == s->cap) {
    s->cap = s->cap ? s->cap * 2 : 8;
    s->items = xrealloc(s->items, sizeof(Local) * s->cap);
  }
  s->items[s->n].name = xstrdup(name);
  s->items[s->n].slot = s->n;
  return s->items[s->n++].slot;
}

static int find_local(Resolver *r, const char *name) {
  for (int i = r->n - 1; i >= 0; i--) {
    Scope *s = &r->items[i];
    if (s->global) continue;
    for (int j = 0; j < s->n; j++) {
      if (!strcmp(s->items[j].name, name)) return s->items[j].slot;
    }
  }
  return -1;
}

static void resolve_expr(Resolver *r, Expr *e) {
  if (!e) return;
  switch (e->kind) {
    case EX_VAR:
      e->slot = find_local(r, e->as.s);
      break;
    case EX_BIN:
      resolve_expr(r, e->as.bin.left);
      resolve_expr(r, e->as.bin.right);
      break;
    case EX_UN:
      resolve_expr(r, e->as.un.value);
      break;
    case EX_CALL:
      resolve_expr(r, e->as.call.callee);
      for (int i = 0; i < e->as.call.argc; i++) resolve_expr(r, e->as.call.args[i]);
      break;
    case EX_INDEX:
      resolve_expr(r, e->as.index.base);
      resolve_expr(r, e->as.index.index);
      break;
    case EX_LIST:
      for (int i = 0; i < e->as.list.n; i++) resolve_expr(r, e->as.list.items[i]);
      break;
    case EX_ATTR:
      resolve_expr(r, e->as.attr.base);
      break;
    case EX_DICT:
      for (int i = 0; i < e->as.dict.n; i++) {
        resolve_expr(r, e->as.dict.keys[i]);
        resolve_expr(r, e->as.dict.values[i]);
      }
      break;
    case EX_SLICE:
      resolve_expr(r, e->as.slice.base);
      resolve_expr(r, e->as.slice.start);
      resolve_expr(r, e->as.slice.end);
      break;
    case EX_LAMBDA: {
      push_scope(r, 0);
      for (int i = 0; i < e->as.lambda.nparams; i++) {
        add_local(&r->items[r->n - 1], e->as.lambda.params[i]);
      }
      resolve_expr(r, e->as.lambda.body);
      Scope scope = *pop_scope(r);
      e->as.lambda.nslots = scope.n;
      break;
    }
    default:
      break;
  }
}

static void resolve_block(Resolver *r, Block *b);

static void resolve_stmt(Resolver *r, Stmt *s) {
  switch (s->kind) {
    case S_EXPR:
      resolve_expr(r, s->as.expr);
      break;
    case S_ASSIGN:
      resolve_expr(r, s->as.assign.value);
      s->as.assign.slot = add_local(&r->items[r->n - 1], s->as.assign.name);
      break;
    case S_SETATTR:
      resolve_expr(r, s->as.setattr.base);
      resolve_expr(r, s->as.setattr.value);
      break;
    case S_SETITEM:
      resolve_expr(r, s->as.setitem.base);
      resolve_expr(r, s->as.setitem.index);
      resolve_expr(r, s->as.setitem.value);
      break;
    case S_IF:
      resolve_expr(r, s->as.cond.cond);
      resolve_block(r, s->as.cond.body);
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        resolve_expr(r, s->as.cond.elifs[i].cond);
        resolve_block(r, s->as.cond.elifs[i].body);
      }
      if (s->as.cond.otherwise) resolve_block(r, s->as.cond.otherwise);
      break;
    case S_WHILE:
      resolve_expr(r, s->as.loop.cond);
      resolve_block(r, s->as.loop.body);
      break;
    case S_FOR:
      resolve_expr(r, s->as.forloop.iter);
      s->as.forloop.slot = add_local(&r->items[r->n - 1], s->as.forloop.var);
      resolve_block(r, s->as.forloop.body);
      break;
    case S_DEF: {
      push_scope(r, 0);
      for (int i = 0; i < s->as.def.nparams; i++) {
        add_local(&r->items[r->n - 1], s->as.def.params[i]);
      }
      resolve_block(r, s->as.def.body);
      Scope scope = *pop_scope(r);
      s->as.def.nslots = scope.n;
      break;
    }
    case S_CLASS:
      for (int i = 0; i < s->as.cls.body->n; i++) {
        Stmt *m = s->as.cls.body->items[i];
        if (m->kind == S_DEF) resolve_stmt(r, m);
      }
      break;
    case S_BLOCK:
      resolve_block(r, s->as.block);
      break;
    case S_RETURN:
      resolve_expr(r, s->as.expr);
      break;
    default:
      break;
  }
}

static void resolve_block(Resolver *r, Block *b) {
  for (int i = 0; i < b->n; i++) resolve_stmt(r, b->items[i]);
}

void resolve_program(Program *p) {
  Resolver r;
  memset(&r, 0, sizeof(r));
  push_scope(&r, 1);
  resolve_block(&r, p->body);
  free(r.items);
}
