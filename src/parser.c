#include "parser.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void fail(Parser *p, Token *t, const char *fmt, ...) {
  if (p->error) return;
  va_list ap;
  char buf[512];
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  p->error = xstrdup(buf);
  p->error_line = t ? t->line : p->lx.line;
  p->error_col = t ? t->col : p->lx.col;
  longjmp(p->error_jmp, 1);
}

static Token *cur(Parser *p) {
  return &p->toks[p->pos];
}

static TokenKind peek(Parser *p) {
  return cur(p)->kind;
}

static int at(Parser *p, TokenKind k) {
  return peek(p) == k;
}

static Token *advance(Parser *p) {
  return &p->toks[p->pos++];
}

static Token *expect(Parser *p, TokenKind k) {
  if (!at(p, k)) fail(p, cur(p), "expected %s, found %s", token_name(k), token_name(peek(p)));
  return advance(p);
}

static int eat(Parser *p, TokenKind k) {
  if (!at(p, k)) return 0;
  advance(p);
  return 1;
}

static void skip_newlines(Parser *p) {
  while (at(p, TK_NEWLINE)) advance(p);
}

static int precedence(TokenKind k) {
  switch (k) {
    case TK_OR: return 1;
    case TK_AND: return 2;
    case TK_DOTDOT:
    case TK_DOTDOTDOT: return 2;
    case TK_EQEQ:
    case TK_NE:
    case TK_LT:
    case TK_LE:
    case TK_GT:
    case TK_GE:
    case TK_IN: return 3;
    case TK_PIPE: return 4;
    case TK_CARET: return 5;
    case TK_AMP: return 6;
    case TK_SHL:
    case TK_SHR: return 7;
    case TK_PLUS:
    case TK_MINUS: return 8;
    case TK_STAR:
    case TK_SLASH:
    case TK_PERCENT:
    case TK_FLOORDIV: return 9;
    case TK_POWER: return 10;
    default: return 0;
  }
}

static BinOp bin_op(TokenKind k) {
  switch (k) {
    case TK_PLUS: return OP_ADD;
    case TK_MINUS: return OP_SUB;
    case TK_STAR: return OP_MUL;
    case TK_SLASH: return OP_DIV;
    case TK_PERCENT: return OP_MOD;
    case TK_POWER: return OP_POW;
    case TK_FLOORDIV: return OP_FLOORDIV;
    case TK_IN: return OP_IN;
    case TK_PIPE: return OP_BITOR;
    case TK_CARET: return OP_BITXOR;
    case TK_AMP: return OP_BITAND;
    case TK_SHL: return OP_SHL;
    case TK_SHR: return OP_SHR;
    case TK_EQEQ: return OP_EQ;
    case TK_NE: return OP_NE;
    case TK_LT: return OP_LT;
    case TK_LE: return OP_LE;
    case TK_GT: return OP_GT;
    case TK_GE: return OP_GE;
    case TK_AND: return OP_AND;
    case TK_OR: return OP_OR;
    default: return OP_ADD;
  }
}

static Expr *parse_expr(Parser *p, int min_prec);
static Expr *synthetic_var(Parser *p, const char *name, int line, int col);

static Expr *clone_expr(Parser *p, Expr *e) {
  Expr *c = arena_alloc(p->arena, sizeof(*e));
  memcpy(c, e, sizeof(*e));
  switch (e->kind) {
    case EX_BIN:
      c->as.bin.left = clone_expr(p, e->as.bin.left);
      c->as.bin.right = clone_expr(p, e->as.bin.right);
      break;
    case EX_UN:
      c->as.un.value = clone_expr(p, e->as.un.value);
      break;
    case EX_CALL: {
      Expr **args = arena_alloc(p->arena, sizeof(Expr *) * (size_t)(e->as.call.argc ? e->as.call.argc : 1));
      for (int i = 0; i < e->as.call.argc; i++) args[i] = clone_expr(p, e->as.call.args[i]);
      c->as.call.callee = clone_expr(p, e->as.call.callee);
      c->as.call.args = args;
      break;
    }
    case EX_INDEX:
      c->as.index.base = clone_expr(p, e->as.index.base);
      c->as.index.index = clone_expr(p, e->as.index.index);
      break;
    case EX_LIST: {
      Expr **items = arena_alloc(p->arena, sizeof(Expr *) * (size_t)(e->as.list.n ? e->as.list.n : 1));
      for (int i = 0; i < e->as.list.n; i++) items[i] = clone_expr(p, e->as.list.items[i]);
      c->as.list.items = items;
      break;
    }
    case EX_LAMBDA:
      c->as.lambda.body = clone_expr(p, e->as.lambda.body);
      break;
    case EX_SLICE:
      c->as.slice.base = clone_expr(p, e->as.slice.base);
      if (e->as.slice.start) c->as.slice.start = clone_expr(p, e->as.slice.start);
      if (e->as.slice.end) c->as.slice.end = clone_expr(p, e->as.slice.end);
      break;
    case EX_DICT: {
      Expr **keys = arena_alloc(p->arena, sizeof(Expr *) * (size_t)(e->as.dict.n ? e->as.dict.n : 1));
      Expr **vals = arena_alloc(p->arena, sizeof(Expr *) * (size_t)(e->as.dict.n ? e->as.dict.n : 1));
      for (int i = 0; i < e->as.dict.n; i++) {
        keys[i] = clone_expr(p, e->as.dict.keys[i]);
        vals[i] = clone_expr(p, e->as.dict.values[i]);
      }
      c->as.dict.keys = keys;
      c->as.dict.values = vals;
      break;
    }
    default:
      break;
  }
  return c;
}

