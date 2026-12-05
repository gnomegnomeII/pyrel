#include "interp.h"
#include "regions.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* Flow carries return/break/continue for one function activation. It lives on
   the C stack so worker threads running closures never share control state. */
typedef struct {
  int kind;
  Value ret;
} Flow;

typedef struct {
  unsigned long tid;
  Value *stack;
  size_t cap;
  size_t committed;
  int top;
  int depth;
} FrameArena;

typedef struct {
  FrameArena *fa;
  Flow *fl;
  Value *frame;
} Ctx;

#define FRAME_ARENAS 64
#define CALL_DEPTH_LIMIT 2000
#define INLINE_ARGS 8
#define STACK_RESERVE ((size_t)2 << 20)
#define STACK_COMMIT ((size_t)64 << 10)

static FrameArena g_arenas[FRAME_ARENAS];
static int g_narenas;
static char g_arena_lock;

/* Frames are addressed through a base pointer that never moves: the stack is
   reserved once and pages are committed as recursion deepens. A moving stack
   would strand every cached frame base the moment a call grew it. */
#define FRAME (cx->frame)

static FrameArena *arena_self(void) {
  unsigned long tid = pyrel_thread_id();
  int n = g_narenas;
  for (int i = 0; i < n; i++)
    if (g_arenas[i].tid == tid) return &g_arenas[i];
  while (__atomic_test_and_set(&g_arena_lock, __ATOMIC_ACQUIRE)) {}
  int idx = -1;
  n = g_narenas;
  for (int i = 0; i < n; i++)
    if (g_arenas[i].tid == tid) idx = i;
  if (idx < 0) {
    if (n >= FRAME_ARENAS) {
      __atomic_clear(&g_arena_lock, __ATOMIC_RELEASE);
      rt_fatal("too many interpreter threads");
    }
    g_arenas[n].tid = tid;
    g_arenas[n].stack = (Value *)pyrel_stack_new(STACK_RESERVE, STACK_COMMIT);
    if (!g_arenas[n].stack) {
      __atomic_clear(&g_arena_lock, __ATOMIC_RELEASE);
      rt_fatal("cannot reserve the interpreter frame stack");
    }
    g_arenas[n].cap = STACK_RESERVE;
    g_arenas[n].committed = STACK_COMMIT;
    idx = n;
    g_narenas = n + 1;
  }
  __atomic_clear(&g_arena_lock, __ATOMIC_RELEASE);
  return &g_arenas[idx];
}

static int fpush(FrameArena *fa, int n) {
  int base = fa->top;
  size_t need = (size_t)(base + n) * sizeof(Value);
  if (need > fa->committed) {
    if (need > fa->cap || !pyrel_stack_more(fa->stack, fa->committed, need))
      rt_fatal("interpreter frame stack exhausted (recursion too deep)");
    fa->committed = (need + STACK_COMMIT - 1) & ~(STACK_COMMIT - 1);
    if (fa->committed > fa->cap) fa->committed = fa->cap;
  }
  fa->top = base + n;
  return base;
}

static void fpop(FrameArena *fa, int n) {
  fa->top -= n;
  if (fa->top < 0) fa->top = 0;
}

static long g_ops;
static int g_prof;

#define FN_SLOTS 4096
static long g_fn_ops[FN_SLOTS];
static long g_fn_calls[FN_SLOTS];
static const char *g_fn_names[FN_SLOTS];
static const void *g_fn_defs[FN_SLOTS];
static int g_cur_fn;

static int fn_slot(const void *def, const char *name) {
  unsigned h = (unsigned)(((uintptr_t)def >> 4) & (FN_SLOTS - 1));
  for (int probe = 0; probe < FN_SLOTS; probe++) {
    int i = (int)((h + (unsigned)probe) & (FN_SLOTS - 1));
    if (!g_fn_defs[i]) {
      g_fn_defs[i] = def;
      g_fn_names[i] = name;
      return i;
    }
    if (g_fn_defs[i] == def) return i;
  }
  return 0;
}
static Value eval(Expr *e, int fbase, Ctx *cx);
static void exec_block(Block *b, int fbase, Ctx *cx);
static void exec_stmt(Stmt *s, int fbase, Ctx *cx);

