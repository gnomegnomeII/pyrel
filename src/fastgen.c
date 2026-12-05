#include "fastgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  T_OTHER = 0,
  T_INT = 1,
  T_BOOL = 2
};


static FastFn *ff_find(FastFn *fns, int nfns, const char *name) {
  for (int i = 0; i < nfns; i++)
    if (!strcmp(fns[i].name, name)) return &fns[i];
  return NULL;
}

static FastFn *ff_by_id(FastFn *fns, int nfns, int fn_id) {
  for (int i = 0; i < nfns; i++)
    if (fns[i].fn_id == fn_id) return &fns[i];
  return NULL;
}


static int texpr(Expr *e, FastFn *fns, int nfns);

static int tcall(Expr *e, FastFn *fns, int nfns) {
  if (e->as.call.callee->kind != EX_VAR) return T_OTHER;
  FastFn *f = ff_find(fns, nfns, e->as.call.callee->as.s);
  if (!f || f->impure) return T_OTHER;
  if (f->nparams != e->as.call.argc) return T_OTHER;
  for (int i = 0; i < e->as.call.argc; i++)
    if (texpr(e->as.call.args[i], fns, nfns) != T_INT) return T_OTHER;
  return T_INT;
}

static int texpr(Expr *e, FastFn *fns, int nfns) {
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
        int t = texpr(e->as.un.value, fns, nfns);
        return (t == T_INT || t == T_BOOL) ? T_BOOL : T_OTHER;
      }
      return texpr(e->as.un.value, fns, nfns) == T_INT ? T_INT : T_OTHER;
    case EX_BIN: {
      int op = e->as.bin.op;
      int l = texpr(e->as.bin.left, fns, nfns);
      int r = texpr(e->as.bin.right, fns, nfns);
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
      return tcall(e, fns, nfns);
    default:
      return T_OTHER;
  }
}

static int fast_stmt_ok(Stmt *s, FastFn *fns, int nfns);

static int fast_block_ok(Block *b, FastFn *fns, int nfns) {
  for (int i = 0; i < b->n; i++)
    if (!fast_stmt_ok(b->items[i], fns, nfns)) return 0;
  return 1;
}

static int fast_stmt_ok(Stmt *s, FastFn *fns, int nfns) {
  switch (s->kind) {
    case S_EXPR:
      return texpr(s->as.expr, fns, nfns) != T_OTHER;
    case S_ASSIGN:
      return s->as.assign.slot >= 0 && texpr(s->as.assign.value, fns, nfns) == T_INT;
    case S_IF: {
      int t = texpr(s->as.cond.cond, fns, nfns);
      if (t == T_OTHER) return 0;
      if (!fast_block_ok(s->as.cond.body, fns, nfns)) return 0;
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        int et = texpr(s->as.cond.elifs[i].cond, fns, nfns);
        if (et == T_OTHER) return 0;
        if (!fast_block_ok(s->as.cond.elifs[i].body, fns, nfns)) return 0;
      }
      if (s->as.cond.otherwise && !fast_block_ok(s->as.cond.otherwise, fns, nfns)) return 0;
      return 1;
    }
    case S_WHILE: {
      int t = texpr(s->as.loop.cond, fns, nfns);
      return t != T_OTHER && fast_block_ok(s->as.loop.body, fns, nfns);
    }
    case S_RETURN:
      return s->as.expr && texpr(s->as.expr, fns, nfns) == T_INT;
    case S_BREAK:
    case S_CONTINUE:
    case S_PASS:
      return 1;
    default:
      return 0;
  }
}

static int expr_has_call(Expr *e) {
  if (!e) return 0;
  switch (e->kind) {
    case EX_CALL:
      return 1;
    case EX_BIN:
      return expr_has_call(e->as.bin.left) || expr_has_call(e->as.bin.right);
    case EX_UN:
      return expr_has_call(e->as.un.value);
    case EX_INDEX:
      return expr_has_call(e->as.index.base) || expr_has_call(e->as.index.index);
    case EX_LIST:
      for (int i = 0; i < e->as.list.n; i++)
        if (expr_has_call(e->as.list.items[i])) return 1;
      return 0;
    case EX_ATTR:
      return expr_has_call(e->as.attr.base);
    case EX_DICT:
      for (int i = 0; i < e->as.dict.n; i++)
        if (expr_has_call(e->as.dict.keys[i]) || expr_has_call(e->as.dict.values[i])) return 1;
      return 0;
    case EX_SLICE:
      return expr_has_call(e->as.slice.base) || expr_has_call(e->as.slice.start) ||
             expr_has_call(e->as.slice.end);
    default:
      return 0;
  }
}

