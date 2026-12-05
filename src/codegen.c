#include "codegen.h"
#include "fastgen.h"
#include "ir.h"
#include "irgen.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  int n;
} Counter;

static int name_reassigned(Program *p, const char *name);
static int name_reassigned_expr(Expr *e, const char *name);
static int block_reassigns(Block *b, const char *name);

#ifndef PYREL_MACOS
#define PYREL_MACOS 0
#endif

static int alloc_slot(Cg *cg) {
  return ++cg->slot_top;
}

static int alloc_slots(Cg *cg, int n) {
  cg->slot_top += n;
  return cg->slot_top - n + 1;
}

static void emit_expr(Cg *cg, Expr *e);

static void emit_call_runtime(Cg *cg, const char *name) {
  emit(cg, "call %s", name);
}

/* A comparison in an integer loop is the hottest branch in any program, and
   routing it through rt_truthy meant two calls per iteration. Booleans are
   tag 3, so a value that admits to being one is tested inline; everything
   else still goes through rt_truthy. */
static void emit_truthy_jump(Cg *cg, int target, int jump_if_true) {
  int slow = new_label(cg);
  int done = new_label(cg);
  emit(cg, "mov r9d, eax");
  emit(cg, "and r9d, 3");
  emit(cg, "cmp r9d, 3");
  emit(cg, "jne .L%d", slow);
  emit(cg, "cmp rax, 3");
  emit(cg, "%s .L%d", jump_if_true ? "je" : "jne", target);
  emit(cg, "jmp .L%d", done);
  mark(cg, slow);
  emit(cg, "mov @1, rax");
  emit_call_runtime(cg, "rt_truthy");
  emit(cg, "test eax, eax");
  emit(cg, "%s .L%d", jump_if_true ? "jnz" : "jz", target);
  mark(cg, done);
}

static void emit_load_var(Cg *cg, Expr *e) {
  if (e->slot >= 0) {
    emit(cg, "mov rax, [rbp-%d]", (e->slot + 1) * 8);
  } else {
    emit(cg, "lea @1, [rip+.LC%d]", cg_string(cg, e->as.s));
    emit_call_runtime(cg, "rt_global_get");
  }
}

static void emit_store_named(Cg *cg, const char *name, int slot) {
  if (slot >= 0) {
    emit(cg, "mov [rbp-%d], rax", (slot + 1) * 8);
  } else {
    emit(cg, "lea @1, [rip+.LC%d]", cg_string(cg, name));
    emit(cg, "mov @2, rax");
    emit_call_runtime(cg, "rt_global_set");
  }
}

/* Both operands are tagged ints, so a 61-bit payload plus two tag bits is the
   whole domain. `add r10, r11` lands on tag bits "10" and `sub 1` fixes them;
   the result is only legal if its payload survived in 61 bits, so the tagged
   word is compared against the tagged bounds rather than untagged and
   re-tagged. Out of range falls through to the runtime, which promotes to
   float instead of wrapping. */
static void emit_bound_guard(Cg *cg, int slow) {
  emit(cg, "movabs rdx, 0x3FFFFFFFFFFFFFFD");
  emit(cg, "cmp r10, rdx");
  emit(cg, "jg .L%d", slow);
  emit(cg, "movabs rdx, 0xC000000000000001");
  emit(cg, "cmp r10, rdx");
  emit(cg, "jl .L%d", slow);
}

static void emit_int_arith(Cg *cg, int temp, int is_add, const char *op) {
  int slow = new_label(cg);
  int done = new_label(cg);
  emit(cg, "mov r11, rax");
  emit(cg, "mov r10, [rbp-%d]", temp * 8);
  emit(cg, "mov r9d, r10d");
  emit(cg, "and r9d, 3");
  emit(cg, "cmp r9d, 1");
  emit(cg, "jne .L%d", slow);
  emit(cg, "mov r9d, r11d");
  emit(cg, "and r9d, 3");
  emit(cg, "cmp r9d, 1");
  emit(cg, "jne .L%d", slow);
  if (is_add) {
    emit(cg, "add r10, r11");
    emit(cg, "sub r10, 1");
  } else {
    emit(cg, "sub r10, r11");
    emit(cg, "add r10, 1");
  }
  emit_bound_guard(cg, slow);
  emit(cg, "mov rax, r10");
  emit(cg, "jmp .L%d", done);
  mark(cg, slow);
  emit(cg, "mov @1, [rbp-%d]", temp * 8);
  emit(cg, "mov @2, rax");
  emit_call_runtime(cg, op);
  mark(cg, done);
}

/* Multiply untags both sides, so the product is a 63-bit signed quantity and
   the overflow flag alone is not enough to know it stayed inside the
   language's 61-bit integers. */
static void emit_int_mul(Cg *cg, int temp) {
  int slow = new_label(cg);
  int done = new_label(cg);
  emit(cg, "mov r11, rax");
  emit(cg, "mov r10, [rbp-%d]", temp * 8);
  emit(cg, "mov r9d, r10d");
  emit(cg, "and r9d, 3");
  emit(cg, "cmp r9d, 1");
  emit(cg, "jne .L%d", slow);
  emit(cg, "mov r9d, r11d");
  emit(cg, "and r9d, 3");
  emit(cg, "cmp r9d, 1");
  emit(cg, "jne .L%d", slow);
  emit(cg, "sar r10, 2");
  emit(cg, "sar r11, 2");
  emit(cg, "imul r10, r11");
  emit(cg, "jo .L%d", slow);
  emit_bound_guard(cg, slow);
  emit(cg, "shl r10, 2");
  emit(cg, "or r10, 1");
  emit(cg, "mov rax, r10");
  emit(cg, "jmp .L%d", done);
  mark(cg, slow);
  emit(cg, "mov @1, [rbp-%d]", temp * 8);
  emit(cg, "mov @2, rax");
  emit_call_runtime(cg, "rt_mul");
  mark(cg, done);
}

