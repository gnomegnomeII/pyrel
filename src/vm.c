#include "vm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
  VOP_CONST,
  VOP_INT,
  VOP_TRUE,
  VOP_FALSE,
  VOP_NONE,
  VOP_LOADL,
  VOP_STOREL,
  VOP_LOADG,
  VOP_STOREG,
  VOP_ADD,
  VOP_SUB,
  VOP_MUL,
  VOP_DIV,
  VOP_MOD,
  VOP_POW,
  VOP_FLOORDIV,
  VOP_EQ,
  VOP_NE,
  VOP_LT,
  VOP_LE,
  VOP_GT,
  VOP_GE,
  VOP_IN,
  VOP_BITOR,
  VOP_BITXOR,
  VOP_BITAND,
  VOP_SHL,
  VOP_SHR,
  VOP_BITNOT,
  VOP_NEG,
  VOP_NOT,
  VOP_JMP,
  VOP_JF,
  VOP_JT,
  VOP_POP,
  VOP_DUP,
  VOP_CALL,
  VOP_INDEX,
  VOP_SETITEM,
  VOP_GETATTR,
  VOP_SETATTR,
  VOP_LIST,
  VOP_DICT,
  VOP_SLICE,
  VOP_ITER,
  VOP_NEXT,
  VOP_RETURN
} OpCode;

typedef struct {
  unsigned char op;
  int a;
} Instr;

typedef struct {
  Instr *code;
  int n;
  int cap;
  Value *consts;
  int nconsts;
  int capconsts;
} Chunk;

static Chunk *new_chunk(void) {
  Chunk *c = xcalloc(1, sizeof(Chunk));
  c->capconsts = 16;
  c->consts = xcalloc((size_t)c->capconsts, sizeof(Value));
  return c;
}

static int emit(Chunk *c, int op, int a) {
  if (c->n == c->cap) {
    c->cap = c->cap ? c->cap * 2 : 64;
    c->code = xrealloc(c->code, sizeof(Instr) * (size_t)c->cap);
  }
  c->code[c->n].op = (unsigned char)op;
  c->code[c->n].a = a;
  return c->n++;
}

static int constant(Chunk *c, Value v) {
  for (int i = 0; i < c->nconsts; i++)
    if (c->consts[i] == v) return i;
  if (c->nconsts == c->capconsts) {
    c->capconsts *= 2;
    c->consts = xrealloc(c->consts, sizeof(Value) * (size_t)c->capconsts);
  }
  c->consts[c->nconsts] = v;
  return c->nconsts++;
}

static int string_const(Chunk *c, const char *s) {
  return constant(c, rt_string_lit(s));
}

static const char *const_cstr(Value v) {
  if (V_IS_OBJ(v)) {
    Obj *o = (Obj *)(uintptr_t)v;
    if (o->type == OBJ_STRING) return ((StringObj *)o)->data;
  }
  return "";
}

static void compile_expr(Chunk *c, Expr *e);
static void compile_block(Chunk *c, Block *b);
static void compile_cond_jump(Chunk *c, Expr *e, int jump_if_true);

typedef struct {
  int is_for;
  int *brk;
  int nbrk;
  int capbrk;
  int *cnt;
  int ncnt;
  int capcnt;
  int start;
} LoopCtx;

static LoopCtx *g_loops;
static int g_nloops;
static int g_caploops;

static LoopCtx *loop_enter(int is_for, int start) {
  if (g_nloops == g_caploops) {
    g_caploops = g_caploops ? g_caploops * 2 : 8;
    g_loops = xrealloc(g_loops, sizeof(LoopCtx) * (size_t)g_caploops);
  }
  LoopCtx *l = &g_loops[g_nloops++];
  memset(l, 0, sizeof(*l));
  l->is_for = is_for;
  l->start = start;
  return l;
}

static void loop_leave(void) {
  if (g_nloops <= 0) return;
  LoopCtx *l = &g_loops[--g_nloops];
  free(l->brk);
  free(l->cnt);
}

static void loop_patch_break(int pc) {
  if (g_nloops <= 0) rt_fatal("'break' outside loop");
  LoopCtx *l = &g_loops[g_nloops - 1];
  if (l->nbrk == l->capbrk) {
    l->capbrk = l->capbrk ? l->capbrk * 2 : 4;
    l->brk = xrealloc(l->brk, sizeof(int) * (size_t)l->capbrk);
  }
  l->brk[l->nbrk++] = pc;
}

