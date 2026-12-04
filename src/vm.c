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
  VOP_LOAD_LOCAL,
  VOP_STORE_LOCAL,
  VOP_LOAD_GLOBAL,
  VOP_STORE_GLOBAL,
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
  int op;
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
    c->code = xrealloc(c->code, sizeof(Instr) * c->cap);
  }
  c->code[c->n].op = op;
  c->code[c->n].a = a;
  return c->n++;
}

static int constant(Chunk *c, Value v) {
  for (int i = 0; i < c->nconsts; i++) if (c->consts[i] == v) return i;
  if (c->nconsts == c->capconsts) {
    c->capconsts *= 2;
    c->consts = xrealloc(c->consts, sizeof(Value) * c->capconsts);
  }
  c->consts[c->nconsts] = v;
  return c->nconsts++;
}

static int string_const(Chunk *c, const char *s) {
  return constant(c, rt_string_lit(s));
}

static void compile_expr(Chunk *c, Expr *e);

static void compile_block(Chunk *c, Block *b);

static void compile_cond_jump(Chunk *c, Expr *e, int jump_if_true);
static void compile_loop(Chunk *c, Stmt *s);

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
      if (e->slot >= 0) emit(c, VOP_LOAD_LOCAL, e->slot);
      else emit(c, VOP_LOAD_GLOBAL, string_const(c, e->as.s));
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
        if (s->as.assign.slot >= 0) emit(c, VOP_STORE_LOCAL, s->as.assign.slot);
        else emit(c, VOP_STORE_GLOBAL, string_const(c, s->as.assign.name));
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
      case S_WHILE:
        compile_loop(c, s);
        break;
      case S_FOR: {
        compile_expr(c, s->as.forloop.iter);
        emit(c, VOP_ITER, 0);
        int start = c->n;
        emit(c, VOP_NEXT, 0);
        emit(c, VOP_DUP, 0);
        emit(c, VOP_CONST, constant(c, K_NONE));
        emit(c, VOP_EQ, 0);
        int exit = emit(c, VOP_JT, -1);
        if (s->as.forloop.slot >= 0) emit(c, VOP_STORE_LOCAL, s->as.forloop.slot);
        else emit(c, VOP_STORE_GLOBAL, string_const(c, s->as.forloop.var));
        compile_block(c, s->as.forloop.body);
        emit(c, VOP_JMP, start);
        c->code[exit].a = c->n;
        emit(c, VOP_POP, 0);
        emit(c, VOP_POP, 0);
        break;
      }
      case S_DEF: {
        Chunk *body = compile_function_body(s);
        Value fn = rt_vmfunc(s->as.def.name, s->as.def.nparams, body, s->as.def.nslots);
        emit(c, VOP_CONST, constant(c, fn));
        if (s->slot >= 0) emit(c, VOP_STORE_LOCAL, s->slot);
        else emit(c, VOP_STORE_GLOBAL, string_const(c, s->as.def.name));
        break;
      }
      case S_CLASS: {
        emit(c, VOP_CONST, constant(c, rt_class(s->as.cls.name)));
        emit(c, VOP_DUP, 0);
        if (s->slot >= 0) emit(c, VOP_STORE_LOCAL, s->slot);
        else emit(c, VOP_STORE_GLOBAL, string_const(c, s->as.cls.name));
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
      case S_RETURN:
        if (s->as.expr) compile_expr(c, s->as.expr);
        else emit(c, VOP_NONE, 0);
        emit(c, VOP_RETURN, 0);
        break;
      case S_BREAK:
        emit(c, VOP_JMP, -2);
        break;
      case S_CONTINUE:
        emit(c, VOP_JMP, -3);
        break;
      case S_IMPORT:
        if (s->as.import.star) {
          rt_fatal("'from ... import *' is not supported by the VM backend");
        } else if (s->as.import.bind_module) {
          emit(c, VOP_LOAD_GLOBAL, string_const(c, "__import__"));
          emit(c, VOP_CONST, string_const(c, s->as.import.module));
          emit(c, VOP_CALL, 1);
          emit(c, VOP_STORE_GLOBAL, string_const(c, s->as.import.aliases[0]));
        } else {
          for (int j = 0; j < s->as.import.nnames; j++) {
            emit(c, VOP_LOAD_GLOBAL, string_const(c, "__import__"));
            emit(c, VOP_CONST, string_const(c, s->as.import.module));
            emit(c, VOP_CALL, 1);
            emit(c, VOP_GETATTR, string_const(c, s->as.import.names[j]));
            emit(c, VOP_STORE_GLOBAL, string_const(c, s->as.import.aliases[j]));
          }
        }
        break;
      case S_PASS:
        break;
    }
  }
}