/* Tagged ints order the same as their payloads because the tag sits below the
   value, so one cmp answers the comparison. The result is a boolean: PYREL_TRUE
   is 3, PYREL_FALSE is 7, and both fit in a 32-bit register. */
static void emit_int_cmp(Cg *cg, int temp, int op, const char *opname) {
  int slow = new_label(cg);
  int done = new_label(cg);
  const char *cc = "e";
  switch (op) {
    case OP_EQ: cc = "e"; break;
    case OP_NE: cc = "ne"; break;
    case OP_LT: cc = "l"; break;
    case OP_LE: cc = "le"; break;
    case OP_GT: cc = "g"; break;
    case OP_GE: cc = "ge"; break;
    default: break;
  }
  emit(cg, "mov r11, rax");
  emit(cg, "mov r10, [rbp-%d]", temp * 8);
  emit(cg, "mov r9d, r10d");
  emit(cg, "and r9d, 3");
  emit(cg, "cmp r9d, 1");
  emit(cg, "jne .L%d", slow);
  emit(cg, "mov r9d, r11d");
  emit(cg, "and r9d, 3");
  emit(cg, "cmp r9d, 1");
  emit(cg, "jne .L%d", slow);
  emit(cg, "cmp r10, r11");
  emit(cg, "mov eax, 7");
  emit(cg, "mov ecx, 3");
  emit(cg, "cmov%s eax, ecx", cc);
  emit(cg, "jmp .L%d", done);
  mark(cg, slow);
  emit(cg, "mov @1, [rbp-%d]", temp * 8);
  emit(cg, "mov @2, rax");
  emit_call_runtime(cg, opname);
  mark(cg, done);
}