static int const_eval(Expr *e, int64_t *out) {
  if (!e) return 0;
  if (e->kind == EX_INT) {
    *out = e->as.i;
    return 1;
  }
  if (e->kind == EX_UN) {
    int64_t v;
    if (!const_eval(e->as.un.value, &v)) return 0;
    if (e->as.un.op == UN_NEG) {
      *out = -v;
      return 1;
    }
    if (e->as.un.op == UN_BITNOT) {
      *out = ~v;
      return 1;
    }
    return 0;
  }
  if (e->kind != EX_BIN) return 0;
  int64_t a, b;
  if (!const_eval(e->as.bin.left, &a) || !const_eval(e->as.bin.right, &b)) return 0;
  switch (e->as.bin.op) {
    case OP_ADD: *out = a + b; return 1;
    case OP_SUB: *out = a - b; return 1;
    case OP_MUL: *out = a * b; return 1;
    case OP_BITOR: *out = a | b; return 1;
    case OP_BITXOR: *out = a ^ b; return 1;
    case OP_BITAND: *out = a & b; return 1;
    case OP_SHL: *out = (int64_t)((uint64_t)a << (b & 63)); return 1;
    case OP_SHR: *out = a >> (b & 63); return 1;
    default: return 0;
  }
}

static const char *CALLEE_REGS[] = {"rbx", "r12", "r13", "r14", "r15"};
static const char *FAST_ARGS[] = {"rdi", "rsi", "rdx", "rcx"};

typedef struct {
  int uses[PYREL_MAX_SLOTS];
  int writes[PYREL_MAX_SLOTS];
} SlotInfo;

static void slot_scan_expr(Expr *e, SlotInfo *si) {
  if (!e) return;
  switch (e->kind) {
    case EX_VAR:
      if (e->slot >= 0 && e->slot < PYREL_MAX_SLOTS) si->uses[e->slot]++;
      break;
    case EX_BIN:
      slot_scan_expr(e->as.bin.left, si);
      slot_scan_expr(e->as.bin.right, si);
      break;
    case EX_UN:
      slot_scan_expr(e->as.un.value, si);
      break;
    case EX_CALL:
      slot_scan_expr(e->as.call.callee, si);
      for (int i = 0; i < e->as.call.argc; i++) slot_scan_expr(e->as.call.args[i], si);
      break;
    case EX_INDEX:
      slot_scan_expr(e->as.index.base, si);
      slot_scan_expr(e->as.index.index, si);
      break;
    case EX_LIST:
      for (int i = 0; i < e->as.list.n; i++) slot_scan_expr(e->as.list.items[i], si);
      break;
    case EX_ATTR:
      slot_scan_expr(e->as.attr.base, si);
      break;
    case EX_DICT:
      for (int i = 0; i < e->as.dict.n; i++) {
        slot_scan_expr(e->as.dict.keys[i], si);
        slot_scan_expr(e->as.dict.values[i], si);
      }
      break;
    case EX_SLICE:
      slot_scan_expr(e->as.slice.base, si);
      slot_scan_expr(e->as.slice.start, si);
      slot_scan_expr(e->as.slice.end, si);
      break;
    default:
      break;
  }
}

static void slot_scan_block(Block *b, SlotInfo *si);

static void slot_scan_stmt(Stmt *s, SlotInfo *si) {
  switch (s->kind) {
    case S_EXPR:
      slot_scan_expr(s->as.expr, si);
      break;
    case S_ASSIGN:
      if (s->as.assign.slot >= 0 && s->as.assign.slot < PYREL_MAX_SLOTS)
        si->writes[s->as.assign.slot]++;
      slot_scan_expr(s->as.assign.value, si);
      break;
    case S_IF:
      slot_scan_expr(s->as.cond.cond, si);
      slot_scan_block(s->as.cond.body, si);
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        slot_scan_expr(s->as.cond.elifs[i].cond, si);
        slot_scan_block(s->as.cond.elifs[i].body, si);
      }
      if (s->as.cond.otherwise) slot_scan_block(s->as.cond.otherwise, si);
      break;
    case S_WHILE:
      slot_scan_expr(s->as.loop.cond, si);
      slot_scan_block(s->as.loop.body, si);
      break;
    case S_FOR:
      if (s->as.forloop.slot >= 0 && s->as.forloop.slot < PYREL_MAX_SLOTS)
        si->writes[s->as.forloop.slot]++;
      slot_scan_expr(s->as.forloop.iter, si);
      slot_scan_block(s->as.forloop.body, si);
      break;
    case S_RETURN:
      slot_scan_expr(s->as.expr, si);
      break;
    default:
      break;
  }
}