static Expr *parse_postfix(Parser *p, Expr *base) {
  for (;;) {
    if (at(p, TK_LPAREN)) {
      Token *tok = advance(p);
      Expr *call = expr_new(p->arena, EX_CALL, tok->line, tok->col);
      call->as.call.callee = base;
      Expr **args = arena_alloc(p->arena, sizeof(Expr *) * 16);
      int n = 0;
      int cap = 16;
      if (!at(p, TK_RPAREN)) {
        for (;;) {
          Expr *arg = parse_expr(p, 0);
          if (n == cap) {
            Expr **bigger = xmalloc(sizeof(Expr *) * cap * 2);
            memcpy(bigger, args, sizeof(Expr *) * n);
            args = bigger;
            cap *= 2;
          }
          args[n++] = arg;
          if (!eat(p, TK_COMMA)) break;
        }
      }
      expect(p, TK_RPAREN);
      call->as.call.args = args;
      call->as.call.argc = n;
      base = call;
      continue;
    }
    if (at(p, TK_LBRACK)) {
      Token *tok = advance(p);
      Expr *first = at(p, TK_COLON) ? NULL : parse_expr(p, 0);
      if (eat(p, TK_COLON)) {
        Expr *second = at(p, TK_RBRACK) ? NULL : parse_expr(p, 0);
        Expr *slice = expr_new(p->arena, EX_SLICE, tok->line, tok->col);
        slice->as.slice.base = base;
        slice->as.slice.start = first;
        slice->as.slice.end = second;
        expect(p, TK_RBRACK);
        base = slice;
      } else {
        Expr *index = expr_new(p->arena, EX_INDEX, tok->line, tok->col);
        index->as.index.base = base;
        index->as.index.index = first;
        expect(p, TK_RBRACK);
        base = index;
      }
      continue;
    }
    if (at(p, TK_DOT)) {
      advance(p);
      Token *name = expect(p, TK_IDENT);
      Expr *attr = expr_new(p->arena, EX_ATTR, base->line, base->col);
      attr->as.attr.base = base;
      attr->as.attr.name = xstrdup(name->text);
      base = attr;
      continue;
    }
    break;
  }
  return base;
}

static Expr *parse_prefix(Parser *p) {
  Token *t = cur(p);
  Expr *e = NULL;
  switch (peek(p)) {
    case TK_NUMBER:
      advance(p);
      e = expr_new(p->arena, EX_INT, t->line, t->col);
      e->as.i = t->ival;
      break;
    case TK_FLOAT:
      advance(p);
      e = expr_new(p->arena, EX_FLOAT, t->line, t->col);
      e->as.f = t->fval;
      break;
    case TK_STRING:
      advance(p);
      e = expr_new(p->arena, EX_STR, t->line, t->col);
      e->as.s = xstrdup(t->text);
      break;
    case TK_TRUE:
    case TK_FALSE: {
      int value = t->kind == TK_TRUE;
      advance(p);
      e = expr_new(p->arena, EX_BOOL, t->line, t->col);
      e->as.b = value;
      break;
    }
    case TK_NONE:
      advance(p);
      e = expr_new(p->arena, EX_NONE, t->line, t->col);
      break;
    case TK_IDENT:
      advance(p);
      e = expr_new(p->arena, EX_VAR, t->line, t->col);
      e->as.s = xstrdup(t->text);
      break;
    case TK_LBRACE: {
      advance(p);
      e = expr_new(p->arena, EX_DICT, t->line, t->col);
      Expr **keys = arena_alloc(p->arena, sizeof(Expr *) * 16);
      Expr **values = arena_alloc(p->arena, sizeof(Expr *) * 16);
      int n = 0;
      int cap = 16;
      if (!at(p, TK_RBRACE)) {
        for (;;) {
          Expr *key = parse_expr(p, 0);
          if (key->kind == EX_VAR && at(p, TK_COLON)) {
            key->kind = EX_STR;
            advance(p);
          } else {
            expect(p, TK_COLON);
          }
          Expr *value = parse_expr(p, 0);
          if (n == cap) {
            Expr **bk = xmalloc(sizeof(Expr *) * cap * 2);
            Expr **bv = xmalloc(sizeof(Expr *) * cap * 2);
            memcpy(bk, keys, sizeof(Expr *) * n);
            memcpy(bv, values, sizeof(Expr *) * n);
            keys = bk;
            values = bv;
            cap *= 2;
          }
          keys[n] = key;
          values[n] = value;
          n++;
          if (!eat(p, TK_COMMA)) break;
        }
      }
      expect(p, TK_RBRACE);
      e->as.dict.keys = keys;
      e->as.dict.values = values;
      e->as.dict.n = n;
      break;
    }
    case TK_LAMBDA: {
      advance(p);
      char **params = arena_alloc(p->arena, sizeof(char *) * 16);
      int nparams = 0;
      int cap = 16;
      if (!at(p, TK_COLON)) {
        for (;;) {
          Token *pname = expect(p, TK_IDENT);
          if (nparams == cap) {
            char **bigger = xmalloc(sizeof(char *) * cap * 2);
            memcpy(bigger, params, sizeof(char *) * nparams);
            params = bigger;
            cap *= 2;
          }
          params[nparams++] = xstrdup(pname->text);
          if (!eat(p, TK_COMMA)) break;
        }
      }
      expect(p, TK_COLON);
      Expr *body = parse_expr(p, 0);
      e = expr_new(p->arena, EX_LAMBDA, t->line, t->col);
      e->as.lambda.params = params;
      e->as.lambda.nparams = nparams;
      e->as.lambda.body = body;
      e->as.lambda.fn_id = p->next_fn_id++;
      e->as.lambda.nslots = nparams;
      break;
    }
    case TK_NEW:
      advance(p);
      if (++p->depth > 1000) fail(p, cur(p), "expression nested too deeply");
      e = parse_prefix(p);
      p->depth--;
      break;
    case TK_LPAREN:
      advance(p);
      e = parse_expr(p, 0);
      expect(p, TK_RPAREN);
      break;
    case TK_LBRACK: {
      advance(p);
      e = expr_new(p->arena, EX_LIST, t->line, t->col);
      Expr **items = arena_alloc(p->arena, sizeof(Expr *) * 16);
      int n = 0;
      int cap = 16;
      if (!at(p, TK_RBRACK)) {
        for (;;) {
          Expr *item = parse_expr(p, 0);
          if (n == cap) {
            Expr **bigger = xmalloc(sizeof(Expr *) * cap * 2);
            memcpy(bigger, items, sizeof(Expr *) * n);
            items = bigger;
            cap *= 2;
          }
          items[n++] = item;
          if (!eat(p, TK_COMMA)) break;
        }
      }
      expect(p, TK_RBRACK);
      e->as.list.items = items;
      e->as.list.n = n;
      break;
    }
    case TK_MINUS:
      advance(p);
      e = expr_new(p->arena, EX_UN, t->line, t->col);
      e->as.un.op = UN_NEG;
      e->as.un.value = parse_expr(p, 9);
      break;
    case TK_TILDE:
      advance(p);
      e = expr_new(p->arena, EX_UN, t->line, t->col);
      e->as.un.op = UN_BITNOT;
      e->as.un.value = parse_expr(p, 9);
      break;
    case TK_NOT:
      advance(p);
      e = expr_new(p->arena, EX_UN, t->line, t->col);
      e->as.un.op = UN_NOT;
      e->as.un.value = parse_expr(p, 2);
      break;
    default:
      fail(p, t, "unexpected %s in expression", token_name(peek(p)));
  }
  return parse_postfix(p, e);
}

