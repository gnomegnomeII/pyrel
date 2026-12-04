#include "irgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "codegen.h"

enum {
  T_OTHER = 0,
  T_INT = 1,
  T_BOOL = 2
};

static IrEntry *by_name(IrSet *s, const char *name) {
  for (int i = 0; i < s->n; i++)
    if (!strcmp(s->e[i].name, name)) return &s->e[i];
  return NULL;
}

static int texpr(Expr *e, IrSet *s);

static int tcall(Expr *e, IrSet *s) {
  if (e->as.call.callee->kind != EX_VAR) return T_OTHER;
  IrEntry *f = by_name(s, e->as.call.callee->as.s);
  if (!f || !f->ok) return T_OTHER;
  if (f->nparams != e->as.call.argc) return T_OTHER;
  for (int i = 0; i < e->as.call.argc; i++)
    if (texpr(e->as.call.args[i], s) != T_INT) return T_OTHER;
  return T_INT;
}

static int texpr(Expr *e, IrSet *s) {
  if (!e) return T_OTHER;
  switch (e->kind) {
    case EX_INT:
      return T_INT;
    case EX_BOOL:
      return T_BOOL;
    case EX_VAR:
      return e->slot >= 0 ? T_INT : T_OTHER;
    case EX_UN:
      if (e->as.un.op == UN_NOT) {
        int t = texpr(e->as.un.value, s);
        return (t == T_INT || t == T_BOOL) ? T_BOOL : T_OTHER;
      }
      return texpr(e->as.un.value, s) == T_INT ? T_INT : T_OTHER;
    case EX_BIN: {
      int op = e->as.bin.op;
      int l = texpr(e->as.bin.left, s);
      int r = texpr(e->as.bin.right, s);
      if (l != T_INT || r != T_INT) return T_OTHER;
      switch (op) {
        case OP_ADD:
        case OP_SUB:
        case OP_MUL:
        case OP_DIV:
        case OP_MOD:
        case OP_BITOR:
        case OP_BITXOR:
        case OP_BITAND:
        case OP_SHL:
        case OP_SHR:
        case OP_AND:
        case OP_OR:
          return T_INT;
        case OP_EQ:
        case OP_NE:
        case OP_LT:
        case OP_LE:
        case OP_GT:
        case OP_GE:
          return T_BOOL;
        default:
          return T_OTHER;
      }
    }
    case EX_CALL:
      return tcall(e, s);
    default:
      return T_OTHER;
  }
}

static int stmt_ok(Stmt *x, IrSet *s);
static int block_ok(Block *b, IrSet *s);

static int stmt_ok(Stmt *x, IrSet *s) {
  switch (x->kind) {
    case S_EXPR:
      return texpr(x->as.expr, s) != T_OTHER;
    case S_ASSIGN:
      return x->as.assign.slot >= 0 && texpr(x->as.assign.value, s) == T_INT;
    case S_IF: {
      if (texpr(x->as.cond.cond, s) == T_OTHER) return 0;
      if (!block_ok(x->as.cond.body, s)) return 0;
      for (int i = 0; i < x->as.cond.nelifs; i++) {
        if (texpr(x->as.cond.elifs[i].cond, s) == T_OTHER) return 0;
        if (!block_ok(x->as.cond.elifs[i].body, s)) return 0;
      }
      if (x->as.cond.otherwise && !block_ok(x->as.cond.otherwise, s)) return 0;
      return 1;
    }
    case S_WHILE:
      return texpr(x->as.loop.cond, s) != T_OTHER && block_ok(x->as.loop.body, s);
    case S_RETURN:
      return x->as.expr && texpr(x->as.expr, s) == T_INT;
    case S_BREAK:
    case S_CONTINUE:
    case S_PASS:
      return 1;
    default:
      return 0;
  }
}

static int block_ok(Block *b, IrSet *s) {
  for (int i = 0; i < b->n; i++)
    if (!stmt_ok(b->items[i], s)) return 0;
  return 1;
}