static void slot_scan_block(Block *b, SlotInfo *si) {
  for (int i = 0; i < b->n; i++) slot_scan_stmt(b->items[i], si);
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

static int stmt_calls_name(Stmt *s, const char *name, int argc);

static int block_calls_name(Block *b, const char *name, int argc) {
  for (int i = 0; i < b->n; i++)
    if (stmt_calls_name(b->items[i], name, argc)) return 1;
  return 0;
}

static int stmt_calls_name(Stmt *s, const char *name, int argc) {
  switch (s->kind) {
    case S_EXPR:
      return expr_calls_name(s->as.expr, name, argc);
    case S_ASSIGN:
      return expr_calls_name(s->as.assign.value, name, argc);
    case S_IF:
      if (expr_calls_name(s->as.cond.cond, name, argc)) return 1;
      if (block_calls_name(s->as.cond.body, name, argc)) return 1;
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        if (expr_calls_name(s->as.cond.elifs[i].cond, name, argc)) return 1;
        if (block_calls_name(s->as.cond.elifs[i].body, name, argc)) return 1;
      }
      return s->as.cond.otherwise ? block_calls_name(s->as.cond.otherwise, name, argc) : 0;
    case S_WHILE:
      return expr_calls_name(s->as.loop.cond, name, argc) ||
             block_calls_name(s->as.loop.body, name, argc);
    case S_FOR:
      return expr_calls_name(s->as.forloop.iter, name, argc) ||
             block_calls_name(s->as.forloop.body, name, argc);
    case S_RETURN:
      return expr_calls_name(s->as.expr, name, argc);
    default:
      return 0;
  }
}

static int fast_memo_ok(FastFn *f) {
  if (f->nparams < 1 || f->nparams > 4) return 0;
  SlotInfo si;
  memset(&si, 0, sizeof(si));
  slot_scan_block(f->body, &si);
  for (int i = 0; i < f->nparams; i++)
    if (si.writes[i]) return 0;
  return block_calls_name(f->body, f->name, f->nparams);
}

static int fast_slot_reg(Cg *cg, int slot) {
  if (slot < 0 || slot >= PYREL_MAX_SLOTS) return -1;
  return cg->slot_reg[slot];
}

static const char *slot_operand(Cg *cg, int slot, char *buf, size_t cap) {
  int r = fast_slot_reg(cg, slot);
  if (r >= 0) return CALLEE_REGS[r];
  snprintf(buf, cap, "[rbp-%d]", (slot + 1) * 8);
  return buf;
}

static const char *reg_of(Cg *cg, Expr *e) {
  if (!e || e->kind != EX_VAR) return NULL;
  int r = fast_slot_reg(cg, e->slot);
  return r >= 0 ? CALLEE_REGS[r] : NULL;
}

static const char *cc_of(int op) {
  switch (op) {
    case OP_EQ: return "e";
    case OP_NE: return "ne";
    case OP_LT: return "l";
    case OP_LE: return "le";
    case OP_GT: return "g";
    default: return "ge";
  }
}

static void fast_expr_to(Cg *cg, Expr *e, FastFn *fns, int nfns, const char *dst);