static void emit_expr(Cg *cg, Expr *e) {
  switch (e->kind) {
    case EX_INT:
      emit(cg, "movabs rax, 0x%llx", (unsigned long long)(((uint64_t)(int64_t)e->as.i << 2) | 1u));
      break;
    case EX_FLOAT:
      emit(cg, "movsd xmm0, [rip+.LF%d]", cg_float(cg, e->as.f));
      emit_call_runtime(cg, "rt_float");
      break;
    case EX_STR:
      emit(cg, "lea @1, [rip+.LC%d]", cg_string(cg, e->as.s));
      emit_call_runtime(cg, "rt_string_lit");
      break;
    case EX_BOOL:
      emit(cg, "movabs rax, %d", e->as.b ? 3 : 7);
      break;
    case EX_NONE:
      emit(cg, "movabs rax, 11");
      break;
    case EX_VAR:
      emit_load_var(cg, e);
      break;
    case EX_BIN: {
      int temp = alloc_slot(cg);
      emit_expr(cg, e->as.bin.left);
      emit(cg, "mov [rbp-%d], rax", temp * 8);
      if (e->as.bin.op == OP_AND || e->as.bin.op == OP_OR) {
        int skip = new_label(cg);
        int end = new_label(cg);
        emit_truthy_jump(cg, skip, e->as.bin.op == OP_OR);
        emit_expr(cg, e->as.bin.right);
        emit(cg, "jmp .L%d", end);
        mark(cg, skip);
        emit(cg, "mov rax, [rbp-%d]", temp * 8);
        mark(cg, end);
        break;
      }
      emit_expr(cg, e->as.bin.right);
      if (e->as.bin.op == OP_ADD || e->as.bin.op == OP_SUB) {
        emit_int_arith(cg, temp, e->as.bin.op == OP_ADD,
                       e->as.bin.op == OP_ADD ? "rt_add" : "rt_sub");
        break;
      }
      if (e->as.bin.op == OP_MUL) {
        emit_int_mul(cg, temp);
        break;
      }
      if (e->as.bin.op == OP_EQ || e->as.bin.op == OP_NE ||
          e->as.bin.op == OP_LT || e->as.bin.op == OP_LE ||
          e->as.bin.op == OP_GT || e->as.bin.op == OP_GE) {
        const char *cmpop = "rt_lt";
        switch (e->as.bin.op) {
          case OP_EQ: cmpop = "rt_eq"; break;
          case OP_NE: cmpop = "rt_ne"; break;
          case OP_LE: cmpop = "rt_le"; break;
          case OP_GT: cmpop = "rt_gt"; break;
          case OP_GE: cmpop = "rt_ge"; break;
          default: break;
        }
        emit_int_cmp(cg, temp, e->as.bin.op, cmpop);
        break;
      }
      emit(cg, "mov @1, [rbp-%d]", temp * 8);
      emit(cg, "mov @2, rax");
      const char *op = "rt_add";
      switch (e->as.bin.op) {
        case OP_ADD: op = "rt_add"; break;
        case OP_SUB: op = "rt_sub"; break;
        case OP_MUL: op = "rt_mul"; break;
        case OP_DIV: op = "rt_div"; break;
        case OP_MOD: op = "rt_mod"; break;
        case OP_POW: op = "rt_pow"; break;
        case OP_FLOORDIV: op = "rt_floordiv"; break;
        case OP_IN: op = "rt_contains"; break;
        case OP_BITOR: op = "rt_bitor"; break;
        case OP_BITXOR: op = "rt_bitxor"; break;
        case OP_BITAND: op = "rt_bitand"; break;
        case OP_SHL: op = "rt_shl"; break;
        case OP_SHR: op = "rt_shr"; break;
        case OP_EQ: op = "rt_eq"; break;
        case OP_NE: op = "rt_ne"; break;
        case OP_LT: op = "rt_lt"; break;
        case OP_LE: op = "rt_le"; break;
        case OP_GT: op = "rt_gt"; break;
        case OP_GE: op = "rt_ge"; break;
        default: break;
      }
      emit_call_runtime(cg, op);
      break;
    }
    case EX_UN:
      emit_expr(cg, e->as.un.value);
      emit(cg, "mov @1, rax");
      const char *uop = "rt_not";
      if (e->as.un.op == UN_NEG) uop = "rt_neg";
      if (e->as.un.op == UN_BITNOT) uop = "rt_bitnot";
      emit_call_runtime(cg, uop);
      break;
    case EX_CALL: {
      int fnslot = alloc_slot(cg);
      int argc = e->as.call.argc;
      int argbase = alloc_slots(cg, argc);
      emit_expr(cg, e->as.call.callee);
      emit(cg, "mov [rbp-%d], rax", fnslot * 8);
      for (int i = argc - 1; i >= 0; i--) {
        emit_expr(cg, e->as.call.args[i]);
        emit(cg, "mov [rbp-%d], rax", (argbase + argc - 1 - i) * 8);
      }
      emit(cg, "mov @1, [rbp-%d]", fnslot * 8);
      emit(cg, "lea @2, [rbp-%d]", (argbase + argc - 1) * 8);
      emit(cg, "mov @3d, %d", argc);
      emit_call_runtime(cg, "rt_call");
      break;
    }
    case EX_INDEX: {
      int base = alloc_slot(cg);
      emit_expr(cg, e->as.index.base);
      emit(cg, "mov [rbp-%d], rax", base * 8);
      emit_expr(cg, e->as.index.index);
      emit(cg, "mov @1, [rbp-%d]", base * 8);
      emit(cg, "mov @2, rax");
      emit_call_runtime(cg, "rt_index");
      break;
    }
    case EX_LIST: {
      int n = e->as.list.n;
      int base = alloc_slots(cg, n);
      for (int i = n - 1; i >= 0; i--) {
        emit_expr(cg, e->as.list.items[i]);
        emit(cg, "mov [rbp-%d], rax", (base + n - 1 - i) * 8);
      }
      emit(cg, "lea @1, [rbp-%d]", (base + n - 1) * 8);
      emit(cg, "mov edx, %d", n);
      emit_call_runtime(cg, "rt_list");
      break;
    }
    case EX_ATTR: {
      int base = alloc_slot(cg);
      emit_expr(cg, e->as.attr.base);
      emit(cg, "mov [rbp-%d], rax", base * 8);
      emit(cg, "mov @1, [rbp-%d]", base * 8);
      emit(cg, "lea @2, [rip+.LC%d]", cg_string(cg, e->as.attr.name));
      emit_call_runtime(cg, "rt_getattr");
      break;
    }
    case EX_DICT: {
      int n = e->as.dict.n;
      int base = alloc_slots(cg, n * 2);
      for (int i = 0; i < n; i++) {
        emit_expr(cg, e->as.dict.keys[i]);
        emit(cg, "mov [rbp-%d], rax", (base + n * 2 - 1 - i * 2) * 8);
        emit_expr(cg, e->as.dict.values[i]);
        emit(cg, "mov [rbp-%d], rax", (base + n * 2 - 2 - i * 2) * 8);
      }
      if (n > 0) emit(cg, "lea @1, [rbp-%d]", (base + n * 2 - 1) * 8);
      else emit(cg, "mov @1, 0");
      emit(cg, "mov @2d, %d", n);
      emit_call_runtime(cg, "rt_dict_pairs");
      break;
    }
    case EX_SLICE: {
      int base = alloc_slot(cg);
      int start = alloc_slot(cg);
      int end = alloc_slot(cg);
      emit_expr(cg, e->as.slice.base);
      emit(cg, "mov [rbp-%d], rax", base * 8);
      if (e->as.slice.start) emit_expr(cg, e->as.slice.start);
      else emit(cg, "movabs rax, 11");
      emit(cg, "mov [rbp-%d], rax", start * 8);
      if (e->as.slice.end) emit_expr(cg, e->as.slice.end);
      else emit(cg, "movabs rax, 11");
      emit(cg, "mov [rbp-%d], rax", end * 8);
      emit(cg, "mov @1, [rbp-%d]", base * 8);
      emit(cg, "mov @2, [rbp-%d]", start * 8);
      emit(cg, "mov @3, [rbp-%d]", end * 8);
      emit_call_runtime(cg, "rt_slice");
      break;
    }
    case EX_LAMBDA: {
      emit(cg, "lea @1, [rip+.LC%d]", cg_string(cg, "lambda"));
      emit(cg, "mov edx, %d", e->as.lambda.nparams);
      emit(cg, "lea @3, [rip+PYREL_fn_%d]", e->as.lambda.fn_id);
      emit(cg, "mov @4d, 0");
      emit_call_runtime(cg, "rt_func");
      break;
    }
  }
}