static void compile_loop(Chunk *c, Stmt *s) {
  int start = c->n;
  compile_expr(c, s->as.loop.cond);
  int exit = emit(c, VOP_JF, -1);
  int body = c->n;
  compile_block(c, s->as.loop.body);
  int cont = c->n;
  emit(c, VOP_JMP, start);
  c->code[exit].a = c->n;
  for (int i = body; i < cont; i++) {
    if (c->code[i].op == VOP_JMP && c->code[i].a == -2) c->code[i].a = c->n;
    if (c->code[i].op == VOP_JMP && c->code[i].a == -3) c->code[i].a = cont;
  }
}

typedef struct {
  Value *stack;
  int sp;
  Chunk *chunk;
  Value *locals;
  int nlocals;
} Frame;

#define FRAME_STACK 2048

static Value run_chunk(Chunk *c, Value *locals, int nlocals);

static Value vm_call(Value fn, Value *args, int n) {
  VMFuncObj *f = (VMFuncObj *)(uintptr_t)fn;
  int slots = f->nslots > 0 ? f->nslots : 1;
  rt_enter_call();
  Value *locals = xcalloc((size_t)slots, sizeof(Value));
  rt_push_root(locals, slots);
  for (int i = 0; i < f->arity && i < n; i++) locals[i] = args[i];
  Value result = run_chunk((Chunk *)f->chunk, locals, slots);
  rt_pop_root();
  free(locals);
  rt_leave_call();
  return result;
}