static void loop_patch_continue(int pc) {
  if (g_nloops <= 0) rt_fatal("'continue' outside loop");
  LoopCtx *l = &g_loops[g_nloops - 1];
  if (l->ncnt == l->capcnt) {
    l->capcnt = l->capcnt ? l->capcnt * 2 : 4;
    l->cnt = xrealloc(l->cnt, sizeof(int) * (size_t)l->capcnt);
  }
  l->cnt[l->ncnt++] = pc;
}

static int bin_opcode(BinOp op) {
  switch (op) {
    case OP_ADD: return VOP_ADD;
    case OP_SUB: return VOP_SUB;
    case OP_MUL: return VOP_MUL;
    case OP_DIV: return VOP_DIV;
    case OP_MOD: return VOP_MOD;
    case OP_POW: return VOP_POW;
    case OP_FLOORDIV: return VOP_FLOORDIV;
    case OP_EQ: return VOP_EQ;
    case OP_NE: return VOP_NE;
    case OP_LT: return VOP_LT;
    case OP_LE: return VOP_LE;
    case OP_GT: return VOP_GT;
    case OP_GE: return VOP_GE;
    case OP_IN: return VOP_IN;
    case OP_BITOR: return VOP_BITOR;
    case OP_BITXOR: return VOP_BITXOR;
    case OP_BITAND: return VOP_BITAND;
    case OP_SHL: return VOP_SHL;
    case OP_SHR: return VOP_SHR;
    default: return VOP_ADD;
  }
}

static Chunk *compile_function_body(Stmt *def) {
  Chunk *c = new_chunk();
  compile_block(c, def->as.def.body);
  emit(c, VOP_NONE, 0);
  emit(c, VOP_RETURN, 0);
  return c;
}

static Chunk *compile_lambda_body(Expr *e) {
  Chunk *c = new_chunk();
  compile_expr(c, e->as.lambda.body);
  emit(c, VOP_RETURN, 0);
  return c;
}

static void compile_expr(Chunk *c, Expr *e) {
  switch (e->kind) {
    case EX_INT:
      if (e->as.i >= -2147483648LL && e->as.i <= 2147483647LL) {
        emit(c, VOP_INT, (int)(int32_t)e->as.i);
      } else {
        emit(c, VOP_CONST, constant(c, V_FROM_INT(e->as.i)));
      }
      break;
    case EX_FLOAT: emit(c, VOP_CONST, constant(c, rt_float(e->as.f))); break;
    case EX_STR: emit(c, VOP_CONST, string_const(c, e->as.s)); break;
    case EX_BOOL: emit(c, e->as.b ? VOP_TRUE : VOP_FALSE, 0); break;
    case EX_NONE: emit(c, VOP_NONE, 0); break;
    case EX_VAR:
      if (e->slot >= 0) emit(c, VOP_LOADL, e->slot);
      else emit(c, VOP_LOADG, rt_global_cell(e->as.s));
      break;
    case EX_BIN: {
      if (e->as.bin.op == OP_AND || e->as.bin.op == OP_OR) {
        compile_expr(c, e->as.bin.left);
        emit(c, VOP_DUP, 0);
        int jump = emit(c, e->as.bin.op == OP_AND ? VOP_JF : VOP_JT, -1);
        emit(c, VOP_POP, 0);
        compile_expr(c, e->as.bin.right);
        c->code[jump].a = c->n;
        break;
      }
      compile_expr(c, e->as.bin.left);
      compile_expr(c, e->as.bin.right);
      emit(c, bin_opcode(e->as.bin.op), 0);
      break;
    }
    case EX_UN:
      compile_expr(c, e->as.un.value);
      if (e->as.un.op == UN_NEG) emit(c, VOP_NEG, 0);
      else if (e->as.un.op == UN_BITNOT) emit(c, VOP_BITNOT, 0);
      else emit(c, VOP_NOT, 0);
      break;
    case EX_CALL:
      compile_expr(c, e->as.call.callee);
      for (int i = 0; i < e->as.call.argc; i++) compile_expr(c, e->as.call.args[i]);
      emit(c, VOP_CALL, e->as.call.argc);
      break;
    case EX_INDEX:
      compile_expr(c, e->as.index.base);
      compile_expr(c, e->as.index.index);
      emit(c, VOP_INDEX, 0);
      break;
    case EX_SLICE:
      compile_expr(c, e->as.slice.base);
      if (e->as.slice.start) compile_expr(c, e->as.slice.start);
      else emit(c, VOP_NONE, 0);
      if (e->as.slice.end) compile_expr(c, e->as.slice.end);
      else emit(c, VOP_NONE, 0);
      emit(c, VOP_SLICE, 0);
      break;
    case EX_LIST:
      for (int i = 0; i < e->as.list.n; i++) compile_expr(c, e->as.list.items[i]);
      emit(c, VOP_LIST, e->as.list.n);
      break;
    case EX_DICT:
      for (int i = 0; i < e->as.dict.n; i++) {
        compile_expr(c, e->as.dict.keys[i]);
        compile_expr(c, e->as.dict.values[i]);
      }
      emit(c, VOP_DICT, e->as.dict.n);
      break;
    case EX_ATTR:
      compile_expr(c, e->as.attr.base);
      emit(c, VOP_GETATTR, string_const(c, e->as.attr.name));
      break;
    case EX_LAMBDA: {
      Chunk *body = compile_lambda_body(e);
      Value fn = rt_vmfunc("lambda", e->as.lambda.nparams, body, e->as.lambda.nslots);
      emit(c, VOP_CONST, constant(c, fn));
      break;
    }
  }
}