static int fast_imm_bin(Cg *cg, int op, int64_t k) {
  switch (op) {
    case OP_ADD:
      if (k) emit(cg, "add rax, %lld", (long long)k);
      return 1;
    case OP_SUB:
      if (k) emit(cg, "sub rax, %lld", (long long)k);
      return 1;
    case OP_MUL:
      if (k == 0) {
        emit(cg, "xor eax, eax");
      } else if (k == 1) {
      } else if (k == -1) {
        emit(cg, "neg rax");
      } else {
        emit(cg, "mov r10, %lld", (long long)k);
        emit(cg, "imul rax, r10");
      }
      return 1;
    case OP_BITOR:
      if (k) emit(cg, "or rax, %lld", (long long)k);
      return 1;
    case OP_BITAND:
      emit(cg, "and rax, %lld", (long long)k);
      return 1;
    case OP_BITXOR:
      if (k) emit(cg, "xor rax, %lld", (long long)k);
      return 1;
    case OP_DIV:
      if (k == 0) {
        emit(cg, "sub rsp, 48");
        emit(cg, "call rt_divzero");
      } else if (k == 1) {
      } else if (k == -1) {
        emit(cg, "neg rax");
      } else {
        emit(cg, "mov r10, %lld", (long long)k);
        emit(cg, "cqo");
        emit(cg, "idiv r10");
      }
      return 1;
    case OP_MOD:
      if (k == 0) {
        emit(cg, "sub rsp, 48");
        emit(cg, "call rt_divzero");
      } else if (k == 1 || k == -1) {
        emit(cg, "xor eax, eax");
      } else {
        emit(cg, "mov r10, %lld", (long long)k);
        emit(cg, "cqo");
        emit(cg, "idiv r10");
        emit(cg, "mov rax, rdx");
      }
      return 1;
    case OP_SHL:
    case OP_SHR:
      if (k & 63) {
        emit(cg, "mov rcx, %lld", (long long)(k & 63));
        emit(cg, "%s rax, cl", op == OP_SHL ? "shl" : "sar");
      }
      return 1;
    case OP_EQ:
    case OP_NE:
    case OP_LT:
    case OP_LE:
    case OP_GT:
    case OP_GE:
      emit(cg, "cmp rax, %lld", (long long)k);
      emit(cg, "set%s al", cc_of(op));
      emit(cg, "movzx rax, al");
      return 1;
    default:
      return 0;
  }
}

static void fast_reg_bin(Cg *cg, int op) {
  switch (op) {
    case OP_ADD: emit(cg, "add rax, r10"); return;
    case OP_SUB: emit(cg, "sub rax, r10"); return;
    case OP_MUL: emit(cg, "imul rax, r10"); return;
    case OP_DIV: {
      int ok = new_label(cg);
      emit(cg, "test r10, r10");
      emit(cg, "jnz .L%d", ok);
      emit(cg, "sub rsp, 48");
      emit(cg, "call rt_divzero");
      emit(cg, ".L%d:", ok);
      emit(cg, "cqo");
      emit(cg, "idiv r10");
      return;
    }
    case OP_MOD: {
      int ok = new_label(cg);
      emit(cg, "test r10, r10");
      emit(cg, "jnz .L%d", ok);
      emit(cg, "sub rsp, 48");
      emit(cg, "call rt_divzero");
      emit(cg, ".L%d:", ok);
      emit(cg, "cqo");
      emit(cg, "idiv r10");
      emit(cg, "mov rax, rdx");
      return;
    }
    case OP_BITOR: emit(cg, "or rax, r10"); return;
    case OP_BITXOR: emit(cg, "xor rax, r10"); return;
    case OP_BITAND: emit(cg, "and rax, r10"); return;
    case OP_SHL:
      emit(cg, "mov rcx, r10");
      emit(cg, "shl rax, cl");
      return;
    case OP_SHR:
      emit(cg, "mov rcx, r10");
      emit(cg, "sar rax, cl");
      return;
    case OP_EQ:
    case OP_NE:
    case OP_LT:
    case OP_LE:
    case OP_GT:
    case OP_GE:
      emit(cg, "cmp rax, r10");
      emit(cg, "set%s al", cc_of(op));
      emit(cg, "movzx rax, al");
      return;
    default:
      emit(cg, "ud2");
      return;
  }
}

static void fast_args(Cg *cg, Expr *e, FastFn *fns, int nfns) {
  int argc = e->as.call.argc;
  if (argc <= 0) return;
  if (argc > 4) {
    emit(cg, "ud2");
    return;
  }
  if (argc == 1) {
    fast_expr_to(cg, e->as.call.args[0], fns, nfns, FAST_ARGS[0]);
    return;
  }
  for (int i = 0; i < argc; i++) {
    fast_expr_to(cg, e->as.call.args[i], fns, nfns, "rax");
    emit(cg, "push rax");
  }
  for (int i = argc - 1; i >= 0; i--)
    emit(cg, "pop %s", FAST_ARGS[i]);
}