/* Names resolve to an index once, then every read and write is a slot access
   instead of a hash probe on the string. */
static inline Value global_read(int *cache, const char *name) {
  int c = *cache;
  if (c < 0) c = *cache = rt_global_cell(name);
  return rt_gcell_get(c);
}

static inline void global_write(int *cache, const char *name, Value v) {
  int c = *cache;
  if (c < 0) c = *cache = rt_global_cell(name);
  rt_gcell_set(c, v);
}

/* The walker spends most of its time on numbers, so tagged ints are resolved
   here instead of in runtime.c. Overflow falls through to the generic
   operator, which promotes to float the same way every other backend does. */
static inline Value eval_operand(Expr *e, int fbase, Ctx *cx) {
  if (e->kind == EX_INT) return V_FROM_INT(e->as.i);
  if (e->kind == EX_VAR)
    return e->slot >= 0 ? FRAME[e->slot] : global_read(&e->cell, e->as.s);
  return eval(e, fbase, cx);
}

static inline int fast_truthy(Value v) {
  if (v == PYREL_FALSE || v == PYREL_NONE) return 0;
  if ((v & 3u) == 1u) return v != 1u;
  return rt_truthy(v);
}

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

static void exec_flow_block(Block *b, int fbase, Ctx *cx) {
  for (int i = 0; i < b->n; i++) {
    exec_stmt(b->items[i], fbase, cx);
    if (cx->fl->kind) return;
  }
}

static void exec_block(Block *b, int fbase, Ctx *cx) {
  for (int i = 0; i < b->n; i++) {
    exec_stmt(b->items[i], fbase, cx);
    if (cx->fl->kind) return;
  }
}

static void assign_name(Stmt *s, Value v, int fbase, Ctx *cx) {
  (void)fbase;
  if (s->as.assign.slot >= 0) FRAME[s->as.assign.slot] = v;
  else global_write(&s->as.assign.cell, s->as.assign.name, v);
}

static void make_class(Stmt *s, int fbase, Ctx *cx) {
  (void)fbase;
  Value cls = rt_class(s->as.cls.name);
  for (int i = 0; i < s->as.cls.nbases; i++)
    rt_class_add_base(cls, s->as.cls.bases[i]);
  for (int i = 0; i < s->as.cls.body->n; i++) {
    Stmt *m = s->as.cls.body->items[i];
    if (m->kind != S_DEF) continue;
    rt_setattr(cls, m->as.def.name, rt_func(m->as.def.name, m->as.def.nparams, NULL, m));
  }
  if (s->slot >= 0) FRAME[s->slot] = cls;
  else global_write(&s->cell, s->as.cls.name, cls);
}