static void emit_make_func(Cg *cg, Stmt *s) {
  emit(cg, "lea @1, [rip+.LC%d]", cg_string(cg, s->as.def.name));
  emit(cg, "mov edx, %d", s->as.def.nparams);
  emit(cg, "lea @3, [rip+PYREL_fn_%d]", s->as.def.fn_id);
  emit(cg, "mov @4d, 0");
  emit_call_runtime(cg, "rt_func");
}

static void emit_stmt(Cg *cg, Stmt *s);

static void emit_block(Cg *cg, Block *b) {
  for (int i = 0; i < b->n; i++) emit_stmt(cg, b->items[i]);
}

static void emit_class(Cg *cg, Stmt *s) {
  int slot = alloc_slot(cg);
  emit(cg, "lea @1, [rip+.LC%d]", cg_string(cg, s->as.cls.name));
  emit_call_runtime(cg, "rt_class");
  emit(cg, "mov [rbp-%d], rax", slot * 8);
  for (int i = 0; i < s->as.cls.nbases; i++) {
    emit(cg, "mov @1, [rbp-%d]", slot * 8);
    emit(cg, "lea @2, [rip+.LC%d]", cg_string(cg, s->as.cls.bases[i]));
    emit_call_runtime(cg, "rt_class_add_base");
    emit(cg, "mov rax, [rbp-%d]", slot * 8);
  }
  emit_store_named(cg, s->as.cls.name, s->slot);
  for (int i = 0; i < s->as.cls.body->n; i++) {
    Stmt *m = s->as.cls.body->items[i];
    if (m->kind != S_DEF && m->kind != S_ASSIGN) continue;
    const char *name = m->kind == S_DEF ? m->as.def.name : m->as.assign.name;
    if (m->kind == S_DEF) emit_make_func(cg, m);
    else emit_expr(cg, m->as.assign.value);
    emit(cg, "mov @1, [rbp-%d]", slot * 8);
    emit(cg, "lea @2, [rip+.LC%d]", cg_string(cg, name));
    emit(cg, "mov @3, rax");
    emit_call_runtime(cg, "rt_setattr");
  }
}

