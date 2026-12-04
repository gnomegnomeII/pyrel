#include "interp.h"

#include <stdlib.h>
#include <string.h>

static Value eval(Expr *e, Value *frame);
static void exec_block(Block *b, Value *frame);
static void exec_stmt(Stmt *s, Value *frame);

static void do_import(Stmt *s) {
  Value mod = rt_import(rt_string_lit(s->as.import.module));
  if (s->as.import.bind_module) {
    rt_global_set(s->as.import.aliases[0], mod);
  } else if (s->as.import.star) {
    int n = 0;
    MapEntry **entries = map_entries(&((ModuleObj *)(uintptr_t)mod)->attrs, &n);
    for (int i = 0; i < n; i++) rt_global_set(entries[i]->key, entries[i]->val);
    free(entries);
  } else {
    for (int i = 0; i < s->as.import.nnames; i++) {
      rt_global_set(s->as.import.aliases[i], rt_getattr(mod, s->as.import.names[i]));
    }
  }
}

static void exec_flow_block(Block *b, Value *frame) {
  for (int i = 0; i < b->n; i++) {
    exec_stmt(b->items[i], frame);
    if (g_vm->flow) return;
  }
}

static void assign_name(Stmt *s, Value v, Value *frame) {
  if (s->as.assign.slot >= 0) frame[s->as.assign.slot] = v;
  else rt_global_set(s->as.assign.name, v);
}

static void make_class(Stmt *s, Value *frame) {
  Value cls = rt_class(s->as.cls.name);
  for (int i = 0; i < s->as.cls.body->n; i++) {
    Stmt *m = s->as.cls.body->items[i];
    if (m->kind != S_DEF) continue;
    rt_setattr(cls, m->as.def.name, rt_func(m->as.def.name, m->as.def.nparams, NULL, m));
  }
  if (s->slot >= 0) frame[s->slot] = cls;
  else rt_global_set(s->as.cls.name, cls);
}

static void exec_stmt(Stmt *s, Value *frame) {
  switch (s->kind) {
    case S_EXPR:
      eval(s->as.expr, frame);
      break;
    case S_ASSIGN:
      assign_name(s, eval(s->as.assign.value, frame), frame);
      break;
    case S_SETATTR:
      rt_setattr(eval(s->as.setattr.base, frame), s->as.setattr.name,
                 eval(s->as.setattr.value, frame));
      break;
    case S_SETITEM:
      rt_setitem(eval(s->as.setitem.base, frame),
                 eval(s->as.setitem.index, frame),
                 eval(s->as.setitem.value, frame));
      break;
    case S_IF: {
      if (rt_truthy(eval(s->as.cond.cond, frame))) {
        exec_flow_block(s->as.cond.body, frame);
        break;
      }
      int matched = 0;
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        if (rt_truthy(eval(s->as.cond.elifs[i].cond, frame))) {
          exec_flow_block(s->as.cond.elifs[i].body, frame);
          matched = 1;
          break;
        }
      }
      if (!matched && s->as.cond.otherwise) exec_flow_block(s->as.cond.otherwise, frame);
      break;
    }
    case S_WHILE:
      while (rt_truthy(eval(s->as.loop.cond, frame))) {
        exec_flow_block(s->as.loop.body, frame);
        if (g_vm->flow == 2) {
          g_vm->flow = 0;
          break;
        }
        if (g_vm->flow == 3) {
          g_vm->flow = 0;
          continue;
        }
        if (g_vm->flow == 1) break;
      }
      break;
    case S_FOR: {
      Value it = rt_iter(eval(s->as.forloop.iter, frame));
      for (;;) {
        Value v = rt_iter_next(it);
        if (v == K_NONE) break;
        if (s->as.forloop.slot >= 0) frame[s->as.forloop.slot] = v;
        else rt_global_set(s->as.forloop.var, v);
        exec_flow_block(s->as.forloop.body, frame);
        if (g_vm->flow == 2) {
          g_vm->flow = 0;
          break;
        }
        if (g_vm->flow == 3) {
          g_vm->flow = 0;
          continue;
        }
        if (g_vm->flow == 1) break;
      }
      break;
    }
    case S_DEF: {
      Value fn = rt_func(s->as.def.name, s->as.def.nparams, NULL, s);
      if (s->slot >= 0) frame[s->slot] = fn;
      else rt_global_set(s->as.def.name, fn);
      break;
    }
    case S_CLASS:
      make_class(s, frame);
      break;
    case S_RETURN:
      g_vm->ret = s->as.expr ? eval(s->as.expr, frame) : K_NONE;
      g_vm->flow = 1;
      break;
    case S_BREAK:
      g_vm->flow = 2;
      break;
    case S_CONTINUE:
      g_vm->flow = 3;
      break;
    case S_IMPORT:
      do_import(s);
      break;
    case S_PASS:
      break;
  }
}