static int is_compare(TokenKind k) {
  return k == TK_EQEQ || k == TK_NE || k == TK_LT || k == TK_LE ||
         k == TK_GT || k == TK_GE || k == TK_IN;
}

static Expr *parse_expr(Parser *p, int min_prec) {
  if (++p->depth > 1000) fail(p, cur(p), "expression nested too deeply");
  Expr *left = parse_prefix(p);
  for (;;) {
    if (peek(p) == TK_IF) {
      Token *kw = advance(p);
      Expr *cond = parse_expr(p, 0);
      expect(p, TK_ELSE);
      Expr *other = parse_expr(p, 0);
      Expr **args = arena_alloc(p->arena, sizeof(Expr *) * 3);
      args[0] = cond;
      args[1] = left;
      args[2] = other;
      Expr *call = expr_new(p->arena, EX_CALL, kw->line, kw->col);
      call->as.call.callee = synthetic_var(p, "select", kw->line, kw->col);
      call->as.call.args = args;
      call->as.call.argc = 3;
      left = call;
      continue;
    }
    if (peek(p) == TK_NOT && p->toks[p->pos + 1].kind == TK_IN) {
      Token *nt = advance(p);
      Token *in = advance(p);
      Expr *right = parse_expr(p, precedence(in->kind));
      Expr *contain = expr_new(p->arena, EX_BIN, in->line, in->col);
      contain->as.bin.op = OP_IN;
      contain->as.bin.left = left;
      contain->as.bin.right = right;
      Expr *node = expr_new(p->arena, EX_UN, nt->line, nt->col);
      node->as.un.op = UN_NOT;
      node->as.un.value = contain;
      left = node;
      continue;
    }
    int pr = precedence(peek(p));
    if (pr <= min_prec) break;
    Token *op = advance(p);
    Expr *right = parse_expr(p, pr);
    if (op->kind == TK_DOTDOT || op->kind == TK_DOTDOTDOT) {
      Expr *end = right;
      if (op->kind == TK_DOTDOT) {
        Expr *one = expr_new(p->arena, EX_INT, op->line, op->col);
        one->as.i = 1;
        end = expr_new(p->arena, EX_BIN, op->line, op->col);
        end->as.bin.op = OP_ADD;
        end->as.bin.left = clone_expr(p, right);
        end->as.bin.right = one;
      }
      Expr **args = arena_alloc(p->arena, sizeof(Expr *) * 2);
      args[0] = clone_expr(p, left);
      args[1] = end;
      Expr *call = expr_new(p->arena, EX_CALL, op->line, op->col);
      call->as.call.callee = synthetic_var(p, "range", op->line, op->col);
      call->as.call.args = args;
      call->as.call.argc = 2;
      left = call;
      continue;
    }
    Expr *node = expr_new(p->arena, EX_BIN, op->line, op->col);
    node->as.bin.op = bin_op(op->kind);
    node->as.bin.left = left;
    node->as.bin.right = right;
    if (is_compare(op->kind) && is_compare(peek(p))) {
      Token *op2 = advance(p);
      Expr *r2 = parse_expr(p, precedence(op2->kind));
      Expr *cmp2 = expr_new(p->arena, EX_BIN, op2->line, op2->col);
      cmp2->as.bin.op = bin_op(op2->kind);
      cmp2->as.bin.left = clone_expr(p, right);
      cmp2->as.bin.right = r2;
      Expr *chain = expr_new(p->arena, EX_BIN, op->line, op->col);
      chain->as.bin.op = OP_AND;
      chain->as.bin.left = node;
      chain->as.bin.right = cmp2;
      node = chain;
    }
    left = node;
  }
  p->depth--;
  return left;
}

static Block *parse_block(Parser *p);

static Stmt *parse_stmt(Parser *p);
static Stmt *parse_simple(Parser *p);