static void compile_cond_jump(Chunk *c, Expr *e, int jump_if_true) {
  compile_expr(c, e);
  emit(c, jump_if_true ? VOP_JT : VOP_JF, -1);
}

static void compile_block(Chunk *c, Block *b) {
  for (int i = 0; i < b->n; i++) {
    Stmt *s = b->items[i];
    switch (s->kind) {
      case S_EXPR:
        compile_expr(c, s->as.expr);
        emit(c, VOP_POP, 0);
        break;
      case S_ASSIGN:
        compile_expr(c, s->as.assign.value);
        if (s->as.assign.slot >= 0) emit(c, VOP_STOREL, s->as.assign.slot);
        else emit(c, VOP_STOREG, rt_global_cell(s->as.assign.name));
        break;
      case S_SETATTR:
        compile_expr(c, s->as.setattr.base);
        compile_expr(c, s->as.setattr.value);
        emit(c, VOP_SETATTR, string_const(c, s->as.setattr.name));
        break;
      case S_SETITEM:
        compile_expr(c, s->as.setitem.base);
        compile_expr(c, s->as.setitem.index);
        compile_expr(c, s->as.setitem.value);
        emit(c, VOP_SETITEM, 0);
        break;
      case S_IF: {
        compile_cond_jump(c, s->as.cond.cond, 0);
        int next = c->n - 1;
        compile_block(c, s->as.cond.body);
        int end = emit(c, VOP_JMP, -1);
        c->code[next].a = c->n;
        for (int j = 0; j < s->as.cond.nelifs; j++) {
          compile_cond_jump(c, s->as.cond.elifs[j].cond, 0);
          int nx = c->n - 1;
          compile_block(c, s->as.cond.elifs[j].body);
          emit(c, VOP_JMP, end);
          c->code[nx].a = c->n;
        }
        if (s->as.cond.otherwise) compile_block(c, s->as.cond.otherwise);
        c->code[end].a = c->n;
        break;
      }
      case S_WHILE: {
        int start = c->n;
        compile_cond_jump(c, s->as.loop.cond, 0);
        int exit = c->n - 1;
        loop_enter(0, start);
        compile_block(c, s->as.loop.body);
        emit(c, VOP_JMP, start);
        c->code[exit].a = c->n;
        LoopCtx *l = &g_loops[g_nloops - 1];
        for (int j = 0; j < l->nbrk; j++) c->code[l->brk[j]].a = c->n;
        for (int j = 0; j < l->ncnt; j++) c->code[l->cnt[j]].a = start;
        loop_leave();
        break;
      }
      case S_FOR: {
        compile_expr(c, s->as.forloop.iter);
        emit(c, VOP_ITER, 0);
        int start = c->n;
        emit(c, VOP_NEXT, 0);
        emit(c, VOP_DUP, 0);
        emit(c, VOP_NONE, 0);
        emit(c, VOP_EQ, 0);
        int exit = emit(c, VOP_JT, -1);
        if (s->as.forloop.slot >= 0) emit(c, VOP_STOREL, s->as.forloop.slot);
        else emit(c, VOP_STOREG, rt_global_cell(s->as.forloop.var));
        loop_enter(1, start);
        compile_block(c, s->as.forloop.body);
        emit(c, VOP_JMP, start);
        c->code[exit].a = c->n;
        emit(c, VOP_POP, 0);
        emit(c, VOP_POP, 0);
        LoopCtx *l = &g_loops[g_nloops - 1];
        for (int j = 0; j < l->nbrk; j++) c->code[l->brk[j]].a = c->n;
        for (int j = 0; j < l->ncnt; j++) c->code[l->cnt[j]].a = start;
        loop_leave();
        break;
      }
      case S_DEF: {
        Chunk *body = compile_function_body(s);
        Value fn = rt_vmfunc(s->as.def.name, s->as.def.nparams, body, s->as.def.nslots);
        emit(c, VOP_CONST, constant(c, fn));
        if (s->slot >= 0) emit(c, VOP_STOREL, s->slot);
        else emit(c, VOP_STOREG, rt_global_cell(s->as.def.name));
        break;
      }
      case S_CLASS: {
        Value cls = rt_class(s->as.cls.name);
        for (int i = 0; i < s->as.cls.nbases; i++)
          rt_class_add_base(cls, s->as.cls.bases[i]);
        emit(c, VOP_CONST, constant(c, cls));
        emit(c, VOP_DUP, 0);
        if (s->slot >= 0) emit(c, VOP_STOREL, s->slot);
        else emit(c, VOP_STOREG, rt_global_cell(s->as.cls.name));
        for (int j = 0; j < s->as.cls.body->n; j++) {
          Stmt *m = s->as.cls.body->items[j];
          if (m->kind != S_DEF) continue;
          emit(c, VOP_DUP, 0);
          Chunk *body = compile_function_body(m);
          Value fn = rt_vmfunc(m->as.def.name, m->as.def.nparams, body, m->as.def.nslots);
          emit(c, VOP_CONST, constant(c, fn));
          emit(c, VOP_SETATTR, string_const(c, m->as.def.name));
        }
        emit(c, VOP_POP, 0);
        break;
      }
      case S_BLOCK:
        compile_block(c, s->as.block);
        break;
      case S_RETURN:
        if (s->as.expr) compile_expr(c, s->as.expr);
        else emit(c, VOP_NONE, 0);
        emit(c, VOP_RETURN, 0);
        break;
      case S_BREAK: {
        if (g_nloops > 0 && g_loops[g_nloops - 1].is_for) emit(c, VOP_POP, 0);
        int pc = emit(c, VOP_JMP, -1);
        loop_patch_break(pc);
        break;
      }
      case S_CONTINUE: {
        int pc = emit(c, VOP_JMP, -1);
        loop_patch_continue(pc);
        break;
      }
      case S_IMPORT:
        if (s->as.import.star) {
          emit(c, VOP_LOADG, rt_global_cell("__import_star__"));
          emit(c, VOP_CONST, string_const(c, s->as.import.module));
          emit(c, VOP_CALL, 1);
          emit(c, VOP_POP, 0);
        } else if (s->as.import.bind_module) {
          emit(c, VOP_LOADG, rt_global_cell("__import__"));
          emit(c, VOP_CONST, string_const(c, s->as.import.module));
          emit(c, VOP_CALL, 1);
          emit(c, VOP_STOREG, rt_global_cell(s->as.import.aliases[0]));
        } else {
          for (int j = 0; j < s->as.import.nnames; j++) {
            emit(c, VOP_LOADG, rt_global_cell("__import__"));
            emit(c, VOP_CONST, string_const(c, s->as.import.module));
            emit(c, VOP_CALL, 1);
            emit(c, VOP_GETATTR, string_const(c, s->as.import.names[j]));
            emit(c, VOP_STOREG, rt_global_cell(s->as.import.aliases[j]));
          }
        }
        break;
      case S_PASS:
        break;
    }
  }
}