static void emit_stmt(Cg *cg, Stmt *s) {
  switch (s->kind) {
    case S_EXPR:
      emit_expr(cg, s->as.expr);
      break;
    case S_ASSIGN:
      emit_expr(cg, s->as.assign.value);
      emit_store_named(cg, s->as.assign.name, s->as.assign.slot);
      break;
    case S_SETATTR: {
      int base = alloc_slot(cg);
      emit_expr(cg, s->as.setattr.base);
      emit(cg, "mov [rbp-%d], rax", base * 8);
      emit_expr(cg, s->as.setattr.value);
      emit(cg, "mov @1, [rbp-%d]", base * 8);
      emit(cg, "lea @2, [rip+.LC%d]", cg_string(cg, s->as.setattr.name));
      emit(cg, "mov @3, rax");
      emit_call_runtime(cg, "rt_setattr");
      break;
    }
    case S_SETITEM: {
      int base = alloc_slot(cg);
      int idx = alloc_slot(cg);
      emit_expr(cg, s->as.setitem.base);
      emit(cg, "mov [rbp-%d], rax", base * 8);
      emit_expr(cg, s->as.setitem.index);
      emit(cg, "mov [rbp-%d], rax", idx * 8);
      emit_expr(cg, s->as.setitem.value);
      emit(cg, "mov @1, [rbp-%d]", base * 8);
      emit(cg, "mov @2, [rbp-%d]", idx * 8);
      emit(cg, "mov @3, rax");
      emit_call_runtime(cg, "rt_setitem");
      break;
    }
    case S_IF: {
      int end = new_label(cg);
      int next = new_label(cg);
      emit_expr(cg, s->as.cond.cond);
      emit_truthy_jump(cg, next, 0);
      emit_block(cg, s->as.cond.body);
      emit(cg, "jmp .L%d", end);
      mark(cg, next);
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        int after = new_label(cg);
        emit_expr(cg, s->as.cond.elifs[i].cond);
        emit_truthy_jump(cg, after, 0);
        emit_block(cg, s->as.cond.elifs[i].body);
        emit(cg, "jmp .L%d", end);
        mark(cg, after);
      }
      if (s->as.cond.otherwise) emit_block(cg, s->as.cond.otherwise);
      mark(cg, end);
      break;
    }
    case S_WHILE: {
      int start = new_label(cg);
      int end = new_label(cg);
      mark(cg, start);
      emit_expr(cg, s->as.loop.cond);
      emit_truthy_jump(cg, end, 0);
      if (cg->loop_depth < 64) {
        cg->breaks[cg->loop_depth] = end;
        cg->continues[cg->loop_depth] = start;
        cg->loop_depth++;
      }
      emit_block(cg, s->as.loop.body);
      if (cg->loop_depth > 0) cg->loop_depth--;
      emit(cg, "jmp .L%d", start);
      mark(cg, end);
      break;
    }
    case S_FOR: {
      int iterable = alloc_slot(cg);
      int iterator = alloc_slot(cg);
      int start = new_label(cg);
      int end = new_label(cg);
      emit_expr(cg, s->as.forloop.iter);
      emit(cg, "mov [rbp-%d], rax", iterable * 8);
      emit(cg, "mov @1, [rbp-%d]", iterable * 8);
      emit_call_runtime(cg, "rt_iter");
      emit(cg, "mov [rbp-%d], rax", iterator * 8);
      mark(cg, start);
      emit(cg, "mov @1, [rbp-%d]", iterator * 8);
      emit_call_runtime(cg, "rt_iter_next");
      emit(cg, "cmp rax, 11");
      emit(cg, "je .L%d", end);
      if (s->as.forloop.slot >= 0) emit(cg, "mov [rbp-%d], rax", (s->as.forloop.slot + 1) * 8);
      else {
        emit(cg, "lea @1, [rip+.LC%d]", cg_string(cg, s->as.forloop.var));
        emit(cg, "mov @2, rax");
        emit_call_runtime(cg, "rt_global_set");
      }
      if (cg->loop_depth < 64) {
        cg->breaks[cg->loop_depth] = end;
        cg->continues[cg->loop_depth] = start;
        cg->loop_depth++;
      }
      emit_block(cg, s->as.forloop.body);
      if (cg->loop_depth > 0) cg->loop_depth--;
      emit(cg, "jmp .L%d", start);
      mark(cg, end);
      break;
    }
    case S_DEF:
      emit_make_func(cg, s);
      emit_store_named(cg, s->as.def.name, s->slot);
      break;
    case S_CLASS:
      emit_class(cg, s);
      break;
    case S_BLOCK:
      for (int i = 0; i < s->as.block->n; i++) emit_stmt(cg, s->as.block->items[i]);
      break;
    case S_RETURN:
      if (s->as.expr) emit_expr(cg, s->as.expr);
      else emit(cg, "movabs rax, 11");
      emit(cg, "jmp .L%d", cg->ret_label);
      break;
    case S_BREAK:
      if (cg->loop_depth > 0) emit(cg, "jmp .L%d", cg->breaks[cg->loop_depth - 1]);
      break;
    case S_CONTINUE:
      if (cg->loop_depth > 0) emit(cg, "jmp .L%d", cg->continues[cg->loop_depth - 1]);
      break;
    case S_IMPORT: {
      int slot = alloc_slot(cg);
      emit(cg, "lea @1, [rip+.LC%d]", cg_string(cg, s->as.import.module));
      emit_call_runtime(cg, "rt_string_lit");
      emit(cg, "mov @1, rax");
      emit_call_runtime(cg, "rt_import");
      emit(cg, "mov [rbp-%d], rax", slot * 8);
      if (s->as.import.bind_module) {
        emit_store_named(cg, s->as.import.aliases[0], -1);
      } else if (s->as.import.star) {
        emit(cg, "mov @1, [rbp-%d]", slot * 8);
        emit_call_runtime(cg, "rt_import_star");
      } else {
        for (int i = 0; i < s->as.import.nnames; i++) {
          emit(cg, "mov @1, [rbp-%d]", slot * 8);
          emit(cg, "lea @2, [rip+.LC%d]", cg_string(cg, s->as.import.names[i]));
          emit_call_runtime(cg, "rt_getattr");
          emit(cg, "lea @1, [rip+.LC%d]", cg_string(cg, s->as.import.aliases[i]));
          emit(cg, "mov @2, rax");
          emit_call_runtime(cg, "rt_global_set");
        }
      }
      break;
    }
    case S_PASS:
      break;
  }
}

static void collect_defs(Block *b, Vec *out) {
  for (int i = 0; i < b->n; i++) {
    Stmt *s = b->items[i];
    switch (s->kind) {
      case S_DEF:
        vec_push(out, s);
        break;
      case S_CLASS:
        for (int j = 0; j < s->as.cls.body->n; j++) {
          if (s->as.cls.body->items[j]->kind == S_DEF) vec_push(out, s->as.cls.body->items[j]);
        }
        break;
      case S_IF:
        collect_defs(s->as.cond.body, out);
        for (int j = 0; j < s->as.cond.nelifs; j++) collect_defs(s->as.cond.elifs[j].body, out);
        if (s->as.cond.otherwise) collect_defs(s->as.cond.otherwise, out);
        break;
      case S_WHILE:
        collect_defs(s->as.loop.body, out);
        break;
      case S_FOR:
        collect_defs(s->as.forloop.body, out);
        break;
      case S_BLOCK:
        collect_defs(s->as.block, out);
        break;
      default:
        break;
    }
  }
}

static void count_expr(Counter *c, Expr *e) {
  if (!e) return;
  switch (e->kind) {
    case EX_BIN:
      c->n++;
      count_expr(c, e->as.bin.left);
      count_expr(c, e->as.bin.right);
      break;
    case EX_UN:
      count_expr(c, e->as.un.value);
      break;
    case EX_CALL:
      c->n++;
      c->n += e->as.call.argc;
      count_expr(c, e->as.call.callee);
      for (int i = 0; i < e->as.call.argc; i++) count_expr(c, e->as.call.args[i]);
      break;
    case EX_INDEX:
      c->n++;
      count_expr(c, e->as.index.base);
      count_expr(c, e->as.index.index);
      break;
    case EX_LIST:
      c->n += e->as.list.n;
      for (int i = 0; i < e->as.list.n; i++) count_expr(c, e->as.list.items[i]);
      break;
    case EX_ATTR:
      c->n++;
      count_expr(c, e->as.attr.base);
      break;
    case EX_DICT:
      c->n += e->as.dict.n * 2;
      for (int i = 0; i < e->as.dict.n; i++) {
        count_expr(c, e->as.dict.keys[i]);
        count_expr(c, e->as.dict.values[i]);
      }
      break;
    case EX_SLICE:
      c->n += 3;
      count_expr(c, e->as.slice.base);
      count_expr(c, e->as.slice.start);
      count_expr(c, e->as.slice.end);
      break;
    default:
      break;
  }
}