static void exec_stmt(Stmt *s, int fbase, Ctx *cx) {
  rt_set_location(rt_source_path(), s->line, s->col);
  if (__builtin_expect(g_prof, 0)) {
    g_ops++;
    if (g_cur_fn >= 0) g_fn_ops[g_cur_fn]++;
  }
  Flow *fl = cx->fl;
  switch (s->kind) {
    case S_EXPR:
      eval(s->as.expr, fbase, cx);
      break;
    case S_SETATTR: {
      Value base = eval(s->as.setattr.base, fbase, cx);
      Value v = eval(s->as.setattr.value, fbase, cx);
      rt_setattr(base, s->as.setattr.name, v);
      break;
    }
    case S_SETITEM: {
      Value base = eval(s->as.setitem.base, fbase, cx);
      Value idx = eval(s->as.setitem.index, fbase, cx);
      Value v = eval(s->as.setitem.value, fbase, cx);
      rt_setitem(base, idx, v);
      break;
    }
    case S_ASSIGN: {
      Value v = eval(s->as.assign.value, fbase, cx);
      assign_name(s, v, fbase, cx);
      break;
    }
    case S_IF: {
      if (fast_truthy(eval(s->as.cond.cond, fbase, cx))) {
        exec_flow_block(s->as.cond.body, fbase, cx);
        break;
      }
      int matched = 0;
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        if (fast_truthy(eval(s->as.cond.elifs[i].cond, fbase, cx))) {
          exec_flow_block(s->as.cond.elifs[i].body, fbase, cx);
          matched = 1;
          break;
        }
      }
      if (!matched && s->as.cond.otherwise) exec_flow_block(s->as.cond.otherwise, fbase, cx);
      break;
    }
    case S_WHILE:
      while (fast_truthy(eval(s->as.loop.cond, fbase, cx))) {
        exec_flow_block(s->as.loop.body, fbase, cx);
        if (fl->kind == 2) {
          fl->kind = 0;
          break;
        }
        if (fl->kind == 3) {
          fl->kind = 0;
          continue;
        }
        if (fl->kind == 1) break;
      }
      break;
    case S_FOR: {
      Value seq = eval(s->as.forloop.iter, fbase, cx);
      int slot = s->as.forloop.slot;
      if (V_IS_OBJ(seq)) {
        Obj *o = (Obj *)(uintptr_t)seq;
        if (o->type == OBJ_LIST) {
          ListObj *l = (ListObj *)o;
          for (size_t i = 0; i < l->len; i++) {
            Value v = l->items[i];
            if (slot >= 0) FRAME[slot] = v;
            else global_write(&s->as.forloop.cell, s->as.forloop.var, v);
            exec_flow_block(s->as.forloop.body, fbase, cx);
            if (fl->kind == 2) { fl->kind = 0; break; }
            if (fl->kind == 3) { fl->kind = 0; continue; }
            if (fl->kind == 1) break;
          }
          break;
        }
        if (o->type == OBJ_RANGE) {
          RangeObj *r = (RangeObj *)o;
          int64_t step = r->step;
          if (!step) break;
          int64_t v = r->start;
          for (;;) {
            if (step > 0 ? v >= r->stop : v <= r->stop) break;
            if (slot >= 0) FRAME[slot] = V_FROM_INT(v);
            else global_write(&s->as.forloop.cell, s->as.forloop.var, V_FROM_INT(v));
            exec_flow_block(s->as.forloop.body, fbase, cx);
            if (fl->kind == 2) { fl->kind = 0; break; }
            if (fl->kind == 3) fl->kind = 0;
            if (fl->kind == 1) break;
            if (pyrel_add_ovf(v, step, &v)) break;
          }
          break;
        }
      }
      Value it = rt_iter(seq);
      for (;;) {
        Value v = rt_iter_next(it);
        if (v == PYREL_NONE) break;
        if (slot >= 0) FRAME[slot] = v;
        else global_write(&s->as.forloop.cell, s->as.forloop.var, v);
        exec_flow_block(s->as.forloop.body, fbase, cx);
        if (fl->kind == 2) { fl->kind = 0; break; }
        if (fl->kind == 3) { fl->kind = 0; continue; }
        if (fl->kind == 1) break;
      }
      break;
    }
    case S_DEF: {
      Value fn = rt_func(s->as.def.name, s->as.def.nparams, NULL, s);
      if (s->slot >= 0) FRAME[s->slot] = fn;
      else global_write(&s->cell, s->as.def.name, fn);
      break;
    }
    case S_CLASS:
      make_class(s, fbase, cx);
      break;
    case S_BLOCK:
      exec_block(s->as.block, fbase, cx);
      break;
    case S_RETURN:
      fl->ret = s->as.expr ? eval(s->as.expr, fbase, cx) : PYREL_NONE;
      fl->kind = 1;
      break;
    case S_BREAK:
      fl->kind = 2;
      break;
    case S_CONTINUE:
      fl->kind = 3;
      break;
    case S_IMPORT:
      do_import(s);
      break;
    case S_PASS:
      break;
  }
}