static void fast_cond(Cg *cg, Expr *e, FastFn *fns, int nfns, int target, int if_true) {
  int64_t cv;
  if (const_eval(e, &cv)) {
    if ((cv != 0) == if_true) emit(cg, "jmp .L%d", target);
    return;
  }
  if (e->kind == EX_BIN) {
    int op = e->as.bin.op;
    if (op == OP_AND || op == OP_OR) {
      int skip = new_label(cg);
      fast_cond(cg, e->as.bin.left, fns, nfns, skip, op == OP_OR ? if_true : !if_true);
      fast_cond(cg, e->as.bin.right, fns, nfns, target, if_true);
      mark(cg, skip);
      return;
    }
    const char *jcc = NULL;
    if (op == OP_EQ) jcc = if_true ? "je" : "jne";
    else if (op == OP_NE) jcc = if_true ? "jne" : "je";
    else if (op == OP_LT) jcc = if_true ? "jl" : "jge";
    else if (op == OP_LE) jcc = if_true ? "jle" : "jg";
    else if (op == OP_GT) jcc = if_true ? "jg" : "jle";
    else if (op == OP_GE) jcc = if_true ? "jge" : "jl";
    if (jcc) {
      const char *lr = reg_of(cg, e->as.bin.left);
      if (lr) {
        if (const_eval(e->as.bin.right, &cv)) {
          emit(cg, "cmp %s, %lld", lr, (long long)cv);
        } else {
          fast_expr_to(cg, e->as.bin.right, fns, nfns, "r10");
          emit(cg, "cmp %s, r10", lr);
        }
      } else if (const_eval(e->as.bin.right, &cv)) {
        fast_expr_to(cg, e->as.bin.left, fns, nfns, "rax");
        emit(cg, "cmp rax, %lld", (long long)cv);
      } else {
        fast_expr_to(cg, e->as.bin.left, fns, nfns, "rax");
        fast_expr_to(cg, e->as.bin.right, fns, nfns, "r10");
        emit(cg, "cmp rax, r10");
      }
      emit(cg, "%s .L%d", jcc, target);
      return;
    }
  }
  if (e->kind == EX_UN && e->as.un.op == UN_NOT) {
    fast_cond(cg, e->as.un.value, fns, nfns, target, !if_true);
    return;
  }
  const char *er = reg_of(cg, e);
  if (er) {
    emit(cg, "test %s, %s", er, er);
  } else {
    fast_expr_to(cg, e, fns, nfns, "rax");
    emit(cg, "test rax, rax");
  }
  emit(cg, "%s .L%d", if_true ? "jnz" : "jz", target);
}

static void fast_expr_to(Cg *cg, Expr *e, FastFn *fns, int nfns, const char *dst) {
  int64_t cv;
  if (const_eval(e, &cv) && e->kind != EX_CALL) {
    emit(cg, "mov %s, %lld", dst, (long long)cv);
    return;
  }
  switch (e->kind) {
    case EX_INT:
      emit(cg, "mov %s, %lld", dst, (long long)e->as.i);
      break;
    case EX_VAR: {
      char buf[32];
      emit(cg, "mov %s, %s", dst, slot_operand(cg, e->slot, buf, sizeof(buf)));
      break;
    }
    case EX_BIN: {
      int op = e->as.bin.op;
      if (op == OP_AND || op == OP_OR) {
        int end = new_label(cg);
        fast_expr_to(cg, e->as.bin.left, fns, nfns, "rax");
        emit(cg, "test rax, rax");
        emit(cg, "%s .L%d", op == OP_OR ? "jnz" : "jz", end);
        fast_expr_to(cg, e->as.bin.right, fns, nfns, "rax");
        mark(cg, end);
        if (strcmp(dst, "rax")) emit(cg, "mov %s, rax", dst);
        break;
      }
      if ((op == OP_ADD || op == OP_SUB) && e->as.bin.right->kind == EX_INT) {
        const char *lr = reg_of(cg, e->as.bin.left);
        if (lr) {
          int64_t k = e->as.bin.right->as.i;
          if (op == OP_SUB) k = -k;
          if (k == 0) emit(cg, "mov %s, %s", dst, lr);
          else emit(cg, "lea %s, [%s%+lld]", dst, lr, (long long)k);
          break;
        }
      }
      fast_expr_to(cg, e->as.bin.left, fns, nfns, "rax");
      int done = 0;
      if (e->as.bin.right->kind == EX_INT)
        done = fast_imm_bin(cg, op, e->as.bin.right->as.i);
      if (!done) {
        if (expr_has_call(e->as.bin.right)) {
          emit(cg, "push rax");
          fast_expr_to(cg, e->as.bin.right, fns, nfns, "rax");
          emit(cg, "mov r10, rax");
          emit(cg, "pop rax");
        } else {
          fast_expr_to(cg, e->as.bin.right, fns, nfns, "r10");
        }
        fast_reg_bin(cg, op);
      }
      if (strcmp(dst, "rax")) emit(cg, "mov %s, rax", dst);
      break;
    }
    case EX_UN: {
      fast_expr_to(cg, e->as.un.value, fns, nfns, "rax");
      if (e->as.un.op == UN_NEG) {
        emit(cg, "neg rax");
      } else if (e->as.un.op == UN_BITNOT) {
        emit(cg, "not rax");
      } else if (e->as.un.op == UN_NOT) {
        emit(cg, "xor rax, 1");
      }
      if (strcmp(dst, "rax")) emit(cg, "mov %s, rax", dst);
      break;
    }
    case EX_CALL: {
      FastFn *f = NULL;
      if (e->as.call.callee->kind == EX_VAR)
        f = ff_find(fns, nfns, e->as.call.callee->as.s);
      if (!f || f->impure) {
        emit(cg, "ud2");
        break;
      }
      fast_args(cg, e, fns, nfns);
      emit(cg, "call PYREL_fast_%d", f->fn_id);
      if (strcmp(dst, "rax")) emit(cg, "mov %s, rax", dst);
      break;
    }
    default:
      emit(cg, "ud2");
      break;
  }
}