static void count_block(Counter *c, Block *b);

static void count_stmt(Counter *c, Stmt *s) {
  switch (s->kind) {
    case S_EXPR:
      count_expr(c, s->as.expr);
      break;
    case S_ASSIGN:
      count_expr(c, s->as.assign.value);
      break;
    case S_SETATTR:
      c->n++;
      count_expr(c, s->as.setattr.base);
      count_expr(c, s->as.setattr.value);
      break;
    case S_SETITEM:
      c->n += 2;
      count_expr(c, s->as.setitem.base);
      count_expr(c, s->as.setitem.index);
      count_expr(c, s->as.setitem.value);
      break;
    case S_IF:
      count_expr(c, s->as.cond.cond);
      count_block(c, s->as.cond.body);
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        count_expr(c, s->as.cond.elifs[i].cond);
        count_block(c, s->as.cond.elifs[i].body);
      }
      if (s->as.cond.otherwise) count_block(c, s->as.cond.otherwise);
      break;
    case S_WHILE:
      count_expr(c, s->as.loop.cond);
      count_block(c, s->as.loop.body);
      break;
    case S_FOR:
      c->n += 2;
      count_expr(c, s->as.forloop.iter);
      count_block(c, s->as.forloop.body);
      break;
    case S_CLASS:
      c->n++;
      for (int i = 0; i < s->as.cls.body->n; i++) {
        Stmt *m = s->as.cls.body->items[i];
        if (m->kind == S_ASSIGN) count_expr(c, m->as.assign.value);
      }
      break;
    case S_IMPORT:
      c->n++;
      break;
    case S_RETURN:
      count_expr(c, s->as.expr);
      break;
    default:
      break;
  }
}

static void count_block(Counter *c, Block *b) {
  for (int i = 0; i < b->n; i++) count_stmt(c, b->items[i]);
}

static void emit_function(Cg *cg, const char *name, int fn_id, Block *body, int nlocals, int nparams) {
  Counter counter;
  counter.n = nlocals;
  count_block(&counter, body);
  int reserve = PYREL_MACOS ? 0 : 32;
  int frame = ((reserve + counter.n * 8 + 15) / 16) * 16;
  cg->slot_top = nlocals;
  cg->frame_size = frame;
  cg->ret_label = new_label(cg);
  cg->loop_depth = 0;

  emit(cg, ".text");
  emit(cg, ".globl %s", name);
  emit(cg, "%s:", name);
  emit(cg, "push rbp");
  emit(cg, "mov rbp, rsp");
  emit(cg, "sub rsp, %d", frame);
  for (int i = 0; i < nparams; i++) {
    emit(cg, "mov rax, [@1+%d]", i * 8);
    emit(cg, "mov [rbp-%d], rax", (i + 1) * 8);
  }
  emit_block(cg, body);
  mark(cg, cg->ret_label);
  emit(cg, "mov rsp, rbp");
  emit(cg, "pop rbp");
  emit(cg, "ret");
  (void)fn_id;
}

static void collect_lambda_expr(Expr *e, Vec *out) {
  if (!e) return;
  switch (e->kind) {
    case EX_BIN:
      collect_lambda_expr(e->as.bin.left, out);
      collect_lambda_expr(e->as.bin.right, out);
      break;
    case EX_UN:
      collect_lambda_expr(e->as.un.value, out);
      break;
    case EX_CALL:
      collect_lambda_expr(e->as.call.callee, out);
      for (int i = 0; i < e->as.call.argc; i++) collect_lambda_expr(e->as.call.args[i], out);
      break;
    case EX_INDEX:
      collect_lambda_expr(e->as.index.base, out);
      collect_lambda_expr(e->as.index.index, out);
      break;
    case EX_LIST:
      for (int i = 0; i < e->as.list.n; i++) collect_lambda_expr(e->as.list.items[i], out);
      break;
    case EX_ATTR:
      collect_lambda_expr(e->as.attr.base, out);
      break;
    case EX_DICT:
      for (int i = 0; i < e->as.dict.n; i++) {
        collect_lambda_expr(e->as.dict.keys[i], out);
        collect_lambda_expr(e->as.dict.values[i], out);
      }
      break;
    case EX_SLICE:
      collect_lambda_expr(e->as.slice.base, out);
      collect_lambda_expr(e->as.slice.start, out);
      collect_lambda_expr(e->as.slice.end, out);
      break;
    case EX_LAMBDA:
      vec_push(out, e);
      collect_lambda_expr(e->as.lambda.body, out);
      break;
    default:
      break;
  }
}