static void slot_scan_expr(Expr *e, int *uses, int *writes) {
  if (!e) return;
  switch (e->kind) {
    case EX_VAR:
      if (e->slot >= 0 && e->slot < PYREL_MAX_SLOTS) uses[e->slot]++;
      break;
    case EX_BIN:
      slot_scan_expr(e->as.bin.left, uses, writes);
      slot_scan_expr(e->as.bin.right, uses, writes);
      break;
    case EX_UN:
      slot_scan_expr(e->as.un.value, uses, writes);
      break;
    case EX_CALL:
      slot_scan_expr(e->as.call.callee, uses, writes);
      for (int i = 0; i < e->as.call.argc; i++)
        slot_scan_expr(e->as.call.args[i], uses, writes);
      break;
    case EX_INDEX:
      slot_scan_expr(e->as.index.base, uses, writes);
      slot_scan_expr(e->as.index.index, uses, writes);
      break;
    case EX_LIST:
      for (int i = 0; i < e->as.list.n; i++)
        slot_scan_expr(e->as.list.items[i], uses, writes);
      break;
    case EX_ATTR:
      slot_scan_expr(e->as.attr.base, uses, writes);
      break;
    case EX_DICT:
      for (int i = 0; i < e->as.dict.n; i++) {
        slot_scan_expr(e->as.dict.keys[i], uses, writes);
        slot_scan_expr(e->as.dict.values[i], uses, writes);
      }
      break;
    case EX_SLICE:
      slot_scan_expr(e->as.slice.base, uses, writes);
      slot_scan_expr(e->as.slice.start, uses, writes);
      slot_scan_expr(e->as.slice.end, uses, writes);
      break;
    default:
      break;
  }
}

static void slot_scan_stmt(Stmt *x, int *uses, int *writes);

static void slot_scan_block(Block *b, int *uses, int *writes) {
  for (int i = 0; i < b->n; i++) slot_scan_stmt(b->items[i], uses, writes);
}

static void slot_scan_stmt(Stmt *x, int *uses, int *writes) {
  switch (x->kind) {
    case S_EXPR:
      slot_scan_expr(x->as.expr, uses, writes);
      break;
    case S_ASSIGN:
      if (x->as.assign.slot >= 0 && x->as.assign.slot < PYREL_MAX_SLOTS)
        writes[x->as.assign.slot]++;
      slot_scan_expr(x->as.assign.value, uses, writes);
      break;
    case S_IF:
      slot_scan_expr(x->as.cond.cond, uses, writes);
      slot_scan_block(x->as.cond.body, uses, writes);
      for (int i = 0; i < x->as.cond.nelifs; i++) {
        slot_scan_expr(x->as.cond.elifs[i].cond, uses, writes);
        slot_scan_block(x->as.cond.elifs[i].body, uses, writes);
      }
      if (x->as.cond.otherwise) slot_scan_block(x->as.cond.otherwise, uses, writes);
      break;
    case S_WHILE:
      slot_scan_expr(x->as.loop.cond, uses, writes);
      slot_scan_block(x->as.loop.body, uses, writes);
      break;
    case S_FOR:
      if (x->as.forloop.slot >= 0 && x->as.forloop.slot < PYREL_MAX_SLOTS)
        writes[x->as.forloop.slot]++;
      slot_scan_expr(x->as.forloop.iter, uses, writes);
      slot_scan_block(x->as.forloop.body, uses, writes);
      break;
    case S_RETURN:
      slot_scan_expr(x->as.expr, uses, writes);
      break;
    default:
      break;
  }
}

static int expr_calls_name(Expr *e, const char *name, int argc) {
  if (!e) return 0;
  switch (e->kind) {
    case EX_CALL:
      if (e->as.call.callee->kind == EX_VAR && !strcmp(e->as.call.callee->as.s, name) &&
          e->as.call.argc == argc)
        return 1;
      if (expr_calls_name(e->as.call.callee, name, argc)) return 1;
      for (int i = 0; i < e->as.call.argc; i++)
        if (expr_calls_name(e->as.call.args[i], name, argc)) return 1;
      return 0;
    case EX_BIN:
      return expr_calls_name(e->as.bin.left, name, argc) ||
             expr_calls_name(e->as.bin.right, name, argc);
    case EX_UN:
      return expr_calls_name(e->as.un.value, name, argc);
    case EX_INDEX:
      return expr_calls_name(e->as.index.base, name, argc) ||
             expr_calls_name(e->as.index.index, name, argc);
    case EX_LIST:
      for (int i = 0; i < e->as.list.n; i++)
        if (expr_calls_name(e->as.list.items[i], name, argc)) return 1;
      return 0;
    case EX_ATTR:
      return expr_calls_name(e->as.attr.base, name, argc);
    case EX_DICT:
      for (int i = 0; i < e->as.dict.n; i++)
        if (expr_calls_name(e->as.dict.keys[i], name, argc) ||
            expr_calls_name(e->as.dict.values[i], name, argc))
          return 1;
      return 0;
    case EX_SLICE:
      return expr_calls_name(e->as.slice.base, name, argc) ||
             expr_calls_name(e->as.slice.start, name, argc) ||
             expr_calls_name(e->as.slice.end, name, argc);
    default:
      return 0;
  }
}