/* Arguments arrive in a C-stack buffer owned by the caller, so growing the
   frame arena inside the body cannot pull them out from under this copy. */
static Value call_ast_function(Stmt *def, Value *args, int n, Ctx *cx) {
  int slots = def->as.def.nslots > 0 ? def->as.def.nslots : 1;
  FrameArena *fa = cx->fa;
  if (fa->depth >= CALL_DEPTH_LIMIT)
    rt_fatal("recursion limit exceeded (%d nested calls)", CALL_DEPTH_LIMIT);
  fa->depth++;
  int saved_fn = g_cur_fn;
  if (__builtin_expect(g_prof, 0)) {
    g_cur_fn = fn_slot(def, def->as.def.name);
    g_fn_calls[g_cur_fn]++;
  }
  int fbase = fpush(fa, slots);
  memset(fa->stack + fbase, 0, sizeof(Value) * (size_t)slots);
  for (int i = 0; i < def->as.def.nparams && i < n; i++)
    fa->stack[fbase + i] = args[i];

  Flow inner;
  inner.kind = 0;
  inner.ret = PYREL_NONE;
  Ctx sub;
  sub.fa = fa;
  sub.fl = &inner;
  sub.frame = fa->stack + fbase;

  rt_trace_push(def->as.def.name, rt_source_path(), def->line);
  exec_block(def->as.def.body, fbase, &sub);
  rt_trace_pop();

  Value result = inner.ret;
  g_cur_fn = saved_fn;
  fpop(fa, slots);
  fa->depth--;
  return result;
}

static Value interp_call(Value fn, Value *args, int n) {
  if (V_IS_OBJ(fn) && ((Obj *)(uintptr_t)fn)->type == OBJ_FUNC) {
    FuncObj *f = (FuncObj *)(uintptr_t)fn;
    if (f->ast) {
      if (n != f->arity)
        rt_fatal("%s() expects %d arguments, got %d", f->name, f->arity, n);
      FrameArena *fa = arena_self();
      Flow fl;
      fl.kind = 0;
      fl.ret = PYREL_NONE;
      Ctx cx;
      cx.fa = fa;
      cx.fl = &fl;
      cx.frame = fa->stack;
      return call_ast_function((Stmt *)f->ast, args, n, &cx);
    }
  }
  return rt_call(fn, args, n);
}