static Block *parse_block(Parser *p) {
  if (at(p, TK_COLON)) advance(p);
  else if (!at(p, TK_NEWLINE)) fail(p, cur(p), "expected ':' or end of line");
  expect(p, TK_NEWLINE);
  expect(p, TK_INDENT);
  Block *b = block_new(p->arena);
  skip_newlines(p);
  while (!at(p, TK_DEDENT) && !at(p, TK_EOF)) {
    Stmt *s = parse_stmt(p);
    block_add(b, s);
    eat(p, TK_NEWLINE);
    skip_newlines(p);
  }
  expect(p, TK_DEDENT);
  return b;
}

static void skip_annotation(Parser *p, TokenKind stop1, TokenKind stop2) {
  int depth = 0;
  while (!at(p, TK_EOF)) {
    TokenKind k = peek(p);
    if (!depth && (k == stop1 || k == stop2)) return;
    if (k == TK_LPAREN || k == TK_LBRACK || k == TK_LBRACE) depth++;
    else if (k == TK_RPAREN || k == TK_RBRACK || k == TK_RBRACE) {
      if (!depth) return;
      depth--;
    }
    advance(p);
  }
}

static Stmt *parse_def(Parser *p) {
  Token *kw = expect(p, TK_DEF);
  Token *name = expect(p, TK_IDENT);
  expect(p, TK_LPAREN);
  char **params = arena_alloc(p->arena, sizeof(char *) * 16);
  int nparams = 0;
  int cap = 16;
  if (!at(p, TK_RPAREN)) {
    for (;;) {
      Token *pname = expect(p, TK_IDENT);
      if (nparams == cap) {
        char **bigger = xmalloc(sizeof(char *) * cap * 2);
        memcpy(bigger, params, sizeof(char *) * nparams);
        params = bigger;
        cap *= 2;
      }
      params[nparams++] = xstrdup(pname->text);
      if (eat(p, TK_COLON)) skip_annotation(p, TK_COMMA, TK_RPAREN);
      if (eat(p, TK_ASSIGN)) skip_annotation(p, TK_COMMA, TK_RPAREN);
      if (!eat(p, TK_COMMA)) break;
    }
  }
  expect(p, TK_RPAREN);
  if (eat(p, TK_ARROW)) skip_annotation(p, TK_COLON, TK_EOF);
  Block *body = parse_block(p);
  Stmt *s = stmt_new(p->arena, S_DEF, kw->line, kw->col);
  s->as.def.name = xstrdup(name->text);
  s->as.def.params = params;
  s->as.def.nparams = nparams;
  s->as.def.body = body;
  s->as.def.fn_id = p->next_fn_id++;
  s->as.def.nslots = nparams;
  return s;
}

static Stmt *parse_unless(Parser *p) {
  Token *kw = expect(p, TK_UNLESS);
  Expr *cond = parse_expr(p, 0);
  Expr *neg = expr_new(p->arena, EX_UN, kw->line, kw->col);
  neg->as.un.op = UN_NOT;
  neg->as.un.value = cond;
  Block *body = parse_block(p);
  Stmt *s = stmt_new(p->arena, S_IF, kw->line, kw->col);
  s->as.cond.cond = neg;
  s->as.cond.body = body;
  s->as.cond.elifs = arena_alloc(p->arena, sizeof(Elif));
  s->as.cond.nelifs = 0;
  s->as.cond.otherwise = NULL;
  return s;
}

static Stmt *parse_until(Parser *p) {
  Token *kw = expect(p, TK_UNTIL);
  Expr *cond = parse_expr(p, 0);
  Expr *neg = expr_new(p->arena, EX_UN, kw->line, kw->col);
  neg->as.un.op = UN_NOT;
  neg->as.un.value = cond;
  Block *body = parse_block(p);
  Stmt *s = stmt_new(p->arena, S_WHILE, kw->line, kw->col);
  s->as.loop.cond = neg;
  s->as.loop.body = body;
  return s;
}

static Stmt *parse_require(Parser *p) {
  Token *kw = expect(p, TK_REQUIRE);
  Token *name = expect(p, TK_STRING);
  Stmt *s = stmt_new(p->arena, S_IMPORT, kw->line, kw->col);
  s->as.import.module = xstrdup(name->text);
  char **names = arena_alloc(p->arena, sizeof(char *));
  char **aliases = arena_alloc(p->arena, sizeof(char *));
  names[0] = xstrdup(name->text);
  aliases[0] = xstrdup(name->text);
  s->as.import.names = names;
  s->as.import.aliases = aliases;
  s->as.import.nnames = 1;
  s->as.import.star = 0;
  s->as.import.bind_module = 1;
  return s;
}

static Stmt *parse_class(Parser *p) {
  Token *kw = expect(p, TK_CLASS);
  Token *name = expect(p, TK_IDENT);
  char **bases = arena_alloc(p->arena, sizeof(char *) * 8);
  int nbases = 0;
  if (eat(p, TK_LPAREN)) {
    for (;;) {
      Token *base_name = expect(p, TK_IDENT);
      if (nbases < 8) bases[nbases++] = xstrdup(base_name->text);
      else fail(p, base_name, "a class may have at most eight bases");
      if (!eat(p, TK_COMMA)) break;
    }
    expect(p, TK_RPAREN);
  }
  Block *body = parse_block(p);
  Stmt *s = stmt_new(p->arena, S_CLASS, kw->line, kw->col);
  s->as.cls.name = xstrdup(name->text);
  s->as.cls.bases = bases;
  s->as.cls.nbases = nbases;
  s->as.cls.body = body;
  return s;
}

static Expr *synthetic_var(Parser *p, const char *name, int line, int col) {
  Expr *e = expr_new(p->arena, EX_VAR, line, col);
  e->as.s = xstrdup(name);
  return e;
}

static Expr *synthetic_attr(Parser *p, const char *base, const char *name, int line, int col) {
  Expr *e = expr_new(p->arena, EX_ATTR, line, col);
  e->as.attr.base = synthetic_var(p, base, line, col);
  e->as.attr.name = xstrdup(name);
  return e;
}