static int stmt_calls_name(Stmt *x, const char *name, int argc);

static int block_calls_name(Block *b, const char *name, int argc) {
  for (int i = 0; i < b->n; i++)
    if (stmt_calls_name(b->items[i], name, argc)) return 1;
  return 0;
}

static int stmt_calls_name(Stmt *x, const char *name, int argc) {
  switch (x->kind) {
    case S_EXPR:
      return expr_calls_name(x->as.expr, name, argc);
    case S_ASSIGN:
      return expr_calls_name(x->as.assign.value, name, argc);
    case S_IF:
      if (expr_calls_name(x->as.cond.cond, name, argc)) return 1;
      if (block_calls_name(x->as.cond.body, name, argc)) return 1;
      for (int i = 0; i < x->as.cond.nelifs; i++) {
        if (expr_calls_name(x->as.cond.elifs[i].cond, name, argc)) return 1;
        if (block_calls_name(x->as.cond.elifs[i].body, name, argc)) return 1;
      }
      return x->as.cond.otherwise ? block_calls_name(x->as.cond.otherwise, name, argc) : 0;
    case S_WHILE:
      return expr_calls_name(x->as.loop.cond, name, argc) ||
             block_calls_name(x->as.loop.body, name, argc);
    case S_FOR:
      return expr_calls_name(x->as.forloop.iter, name, argc) ||
             block_calls_name(x->as.forloop.body, name, argc);
    case S_RETURN:
      return expr_calls_name(x->as.expr, name, argc);
    default:
      return 0;
  }
}

typedef struct LoopCtx {
  IrBlockId brk;
  IrBlockId cont;
  uint32_t slots[PYREL_MAX_SLOTS];
  int nslots;
  struct LoopCtx *parent;
} LoopCtx;

typedef struct {
  IrFunc *f;
  IrSet *set;
  int nslots;
  IrVal cur[PYREL_MAX_SLOTS];
  IrBlockId b;
  int ended;
  int ok;
  LoopCtx *loop;
} Gen;

static IrVal need(Gen *g, int slot) {
  if (slot < 0 || slot >= PYREL_MAX_SLOTS) {
    g->ok = 0;
    return ir_const(g->f, 0, 0);
  }
  if (g->cur[slot] == IR_NONE) g->cur[slot] = ir_const(g->f, 0, 0);
  return g->cur[slot];
}

static IrVal gen_expr(Gen *g, Expr *e);
static void gen_block(Gen *g, Block *b);

static void written_block(Block *b, uint8_t *set);

static void written_stmt(Stmt *x, uint8_t *set) {
  switch (x->kind) {
    case S_ASSIGN:
      if (x->as.assign.slot >= 0 && x->as.assign.slot < PYREL_MAX_SLOTS)
        set[x->as.assign.slot] = 1;
      break;
    case S_IF:
      written_block(x->as.cond.body, set);
      for (int i = 0; i < x->as.cond.nelifs; i++) written_block(x->as.cond.elifs[i].body, set);
      if (x->as.cond.otherwise) written_block(x->as.cond.otherwise, set);
      break;
    case S_WHILE:
      written_block(x->as.loop.body, set);
      break;
    case S_FOR:
      if (x->as.forloop.slot >= 0 && x->as.forloop.slot < PYREL_MAX_SLOTS)
        set[x->as.forloop.slot] = 1;
      written_block(x->as.forloop.body, set);
      break;
    default:
      break;
  }
}

static void written_block(Block *b, uint8_t *set) {
  for (int i = 0; i < b->n; i++) written_stmt(b->items[i], set);
}