static void emit_fast_epilogue(Cg *cg) {
  if (cg->has_frame) {
    emit(cg, "mov rsp, rbp");
    emit(cg, "pop rbp");
  }
  for (int i = 4; i >= 0; i--)
    if (cg->saved_mask & (1 << i)) emit(cg, "pop %s", CALLEE_REGS[i]);
}

static int fast_tail_call(Cg *cg, Expr *e, FastFn *fns, int nfns) {
  if (!e || e->kind != EX_CALL) return 0;
  if (e->as.call.callee->kind != EX_VAR) return 0;
  FastFn *f = ff_find(fns, nfns, e->as.call.callee->as.s);
  if (!f || f->impure || f->memo) return 0;
  fast_args(cg, e, fns, nfns);
  emit_fast_epilogue(cg);
  emit(cg, "jmp PYREL_fast_%d", f->fn_id);
  return 1;
}

static void emit_memo_args(Cg *cg, FastFn *f) {
  for (int i = 0; i < f->nparams; i++) {
    char buf[32];
    emit(cg, "mov rax, %s", slot_operand(cg, i, buf, sizeof(buf)));
    emit(cg, "mov [rbp-%d], rax", cg->memo_off - i * 8);
  }
}

static void emit_memo_probe(Cg *cg, FastFn *f) {
  int miss = new_label(cg);
  emit_memo_args(cg, f);
  emit(cg, "mov rcx, %d", f->fn_id);
  emit(cg, "mov edx, %d", f->nparams);
  emit(cg, "lea r8, [rbp-%d]", cg->memo_off);
  emit(cg, "lea r9, [rbp-%d]", cg->memo_off - 40);
  emit(cg, "call rt_memo_hit");
  emit(cg, "test eax, eax");
  emit(cg, "jz .L%d", miss);
  emit(cg, "mov rax, [rbp-%d]", cg->memo_off - 40);
  emit_fast_epilogue(cg);
  emit(cg, "ret");
  mark(cg, miss);
}

static void emit_memo_store(Cg *cg) {
  emit(cg, "mov [rbp-%d], rax", cg->memo_off - 32);
  for (int i = 0; i < cg->memo_nargs; i++) {
    char buf[32];
    emit(cg, "mov r10, %s", slot_operand(cg, i, buf, sizeof(buf)));
    emit(cg, "mov [rbp-%d], r10", cg->memo_off - i * 8);
  }
  emit(cg, "mov rcx, %d", cg->memo_fn);
  emit(cg, "mov edx, %d", cg->memo_nargs);
  emit(cg, "lea r8, [rbp-%d]", cg->memo_off);
  emit(cg, "mov r9, [rbp-%d]", cg->memo_off - 32);
  emit(cg, "call rt_memo_put");
  emit(cg, "mov rax, [rbp-%d]", cg->memo_off - 32);
}

static int fast_stmt(Cg *cg, Stmt *s, FastFn *fns, int nfns);

static int fast_block(Cg *cg, Block *b, FastFn *fns, int nfns) {
  for (int i = 0; i < b->n; i++)
    if (fast_stmt(cg, b->items[i], fns, nfns)) return 1;
  return 0;
}