static Stmt *parse_struct(Parser *p) {
  Token *kw = expect(p, TK_STRUCT);
  Token *name = expect(p, TK_IDENT);
  Block *fields = parse_block(p);

  int n = fields->n;
  char **names = arena_alloc(p->arena, sizeof(char *) * (size_t)(n + 1));
  for (int i = 0; i < n; i++) {
    Stmt *s = fields->items[i];
    if (s->kind != S_EXPR || s->as.expr->kind != EX_VAR)
      fail(p, NULL, "struct fields must be plain names");
    names[i] = s->as.expr->as.s;
  }
  names[n] = NULL;

  char **params = arena_alloc(p->arena, sizeof(char *) * (size_t)(n + 1));
  params[0] = xstrdup("self");
  for (int i = 0; i < n; i++) params[i + 1] = names[i];

  Block *init_body = block_new(p->arena);
  for (int i = 0; i < n; i++) {
    Expr *base = expr_new(p->arena, EX_VAR, kw->line, kw->col);
    base->as.s = xstrdup("self");
    Expr *value = expr_new(p->arena, EX_VAR, kw->line, kw->col);
    value->as.s = names[i];
    Stmt *set = stmt_new(p->arena, S_SETATTR, kw->line, kw->col);
    set->as.setattr.base = base;
    set->as.setattr.name = names[i];
    set->as.setattr.value = value;
    block_add(init_body, set);
  }

  Stmt *init = stmt_new(p->arena, S_DEF, kw->line, kw->col);
  init->as.def.name = xstrdup("__init__");
  init->as.def.params = params;
  init->as.def.nparams = n + 1;
  init->as.def.body = init_body;
  init->as.def.fn_id = p->next_fn_id++;
  init->as.def.nslots = n + 1;

  Block *body = block_new(p->arena);
  block_add(body, init);
  Stmt *cls = stmt_new(p->arena, S_CLASS, kw->line, kw->col);
  cls->as.cls.name = xstrdup(name->text);
  cls->as.cls.bases = NULL;
  cls->as.cls.nbases = 0;
  cls->as.cls.body = body;
  return cls;
}

static Stmt *parse_enum(Parser *p) {
  Token *kw = expect(p, TK_ENUM);
  Token *name = expect(p, TK_IDENT);
  Block *variants = parse_block(p);

  int n = variants->n;
  char **names = arena_alloc(p->arena, sizeof(char *) * (size_t)(n + 1));
  for (int i = 0; i < n; i++) {
    Stmt *s = variants->items[i];
    if (s->kind != S_EXPR || s->as.expr->kind != EX_VAR)
      fail(p, NULL, "enum variants must be plain names");
    names[i] = s->as.expr->as.s;
  }
  names[n] = NULL;

  char **init_params = arena_alloc(p->arena, sizeof(char *) * 3);
  init_params[0] = xstrdup("self");
  init_params[1] = xstrdup("tag");
  init_params[2] = xstrdup("value");
  Block *init_body = block_new(p->arena);
  for (int i = 0; i < 2; i++) {
    const char *field = i ? "value" : "tag";
    Stmt *set = stmt_new(p->arena, S_SETATTR, kw->line, kw->col);
    set->as.setattr.base = synthetic_var(p, "self", kw->line, kw->col);
    set->as.setattr.name = xstrdup(field);
    set->as.setattr.value = synthetic_var(p, field, kw->line, kw->col);
    block_add(init_body, set);
  }

  Expr *valid = NULL;
  for (int i = 0; i < n; i++) {
    Expr *left = synthetic_var(p, "tag", kw->line, kw->col);
    Expr *right = expr_new(p->arena, EX_STR, kw->line, kw->col);
    right->as.s = names[i];
    Expr *cmp = expr_new(p->arena, EX_BIN, kw->line, kw->col);
    cmp->as.bin.op = OP_EQ;
    cmp->as.bin.left = left;
    cmp->as.bin.right = right;
    if (!valid) {
      valid = cmp;
    } else {
      Expr *or_expr = expr_new(p->arena, EX_BIN, kw->line, kw->col);
      or_expr->as.bin.op = OP_OR;
      or_expr->as.bin.left = valid;
      or_expr->as.bin.right = cmp;
      valid = or_expr;
    }
  }
  if (valid) {
    Expr **args = arena_alloc(p->arena, sizeof(Expr *));
    args[0] = valid;
    Expr *call = expr_new(p->arena, EX_CALL, kw->line, kw->col);
    call->as.call.callee = synthetic_var(p, "assert", kw->line, kw->col);
    call->as.call.args = args;
    call->as.call.argc = 1;
    Stmt *check = stmt_new(p->arena, S_EXPR, kw->line, kw->col);
    check->as.expr = call;
    block_add(init_body, check);
  }

  Stmt *init = stmt_new(p->arena, S_DEF, kw->line, kw->col);
  init->as.def.name = xstrdup("__init__");
  init->as.def.params = init_params;
  init->as.def.nparams = 3;
  init->as.def.body = init_body;
  init->as.def.fn_id = p->next_fn_id++;
  init->as.def.nslots = 3;

  Expr *cond = expr_new(p->arena, EX_BIN, kw->line, kw->col);
  cond->as.bin.op = OP_EQ;
  cond->as.bin.left = synthetic_attr(p, "self", "tag", kw->line, kw->col);
  cond->as.bin.right = synthetic_var(p, "tag", kw->line, kw->col);

  char **has_params = arena_alloc(p->arena, sizeof(char *) * 2);
  has_params[0] = xstrdup("self");
  has_params[1] = xstrdup("tag");
  Block *has_body = block_new(p->arena);
  Stmt *ret = stmt_new(p->arena, S_RETURN, kw->line, kw->col);
  ret->as.expr = cond ? cond : synthetic_var(p, "tag", kw->line, kw->col);
  block_add(has_body, ret);
  Stmt *has = stmt_new(p->arena, S_DEF, kw->line, kw->col);
  has->as.def.name = xstrdup("has");
  has->as.def.params = has_params;
  has->as.def.nparams = 2;
  has->as.def.body = has_body;
  has->as.def.fn_id = p->next_fn_id++;
  has->as.def.nslots = 2;

  Block *body = block_new(p->arena);
  block_add(body, init);
  block_add(body, has);
  Stmt *cls = stmt_new(p->arena, S_CLASS, kw->line, kw->col);
  cls->as.cls.name = xstrdup(name->text);
  cls->as.cls.bases = NULL;
  cls->as.cls.nbases = 0;
  cls->as.cls.body = body;
  return cls;
}