static IrVal gen_short_circuit(Gen *g, Expr *e) {
  IrFunc *f = g->f;
  int is_or = e->as.bin.op == OP_OR;
  IrVal l = gen_expr(g, e->as.bin.left);
  if (g->ended || !g->ok) return l;
  IrBlockId rhs = ir_block_new(f, 0);
  IrBlockId join = ir_block_new(f, 1);
  IrVal rp = ir_param_val(f, join, 0);
  IrVal la[1];
  la[0] = l;
  if (is_or) ir_br(f, g->b, l, join, la, 1, rhs, NULL, 0);
  else ir_br(f, g->b, l, rhs, NULL, 0, join, la, 1);
  g->b = rhs;
  g->ended = 0;
  IrVal r = gen_expr(g, e->as.bin.right);
  if (!g->ended) ir_jmp(f, g->b, join, &r, 1);
  g->b = join;
  g->ended = 0;
  return rp;
}

static IrOp bin_op(int op, int *ok) {
  *ok = 1;
  switch (op) {
    case OP_ADD: return IR_ADD;
    case OP_SUB: return IR_SUB;
    case OP_MUL: return IR_MUL;
    case OP_DIV: return IR_DIV;
    case OP_MOD: return IR_MOD;
    case OP_BITOR: return IR_OR;
    case OP_BITXOR: return IR_XOR;
    case OP_BITAND: return IR_AND;
    case OP_SHL: return IR_SHL;
    case OP_SHR: return IR_SHR;
    default:
      *ok = 0;
      return IR_ADD;
  }
}

static IrCc cmp_cc(int op, int *ok) {
  *ok = 1;
  switch (op) {
    case OP_EQ: return IR_CC_EQ;
    case OP_NE: return IR_CC_NE;
    case OP_LT: return IR_CC_LT;
    case OP_LE: return IR_CC_LE;
    case OP_GT: return IR_CC_GT;
    case OP_GE: return IR_CC_GE;
    default:
      *ok = 0;
      return IR_CC_EQ;
  }
}

static IrVal gen_expr(Gen *g, Expr *e) {
  if (!e) {
    g->ok = 0;
    return ir_const(g->f, g->b, 0);
  }
  switch (e->kind) {
    case EX_INT:
      return ir_const(g->f, g->b, e->as.i);
    case EX_BOOL:
      return ir_const(g->f, g->b, e->as.b ? 1 : 0);
    case EX_VAR:
      if (e->slot < 0) {
        g->ok = 0;
        return ir_const(g->f, g->b, 0);
      }
      return need(g, e->slot);
    case EX_UN:
      if (e->as.un.op == UN_NOT) {
        IrVal v = gen_expr(g, e->as.un.value);
        IrVal one = ir_const(g->f, g->b, 1);
        return ir_emit2(g->f, g->b, IR_XOR, v, one);
      }
      if (e->as.un.op == UN_NEG)
        return ir_emit(g->f, g->b, IR_NEG, gen_expr(g, e->as.un.value), IR_NONE, 0);
      return ir_emit(g->f, g->b, IR_NOT, gen_expr(g, e->as.un.value), IR_NONE, 0);
    case EX_BIN: {
      int op = e->as.bin.op;
      if (op == OP_AND || op == OP_OR) return gen_short_circuit(g, e);
      int cok = 0;
      IrCc cc = cmp_cc(op, &cok);
      if (cok) {
        IrVal a = gen_expr(g, e->as.bin.left);
        IrVal b = gen_expr(g, e->as.bin.right);
        return ir_cmp(g->f, g->b, cc, a, b);
      }
      IrOp iop = bin_op(op, &cok);
      if (!cok) {
        g->ok = 0;
        return ir_const(g->f, g->b, 0);
      }
      IrVal a = gen_expr(g, e->as.bin.left);
      IrVal b = gen_expr(g, e->as.bin.right);
      return ir_emit2(g->f, g->b, iop, a, b);
    }
    case EX_CALL: {
      IrEntry *callee = NULL;
      if (e->as.call.callee->kind == EX_VAR) callee = by_name(g->set, e->as.call.callee->as.s);
      if (e->as.call.argc > 4) {
        g->ok = 0;
        return ir_const(g->f, g->b, 0);
      }
      IrVal args[4];
      for (int i = 0; i < e->as.call.argc; i++) args[i] = gen_expr(g, e->as.call.args[i]);
      return ir_call(g->f, g->b, callee ? callee->fn_id : -1, args, e->as.call.argc);
    }
    default:
      g->ok = 0;
      return ir_const(g->f, g->b, 0);
  }
}