static void exec_block(Block *b, Value *frame) {
  for (int i = 0; i < b->n; i++) {
    exec_stmt(b->items[i], frame);
    if (g_vm->flow) return;
  }
}

static Value call_ast_function(Stmt *def, Value *args, int n) {
  int slots = def->as.def.nslots > 0 ? def->as.def.nslots : 1;
  rt_enter_call();
  Value *frame = xcalloc((size_t)slots, sizeof(Value));
  rt_push_root(frame, slots);
  for (int i = 0; i < def->as.def.nparams && i < n; i++) frame[i] = args[i];

  int saved_flow = g_vm->flow;
  Value saved_ret = g_vm->ret;
  g_vm->flow = 0;
  g_vm->ret = K_NONE;

  exec_block(def->as.def.body, frame);

  Value result = g_vm->ret;
  g_vm->flow = saved_flow;
  g_vm->ret = saved_ret;
  rt_pop_root();
  free(frame);
  rt_leave_call();
  return result;
}

static Value interp_call(Value fn, Value *args, int n) {
  if (V_IS_OBJ(fn) && ((Obj *)(uintptr_t)fn)->type == OBJ_FUNC) {
    FuncObj *f = (FuncObj *)(uintptr_t)fn;
    if (f->ast) return call_ast_function((Stmt *)f->ast, args, n);
  }
  return rt_call(fn, args, n);
}