#define VM_STACK_INIT 512
#define VM_FRAME_LIMIT 8000

typedef struct {
  Chunk *chunk;
  int ip;
  int base;
  int nlocals;
  int held;
} Act;

typedef struct {
  Value *stack;
  int sp;
  int cap;
  Act *frames;
  int nframes;
  int capframes;
} VMState;

static void stack_need(VMState *s, int need) {
  if (need <= s->cap) return;
  int cap = s->cap ? s->cap : VM_STACK_INIT;
  while (cap < need) cap *= 2;
  s->stack = xrealloc(s->stack, (size_t)cap * sizeof(Value));
  s->cap = cap;
}

static Act *frame_need(VMState *s) {
  if (s->nframes == s->capframes) {
    s->capframes = s->capframes ? s->capframes * 2 : 64;
    s->frames = xrealloc(s->frames, sizeof(Act) * (size_t)s->capframes);
  }
  return &s->frames[s->nframes++];
}


static Value vm_exec(VMState *s) {
  Act *frames = s->frames;
  Act *f = &frames[s->nframes - 1];
  Chunk *chunk = f->chunk;
  Instr *code = chunk->code;
  Value *consts = chunk->consts;
  Value *st = s->stack;
  int sp = s->sp;
  int ip = f->ip;
  int base = f->base;

  for (;;) {
    Instr in = code[ip++];
    switch (in.op) {
      case VOP_CONST: st[sp++] = consts[in.a]; break;
      case VOP_INT: st[sp++] = V_FROM_INT(in.a); break;
      case VOP_TRUE: st[sp++] = PYREL_TRUE; break;
      case VOP_FALSE: st[sp++] = PYREL_FALSE; break;
      case VOP_NONE: st[sp++] = PYREL_NONE; break;
      case VOP_LOADL: st[sp++] = st[base + in.a]; break;
      case VOP_STOREL: st[base + in.a] = st[--sp]; break;
      case VOP_LOADG: st[sp++] = rt_gcell_get(in.a); break;
      case VOP_STOREG: rt_gcell_set(in.a, st[--sp]); break;
      case VOP_ADD: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u) {
          int64_t x = ((int64_t)a) >> 2;
          int64_t y = ((int64_t)b) >> 2;
          int64_t r;
          if (!pyrel_add_ovf(x, y, &r) && pyrel_int_fits(r)) st[sp++] = V_FROM_INT(r);
          else st[sp++] = rt_float((double)x + (double)y);
        } else st[sp++] = rt_add(a, b);
        break;
      }
      case VOP_SUB: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u) {
          int64_t x = ((int64_t)a) >> 2;
          int64_t y = ((int64_t)b) >> 2;
          int64_t r;
          if (!pyrel_sub_ovf(x, y, &r) && pyrel_int_fits(r)) st[sp++] = V_FROM_INT(r);
          else st[sp++] = rt_float((double)x - (double)y);
        } else st[sp++] = rt_sub(a, b);
        break;
      }
      case VOP_MUL: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u) {
          int64_t x = ((int64_t)a) >> 2;
          int64_t y = ((int64_t)b) >> 2;
          int64_t r;
          if (!pyrel_mul_ovf(x, y, &r) && pyrel_int_fits(r)) st[sp++] = V_FROM_INT(r);
          else st[sp++] = rt_float((double)x * (double)y);
        } else st[sp++] = rt_mul(a, b);
        break;
      }
      case VOP_LT: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = (((int64_t)a) >> 2) < (((int64_t)b) >> 2) ? PYREL_TRUE : PYREL_FALSE;
        else st[sp++] = rt_lt(a, b);
        break;
      }
      case VOP_LE: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = (((int64_t)a) >> 2) <= (((int64_t)b) >> 2) ? PYREL_TRUE : PYREL_FALSE;
        else st[sp++] = rt_le(a, b);
        break;
      }
      case VOP_GT: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = (((int64_t)a) >> 2) > (((int64_t)b) >> 2) ? PYREL_TRUE : PYREL_FALSE;
        else st[sp++] = rt_gt(a, b);
        break;
      }
      case VOP_GE: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = (((int64_t)a) >> 2) >= (((int64_t)b) >> 2) ? PYREL_TRUE : PYREL_FALSE;
        else st[sp++] = rt_ge(a, b);
        break;
      }
      case VOP_EQ: {
        Value b = st[--sp];
        Value a = st[--sp];
        if (a == b) st[sp++] = PYREL_TRUE;
        else if ((a & 3u) == 1u && (b & 3u) == 1u) st[sp++] = PYREL_FALSE;
        else st[sp++] = rt_eq(a, b);
        break;
      }
      case VOP_NE: {
        Value b = st[--sp];
        Value a = st[--sp];
        if (a == b) st[sp++] = PYREL_FALSE;
        else if ((a & 3u) == 1u && (b & 3u) == 1u) st[sp++] = PYREL_TRUE;
        else st[sp++] = rt_ne(a, b);
        break;
      }
      case VOP_NEG: {
        Value a = st[sp - 1];
        if ((a & 3u) == 1u) {
          int64_t x = ((int64_t)a) >> 2;
          st[sp - 1] = pyrel_int_fits(-x) ? V_FROM_INT(-x) : rt_float(-(double)x);
        } else st[sp - 1] = rt_neg(a);
        break;
      }
      case VOP_NOT: {
        Value a = st[sp - 1];
        int t;
        if (a == PYREL_FALSE || a == PYREL_NONE) t = 0;
        else if ((a & 3u) == 1u) t = (((int64_t)a) >> 2) != 0;
        else t = rt_truthy(a);
        st[sp - 1] = t ? PYREL_FALSE : PYREL_TRUE;
        break;
      }
      case VOP_BITNOT: st[sp - 1] = rt_bitnot(st[sp - 1]); break;
      case VOP_DIV: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_div(a, b);
        break;
      }
      case VOP_MOD: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_mod(a, b);
        break;
      }
      case VOP_POW: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_pow(a, b);
        break;
      }
      case VOP_FLOORDIV: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_floordiv(a, b);
        break;
      }
      case VOP_IN: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_contains(a, b);
        break;
      }
      case VOP_BITOR: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) | (((int64_t)b) >> 2));
        else st[sp++] = rt_bitor(a, b);
        break;
      }
      case VOP_BITXOR: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) ^ (((int64_t)b) >> 2));
        else st[sp++] = rt_bitxor(a, b);
        break;
      }
      case VOP_BITAND: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) & (((int64_t)b) >> 2));
        else st[sp++] = rt_bitand(a, b);
        break;
      }
      case VOP_SHL: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) << (((int64_t)b) >> 2));
        else st[sp++] = rt_shl(a, b);
        break;
      }
      case VOP_SHR: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) >> (((int64_t)b) >> 2));
        else st[sp++] = rt_shr(a, b);
        break;
      }
      case VOP_JMP: ip = in.a; break;
      case VOP_JF: {
        Value v = st[--sp];
        int t;
        if (v == PYREL_FALSE || v == PYREL_NONE) t = 0;
        else if ((v & 3u) == 1u) t = (((int64_t)v) >> 2) != 0;
        else t = rt_truthy(v);
        if (!t) ip = in.a;
        break;
      }
      case VOP_JT: {
        Value v = st[--sp];
        int t;
        if (v == PYREL_FALSE || v == PYREL_NONE) t = 0;
        else if ((v & 3u) == 1u) t = (((int64_t)v) >> 2) != 0;
        else t = rt_truthy(v);
        if (t) ip = in.a;
        break;
      }
      case VOP_POP: sp--; break;
      case VOP_DUP: st[sp] = st[sp - 1]; sp++; break;
      case VOP_CALL: {
        int argc = in.a;
        int fb = sp - 1 - argc;
        Value fn = st[fb];
        if (V_IS_OBJ(fn) && ((Obj *)(uintptr_t)fn)->type == OBJ_VMFUNC) {
          VMFuncObj *vf = (VMFuncObj *)(uintptr_t)fn;
          if (argc != vf->arity)
            rt_fatal("%s() expects %d arguments, got %d", vf->name, vf->arity, argc);
          if (s->nframes >= VM_FRAME_LIMIT)
            rt_fatal("recursion limit exceeded (%d nested calls)", VM_FRAME_LIMIT);
          rt_enter_call();
          rt_trace_push(vf->name, rt_source_path(), 0);
          int nl = vf->nslots > 0 ? vf->nslots : 1;
          f->ip = ip;
          if (fb + nl + 16 > s->cap) stack_need(s, fb + nl + 16);
          st = s->stack;
          for (int i = 0; i < argc; i++) st[fb + i] = st[fb + 1 + i];
          for (int i = argc; i < nl; i++) st[fb + i] = PYREL_NONE;
          sp = fb + nl;
          Act *nf = frame_need(s);
          nf->chunk = (Chunk *)vf->chunk;
          nf->ip = 0;
          nf->base = fb;
          nf->nlocals = nl;
          nf->held = 1;
          frames = s->frames;
          f = &frames[s->nframes - 1];
          chunk = f->chunk;
          code = chunk->code;
          consts = chunk->consts;
          ip = 0;
          base = fb;
          break;
        }
        Value r = rt_call(fn, st + sp - argc, argc);
        sp -= argc + 1;
        st = s->stack;
        st[sp++] = r;
        break;
      }
      case VOP_INDEX: {
        Value idx = st[--sp];
        Value basev = st[--sp];
        st[sp++] = rt_index(basev, idx);
        break;
      }
      case VOP_SETITEM: {
        Value v = st[--sp];
        Value idx = st[--sp];
        Value basev = st[--sp];
        rt_setitem(basev, idx, v);
        break;
      }
      case VOP_GETATTR: {
        Value basev = st[--sp];
        st[sp++] = rt_getattr(basev, const_cstr(consts[in.a]));
        break;
      }
      case VOP_SETATTR: {
        Value v = st[--sp];
        Value basev = st[--sp];
        rt_setattr(basev, const_cstr(consts[in.a]), v);
        break;
      }
      case VOP_LIST: {
        int n = in.a;
        Value r = rt_list(st + sp - n, n);
        sp -= n;
        st = s->stack;
        st[sp++] = r;
        break;
      }
      case VOP_DICT: {
        int n = in.a * 2;
        Value r = rt_dict_pairs(st + sp - n, in.a);
        sp -= n;
        st = s->stack;
        st[sp++] = r;
        break;
      }
      case VOP_SLICE: {
        Value end = st[--sp];
        Value start = st[--sp];
        Value basev = st[--sp];
        st[sp++] = rt_slice(basev, start, end);
        break;
      }
      case VOP_ITER: st[sp - 1] = rt_iter(st[sp - 1]); break;
      case VOP_NEXT: st[sp] = rt_iter_next(st[sp - 1]); sp++; break;
      case VOP_RETURN: {
        Value r = st[sp - 1];
        if (f->held) {
          rt_trace_pop();
          rt_leave_call();
        }
        s->nframes--;
        s->sp = base;
        sp = base;
        if (s->nframes == 0) {
          s->sp = 0;
          return r;
        }
        frames = s->frames;
        f = &frames[s->nframes - 1];
        chunk = f->chunk;
        code = chunk->code;
        consts = chunk->consts;
        ip = f->ip;
        base = f->base;
        st = s->stack;
        st[sp++] = r;
        break;
      }
    }
    s->sp = sp;
    if (sp + 24 > s->cap) {
      stack_need(s, sp + 24);
      st = s->stack;
    }
  }
}