static void jump_slots(Gen *g, IrBlockId target, uint32_t *slots, int n) {
  IrVal args[PYREL_MAX_SLOTS];
  for (int i = 0; i < n; i++) args[i] = need(g, (int)slots[i]);
  ir_jmp(g->f, g->b, target, args, n);
}

static void gen_if(Gen *g, IfData *d) {
  IrFunc *f = g->f;
  uint8_t set[PYREL_MAX_SLOTS];
  memset(set, 0, sizeof(set));
  written_block(d->body, set);
  for (int i = 0; i < d->nelifs; i++) written_block(d->elifs[i].body, set);
  if (d->otherwise) written_block(d->otherwise, set);

  uint32_t slots[PYREL_MAX_SLOTS];
  int nset = 0;
  for (int i = 0; i < g->nslots && i < PYREL_MAX_SLOTS; i++)
    if (set[i]) slots[nset++] = (uint32_t)i;

  IrVal incoming[PYREL_MAX_SLOTS];
  for (int i = 0; i < nset; i++) incoming[i] = need(g, (int)slots[i]);

  IrBlockId join = ir_block_new(f, (uint32_t)nset);
  IrBlockId thenb = ir_block_new(f, (uint32_t)nset);
  IrBlockId elseb = ir_block_new(f, (uint32_t)nset);

  IrVal cond = gen_expr(g, d->cond);
  if (g->ended) return;
  ir_br(f, g->b, cond, thenb, incoming, nset, elseb, incoming, nset);

  g->b = thenb;
  g->ended = 0;
  for (int i = 0; i < nset; i++)
    g->cur[slots[i]] = ir_param_val(f, thenb, (uint32_t)i);
  gen_block(g, d->body);
  if (!g->ended) jump_slots(g, join, slots, nset);

  IrBlockId else_cur = elseb;
  for (int i = 0; i < d->nelifs; i++) {
    g->b = else_cur;
    g->ended = 0;
    for (int k = 0; k < nset; k++)
      g->cur[slots[k]] = ir_param_val(f, else_cur, (uint32_t)k);
    IrVal c = gen_expr(g, d->elifs[i].cond);
    if (g->ended) return;
    IrBlockId then_i = ir_block_new(f, (uint32_t)nset);
    IrBlockId next = ir_block_new(f, (uint32_t)nset);
    IrVal now[PYREL_MAX_SLOTS];
    for (int k = 0; k < nset; k++) now[k] = need(g, (int)slots[k]);
    ir_br(f, g->b, c, then_i, now, nset, next, now, nset);
    g->b = then_i;
    g->ended = 0;
    for (int k = 0; k < nset; k++)
      g->cur[slots[k]] = ir_param_val(f, then_i, (uint32_t)k);
    gen_block(g, d->elifs[i].body);
    if (!g->ended) jump_slots(g, join, slots, nset);
    else_cur = next;
  }

  g->b = else_cur;
  g->ended = 0;
  for (int k = 0; k < nset; k++)
    g->cur[slots[k]] = ir_param_val(f, else_cur, (uint32_t)k);
  if (d->otherwise) gen_block(g, d->otherwise);
  if (!g->ended) jump_slots(g, join, slots, nset);

  g->b = join;
  g->ended = 0;
  for (int k = 0; k < nset; k++)
    g->cur[slots[k]] = ir_param_val(f, join, (uint32_t)k);
}