static Value eval(Expr *e, int fbase, Ctx *cx) {
  if (__builtin_expect(g_prof, 0)) {
    g_ops++;
    if (g_cur_fn >= 0) g_fn_ops[g_cur_fn]++;
  }
  switch (e->kind) {
    case EX_INT: return V_FROM_INT(e->as.i);
    case EX_FLOAT: return rt_float(e->as.f);
    case EX_STR: return rt_string_lit(e->as.s);
    case EX_BOOL: return e->as.b ? PYREL_TRUE : PYREL_FALSE;
    case EX_NONE: return PYREL_NONE;
    case EX_VAR:
      return e->slot >= 0 ? FRAME[e->slot] : global_read(&e->cell, e->as.s);
    case EX_BIN: {
      if (e->as.bin.op == OP_AND) {
        Value l = eval(e->as.bin.left, fbase, cx);
        return fast_truthy(l) ? eval(e->as.bin.right, fbase, cx) : l;
      }
      if (e->as.bin.op == OP_OR) {
        Value l = eval(e->as.bin.left, fbase, cx);
        return fast_truthy(l) ? l : eval(e->as.bin.right, fbase, cx);
      }
      Value l = eval_operand(e->as.bin.left, fbase, cx);
      Value r = eval_operand(e->as.bin.right, fbase, cx);
      int op = e->as.bin.op;
      if (((l & 3u) == 1u) & ((r & 3u) == 1u)) {
        int64_t x = V_INT(l), y = V_INT(r), z = 0;
        switch (op) {
          case OP_ADD:
            if (!pyrel_add_ovf(x, y, &z) && pyrel_int_fits(z)) return V_FROM_INT(z);
            break;
          case OP_SUB:
            if (!pyrel_sub_ovf(x, y, &z) && pyrel_int_fits(z)) return V_FROM_INT(z);
            break;
          case OP_MUL:
            if (!pyrel_mul_ovf(x, y, &z) && pyrel_int_fits(z)) return V_FROM_INT(z);
            break;
          case OP_MOD:
            if (!y) rt_fatal("modulo by zero");
            return V_FROM_INT(x % y);
          case OP_FLOORDIV: {
            if (!y) rt_fatal("division by zero");
            if (x == INT64_MIN && y == -1) break;
            int64_t q = x / y;
            if ((x % y) && ((x < 0) != (y < 0))) q--;
            if (pyrel_int_fits(q)) return V_FROM_INT(q);
            break;
          }
          case OP_POW: {
            if (y < 0 || y > 62) break;
            int64_t result = 1;
            int ok = 1;
            for (int64_t i = 0; i < y; i++) {
              if (pyrel_mul_ovf(result, x, &result) || !pyrel_int_fits(result)) {
                ok = 0;
                break;
              }
            }
            if (ok) return V_FROM_INT(result);
            break;
          }
          case OP_BITAND: return V_FROM_INT(x & y);
          case OP_BITOR: return V_FROM_INT(x | y);
          case OP_BITXOR: return V_FROM_INT(x ^ y);
          case OP_EQ: return x == y ? PYREL_TRUE : PYREL_FALSE;
          case OP_NE: return x != y ? PYREL_TRUE : PYREL_FALSE;
          case OP_LT: return x < y ? PYREL_TRUE : PYREL_FALSE;
          case OP_LE: return x <= y ? PYREL_TRUE : PYREL_FALSE;
          case OP_GT: return x > y ? PYREL_TRUE : PYREL_FALSE;
          case OP_GE: return x >= y ? PYREL_TRUE : PYREL_FALSE;
          default: break;
        }
      }
      switch (op) {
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
      Value v = eval(e->as.un.value, fbase, cx);
      if (e->as.un.op == UN_NEG) return rt_neg(v);
      if (e->as.un.op == UN_BITNOT) return rt_bitnot(v);
      return rt_not(v);
    }
    case EX_CALL: {
      int argc = e->as.call.argc;
      Value callee = eval(e->as.call.callee, fbase, cx);
      Value stackbuf[INLINE_ARGS];
      Value *args = argc <= INLINE_ARGS ? stackbuf : xmalloc(sizeof(Value) * (size_t)argc);
      for (int i = 0; i < argc; i++) args[i] = eval(e->as.call.args[i], fbase, cx);
      Value r;
      if (V_IS_OBJ(callee) && ((Obj *)(uintptr_t)callee)->type == OBJ_FUNC) {
        FuncObj *f = (FuncObj *)(uintptr_t)callee;
        if (f->ast) {
          if (argc != f->arity)
            rt_fatal("%s() expects %d arguments, got %d", f->name, f->arity, argc);
          r = call_ast_function((Stmt *)f->ast, args, argc, cx);
        }
        else r = rt_call(callee, args, argc);
      } else {
        r = rt_call(callee, args, argc);
      }
      if (args != stackbuf) free(args);
      return r;
    }
    case EX_INDEX:
      return rt_index(eval(e->as.index.base, fbase, cx), eval(e->as.index.index, fbase, cx));
    case EX_SLICE: {
      Value base = eval(e->as.slice.base, fbase, cx);
      Value start = e->as.slice.start ? eval(e->as.slice.start, fbase, cx) : PYREL_NONE;
      Value end = e->as.slice.end ? eval(e->as.slice.end, fbase, cx) : PYREL_NONE;
      return rt_slice(base, start, end);
    }
    case EX_LIST: {
      int n = e->as.list.n;
      Value stackbuf[INLINE_ARGS];
      Value *items = n <= INLINE_ARGS ? stackbuf : xmalloc(sizeof(Value) * (size_t)n);
      for (int i = 0; i < n; i++) items[i] = eval(e->as.list.items[i], fbase, cx);
      Value v = rt_list(items, n);
      if (items != stackbuf) free(items);
      return v;
    }
    case EX_DICT: {
      int n = e->as.dict.n;
      int cells = n * 2;
      Value stackbuf[INLINE_ARGS * 2];
      Value *pairs = cells <= INLINE_ARGS * 2 ? stackbuf : xmalloc(sizeof(Value) * (size_t)cells);
      for (int i = 0; i < n; i++) {
        pairs[i * 2] = eval(e->as.dict.keys[i], fbase, cx);
        pairs[i * 2 + 1] = eval(e->as.dict.values[i], fbase, cx);
      }
      Value d = rt_dict_pairs(pairs, n);
      if (pairs != stackbuf) free(pairs);
      return d;
    }
    case EX_ATTR:
      return rt_getattr(eval(e->as.attr.base, fbase, cx), e->as.attr.name);
    case EX_LAMBDA: {
      Stmt *fn = xcalloc(1, sizeof(Stmt));
      fn->kind = S_DEF;
      fn->slot = -1;
      fn->cell = -1;
      fn->as.def.name = "lambda";
      fn->as.def.params = e->as.lambda.params;
      fn->as.def.nparams = e->as.lambda.nparams;
      fn->as.def.nslots = e->as.lambda.nslots;
      fn->as.def.fn_id = e->as.lambda.fn_id;
      Block *body = xcalloc(1, sizeof(Block));
      Stmt *ret = xcalloc(1, sizeof(Stmt));
      ret->kind = S_RETURN;
      ret->slot = -1;
      ret->cell = -1;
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
  return PYREL_NONE;
}

static void report_ops(void) {
  fprintf(stderr, "pyrel ops: %ld\n", g_ops);
  long total = 0;
  for (int i = 0; i < FN_SLOTS; i++) total += g_fn_ops[i];
  fprintf(stderr, "accounted: %ld\n", total);
  for (int rank = 0; rank < 15; rank++) {
    long best = 0;
    int bi = -1;
    for (int i = 0; i < FN_SLOTS; i++) {
      if (g_fn_ops[i] > best) {
        best = g_fn_ops[i];
        bi = i;
      }
    }
    if (bi < 0) break;
    fprintf(stderr, "%10ld  %8ld calls  %s\n", best, g_fn_calls[bi], g_fn_names[bi] ? g_fn_names[bi] : "?");
    g_fn_ops[bi] = 0;
    g_fn_calls[bi] = 0;
  }
}

void interp_install(void) {
  static int hooked;
  g_interp_call = interp_call;
  if (!hooked && getenv("PYREL_OPS")) {
    hooked = 1;
    g_prof = 1;
    atexit(report_ops);
  }
}

Value interp_program(Program *p) {
  interp_install();
  FrameArena *fa = arena_self();
  Flow fl;
  fl.kind = 0;
  fl.ret = PYREL_NONE;
  Ctx cx;
  cx.fa = fa;
  cx.fl = &fl;
  int fbase = fpush(fa, 1);
  cx.frame = fa->stack + fbase;
  fa->stack[fbase] = PYREL_NONE;
  g_ops = 0;
  exec_block(p->body, fbase, &cx);
  if (getenv("PYREL_OPS")) fprintf(stderr, "pyrel ops: %ld\n", g_ops);
  fpop(fa, 1);
  fa->top = 0;
  return PYREL_NONE;
}
