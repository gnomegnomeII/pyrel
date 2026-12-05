#include "ir.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *ALLREGS[12] = {
  "rsi", "rdi", "r8", "r9", "rbx", "r12", "r13", "r14", "r15", "rdx", "rcx", "r11"
};

#define REG_R11 11

typedef struct {
  int dreg;
  int doff;
  int sreg;
  int soff;
  int simm;
  int64_t imm;
} Move;

static void ins(Str *s, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  char buf[512];
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  str_puts(s, buf);
  str_putc(s, '\n');
}

typedef struct {
  IrFunc *f;
  IrAlloc *a;
  Str *s;
  int memo_off;
  int frame;
  int saved_mask;
  uint8_t *isc;
  int64_t *cval;
  int zero_check;
} Em;

static int spill_off(IrAlloc *a, IrVal v) {
  return 8 * (a->loc[v].spill + 1);
}

static void load_val(Em *em, const char *reg, IrVal v) {
  IrAlloc *a = em->a;
  if (a->loc[v].reg >= 0) ins(em->s, "mov %s, %s", reg, ALLREGS[a->loc[v].reg]);
  else ins(em->s, "mov %s, [rbp-%d]", reg, spill_off(a, v));
}

static void store_val(Em *em, IrVal v, const char *reg) {
  IrAlloc *a = em->a;
  if (a->loc[v].reg >= 0) ins(em->s, "mov %s, %s", ALLREGS[a->loc[v].reg], reg);
  else ins(em->s, "mov [rbp-%d], %s", spill_off(a, v), reg);
}

static void const_table(IrFunc *f, uint8_t **isc, int64_t **cv) {
  uint8_t *c = xcalloc(f->nvals ? f->nvals : 1, 1);
  int64_t *v = xcalloc(f->nvals ? f->nvals : 1, sizeof(int64_t));
  for (uint32_t i = 0; i < f->ninsts; i++) {
    IrInst *in = &f->insts[i];
    if (in->op == IR_CONST && in->dst != IR_NONE && in->dst < f->nvals) {
      c[in->dst] = 1;
      v[in->dst] = in->imm;
    }
  }
  *isc = c;
  *cv = v;
}

static void emit_move(Em *em, const Move *m) {
  Str *s = em->s;
  if (m->simm) {
    ins(s, "mov rax, %lld", (long long)m->imm);
    if (m->dreg >= 0) ins(s, "mov %s, rax", ALLREGS[m->dreg]);
    else ins(s, "mov [rbp-%d], rax", m->doff);
    return;
  }
  if (m->dreg >= 0 && m->sreg >= 0) {
    ins(s, "mov %s, %s", ALLREGS[m->dreg], ALLREGS[m->sreg]);
  } else if (m->dreg >= 0) {
    ins(s, "mov %s, [rbp-%d]", ALLREGS[m->dreg], m->soff);
  } else if (m->sreg >= 0) {
    ins(s, "mov [rbp-%d], %s", m->doff, ALLREGS[m->sreg]);
  } else {
    ins(s, "mov r10, [rbp-%d]", m->soff);
    ins(s, "mov [rbp-%d], r10", m->doff);
  }
}

static void emit_moves(Em *em, Move *mv, int n) {
  int done[128];
  int left = n;
  memset(done, 0, sizeof(done));
  int guard = 0;
  while (left > 0 && guard++ < 128) {
    int pick = -1;
    for (int i = 0; i < n; i++) {
      if (done[i]) continue;
      int blocked = 0;
      if (mv[i].dreg >= 0) {
        for (int j = 0; j < n; j++) {
          if (done[j] || j == i) continue;
          if (!mv[j].simm && mv[j].sreg == mv[i].dreg) {
            blocked = 1;
            break;
          }
        }
      }
      if (!blocked) {
        pick = i;
        break;
      }
    }
    if (pick < 0) {
      for (int i = 0; i < n; i++) {
        if (done[i] || mv[i].simm || mv[i].sreg < 0) continue;
        int src = mv[i].sreg;
        ins(em->s, "mov r11, %s", ALLREGS[src]);
        for (int j = 0; j < n; j++)
          if (!done[j] && !mv[j].simm && mv[j].sreg == src) mv[j].sreg = REG_R11;
        break;
      }
      continue;
    }
    emit_move(em, &mv[pick]);
    done[pick] = 1;
    left--;
  }
}