static void gen_while(Gen *g, LoopData *d) {
  IrFunc *f = g->f;
  uint8_t set[PYREL_MAX_SLOTS];
  memset(set, 0, sizeof(set));
  written_block(d->body, set);
  uint32_t slots[PYREL_MAX_SLOTS];
  int nset = 0;
  for (int i = 0; i < g->nslots && i < PYREL_MAX_SLOTS; i++)
    if (set[i]) slots[nset++] = (uint32_t)i;

  IrVal incoming[PYREL_MAX_SLOTS];
  for (int i = 0; i < nset; i++) incoming[i] = need(g, (int)slots[i]);

  IrBlockId header = ir_block_new(f, (uint32_t)nset);
  IrBlockId exitb = ir_block_new(f, (uint32_t)nset);
  ir_jmp(f, g->b, header, incoming, nset);

  g->b = header;
  g->ended = 0;
  for (int i = 0; i < nset; i++)
    g->cur[slots[i]] = ir_param_val(f, header, (uint32_t)i);
  IrVal cond = gen_expr(g, d->cond);
  if (g->ended) return;
  IrVal now[PYREL_MAX_SLOTS];
  for (int i = 0; i < nset; i++) now[i] = need(g, (int)slots[i]);
  IrBlockId bodyb = ir_block_new(f, (uint32_t)nset);
  ir_br(f, g->b, cond, bodyb, now, nset, exitb, now, nset);

  LoopCtx ctx;
  ctx.brk = exitb;
  ctx.cont = header;
  ctx.nslots = nset;
  for (int i = 0; i < nset; i++) ctx.slots[i] = slots[i];
  ctx.parent = g->loop;

  g->b = bodyb;
  g->ended = 0;
  for (int i = 0; i < nset; i++)
    g->cur[slots[i]] = ir_param_val(f, bodyb, (uint32_t)i);
  g->loop = &ctx;
  gen_block(g, d->body);
  g->loop = ctx.parent;
  if (!g->ended) jump_slots(g, header, slots, nset);

  g->b = exitb;
  g->ended = 0;
  for (int i = 0; i < nset; i++)
    g->cur[slots[i]] = ir_param_val(f, exitb, (uint32_t)i);
}

static void gen_stmt(Gen *g, Stmt *x) {
  if (g->ended) return;
  switch (x->kind) {
    case S_EXPR:
      gen_expr(g, x->as.expr);
      break;
    case S_ASSIGN:
      if (x->as.assign.slot < 0 || x->as.assign.slot >= PYREL_MAX_SLOTS) {
        g->ok = 0;
        break;
      }
      g->cur[x->as.assign.slot] = gen_expr(g, x->as.assign.value);
      break;
    case S_IF:
      gen_if(g, &x->as.cond);
      break;
    case S_WHILE:
      gen_while(g, &x->as.loop);
      break;
    case S_RETURN: {
      IrVal v = x->as.expr ? gen_expr(g, x->as.expr) : ir_const(g->f, g->b, 0);
      ir_ret(g->f, g->b, v);
      g->ended = 1;
      break;
    }
    case S_BREAK: {
      if (!g->loop) {
        g->ok = 0;
        break;
      }
      jump_slots(g, g->loop->brk, g->loop->slots, g->loop->nslots);
      g->ended = 1;
      break;
    }
    case S_CONTINUE: {
      if (!g->loop) {
        g->ok = 0;
        break;
      }
      jump_slots(g, g->loop->cont, g->loop->slots, g->loop->nslots);
      g->ended = 1;
      break;
    }
    case S_PASS:
      break;
    default:
      g->ok = 0;
      break;
  }
}

static void gen_block(Gen *g, Block *b) {
  for (int i = 0; i < b->n; i++) {
    if (g->ended) break;
    gen_stmt(g, b->items[i]);
  }
}

static int computed_memo(IrEntry *e, Block *body) {
  if (e->nparams < 1 || e->nparams > 4) return 0;
  int uses[PYREL_MAX_SLOTS];
  int writes[PYREL_MAX_SLOTS];
  memset(uses, 0, sizeof(uses));
  memset(writes, 0, sizeof(writes));
  slot_scan_block(body, uses, writes);
  for (int i = 0; i < e->nparams; i++)
    if (writes[i]) return 0;
  return block_calls_name(body, e->name, e->nparams);
}