static int fast_stmt(Cg *cg, Stmt *s, FastFn *fns, int nfns) {
  switch (s->kind) {
    case S_EXPR:
      fast_expr_to(cg, s->as.expr, fns, nfns, "rax");
      return 0;
    case S_ASSIGN: {
      int r = fast_slot_reg(cg, s->as.assign.slot);
      fast_expr_to(cg, s->as.assign.value, fns, nfns, r >= 0 ? CALLEE_REGS[r] : "rax");
      if (r < 0) emit(cg, "mov [rbp-%d], rax", (s->as.assign.slot + 1) * 8);
      return 0;
    }
    case S_IF: {
      int end = new_label(cg);
      int next = new_label(cg);
      fast_cond(cg, s->as.cond.cond, fns, nfns, next, 0);
      int term = fast_block(cg, s->as.cond.body, fns, nfns);
      if (!term) emit(cg, "jmp .L%d", end);
      mark(cg, next);
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        int after = new_label(cg);
        fast_cond(cg, s->as.cond.elifs[i].cond, fns, nfns, after, 0);
        int t2 = fast_block(cg, s->as.cond.elifs[i].body, fns, nfns);
        if (!t2) emit(cg, "jmp .L%d", end);
        mark(cg, after);
      }
      int last = 0;
      if (s->as.cond.otherwise) last = fast_block(cg, s->as.cond.otherwise, fns, nfns);
      mark(cg, end);
      return last;
    }
    case S_WHILE: {
      int start = new_label(cg);
      int end = new_label(cg);
      mark(cg, start);
      fast_cond(cg, s->as.loop.cond, fns, nfns, end, 0);
      if (cg->loop_depth < 64) {
        cg->breaks[cg->loop_depth] = end;
        cg->continues[cg->loop_depth] = start;
        cg->loop_depth++;
      }
      fast_block(cg, s->as.loop.body, fns, nfns);
      if (cg->loop_depth > 0) cg->loop_depth--;
      emit(cg, "jmp .L%d", start);
      mark(cg, end);
      return 0;
    }
    case S_RETURN:
      if (fast_tail_call(cg, s->as.expr, fns, nfns)) return 1;
      fast_expr_to(cg, s->as.expr, fns, nfns, "rax");
      if (cg->memo_on) emit_memo_store(cg);
      emit_fast_epilogue(cg);
      emit(cg, "ret");
      return 1;
    case S_BREAK:
      if (cg->loop_depth > 0) emit(cg, "jmp .L%d", cg->breaks[cg->loop_depth - 1]);
      return 1;
    case S_CONTINUE:
      if (cg->loop_depth > 0) emit(cg, "jmp .L%d", cg->continues[cg->loop_depth - 1]);
      return 1;
    case S_PASS:
      return 0;
    default:
      emit(cg, "ud2");
      return 1;
  }
}

static void plan_fast_regs(Cg *cg, FastFn *f) {
  SlotInfo si;
  memset(&si, 0, sizeof(si));
  slot_scan_block(f->body, &si);
  for (int i = 0; i < PYREL_MAX_SLOTS; i++) cg->slot_reg[i] = -1;

  int free_mask = (1 << 5) - 1;
  for (int i = 0; i < f->nslots && i < PYREL_MAX_SLOTS; i++) {
    int hot = i < f->nparams || si.uses[i] > 1 || si.writes[i];
    if (!hot || !free_mask) continue;
    int r = 0;
    while (!(free_mask & (1 << r))) r++;
    free_mask &= ~(1 << r);
    cg->slot_reg[i] = r;
  }
  cg->saved_mask = ((1 << 5) - 1) & ~free_mask;

  int max_slot = -1;
  for (int i = 0; i < f->nslots && i < PYREL_MAX_SLOTS; i++) {
    int live = i < f->nparams || si.uses[i] || si.writes[i];
    if (live && cg->slot_reg[i] < 0 && i > max_slot) max_slot = i;
  }
  cg->has_frame = max_slot >= 0;
  cg->fast_frame = cg->has_frame ? ((max_slot + 1) * 8 + 15) & ~15 : 0;
}