static Value eval(Expr *e, Value *frame) {
  switch (e->kind) {
    case EX_INT: return V_FROM_INT(e->as.i);
    case EX_FLOAT: return rt_float(e->as.f);
    case EX_STR: return rt_string_lit(e->as.s);
    case EX_BOOL: return e->as.b ? K_TRUE : K_FALSE;
    case EX_NONE: return K_NONE;
    case EX_VAR:
      return e->slot >= 0 ? frame[e->slot] : rt_global_get(e->as.s);
    case EX_BIN: {
      if (e->as.bin.op == OP_AND) {
        Value l = eval(e->as.bin.left, frame);
        return rt_truthy(l) ? eval(e->as.bin.right, frame) : l;
      }
      if (e->as.bin.op == OP_OR) {
        Value l = eval(e->as.bin.left, frame);
        return rt_truthy(l) ? l : eval(e->as.bin.right, frame);
      }
      Value l = eval(e->as.bin.left, frame);
      Value r = eval(e->as.bin.right, frame);
      switch (e->as.bin.op) {
        case OP_ADD: return rt_add(l, r);
        case OP_SUB: return rt_sub(l, r);
        case OP_MUL: return rt_mul(l, r);
        case OP_DIV: return rt_div(l, r);
        case OP_MOD: return rt_mod(l, r);
        case OP_POW: return rt_pow(l, r);
        case OP_FLOORDIV: return rt_floordiv(l, r);
        case OP_IN: return rt_contains(l, r);
        case OP_BITOR: return rt_bitor(l, r);
        case OP_BITXOR: return rt_bitxor(l, r);
        case OP_BITAND: return rt_bitand(l, r);
        case OP_SHL: return rt_shl(l, r);
        case OP_SHR: return rt_shr(l, r);
        case OP_EQ: return rt_eq(l, r);
        case OP_NE: return rt_ne(l, r);
        case OP_LT: return rt_lt(l, r);
        case OP_LE: return rt_le(l, r);
        case OP_GT: return rt_gt(l, r);
        case OP_GE: return rt_ge(l, r);
        default: break;
      }
      break;
    }
    case EX_UN: {
      Value v = eval(e->as.un.value, frame);
      if (e->as.un.op == UN_NEG) return rt_neg(v);
      if (e->as.un.op == UN_BITNOT) return rt_bitnot(v);
      return rt_not(v);
    }
    case EX_CALL: {
      Value callee = eval(e->as.call.callee, frame);
      int argc = e->as.call.argc;
      Value *args = xcalloc((size_t)(argc > 0 ? argc : 1), sizeof(Value));
      for (int i = 0; i < argc; i++) args[i] = eval(e->as.call.args[i], frame);
      Value r = interp_call(callee, args, argc);
      free(args);
      return r;
    }
    case EX_INDEX:
      return rt_index(eval(e->as.index.base, frame), eval(e->as.index.index, frame));
    case EX_SLICE: {
      Value base = eval(e->as.slice.base, frame);
      Value start = e->as.slice.start ? eval(e->as.slice.start, frame) : K_NONE;
      Value end = e->as.slice.end ? eval(e->as.slice.end, frame) : K_NONE;
      return rt_slice(base, start, end);
    }
    case EX_LIST: {
      int n = e->as.list.n;
      Value *items = xcalloc((size_t)(n > 0 ? n : 1), sizeof(Value));
      for (int i = 0; i < n; i++) items[i] = eval(e->as.list.items[i], frame);
      Value v = rt_list(items, n);
      free(items);
      return v;
    }
    case EX_DICT: {
      int n = e->as.dict.n;
      Value *pairs = xcalloc((size_t)(n * 2 + 1), sizeof(Value));
      for (int i = 0; i < n; i++) {
        pairs[i * 2] = eval(e->as.dict.keys[i], frame);
        pairs[i * 2 + 1] = eval(e->as.dict.values[i], frame);
      }
      Value d = rt_dict_pairs(pairs, n);
      free(pairs);
      return d;
    }
    case EX_ATTR:
      return rt_getattr(eval(e->as.attr.base, frame), e->as.attr.name);
    case EX_LAMBDA: {
      Stmt *fn = xcalloc(1, sizeof(Stmt));
      fn->kind = S_DEF;
      fn->as.def.name = "lambda";
      fn->as.def.params = e->as.lambda.params;
      fn->as.def.nparams = e->as.lambda.nparams;
      fn->as.def.nslots = e->as.lambda.nslots;
      fn->as.def.fn_id = e->as.lambda.fn_id;
      Block *body = xcalloc(1, sizeof(Block));
      Stmt *ret = xcalloc(1, sizeof(Stmt));
      ret->kind = S_RETURN;
      ret->as.expr = e->as.lambda.body;
      body->items = xcalloc(1, sizeof(Stmt *));
      body->items[0] = ret;
      body->n = 1;
      body->cap = 1;
      fn->as.def.body = body;
      return rt_func("lambda", e->as.lambda.nparams, NULL, fn);
    }
  }
  rt_fatal("invalid expression");
  return K_NONE;
}

void interp_install(void) {
  g_interp_call = interp_call;
}

Value interp_program(Program *p) {
  interp_install();
  Value *frame = xcalloc(1, sizeof(Value));
  int saved_flow = g_vm->flow;
  g_vm->flow = 0;
  exec_block(p->body, frame);
  g_vm->flow = saved_flow;
  free(frame);
  return K_NONE;
}