static void stack_off_to_move(Em *em, IrVal v, Move *m) {
  IrAlloc *a = em->a;
  memset(m, 0, sizeof(*m));
  m->sreg = -1;
  if (a->loc[v].reg >= 0) m->sreg = a->loc[v].reg;
  else m->soff = spill_off(a, v);
  m->dreg = -1;
  m->doff = 0;
}

static void jump_moves(Em *em, IrBlockId target, uint32_t off, int n) {
  IrBlock *tb = &em->f->blocks[target];
  (void)n;
  Move mv[128];
  int nm = 0;
  for (uint32_t i = 0; i < tb->nparams && nm < 128; i++) {
    IrVal arg = em->f->jargs[off + i];
    stack_off_to_move(em, arg, &mv[nm]);
    IrVal pv = tb->params[i];
    if (em->a->loc[pv].reg >= 0) {
      mv[nm].dreg = em->a->loc[pv].reg;
      mv[nm].doff = 0;
    } else {
      mv[nm].dreg = -1;
      mv[nm].doff = spill_off(em->a, pv);
    }
    nm++;
  }
  emit_moves(em, mv, nm);
}

static void emit_jmp(Em *em, IrBlock *b, IrInst *t) {
  IrBlockId target = t->args[0];
  (void)b;
  jump_moves(em, target, (uint32_t)t->imm, t->nargs);
  ins(em->s, "jmp .Lir%d_b%u", em->f->fn_id, target);
}

static void emit_br(Em *em, IrBlockId bi, IrInst *t) {
  IrFunc *f = em->f;
  IrVal cond = t->args[0];
  if (em->a->loc[cond].reg >= 0)
    ins(em->s, "test %s, %s", ALLREGS[em->a->loc[cond].reg], ALLREGS[em->a->loc[cond].reg]);
  else {
    load_val(em, "r10", cond);
    ins(em->s, "test r10, r10");
  }
  IrBlockId tv = t->args[1];
  IrBlockId fv = t->args[2];
  uint32_t toff = (uint32_t)((uint64_t)t->imm >> 32);
  uint32_t eoff = (uint32_t)((uint64_t)t->imm & 0xffffffffu);
  ins(em->s, "jnz .Lir%d_t%u", f->fn_id, bi);
  jump_moves(em, fv, eoff, (int)f->blocks[fv].nparams);
  ins(em->s, "jmp .Lir%d_b%u", f->fn_id, fv);
  ins(em->s, ".Lir%d_t%u:", f->fn_id, bi);
  jump_moves(em, tv, toff, (int)f->blocks[tv].nparams);
  ins(em->s, "jmp .Lir%d_b%u", f->fn_id, tv);
}

static void emit_epilogue(Em *em) {
  ins(em->s, "mov rsp, rbp");
  ins(em->s, "pop rbp");
  for (int i = 8; i >= 4; i--)
    if (em->saved_mask & (1 << i)) ins(em->s, "pop %s", ALLREGS[i]);
  ins(em->s, "ret");
}

static void emit_ret(Em *em, IrInst *t) {
  IrFunc *f = em->f;
  if (t->nargs) {
    IrVal v = t->args[0];
    if (em->a->loc[v].reg >= 0) ins(em->s, "mov rax, %s", ALLREGS[em->a->loc[v].reg]);
    else ins(em->s, "mov rax, [rbp-%d]", spill_off(em->a, v));
  } else {
    ins(em->s, "xor eax, eax");
  }
  if (f->memo) {
    int res = em->memo_off - 48;
    ins(em->s, "mov [rbp-%d], rax", res);
    ins(em->s, "mov rcx, %d", f->fn_id);
    ins(em->s, "mov edx, %d", (int)f->nparams);
    ins(em->s, "lea r8, [rbp-%d]", em->memo_off);
    ins(em->s, "mov r9, [rbp-%d]", res);
    ins(em->s, "call rt_memo_put");
    ins(em->s, "mov rax, [rbp-%d]", res);
  }
  emit_epilogue(em);
}

static const char *ALU_NAME[] = {
  "", "add", "sub", "imul", "", "", "and", "or", "xor", "shl", "sar", "", "", "", "", "", "", ""
};