static void emit_fast_prologue(Cg *cg, FastFn *f) {
  for (int i = 0; i < 5; i++)
    if (cg->saved_mask & (1 << i)) emit(cg, "push %s", CALLEE_REGS[i]);
  if (cg->has_frame) {
    emit(cg, "push rbp");
    emit(cg, "mov rbp, rsp");
    if (cg->memo_on) emit(cg, "and rsp, -16");
    if (cg->fast_frame) emit(cg, "sub rsp, %d", cg->fast_frame);
  }
  for (int i = 0; i < f->nparams; i++) {
    int r = fast_slot_reg(cg, i);
    if (r >= 0) emit(cg, "mov %s, %s", CALLEE_REGS[r], FAST_ARGS[i]);
    else emit(cg, "mov [rbp-%d], %s", (i + 1) * 8, FAST_ARGS[i]);
  }
}

static void emit_fast_wrapper(Cg *cg, FastFn *f) {
  int slow = new_label(cg);
  emit(cg, ".text");
  emit(cg, ".globl PYREL_fn_%d", f->fn_id);
  emit(cg, "PYREL_fn_%d:", f->fn_id);
  for (int i = 0; i < f->nparams; i++) {
    emit(cg, "mov rax, [@1+%d]", i * 8);
    emit(cg, "and eax, 3");
    emit(cg, "cmp eax, 1");
    emit(cg, "jne .L%d", slow);
  }
  emit(cg, "push rdi");
  emit(cg, "push rsi");
  for (int i = 0; i < f->nparams; i++) {
    emit(cg, "mov rax, [@1+%d]", i * 8);
    emit(cg, "sar rax, 2");
    emit(cg, "push rax");
  }
  for (int i = f->nparams - 1; i >= 0; i--)
    emit(cg, "pop %s", FAST_ARGS[i]);
  emit(cg, "call PYREL_fast_%d", f->fn_id);
  emit(cg, "shl rax, 2");
  emit(cg, "or rax, 1");
  emit(cg, "pop rsi");
  emit(cg, "pop rdi");
  emit(cg, "ret");
  mark(cg, slow);
  emit(cg, "jmp PYREL_gen_%d", f->fn_id);
}

static void emit_fast_function(Cg *cg, FastFn *f, FastFn *fns, int nfns) {
  plan_fast_regs(cg, f);
  cg->memo_on = f->memo;
  cg->memo_fn = f->fn_id;
  cg->memo_nargs = f->nparams;
  if (cg->memo_on && !cg->has_frame) {
    cg->has_frame = 1;
    cg->fast_frame = 0;
  }
  if (cg->memo_on) {
    cg->fast_frame = (cg->fast_frame + 48 + 15) & ~15;
    cg->memo_off = cg->fast_frame;
  }
  cg->slot_top = f->nslots;
  cg->frame_size = cg->fast_frame;
  cg->loop_depth = 0;

  emit(cg, ".text");
  emit(cg, ".globl PYREL_fast_%d", f->fn_id);
  emit(cg, "PYREL_fast_%d:", f->fn_id);
  emit_fast_prologue(cg, f);
  if (cg->memo_on) emit_memo_probe(cg, f);
  if (!fast_block(cg, f->body, fns, nfns)) {
    emit(cg, "xor eax, eax");
    if (cg->memo_on) emit_memo_store(cg);
    emit_fast_epilogue(cg);
    emit(cg, "ret");
  }
  emit_fast_wrapper(cg, f);
}


void fg_select(FastCand *cands, int n, FastFn **out, int *nout) {
  FastFn *fns = xcalloc((size_t)(n ? n : 1), sizeof(FastFn));
  int nfns = 0;
  for (int i = 0; i < n; i++) {
    FastFn *f = &fns[nfns++];
    f->name = cands[i].name;
    f->fn_id = cands[i].fn_id;
    f->nparams = cands[i].nparams;
    f->body = cands[i].body;
    f->nslots = cands[i].nslots;
  }
  int changed = 1;
  while (changed) {
    changed = 0;
    for (int i = 0; i < nfns; i++) {
      if (fns[i].impure) continue;
      if (!fast_block_ok(fns[i].body, fns, nfns)) {
        fns[i].impure = 1;
        changed = 1;
      }
    }
  }
  for (int i = 0; i < nfns; i++)
    if (!fns[i].impure) fns[i].memo = fast_memo_ok(&fns[i]);
  *out = fns;
  *nout = nfns;
}

FastFn *fg_by_id(FastFn *fns, int nfns, int fn_id) {
  return ff_by_id(fns, nfns, fn_id);
}

void fg_emit(Cg *cg, FastFn *fns, int nfns) {
  for (int i = 0; i < nfns; i++)
    if (!fns[i].impure) emit_fast_function(cg, &fns[i], fns, nfns);
}