static IrFunc *lower(IrEntry *e, Block *body, int nslots, IrSet *set) {
  IrFunc *f = ir_new(e->fn_id, e->name);
  IrBlockId entry = ir_block_new(f, (uint32_t)e->nparams);
  f->nparams = (uint32_t)e->nparams;
  f->params = xcalloc((size_t)(e->nparams ? e->nparams : 1), sizeof(IrVal));
  Gen g;
  memset(&g, 0, sizeof(g));
  g.f = f;
  g.set = set;
  g.nslots = nslots;
  g.ok = 1;
  g.b = entry;
  for (int i = 0; i < PYREL_MAX_SLOTS; i++) g.cur[i] = IR_NONE;
  for (int i = 0; i < e->nparams; i++) {
    IrVal p = ir_param_val(f, entry, (uint32_t)i);
    f->params[i] = p;
    g.cur[i] = p;
  }
  for (int i = e->nparams; i < nslots && i < PYREL_MAX_SLOTS; i++)
    g.cur[i] = ir_const(f, entry, 0);
  gen_block(&g, body);
  if (!g.ended) ir_ret(f, g.b, ir_const(f, g.b, 0));
  if (!g.ok) {
    ir_free(f);
    return NULL;
  }
  return f;
}

static void propagate_bad(IrSet *s) {
  int changed = 1;
  while (changed) {
    changed = 0;
    for (int i = 0; i < s->n; i++) {
      IrEntry *e = &s->e[i];
      if (!e->ok || !e->ir) continue;
      int bad = 0;
      for (uint32_t bi = 0; bi < e->ir->nblocks && !bad; bi++) {
        IrBlock *b = &e->ir->blocks[bi];
        for (uint32_t ii = 0; ii < b->ninsts; ii++) {
          IrInst *in = &e->ir->insts[b->insts[ii]];
          if (in->op != IR_CALL) continue;
          IrEntry *callee = irgen_entry(s, (int)in->imm);
          if (!callee || !callee->ok || !callee->ir) {
            bad = 1;
            break;
          }
        }
      }
      if (bad) {
        e->ok = 0;
        ir_free(e->ir);
        e->ir = NULL;
        changed = 1;
      }
    }
  }
}

IrSet *irgen_build(IrCand *cands, int ncand) {
  IrSet *s = xcalloc(1, sizeof(IrSet));
  s->n = ncand;
  s->e = xcalloc((size_t)(ncand ? ncand : 1), sizeof(IrEntry));
  for (int i = 0; i < ncand; i++) {
    s->e[i].fn_id = cands[i].fn_id;
    s->e[i].name = cands[i].name;
    s->e[i].nparams = cands[i].nparams;
    s->e[i].ok = 1;
  }
  int changed = 1;
  while (changed) {
    changed = 0;
    for (int i = 0; i < ncand; i++) {
      if (!s->e[i].ok) continue;
      if (!block_ok(cands[i].body, s)) {
        s->e[i].ok = 0;
        changed = 1;
      }
    }
  }
  for (int i = 0; i < ncand; i++) {
    IrEntry *e = &s->e[i];
    if (!e->ok) continue;
    e->memo = computed_memo(e, cands[i].body);
    e->ir = lower(e, cands[i].body, cands[i].nslots, s);
    if (!e->ir) e->ok = 0;
    else e->ir->memo = e->memo;
  }
  propagate_bad(s);
  IrFunc **pool = xcalloc((size_t)(ncand ? ncand : 1), sizeof(IrFunc *));
  int npool = 0;
  for (int i = 0; i < ncand; i++)
    if (s->e[i].ok && s->e[i].ir) pool[npool++] = s->e[i].ir;
  for (int i = 0; i < npool; i++) {
    ir_fold(pool[i]);
    ir_dce(pool[i]);
    ir_prune(pool[i]);
    ir_inline(pool[i], pool, npool);
    ir_fold(pool[i]);
    ir_dce(pool[i]);
    ir_prune(pool[i]);
  }
  free(pool);
  return s;
}

IrEntry *irgen_entry(IrSet *s, int fn_id) {
  for (int i = 0; i < s->n; i++)
    if (s->e[i].fn_id == fn_id) return &s->e[i];
  return NULL;
}

char *irgen_dump(IrSet *s) {
  Str out;
  str_init(&out);
  for (int i = 0; i < s->n; i++) {
    if (!s->e[i].ok || !s->e[i].ir) continue;
    char *t = ir_print(s->e[i].ir);
    str_puts(&out, t);
    str_putc(&out, '\n');
    free(t);
  }
  return str_take(&out);
}

void irgen_free(IrSet *s) {
  if (!s) return;
  for (int i = 0; i < s->n; i++) ir_free(s->e[i].ir);
  free(s->e);
  free(s);
}