static Stmt *parse_if(Parser *p) {
  Token *kw = expect(p, TK_IF);
  Expr *cond = parse_expr(p, 0);
  Block *body = parse_block(p);
  Stmt *s = stmt_new(p->arena, S_IF, kw->line, kw->col);
  s->as.cond.cond = cond;
  s->as.cond.body = body;
  Elif *elifs = arena_alloc(p->arena, sizeof(Elif) * 8);
  int nelifs = 0;
  int cap = 8;
  while (at(p, TK_ELIF)) {
    advance(p);
    Expr *c = parse_expr(p, 0);
    Block *b = parse_block(p);
    if (nelifs == cap) {
      Elif *bigger = xmalloc(sizeof(Elif) * cap * 2);
      memcpy(bigger, elifs, sizeof(Elif) * nelifs);
      elifs = bigger;
      cap *= 2;
    }
    elifs[nelifs].cond = c;
    elifs[nelifs].body = b;
    nelifs++;
  }
  Block *otherwise = NULL;
  if (eat(p, TK_ELSE)) otherwise = parse_block(p);
  s->as.cond.elifs = elifs;
  s->as.cond.nelifs = nelifs;
  s->as.cond.otherwise = otherwise;
  return s;
}

static Stmt *parse_while(Parser *p) {
  Token *kw = expect(p, TK_WHILE);
  Expr *cond = parse_expr(p, 0);
  Block *body = parse_block(p);
  Stmt *s = stmt_new(p->arena, S_WHILE, kw->line, kw->col);
  s->as.loop.cond = cond;
  s->as.loop.body = body;
  return s;
}

static Stmt *parse_for(Parser *p) {
  Token *kw = expect(p, TK_FOR);
  Token *name = expect(p, TK_IDENT);
  expect(p, TK_IN);
  Expr *iter = parse_expr(p, 0);
  Block *body = parse_block(p);
  Stmt *s = stmt_new(p->arena, S_FOR, kw->line, kw->col);
  s->as.forloop.var = xstrdup(name->text);
  s->as.forloop.iter = iter;
  s->as.forloop.body = body;
  s->as.forloop.slot = -1;
  s->as.forloop.cell = -1;
  return s;
}

static Stmt *parse_cfor(Parser *p) {
  Token *kw = expect(p, TK_FOR);
  expect(p, TK_LPAREN);
  Stmt *init = parse_simple(p);
  expect(p, TK_SEMICOLON);
  Expr *cond = parse_expr(p, 0);
  expect(p, TK_SEMICOLON);
  Stmt *step = parse_simple(p);
  expect(p, TK_RPAREN);
  Block *body = parse_block(p);
  block_add(body, step);

  Stmt *loop = stmt_new(p->arena, S_WHILE, kw->line, kw->col);
  loop->as.loop.cond = cond;
  loop->as.loop.body = body;

  Block *outer = block_new(p->arena);
  block_add(outer, init);
  block_add(outer, loop);
  Stmt *s = stmt_new(p->arena, S_BLOCK, kw->line, kw->col);
  s->as.block = outer;
  return s;
}

static Stmt *parse_return(Parser *p) {
  Token *kw = expect(p, TK_RETURN);
  Stmt *s = stmt_new(p->arena, S_RETURN, kw->line, kw->col);
  if (!at(p, TK_NEWLINE) && !at(p, TK_DEDENT) && !at(p, TK_EOF)) {
    s->as.expr = parse_expr(p, 0);
  } else {
    s->as.expr = NULL;
  }
  return s;
}

static Stmt *parse_import(Parser *p) {
  Token *kw = expect(p, TK_IMPORT);
  Token *name = expect(p, TK_IDENT);
  Stmt *s = stmt_new(p->arena, S_IMPORT, kw->line, kw->col);
  s->as.import.module = xstrdup(name->text);
  char **names = arena_alloc(p->arena, sizeof(char *) * 8);
  char **aliases = arena_alloc(p->arena, sizeof(char *) * 8);
  names[0] = xstrdup(name->text);
  aliases[0] = xstrdup(name->text);
  if (eat(p, TK_AS)) aliases[0] = xstrdup(expect(p, TK_IDENT)->text);
  s->as.import.names = names;
  s->as.import.aliases = aliases;
  s->as.import.nnames = 1;
  s->as.import.star = 0;
  s->as.import.bind_module = 1;
  return s;
}