static void emit_bin(Em *em, IrInst *in) {
  IrAlloc *a = em->a;
  uint8_t *isc = em->isc;
  int64_t *cval = em->cval;
  IrVal av = in->args[0];
  IrVal bv = in->nargs > 1 ? in->args[1] : IR_NONE;
  int areg = a->loc[av].reg;
  int breg = bv != IR_NONE ? a->loc[bv].reg : -1;
  int dreg = a->loc[in->dst].reg;
  char bo[64];
  int bimm = bv != IR_NONE && isc[bv];
  if (bimm) snprintf(bo, sizeof(bo), "%lld", (long long)cval[bv]);
  else if (breg >= 0) snprintf(bo, sizeof(bo), "%s", ALLREGS[breg]);
  else if (bv != IR_NONE) snprintf(bo, sizeof(bo), "[rbp-%d]", spill_off(a, bv));
  else snprintf(bo, sizeof(bo), "0");

  int op = in->op;
  if (op == IR_DIV || op == IR_MOD) {
    int zc = em->zero_check++;
    if (bimm && cval[bv] == 0) {
      ins(em->s, "sub rsp, 48");
      ins(em->s, "call rt_divzero");
      return;
    }
    if (!bimm) {
      ins(em->s, "cmp %s, 0", bo);
      ins(em->s, "jne .Lir%d_z%d", em->f->fn_id, zc);
      ins(em->s, "sub rsp, 48");
      ins(em->s, "call rt_divzero");
      ins(em->s, ".Lir%d_z%d:", em->f->fn_id, zc);
    }
    load_val(em, "rax", av);
    ins(em->s, "cqo");
    if (bimm) {
      ins(em->s, "mov r10, %lld", (long long)cval[bv]);
      ins(em->s, "idiv r10");
    } else {
      ins(em->s, "idiv %s", bo);
    }
    if (op == IR_MOD) ins(em->s, "mov rax, rdx");
    store_val(em, in->dst, "rax");
    return;
  }
  if (op == IR_SHL || op == IR_SHR) {
    load_val(em, "rax", av);
    if (bimm) {
      ins(em->s, "%s rax, %lld", op == IR_SHL ? "shl" : "sar",
          (long long)(cval[bv] & 63));
    } else {
      ins(em->s, "mov rcx, %s", bo);
      ins(em->s, "%s rax, cl", op == IR_SHL ? "shl" : "sar");
    }
    store_val(em, in->dst, "rax");
    return;
  }
  if (op == IR_CMP) {
    load_val(em, "rax", av);
    ins(em->s, "cmp rax, %s", bo);
    static const char *CC[6] = {"e", "ne", "l", "le", "g", "ge"};
    ins(em->s, "set%s al", CC[in->cc]);
    ins(em->s, "movzx eax, al");
    store_val(em, in->dst, "rax");
    return;
  }
  const char *mn = ALU_NAME[op];
  if (bimm) {
    int64_t k = cval[bv];
    if (k == 0 && (op == IR_ADD || op == IR_SUB || op == IR_OR || op == IR_XOR)) {
      if (dreg >= 0 && dreg == areg) return;
      load_val(em, "rax", av);
      store_val(em, in->dst, "rax");
      return;
    }
    if (op == IR_MUL && (k == 0 || k == 1)) {
      if (k == 0) {
        ins(em->s, "xor eax, eax");
      } else {
        load_val(em, "rax", av);
      }
      store_val(em, in->dst, "rax");
      return;
    }
    if (op == IR_MUL && k == -1) {
      load_val(em, "rax", av);
      ins(em->s, "neg rax");
      store_val(em, in->dst, "rax");
      return;
    }
    /* x86 has no two-operand imul with an immediate: the constant has to be
       the third operand, or live in a register. The old fallthrough emitted
       "imul rax, 5", which assembled as a load from address 0. */
    if (op == IR_MUL) {
      load_val(em, "rax", av);
      if (k >= -2147483648LL && k <= 2147483647LL) {
        ins(em->s, "imul rax, rax, %lld", (long long)k);
      } else {
        ins(em->s, "mov r10, %lld", (long long)k);
        ins(em->s, "imul rax, r10");
      }
      store_val(em, in->dst, "rax");
      return;
    }
  }
  if (dreg >= 0 && dreg == areg) {
    ins(em->s, "%s %s, %s", mn, ALLREGS[dreg], bo);
    return;
  }
  load_val(em, "rax", av);
  ins(em->s, "%s rax, %s", mn, bo);
  store_val(em, in->dst, "rax");
}