static Value vm_call(Value fn, Value *args, int n) {
  VMFuncObj *vf = (VMFuncObj *)(uintptr_t)fn;
  VMState s;
  memset(&s, 0, sizeof(s));
  int nl = vf->nslots > 0 ? vf->nslots : 1;
  stack_need(&s, nl + 32);
  for (int i = 0; i < nl; i++) s.stack[i] = i < n ? args[i] : PYREL_NONE;
  s.sp = nl;
  Act *f = frame_need(&s);
  f->chunk = (Chunk *)vf->chunk;
  f->ip = 0;
  f->base = 0;
  f->nlocals = nl;
  f->held = 0;
  rt_enter_call();
  Value r = vm_exec(&s);
  rt_leave_call();
  free(s.frames);
  free(s.stack);
  return r;
}

void vm_install(void) {
  g_vm_call = vm_call;
}

Value vm_program(Program *p) {
  vm_install();
  Chunk *main_chunk = new_chunk();
  compile_block(main_chunk, p->body);
  emit(main_chunk, VOP_NONE, 0);
  emit(main_chunk, VOP_RETURN, 0);
  VMState s;
  memset(&s, 0, sizeof(s));
  stack_need(&s, 64);
  s.stack[0] = PYREL_NONE;
  s.sp = 1;
  Act *f = frame_need(&s);
  f->chunk = main_chunk;
  f->ip = 0;
  f->base = 0;
  f->nlocals = 1;
  f->held = 0;
  Value result = vm_exec(&s);
  free(s.frames);
  free(s.stack);
  return result;
}