static Stmt *parse_from(Parser *p) {
  Token *kw = expect(p, TK_FROM);
  Token *module = expect(p, TK_IDENT);
  expect(p, TK_IMPORT);
  Stmt *s = stmt_new(p->arena, S_IMPORT, kw->line, kw->col);
  s->as.import.module = xstrdup(module->text);
  int cap = 16;
  char **names = xmalloc(sizeof(char *) * (size_t)cap);
  char **aliases = xmalloc(sizeof(char *) * (size_t)cap);
  int n = 0;
  if (eat(p, TK_STAR)) {
    s->as.import.star = 1;
  } else {
    for (;;) {
      Token *name = expect(p, TK_IDENT);
      if (n == cap) {
        names = xrealloc(names, sizeof(char *) * (size_t)cap * 2);
        aliases = xrealloc(aliases, sizeof(char *) * (size_t)cap * 2);
        cap *= 2;
      }
      names[n] = xstrdup(name->text);
      aliases[n] = xstrdup(name->text);
      if (eat(p, TK_AS)) aliases[n] = xstrdup(expect(p, TK_IDENT)->text);
      n++;
      if (!eat(p, TK_COMMA)) break;
    }
  }
  s->as.import.names = names;
  s->as.import.aliases = aliases;
  s->as.import.nnames = n;
  return s;
}

static Expr *clone_target(Parser *p, Expr *e) {
  if (e->kind == EX_VAR) {
    Expr *copy = expr_new(p->arena, EX_VAR, e->line, e->col);
    copy->as.s = e->as.s;
    return copy;
  }
  if (e->kind == EX_ATTR) {
    Expr *copy = expr_new(p->arena, EX_ATTR, e->line, e->col);
    copy->as.attr.base = e->as.attr.base;
    copy->as.attr.name = e->as.attr.name;
    return copy;
  }
  if (e->kind == EX_INDEX) {
    Expr *copy = expr_new(p->arena, EX_INDEX, e->line, e->col);
    copy->as.index.base = e->as.index.base;
    copy->as.index.index = e->as.index.index;
    return copy;
  }
  fail(p, NULL, "invalid assignment target");
  return NULL;
}

static Stmt *parse_simple(Parser *p) {
  Token *start = cur(p);

  if (peek(p) == TK_IDENT && p->toks[p->pos + 1].kind == TK_COMMA) {
    int cap = 16;
    char **names = xmalloc(sizeof(char *) * (size_t)cap);
    int n = 0;
    while (peek(p) == TK_IDENT) {
      if (n == cap) {
        names = xrealloc(names, sizeof(char *) * (size_t)cap * 2);
        cap *= 2;
      }
      names[n++] = xstrdup(advance(p)->text);
      if (!eat(p, TK_COMMA)) break;
    }
    if (n < 2 || !eat(p, TK_ASSIGN)) fail(p, start, "invalid unpacking target");
    Expr *rhs = parse_expr(p, 0);
    Block *b = block_new(p->arena);
    for (int i = 0; i < n; i++) {
      Expr *idx = expr_new(p->arena, EX_INT, start->line, start->col);
      idx->as.i = i;
      Expr *get = expr_new(p->arena, EX_INDEX, start->line, start->col);
      get->as.index.base = clone_expr(p, rhs);
      get->as.index.index = idx;
      Stmt *s = stmt_new(p->arena, S_ASSIGN, start->line, start->col);
      s->as.assign.name = names[i];
      s->as.assign.value = get;
      s->as.assign.slot = -1;
      s->as.assign.cell = -1;
      block_add(b, s);
    }
    Stmt *out = stmt_new(p->arena, S_BLOCK, start->line, start->col);
    out->as.block = b;
    return out;
  }

  Expr *e = parse_expr(p, 0);

  if (e->kind == EX_VAR &&
      (!strcmp(e->as.s, "puts") || !strcmp(e->as.s, "print") || !strcmp(e->as.s, "p")) &&
      !at(p, TK_LPAREN) &&
      (peek(p) == TK_STRING || peek(p) == TK_NUMBER || peek(p) == TK_FLOAT ||
       peek(p) == TK_IDENT || peek(p) == TK_TRUE || peek(p) == TK_FALSE ||
       peek(p) == TK_NONE)) {
    Expr *arg = parse_expr(p, 0);
    Expr **args = arena_alloc(p->arena, sizeof(Expr *));
    args[0] = arg;
    Expr *call = expr_new(p->arena, EX_CALL, start->line, start->col);
    call->as.call.callee = e;
    call->as.call.args = args;
    call->as.call.argc = 1;
    e = call;
  }

  if (peek(p) == TK_COLON && e->kind == EX_VAR) {
    advance(p);
    skip_annotation(p, TK_ASSIGN, TK_NEWLINE);
    if (!at(p, TK_ASSIGN)) skip_annotation(p, TK_DEDENT, TK_EOF);
    if (eat(p, TK_ASSIGN)) {
      Expr *value = parse_expr(p, 0);
      Stmt *s = stmt_new(p->arena, S_ASSIGN, start->line, start->col);
      s->as.assign.name = xstrdup(e->as.s);
      s->as.assign.value = value;
      s->as.assign.slot = -1;
      s->as.assign.cell = -1;
      return s;
    }
    return stmt_new(p->arena, S_PASS, start->line, start->col);
  }
  BinOp cop = OP_ADD;
  int compound = 1;
  int increment = 0;
  switch (peek(p)) {
    case TK_PLUSEQ: cop = OP_ADD; break;
    case TK_MINUSEQ: cop = OP_SUB; break;
    case TK_STAREQ: cop = OP_MUL; break;
    case TK_SLASHEQ: cop = OP_DIV; break;
    case TK_FLOOREQ: cop = OP_FLOORDIV; break;
    case TK_MODEQ: cop = OP_MOD; break;
    case TK_POWEREQ: cop = OP_POW; break;
    case TK_ORASSIGN: cop = OP_OR; break;
    case TK_PLUSPLUS: cop = OP_ADD; increment = 1; break;
    case TK_MINUSMINUS: cop = OP_SUB; increment = 1; break;
    default: compound = 0; break;
  }
  if (compound) {
    advance(p);
    Expr *rhs;
    if (increment) {
      rhs = expr_new(p->arena, EX_INT, start->line, start->col);
      rhs->as.i = 1;
    } else {
      rhs = parse_expr(p, 0);
    }
    Expr *lhs = clone_target(p, e);
    Expr *bin = expr_new(p->arena, EX_BIN, start->line, start->col);
    bin->as.bin.op = cop;
    bin->as.bin.left = lhs;
    bin->as.bin.right = rhs;
    Expr *value = bin;
    if (e->kind == EX_VAR) {
      Stmt *s = stmt_new(p->arena, S_ASSIGN, start->line, start->col);
      s->as.assign.name = xstrdup(e->as.s);
      s->as.assign.value = value;
      s->as.assign.slot = -1;
      s->as.assign.cell = -1;
      return s;
    }
    if (e->kind == EX_INDEX) {
      Stmt *s = stmt_new(p->arena, S_SETITEM, start->line, start->col);
      s->as.setitem.base = e->as.index.base;
      s->as.setitem.index = e->as.index.index;
      s->as.setitem.value = value;
      return s;
    }
    Stmt *s = stmt_new(p->arena, S_SETATTR, start->line, start->col);
    s->as.setattr.base = e->as.attr.base;
    s->as.setattr.name = xstrdup(e->as.attr.name);
    s->as.setattr.value = value;
    return s;
  }
  if (eat(p, TK_ASSIGN)) {
    Expr *value = parse_expr(p, 0);
    if (e->kind == EX_VAR) {
      Stmt *s = stmt_new(p->arena, S_ASSIGN, start->line, start->col);
      s->as.assign.name = xstrdup(e->as.s);
      s->as.assign.value = value;
      s->as.assign.slot = -1;
      s->as.assign.cell = -1;
      return s;
    }
    if (e->kind == EX_ATTR) {
      Stmt *s = stmt_new(p->arena, S_SETATTR, start->line, start->col);
      s->as.setattr.base = e->as.attr.base;
      s->as.setattr.name = xstrdup(e->as.attr.name);
      s->as.setattr.value = value;
      return s;
    }
    if (e->kind == EX_INDEX) {
      Stmt *s = stmt_new(p->arena, S_SETITEM, start->line, start->col);
      s->as.setitem.base = e->as.index.base;
      s->as.setitem.index = e->as.index.index;
      s->as.setitem.value = value;
      return s;
    }
    fail(p, start, "invalid assignment target");
  }
  Stmt *s = stmt_new(p->arena, S_EXPR, start->line, start->col);
  s->as.expr = e;
  return s;
}