static void collect_lambda_block(Block *b, Vec *out) {
  for (int i = 0; i < b->n; i++) {
    Stmt *s = b->items[i];
    switch (s->kind) {
      case S_EXPR: collect_lambda_expr(s->as.expr, out); break;
      case S_ASSIGN: collect_lambda_expr(s->as.assign.value, out); break;
      case S_SETATTR:
        collect_lambda_expr(s->as.setattr.base, out);
        collect_lambda_expr(s->as.setattr.value, out);
        break;
      case S_SETITEM:
        collect_lambda_expr(s->as.setitem.base, out);
        collect_lambda_expr(s->as.setitem.index, out);
        collect_lambda_expr(s->as.setitem.value, out);
        break;
      case S_IF:
        collect_lambda_expr(s->as.cond.cond, out);
        collect_lambda_block(s->as.cond.body, out);
        for (int j = 0; j < s->as.cond.nelifs; j++) {
          collect_lambda_expr(s->as.cond.elifs[j].cond, out);
          collect_lambda_block(s->as.cond.elifs[j].body, out);
        }
        if (s->as.cond.otherwise) collect_lambda_block(s->as.cond.otherwise, out);
        break;
      case S_WHILE:
        collect_lambda_expr(s->as.loop.cond, out);
        collect_lambda_block(s->as.loop.body, out);
        break;
      case S_FOR:
        collect_lambda_expr(s->as.forloop.iter, out);
        collect_lambda_block(s->as.forloop.body, out);
        break;
      case S_RETURN: collect_lambda_expr(s->as.expr, out); break;
      case S_CLASS: collect_lambda_block(s->as.cls.body, out); break;
      case S_BLOCK: collect_lambda_block(s->as.block, out); break;
      default: break;
    }
  }
}

static int is_top_def(Program *p, Stmt *s) {
  for (int i = 0; i < p->body->n; i++)
    if (p->body->items[i] == s) return 1;
  return 0;
}

static int name_duplicated(Program *p, const char *name) {
  int n = 0;
  for (int i = 0; i < p->body->n; i++) {
    Stmt *s = p->body->items[i];
    if (s->kind == S_DEF && !strcmp(s->as.def.name, name)) n++;
  }
  return n > 1;
}

static int name_reassigned(Program *p, const char *name) {
  return block_reassigns(p->body, name);
}

static int name_reassigned_expr(Expr *e, const char *name) {
  if (!e) return 0;
  switch (e->kind) {
    case EX_BIN:
      return name_reassigned_expr(e->as.bin.left, name) || name_reassigned_expr(e->as.bin.right, name);
    case EX_UN:
      return name_reassigned_expr(e->as.un.value, name);
    case EX_CALL:
      if (name_reassigned_expr(e->as.call.callee, name)) return 1;
      for (int i = 0; i < e->as.call.argc; i++)
        if (name_reassigned_expr(e->as.call.args[i], name)) return 1;
      return 0;
    case EX_INDEX:
      return name_reassigned_expr(e->as.index.base, name) || name_reassigned_expr(e->as.index.index, name);
    case EX_LIST:
      for (int i = 0; i < e->as.list.n; i++)
        if (name_reassigned_expr(e->as.list.items[i], name)) return 1;
      return 0;
    case EX_ATTR:
      return name_reassigned_expr(e->as.attr.base, name);
    case EX_DICT:
      for (int i = 0; i < e->as.dict.n; i++) {
        if (name_reassigned_expr(e->as.dict.keys[i], name)) return 1;
        if (name_reassigned_expr(e->as.dict.values[i], name)) return 1;
      }
      return 0;
    case EX_SLICE:
      return name_reassigned_expr(e->as.slice.base, name) ||
             name_reassigned_expr(e->as.slice.start, name) ||
             name_reassigned_expr(e->as.slice.end, name);
    default:
      return 0;
  }
}

static int block_reassigns(Block *b, const char *name) {
  for (int i = 0; i < b->n; i++) {
    Stmt *s = b->items[i];
    switch (s->kind) {
      case S_ASSIGN:
        if (!strcmp(s->as.assign.name, name)) return 1;
        if (name_reassigned_expr(s->as.assign.value, name)) return 1;
        break;
      case S_SETATTR:
        if (name_reassigned_expr(s->as.setattr.base, name)) return 1;
        if (name_reassigned_expr(s->as.setattr.value, name)) return 1;
        break;
      case S_SETITEM:
        if (name_reassigned_expr(s->as.setitem.base, name)) return 1;
        if (name_reassigned_expr(s->as.setitem.index, name)) return 1;
        if (name_reassigned_expr(s->as.setitem.value, name)) return 1;
        break;
      case S_EXPR:
        if (name_reassigned_expr(s->as.expr, name)) return 1;
        break;
      case S_IF:
        if (name_reassigned_expr(s->as.cond.cond, name)) return 1;
        if (block_reassigns(s->as.cond.body, name)) return 1;
        for (int j = 0; j < s->as.cond.nelifs; j++) {
          if (name_reassigned_expr(s->as.cond.elifs[j].cond, name)) return 1;
          if (block_reassigns(s->as.cond.elifs[j].body, name)) return 1;
        }
        if (s->as.cond.otherwise && block_reassigns(s->as.cond.otherwise, name)) return 1;
        break;
      case S_WHILE:
        if (name_reassigned_expr(s->as.loop.cond, name)) return 1;
        if (block_reassigns(s->as.loop.body, name)) return 1;
        break;
      case S_FOR:
        if (name_reassigned_expr(s->as.forloop.iter, name)) return 1;
        if (block_reassigns(s->as.forloop.body, name)) return 1;
        break;
      case S_RETURN:
        if (name_reassigned_expr(s->as.expr, name)) return 1;
        break;
      case S_CLASS:
        if (block_reassigns(s->as.cls.body, name)) return 1;
        break;
      case S_BLOCK:
        if (block_reassigns(s->as.block, name)) return 1;
        break;
      default:
        break;
    }
  }
  return 0;
}