static void emit_inst(Em *em, IrInst *in) {
  IrAlloc *a = em->a;
  switch (in->op) {
    case IR_CONST: {
      int dreg = a->loc[in->dst].reg;
      if (dreg >= 0) ins(em->s, "mov %s, %lld", ALLREGS[dreg], (long long)in->imm);
      else if (a->loc[in->dst].spill >= 0) {
        ins(em->s, "mov rax, %lld", (long long)in->imm);
        ins(em->s, "mov [rbp-%d], rax", spill_off(a, in->dst));
      }
      break;
    }
    case IR_NEG:
      load_val(em, "rax", in->args[0]);
      ins(em->s, "neg rax");
      store_val(em, in->dst, "rax");
      break;
    case IR_NOT:
      load_val(em, "rax", in->args[0]);
      ins(em->s, "not rax");
      store_val(em, in->dst, "rax");
      break;
    case IR_ADD:
    case IR_SUB:
    case IR_MUL:
    case IR_DIV:
    case IR_MOD:
    case IR_AND:
    case IR_OR:
    case IR_XOR:
    case IR_SHL:
    case IR_SHR:
    case IR_CMP:
      emit_bin(em, in);
      break;
    case IR_CALL: {
      Move mv[4];
      for (int i = 0; i < in->nargs; i++) {
        memset(&mv[i], 0, sizeof(Move));
        IrVal v = in->args[i];
        mv[i].sreg = -1;
        if (a->loc[v].reg >= 0) mv[i].sreg = a->loc[v].reg;
        else mv[i].soff = spill_off(a, v);
        static const int ARGREG[4] = {1, 0, 9, 10};
        mv[i].dreg = ARGREG[i];
      }
      emit_moves(em, mv, in->nargs);
      ins(em->s, "call PYREL_fast_%d", (int)in->imm);
      store_val(em, in->dst, "rax");
      break;
    }
    default:
      ins(em->s, "ud2");
      break;
  }
}

static void emit_block(Em *em, IrBlockId bi) {
  IrFunc *f = em->f;
  IrBlock *b = &f->blocks[bi];
  if (b->term == IR_NONE && b->ninsts == 0) return;
  ins(em->s, ".Lir%d_b%u:", f->fn_id, bi);
  for (uint32_t i = 0; i < b->ninsts; i++) emit_inst(em, &f->insts[b->insts[i]]);
  if (b->term == IR_NONE) {
    ins(em->s, "xor eax, eax");
    emit_epilogue(em);
    return;
  }
  IrInst *t = &f->insts[b->term];
  switch (t->op) {
    case IR_JMP: emit_jmp(em, b, t); break;
    case IR_BR: emit_br(em, bi, t); break;
    case IR_RET: emit_ret(em, t); break;
    default: ins(em->s, "ud2"); break;
  }
}

static void emit_wrapper(Em *em) {
  IrFunc *f = em->f;
  int slow = f->fn_id * 1000 + 997;
  ins(em->s, ".globl PYREL_fn_%d", f->fn_id);
  ins(em->s, "PYREL_fn_%d:", f->fn_id);
  for (uint32_t i = 0; i < f->nparams; i++) {
    ins(em->s, "mov rax, [@1+%d]", (int)i * 8);
    ins(em->s, "and eax, 3");
    ins(em->s, "cmp eax, 1");
    ins(em->s, "jne .Lir%d_w", f->fn_id);
  }
  ins(em->s, "push rdi");
  ins(em->s, "push rsi");
  for (uint32_t i = 0; i < f->nparams; i++) {
    ins(em->s, "mov rax, [@1+%d]", (int)i * 8);
    ins(em->s, "sar rax, 2");
    ins(em->s, "push rax");
  }
  static const char *ARGREG[4] = {"rdi", "rsi", "rdx", "rcx"};
  for (int i = (int)f->nparams - 1; i >= 0; i--)
    ins(em->s, "pop %s", ARGREG[i]);
  ins(em->s, "sub rsp, 8");
  ins(em->s, "call PYREL_fast_%d", f->fn_id);
  ins(em->s, "add rsp, 8");
  ins(em->s, "shl rax, 2");
  ins(em->s, "or rax, 1");
  ins(em->s, "pop rsi");
  ins(em->s, "pop rdi");
  ins(em->s, "ret");
  ins(em->s, ".Lir%d_w:", f->fn_id);
  ins(em->s, "jmp PYREL_gen_%d", f->fn_id);
  (void)slow;
}