static Value run_chunk(Chunk *c, Value *locals, int nlocals) {
  Frame frame;
  memset(&frame, 0, sizeof(frame));
  frame.stack = xmalloc(FRAME_STACK * sizeof(Value));
  frame.chunk = c;
  frame.locals = locals;
  frame.nlocals = nlocals;
  rt_push_root(c->consts, c->nconsts);
  int ip = 0;
  int guard = 0;
  while (ip < c->n) {
    Instr in = c->code[ip++];
    if (++guard > 100000000) rt_fatal("VM instruction limit exceeded");
    switch (in.op) {
      case VOP_CONST: frame.stack[frame.sp++] = c->consts[in.a]; break;
      case VOP_INT: frame.stack[frame.sp++] = V_FROM_INT(in.a); break;
      case VOP_TRUE: frame.stack[frame.sp++] = K_TRUE; break;
      case VOP_FALSE: frame.stack[frame.sp++] = K_FALSE; break;
      case VOP_NONE: frame.stack[frame.sp++] = K_NONE; break;
      case VOP_LOAD_LOCAL:
        if (in.a < 0 || in.a >= frame.nlocals) rt_fatal("bad local slot");
        frame.stack[frame.sp++] = frame.locals[in.a];
        break;
      case VOP_STORE_LOCAL:
        if (in.a < 0 || in.a >= frame.nlocals) rt_fatal("bad local slot");
        frame.locals[in.a] = frame.stack[--frame.sp];
        break;
      case VOP_LOAD_GLOBAL: {
        char *name = rt_to_cstr(c->consts[in.a]);
        frame.stack[frame.sp++] = rt_global_get(name);
        free(name);
        break;
      }
      case VOP_STORE_GLOBAL: {
        Value v = frame.stack[--frame.sp];
        char *name = rt_to_cstr(c->consts[in.a]);
        rt_global_set(name, v);
        free(name);
        break;
      }
      case VOP_ADD: case VOP_SUB: case VOP_MUL: case VOP_DIV: case VOP_MOD:
      case VOP_POW: case VOP_FLOORDIV: case VOP_EQ: case VOP_NE:
      case VOP_LT: case VOP_LE: case VOP_GT: case VOP_GE: case VOP_IN:
      case VOP_BITOR: case VOP_BITXOR: case VOP_BITAND: case VOP_SHL: case VOP_SHR: {
        Value b = frame.stack[--frame.sp];
        Value a = frame.stack[--frame.sp];
        Value r = K_NONE;
        switch (in.op) {
          case VOP_ADD: r = rt_add(a, b); break;
          case VOP_SUB: r = rt_sub(a, b); break;
          case VOP_MUL: r = rt_mul(a, b); break;
          case VOP_DIV: r = rt_div(a, b); break;
          case VOP_MOD: r = rt_mod(a, b); break;
          case VOP_POW: r = rt_pow(a, b); break;
          case VOP_FLOORDIV: r = rt_floordiv(a, b); break;
          case VOP_EQ: r = rt_eq(a, b); break;
          case VOP_NE: r = rt_ne(a, b); break;
          case VOP_LT: r = rt_lt(a, b); break;
          case VOP_LE: r = rt_le(a, b); break;
          case VOP_GT: r = rt_gt(a, b); break;
          case VOP_GE: r = rt_ge(a, b); break;
          case VOP_IN: r = rt_contains(a, b); break;
          case VOP_BITOR: r = rt_bitor(a, b); break;
          case VOP_BITXOR: r = rt_bitxor(a, b); break;
          case VOP_BITAND: r = rt_bitand(a, b); break;
          case VOP_SHL: r = rt_shl(a, b); break;
          case VOP_SHR: r = rt_shr(a, b); break;
        }
        frame.stack[frame.sp++] = r;
        break;
      }
      case VOP_BITNOT:
        frame.stack[frame.sp - 1] = rt_bitnot(frame.stack[frame.sp - 1]);
        break;
      case VOP_NEG:
        frame.stack[frame.sp - 1] = rt_neg(frame.stack[frame.sp - 1]);
        break;
      case VOP_NOT:
        frame.stack[frame.sp - 1] = rt_not(frame.stack[frame.sp - 1]);
        break;
      case VOP_JMP:
        ip = in.a;
        break;
      case VOP_JF:
        if (!rt_truthy(frame.stack[--frame.sp])) ip = in.a;
        break;
      case VOP_JT:
        if (rt_truthy(frame.stack[--frame.sp])) ip = in.a;
        break;
      case VOP_POP:
        frame.sp--;
        break;
      case VOP_DUP:
        frame.stack[frame.sp] = frame.stack[frame.sp - 1];
        frame.sp++;
        break;
      case VOP_CALL: {
        int argc = in.a;
        Value fn = frame.stack[frame.sp - 1 - argc];
        Value *args = frame.stack + frame.sp - argc;
        Value r = rt_call(fn, args, argc);
        frame.sp -= argc + 1;
        frame.stack[frame.sp++] = r;
        break;
      }
      case VOP_INDEX: {
        Value idx = frame.stack[--frame.sp];
        Value base = frame.stack[--frame.sp];
        frame.stack[frame.sp++] = rt_index(base, idx);
        break;
      }
      case VOP_SETITEM: {
        Value v = frame.stack[--frame.sp];
        Value idx = frame.stack[--frame.sp];
        Value base = frame.stack[--frame.sp];
        rt_setitem(base, idx, v);
        break;
      }
      case VOP_GETATTR: {
        Value base = frame.stack[--frame.sp];
        char *name = rt_to_cstr(c->consts[in.a]);
        frame.stack[frame.sp++] = rt_getattr(base, name);
        free(name);
        break;
      }
      case VOP_SETATTR: {
        Value v = frame.stack[--frame.sp];
        Value base = frame.stack[--frame.sp];
        char *name = rt_to_cstr(c->consts[in.a]);
        rt_setattr(base, name, v);
        free(name);
        break;
      }
      case VOP_LIST: {
        int n = in.a;
        Value *items = frame.stack + frame.sp - n;
        Value r = rt_list(items, n);
        frame.sp -= n;
        frame.stack[frame.sp++] = r;
        break;
      }
      case VOP_DICT: {
        int n = in.a * 2;
        Value *pairs = frame.stack + frame.sp - n;
        Value r = rt_dict_pairs(pairs, in.a);
        frame.sp -= n;
        frame.stack[frame.sp++] = r;
        break;
      }
      case VOP_SLICE: {
        Value end = frame.stack[--frame.sp];
        Value start = frame.stack[--frame.sp];
        Value base = frame.stack[--frame.sp];
        frame.stack[frame.sp++] = rt_slice(base, start, end);
        break;
      }
      case VOP_ITER:
        frame.stack[frame.sp - 1] = rt_iter(frame.stack[frame.sp - 1]);
        break;
      case VOP_NEXT: {
        Value v = rt_iter_next(frame.stack[frame.sp - 1]);
        frame.stack[frame.sp++] = v;
        break;
      }
      case VOP_RETURN: {
        Value result = frame.stack[frame.sp - 1];
        rt_pop_root();
        free(frame.stack);
        return result;
      }
    }
  }
  rt_pop_root();
  free(frame.stack);
  return K_NONE;
}

void vm_install(void) {
  g_vm_call = vm_call;
}

Value vm_program(Program *p) {
  vm_install();
  Chunk *main_chunk = new_chunk();
  compile_block(main_chunk, p->body);
  emit(main_chunk, VOP_NONE, 0);
  Value *locals = xcalloc(1, sizeof(Value));
  rt_push_root(locals, 1);
  Value result = run_chunk(main_chunk, locals, 1);
  rt_pop_root();
  free(locals);
  return result;
}