static Stmt *parse_stmt(Parser *p) {
  switch (peek(p)) {
    case TK_PUBLIC:
    case TK_PRIVATE:
    case TK_FINAL:
    case TK_STATIC:
      advance(p);
      return parse_stmt(p);
    case TK_DEF: return parse_def(p);
    case TK_CLASS: return parse_class(p);
    case TK_STRUCT: return parse_struct(p);
    case TK_ENUM: return parse_enum(p);
    case TK_IF: return parse_if(p);
    case TK_UNLESS: return parse_unless(p);
    case TK_UNTIL: return parse_until(p);
    case TK_REQUIRE: return parse_require(p);
    case TK_END: {
      Token *t = advance(p);
      return stmt_new(p->arena, S_PASS, t->line, t->col);
    }
    case TK_WHILE: return parse_while(p);
    case TK_FOR:
      if (p->toks[p->pos + 1].kind == TK_LPAREN) return parse_cfor(p);
      return parse_for(p);
    case TK_RETURN: return parse_return(p);
    case TK_IMPORT: return parse_import(p);
    case TK_FROM: return parse_from(p);
    case TK_BREAK: {
      Token *t = advance(p);
      return stmt_new(p->arena, S_BREAK, t->line, t->col);
    }
    case TK_CONTINUE: {
      Token *t = advance(p);
      return stmt_new(p->arena, S_CONTINUE, t->line, t->col);
    }
    case TK_PASS: {
      Token *t = advance(p);
      return stmt_new(p->arena, S_PASS, t->line, t->col);
    }
    default: return parse_simple(p);
  }
}

void parser_report(const Parser *p, const char *path) {
  if (!p->error) return;
  fprintf(stderr, "%s:%d:%d: %s\n", path, p->error_line, p->error_col, p->error);
  if (!p->src) return;
  int line = 1;
  const char *start = p->src;
  while (start && *start && line < p->error_line) {
    if (*start == '\n') line++;
    start++;
  }
  if (!start || !*start) return;
  const char *end = start;
  while (*end && *end != '\n') end++;
  size_t width = (size_t)(end - start);
  fputs("  | ", stderr);
  fwrite(start, 1, width, stderr);
  fputc('\n', stderr);
  fputs("  | ", stderr);
  int col = p->error_col > 0 ? p->error_col : 1;
  for (int i = 1; i < col; i++) fputc(' ', stderr);
  fputs("^\n", stderr);
}

int parse(Parser *p, const char *src, Arena *arena, Program **out) {
  memset(p, 0, sizeof(*p));
  p->src = src;
  p->arena = arena;
  p->next_fn_id = 0;
  if (!lex(&p->lx, src)) {
    p->error = p->lx.error;
    p->error_line = p->lx.error_line;
    p->error_col = p->lx.error_col;
    return 0;
  }
  p->toks = p->lx.items;
  p->n = (int)p->lx.len;
  if (setjmp(p->error_jmp)) return 0;
  Block *body = block_new(arena);
  skip_newlines(p);
  while (!at(p, TK_EOF)) {
    Stmt *s = parse_stmt(p);
    block_add(body, s);
    eat(p, TK_NEWLINE);
    skip_newlines(p);
  }
  *out = program_new(arena, body);
  return 1;
}