char *ir_emit_asm(IrFunc *f, IrAlloc *a, int nslots_hint) {
  (void)nslots_hint;
  Str s;
  str_init(&s);
  Em em;
  em.f = f;
  em.a = a;
  em.s = &s;
  em.saved_mask = (int)a->saved_mask;
  em.zero_check = 0;
  const_table(f, &em.isc, &em.cval);
  int nsaved = 0;
  for (int i = 4; i < 9; i++)
    if (em.saved_mask & (1 << i)) nsaved++;
  int memo_bytes = f->memo ? (48 + (int)f->nparams * 8) : 0;
  int need = a->spill_bytes + memo_bytes + (f->memo ? 32 : 0);
  int k = nsaved + 1;
  int t = ((8 - 8 * k) % 16 + 16) % 16;
  int frame = need;
  if (frame % 16 != t) frame += (t - (frame % 16) + 16) % 16;
  em.frame = frame;
  em.memo_off = f->memo ? frame - 32 : 0;

  ins(&s, ".text");
  ins(&s, ".p2align 4");
  ins(&s, ".globl PYREL_fast_%d", f->fn_id);
  ins(&s, "PYREL_fast_%d:", f->fn_id);
  for (int i = 4; i < 9; i++)
    if (em.saved_mask & (1 << i)) ins(&s, "push %s", ALLREGS[i]);
  ins(&s, "push rbp");
  ins(&s, "mov rbp, rsp");
  if (frame) ins(&s, "sub rsp, %d", frame);

  if (f->memo) {
    for (uint32_t i = 0; i < f->nparams; i++) {
      static const char *ARGREG[4] = {"rdi", "rsi", "rdx", "rcx"};
      ins(&s, "mov [rbp-%d], %s", em.memo_off - (int)i * 8, ARGREG[i]);
    }
    int miss = f->fn_id * 1000 + 991;
    ins(&s, "mov rcx, %d", f->fn_id);
    ins(&s, "mov edx, %d", (int)f->nparams);
    ins(&s, "lea r8, [rbp-%d]", em.memo_off);
    ins(&s, "lea r9, [rbp-%d]", em.memo_off - 40);
    ins(&s, "call rt_memo_hit");
    ins(&s, "test eax, eax");
    ins(&s, "jz .Lir%d_m", f->fn_id);
    ins(&s, "mov rax, [rbp-%d]", em.memo_off - 40);
    emit_epilogue(&em);
    ins(&s, ".Lir%d_m:", f->fn_id);
    (void)miss;
    Move mv[4];
    for (uint32_t i = 0; i < f->nparams; i++) {
      memset(&mv[i], 0, sizeof(Move));
      mv[i].soff = em.memo_off - (int)i * 8;
      mv[i].sreg = -1;
      if (a->loc[f->params[i]].reg >= 0) mv[i].dreg = a->loc[f->params[i]].reg;
      else {
        mv[i].dreg = -1;
        mv[i].doff = spill_off(a, f->params[i]);
      }
    }
    emit_moves(&em, mv, (int)f->nparams);
  } else {
    Move mv[4];
    static const int ARGREG[4] = {1, 0, 9, 10};
    for (uint32_t i = 0; i < f->nparams; i++) {
      memset(&mv[i], 0, sizeof(Move));
      mv[i].sreg = ARGREG[i];
      if (a->loc[f->params[i]].reg >= 0) mv[i].dreg = a->loc[f->params[i]].reg;
      else {
        mv[i].dreg = -1;
        mv[i].doff = spill_off(a, f->params[i]);
      }
    }
    emit_moves(&em, mv, (int)f->nparams);
  }

  for (uint32_t bi = 0; bi < f->nblocks; bi++) emit_block(&em, bi);
  emit_wrapper(&em);
  free(em.isc);
  free(em.cval);
  return str_take(&s);
}