void cg_init(Cg *cg) {
  memset(cg, 0, sizeof(*cg));
  emit_init(&cg->e);
}

char *cg_generate(Program *p) {
  Cg cg;
  cg_init(&cg);
  emit(&cg, ".intel_syntax noprefix");
  emit(&cg, ".code64");

  Vec defs;
  memset(&defs, 0, sizeof(defs));
  collect_defs(p->body, &defs);

  IrCand *cands = xcalloc(defs.len ? defs.len : 1, sizeof(IrCand));
  int ncand = 0;
  for (size_t i = 0; i < defs.len; i++) {
    Stmt *s = defs.data[i];
    if (!is_top_def(p, s)) continue;
    if (name_duplicated(p, s->as.def.name)) continue;
    if (name_reassigned(p, s->as.def.name)) continue;
    if (s->as.def.nparams > 4) continue;
    IrCand *c = &cands[ncand++];
    c->name = s->as.def.name;
    c->fn_id = s->as.def.fn_id;
    c->nparams = s->as.def.nparams;
    c->body = s->as.def.body;
    c->nslots = s->as.def.nslots;
  }

  IrSet *irs = irgen_build(cands, ncand);

  for (size_t i = 0; i < defs.len; i++) {
    Stmt *s = defs.data[i];
    IrEntry *e = irgen_entry(irs, s->as.def.fn_id);
    int ir_ok = e && e->ok && e->ir;
    char *name = xstrfmt(ir_ok ? "PYREL_gen_%d" : "PYREL_fn_%d", s->as.def.fn_id);
    emit_function(&cg, name, s->as.def.fn_id, s->as.def.body, s->as.def.nslots, s->as.def.nparams);
    free(name);
    if (ir_ok) {
      IrAlloc *al = ir_alloc(e->ir);
      char *text = ir_emit_asm(e->ir, al, s->as.def.nslots);
      emit(&cg, "%s", text);
      free(text);
      free(al->loc);
      free(al);
    }
  }

  Vec lambdas;
  memset(&lambdas, 0, sizeof(lambdas));
  collect_lambda_block(p->body, &lambdas);
  for (size_t i = 0; i < defs.len; i++) {
    collect_lambda_block(((Stmt *)defs.data[i])->as.def.body, &lambdas);
  }
  for (size_t i = 0; i < lambdas.len; i++) {
    Expr *e = lambdas.data[i];
    Block *body = xcalloc(1, sizeof(Block));
    Stmt *ret = xcalloc(1, sizeof(Stmt));
    ret->kind = S_RETURN;
    ret->as.expr = e->as.lambda.body;
    body->items = xcalloc(1, sizeof(Stmt *));
    body->items[0] = ret;
    body->n = 1;
    body->cap = 1;
    char *name = xstrfmt("PYREL_fn_%d", e->as.lambda.fn_id);
    emit_function(&cg, name, e->as.lambda.fn_id, body, e->as.lambda.nslots, e->as.lambda.nparams);
    free(name);
  }

  emit_function(&cg, "PYREL_main", -1, p->body, 0, 0);

  emit(&cg, ".section .rdata,\"dr\"");
  for (size_t i = 0; i < cg.e.strings.len; i++) {
    char *s = cg.e.strings.data[i];
    emit(&cg, ".LC%zu:", i);
    Str bytes;
    str_init(&bytes);
    str_puts(&bytes, ".byte ");
    size_t n = strlen(s);
    for (size_t j = 0; j <= n; j++) {
      if (j) str_putc(&bytes, ',');
      str_printf(&bytes, "0x%02x", (unsigned char)s[j]);
    }
    emit(&cg, "%s", bytes.data);
  }
  for (size_t i = 0; i < cg.e.floats.len; i++) {
    emit(&cg, ".LF%zu:", i);
    emit(&cg, ".double %.17g", *(double *)cg.e.floats.data[i]);
  }

  irgen_free(irs);
  free(cands);
  free(defs.data);
  free(lambdas.data);
  return emit_take(&cg.e);
}

char *cg_ir_dump(Program *p) {
  Vec defs;
  memset(&defs, 0, sizeof(defs));
  collect_defs(p->body, &defs);
  IrCand *cands = xcalloc(defs.len ? defs.len : 1, sizeof(IrCand));
  int ncand = 0;
  for (size_t i = 0; i < defs.len; i++) {
    Stmt *s = defs.data[i];
    if (!is_top_def(p, s)) continue;
    if (name_duplicated(p, s->as.def.name)) continue;
    if (name_reassigned(p, s->as.def.name)) continue;
    if (s->as.def.nparams > 4) continue;
    IrCand *c = &cands[ncand++];
    c->name = s->as.def.name;
    c->fn_id = s->as.def.fn_id;
    c->nparams = s->as.def.nparams;
    c->body = s->as.def.body;
    c->nslots = s->as.def.nslots;
  }
  IrSet *irs = irgen_build(cands, ncand);
  char *out = irgen_dump(irs);
  irgen_free(irs);
  free(cands);
  free(defs.data);
  return out;
}
