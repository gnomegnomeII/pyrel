#include "ir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *xrealloc_checked(void *p, size_t n) {
  void *q = xrealloc(p, n);
  return q;
}

static void block_push(IrFunc *f, IrBlockId b, IrInstId id) {
  IrBlock *blk = &f->blocks[b];
  if (blk->ninsts == blk->instcap) {
    uint32_t cap = blk->instcap ? blk->instcap * 2 : 8;
    blk->insts = xrealloc_checked(blk->insts, cap * sizeof(IrInstId));
    blk->instcap = cap;
  }
  blk->insts[blk->ninsts++] = id;
}

static IrInstId inst_add(IrFunc *f, IrInst in) {
  if (f->ninsts == f->instcap) {
    uint32_t cap = f->instcap ? f->instcap * 2 : 64;
    f->insts = xrealloc_checked(f->insts, cap * sizeof(IrInst));
    f->instcap = cap;
  }
  uint32_t id = f->ninsts;
  f->insts[f->ninsts++] = in;
  return id;
}

static uint32_t jarg_alloc(IrFunc *f, uint32_t n) {
  if (f->njargs + n > f->jargcap) {
    uint32_t cap = f->jargcap ? f->jargcap : 32;
    while (cap < f->njargs + n) cap *= 2;
    f->jargs = xrealloc_checked(f->jargs, cap * sizeof(IrVal));
    f->jargcap = cap;
  }
  uint32_t at = f->njargs;
  f->njargs += n;
  for (uint32_t i = 0; i < n; i++) f->jargs[at + i] = 0;
  return at;
}

IrFunc *ir_new(int fn_id, const char *name) {
  IrFunc *f = xcalloc(1, sizeof(IrFunc));
  f->fn_id = fn_id;
  f->name = xstrdup(name);
  return f;
}

IrBlockId ir_block_new(IrFunc *f, uint32_t nparams) {
  if (f->nblocks == f->blockcap) {
    uint32_t cap = f->blockcap ? f->blockcap * 2 : 8;
    f->blocks = xrealloc_checked(f->blocks, cap * sizeof(IrBlock));
    f->blockcap = cap;
  }
  IrBlockId id = f->nblocks++;
  IrBlock *b = &f->blocks[id];
  memset(b, 0, sizeof(*b));
  b->term = IR_NONE;
  if (nparams) {
    b->params = xcalloc(nparams, sizeof(IrVal));
    b->nparams = nparams;
    for (uint32_t i = 0; i < nparams; i++) b->params[i] = ir_value(f, IR_T_I64);
  }
  return id;
}

IrVal ir_param_val(IrFunc *f, IrBlockId b, uint32_t i) {
  if (b >= f->nblocks || i >= f->blocks[b].nparams) return IR_NONE;
  return f->blocks[b].params[i];
}

IrVal ir_value(IrFunc *f, IrType t) {
  if (f->nvals == f->valcap) {
    uint32_t cap = f->valcap ? f->valcap * 2 : 32;
    f->vtype = xrealloc_checked(f->vtype, cap * sizeof(uint8_t));
    f->valcap = cap;
  }
  uint32_t id = f->nvals++;
  f->vtype[id] = (uint8_t)t;
  return id;
}

IrVal ir_const(IrFunc *f, IrBlockId b, int64_t v) {
  IrVal dst = ir_value(f, IR_T_I64);
  IrInst in;
  memset(&in, 0, sizeof(in));
  in.op = IR_CONST;
  in.dst = dst;
  in.imm = v;
  block_push(f, b, inst_add(f, in));
  return dst;
}

IrVal ir_emit(IrFunc *f, IrBlockId b, IrOp op, IrVal a, IrVal bb, int64_t imm) {
  IrVal dst = ir_value(f, IR_T_I64);
  IrInst in;
  memset(&in, 0, sizeof(in));
  in.op = (uint8_t)op;
  in.dst = dst;
  in.nargs = bb == IR_NONE ? 1 : 2;
  in.args[0] = a;
  in.args[1] = bb;
  in.imm = imm;
  block_push(f, b, inst_add(f, in));
  return dst;
}

IrVal ir_emit2(IrFunc *f, IrBlockId b, IrOp op, IrVal a, IrVal bb) {
  return ir_emit(f, b, op, a, bb, 0);
}

IrVal ir_cmp(IrFunc *f, IrBlockId b, IrCc cc, IrVal a, IrVal bb) {
  IrVal dst = ir_value(f, IR_T_I64);
  IrInst in;
  memset(&in, 0, sizeof(in));
  in.op = IR_CMP;
  in.cc = (uint8_t)cc;
  in.dst = dst;
  in.nargs = 2;
  in.args[0] = a;
  in.args[1] = bb;
  block_push(f, b, inst_add(f, in));
  return dst;
}

IrVal ir_call(IrFunc *f, IrBlockId b, int fn_id, IrVal *args, int n) {
  IrVal dst = ir_value(f, IR_T_I64);
  IrInst in;
  memset(&in, 0, sizeof(in));
  in.op = IR_CALL;
  in.dst = dst;
  in.nargs = (uint16_t)n;
  in.imm = fn_id;
  for (int i = 0; i < n && i < 4; i++) in.args[i] = args[i];
  block_push(f, b, inst_add(f, in));
  return dst;
}

static void set_term(IrFunc *f, IrBlockId b, IrOp op, IrInst in) {
  IrBlock *blk = &f->blocks[b];
  in.op = (uint8_t)op;
  in.dst = IR_NONE;
  blk->term = inst_add(f, in);
}

void ir_jmp(IrFunc *f, IrBlockId b, IrBlockId target, IrVal *args, int n) {
  IrInst in;
  memset(&in, 0, sizeof(in));
  uint32_t off = 0;
  if (n > 0) {
    off = jarg_alloc(f, (uint32_t)n);
    for (int i = 0; i < n; i++) f->jargs[off + (uint32_t)i] = args[i];
  }
  in.nargs = (uint16_t)n;
  in.args[0] = target;
  in.imm = off;
  set_term(f, b, IR_JMP, in);
  IrBlock *blk = &f->blocks[b];
  blk->nsucc = 1;
  blk->succ[0] = target;
}

void ir_br(IrFunc *f, IrBlockId b, IrVal cond, IrBlockId t, IrVal *targs, int tn,
           IrBlockId e, IrVal *eargs, int en) {
  IrInst in;
  memset(&in, 0, sizeof(in));
  uint32_t toff = 0;
  uint32_t eoff = 0;
  if (tn > 0) {
    toff = jarg_alloc(f, (uint32_t)tn);
    for (int i = 0; i < tn; i++) f->jargs[toff + (uint32_t)i] = targs[i];
  }
  if (en > 0) {
    eoff = jarg_alloc(f, (uint32_t)en);
    for (int i = 0; i < en; i++) f->jargs[eoff + (uint32_t)i] = eargs[i];
  }
  in.nargs = 3;
  in.args[0] = cond;
  in.args[1] = t;
  in.args[2] = e;
  in.imm = (int64_t)(((uint64_t)toff << 32) | (uint64_t)eoff);
  set_term(f, b, IR_BR, in);
  IrBlock *blk = &f->blocks[b];
  blk->nsucc = 2;
  blk->succ[0] = t;
  blk->succ[1] = e;
}

void ir_ret(IrFunc *f, IrBlockId b, IrVal v) {
  IrInst in;
  memset(&in, 0, sizeof(in));
  in.nargs = v == IR_NONE ? 0 : 1;
  in.args[0] = v;
  set_term(f, b, IR_RET, in);
  f->blocks[b].nsucc = 0;
}

static const char *OP_NAME[] = {
  "const", "add", "sub", "mul", "div", "mod", "and", "or", "xor",
  "shl", "shr", "neg", "not", "cmp", "call", "ret", "jmp", "br"
};

static const char *CC_NAME[] = {"eq", "ne", "lt", "le", "gt", "ge"};

static void print_jargs(Str *s, IrFunc *f, uint32_t off, int n) {
  str_putc(s, '(');
  for (int i = 0; i < n; i++) {
    if (i) str_puts(s, ", ");
    str_printf(s, "%%%u", f->jargs[off + (uint32_t)i]);
  }
  str_putc(s, ')');
}

char *ir_print(IrFunc *f) {
  Str s;
  str_init(&s);
  str_printf(&s, "fn %s (id %d, params %u, %s) {\n", f->name, f->fn_id, f->nparams,
             f->memo ? "memo" : "plain");
  for (uint32_t bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = &f->blocks[bi];
    str_printf(&s, "b%u", bi);
    if (b->nparams) {
      str_putc(&s, '(');
      for (uint32_t i = 0; i < b->nparams; i++) {
        if (i) str_puts(&s, ", ");
        str_printf(&s, "%%%u:i64", b->params[i]);
      }
      str_putc(&s, ')');
    }
    str_puts(&s, ":\n");
    for (uint32_t i = 0; i < b->ninsts; i++) {
      IrInst *in = &f->insts[b->insts[i]];
      str_puts(&s, "  ");
      switch (in->op) {
        case IR_CONST:
          str_printf(&s, "%%%u = const.i64 %lld\n", in->dst, (long long)in->imm);
          break;
        case IR_CMP:
          str_printf(&s, "%%%u = cmp.%s %%%u, %%%u\n", in->dst, CC_NAME[in->cc],
                     in->args[0], in->args[1]);
          break;
        case IR_CALL:
          str_printf(&s, "%%%u = call fn%d(", in->dst, (int)in->imm);
          for (int k = 0; k < in->nargs; k++) {
            if (k) str_puts(&s, ", ");
            str_printf(&s, "%%%u", in->args[k]);
          }
          str_puts(&s, ")\n");
          break;
        case IR_NEG:
        case IR_NOT:
          str_printf(&s, "%%%u = %s %%%u\n", in->dst, OP_NAME[in->op], in->args[0]);
          break;
        default:
          str_printf(&s, "%%%u = %s %%%u, %%%u\n", in->dst, OP_NAME[in->op],
                     in->args[0], in->args[1]);
          break;
      }
    }
    if (b->term != IR_NONE) {
      IrInst *t = &f->insts[b->term];
      str_puts(&s, "  ");
      switch (t->op) {
        case IR_JMP:
          str_printf(&s, "jmp b%u", t->args[0]);
          if (t->nargs) print_jargs(&s, f, (uint32_t)t->imm, t->nargs);
          str_putc(&s, '\n');
          break;
        case IR_BR: {
          uint32_t toff = (uint32_t)((uint64_t)t->imm >> 32);
          uint32_t eoff = (uint32_t)((uint64_t)t->imm & 0xffffffffu);
          uint32_t tn = f->blocks[t->args[1]].nparams;
          uint32_t en = f->blocks[t->args[2]].nparams;
          str_printf(&s, "br %%%u, b%u", t->args[0], t->args[1]);
          print_jargs(&s, f, toff, (int)tn);
          str_printf(&s, ", b%u", t->args[2]);
          print_jargs(&s, f, eoff, (int)en);
          str_putc(&s, '\n');
          break;
        }
        case IR_RET:
          if (t->nargs) str_printf(&s, "ret %%%u\n", t->args[0]);
          else str_puts(&s, "ret\n");
          break;
        default:
          str_puts(&s, "terminator?\n");
          break;
      }
    }
  }
  str_puts(&s, "}\n");
  return str_take(&s);
}

static int64_t fold_calc(IrInst *in, int64_t a, int64_t b, int *ok) {
  uint64_t ua = (uint64_t)a;
  uint64_t ub = (uint64_t)b;
  *ok = 1;
  switch (in->op) {
    case IR_ADD: return (int64_t)(ua + ub);
    case IR_SUB: return (int64_t)(ua - ub);
    case IR_MUL: return (int64_t)(ua * ub);
    case IR_DIV:
      if (b == 0 || (a == INT64_MIN && b == -1)) { *ok = 0; return 0; }
      return a / b;
    case IR_MOD:
      if (b == 0 || (a == INT64_MIN && b == -1)) { *ok = 0; return 0; }
      return a % b;
    case IR_AND: return a & b;
    case IR_OR: return a | b;
    case IR_XOR: return a ^ b;
    case IR_SHL: return (int64_t)(ua << (ub & 63));
    case IR_SHR: return a >> (ub & 63);
    case IR_CMP:
      switch (in->cc) {
        case IR_CC_EQ: return a == b;
        case IR_CC_NE: return a != b;
        case IR_CC_LT: return a < b;
        case IR_CC_LE: return a <= b;
        case IR_CC_GT: return a > b;
        case IR_CC_GE: return a >= b;
        default: *ok = 0; return 0;
      }
    default:
      *ok = 0;
      return 0;
  }
}

int ir_fold(IrFunc *f) {
  int changed = 0;
  uint8_t *known = xcalloc(f->nvals ? f->nvals : 1, 1);
  int64_t *value = xcalloc(f->nvals ? f->nvals : 1, sizeof(int64_t));
  for (uint32_t bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = &f->blocks[bi];
    for (uint32_t i = 0; i < b->ninsts; i++) {
      IrInst *in = &f->insts[b->insts[i]];
      if (in->op == IR_CONST) {
        known[in->dst] = 1;
        value[in->dst] = in->imm;
        continue;
      }
      if (in->op == IR_CALL) continue;
      if (in->op == IR_NEG || in->op == IR_NOT) {
        if (!known[in->args[0]]) continue;
        int64_t a = value[in->args[0]];
        int64_t r = in->op == IR_NEG ? (int64_t)(0 - (uint64_t)a) : ~a;
        in->op = IR_CONST;
        in->nargs = 0;
        in->imm = r;
        known[in->dst] = 1;
        value[in->dst] = r;
        changed++;
        continue;
      }
      if (in->op == IR_CMP || (in->op >= IR_ADD && in->op <= IR_SHR)) {
        if (in->nargs < 2) continue;
        if (!known[in->args[0]] || !known[in->args[1]]) continue;
        int ok = 0;
        int64_t r = fold_calc(in, value[in->args[0]], value[in->args[1]], &ok);
        if (!ok) continue;
        in->op = IR_CONST;
        in->nargs = 0;
        in->imm = r;
        known[in->dst] = 1;
        value[in->dst] = r;
        changed++;
      }
    }
  }
  free(known);
  free(value);
  return changed;
}

static void count_use(uint32_t *uses, IrVal v) {
  if (v != IR_NONE) uses[v]++;
}

int ir_dce(IrFunc *f) {
  int total = 0;
  for (;;) {
    uint32_t *uses = xcalloc(f->nvals ? f->nvals : 1, sizeof(uint32_t));
    for (uint32_t bi = 0; bi < f->nblocks; bi++) {
      IrBlock *b = &f->blocks[bi];
      for (uint32_t i = 0; i < b->ninsts; i++) {
        IrInst *in = &f->insts[b->insts[i]];
        for (int k = 0; k < in->nargs && k < 4; k++) count_use(uses, in->args[k]);
      }
      if (b->term != IR_NONE) {
        IrInst *t = &f->insts[b->term];
        if (t->op == IR_RET && t->nargs) count_use(uses, t->args[0]);
        if (t->op == IR_JMP) {
          for (uint32_t k = 0; k < t->nargs; k++)
            count_use(uses, f->jargs[(uint32_t)t->imm + k]);
        } else if (t->op == IR_BR) {
          count_use(uses, t->args[0]);
          uint32_t toff = (uint32_t)((uint64_t)t->imm >> 32);
          uint32_t eoff = (uint32_t)((uint64_t)t->imm & 0xffffffffu);
          uint32_t tn = f->blocks[t->args[1]].nparams;
          uint32_t en = f->blocks[t->args[2]].nparams;
          for (uint32_t k = 0; k < tn; k++) count_use(uses, f->jargs[toff + k]);
          for (uint32_t k = 0; k < en; k++) count_use(uses, f->jargs[eoff + k]);
        }
      }
    }
    int removed = 0;
    for (uint32_t bi = 0; bi < f->nblocks; bi++) {
      IrBlock *b = &f->blocks[bi];
      uint32_t out = 0;
      for (uint32_t i = 0; i < b->ninsts; i++) {
        IrInst *in = &f->insts[b->insts[i]];
        int pure = in->op != IR_CALL && in->dst != IR_NONE;
        if (pure && uses[in->dst] == 0) {
          removed++;
          continue;
        }
        b->insts[out++] = b->insts[i];
      }
      b->ninsts = out;
    }
    free(uses);
    total += removed;
    if (!removed) break;
  }
  return total;
}

int ir_prune(IrFunc *f) {
  if (!f->nblocks) return 0;
  uint8_t *seen = xcalloc(f->nblocks, 1);
  IrBlockId *stack = xcalloc(f->nblocks, sizeof(IrBlockId));
  uint32_t sp = 0;
  stack[sp++] = 0;
  seen[0] = 1;
  while (sp) {
    IrBlockId b = stack[--sp];
    for (uint32_t i = 0; i < f->blocks[b].nsucc; i++) {
      IrBlockId s = f->blocks[b].succ[i];
      if (s < f->nblocks && !seen[s]) {
        seen[s] = 1;
        if (sp < f->nblocks) stack[sp++] = s;
      }
    }
  }
  int removed = 0;
  for (uint32_t i = 0; i < f->nblocks; i++) {
    if (seen[i]) continue;
    f->blocks[i].ninsts = 0;
    f->blocks[i].term = IR_NONE;
    f->blocks[i].nsucc = 0;
    removed++;
  }
  free(seen);
  free(stack);
  return removed;
}

static IrFunc *pool_find(IrFunc **pool, int npool, int fn_id) {
  for (int i = 0; i < npool; i++)
    if (pool[i] && pool[i]->fn_id == fn_id) return pool[i];
  return NULL;
}

static int func_has_call(IrFunc *f) {
  for (uint32_t bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = &f->blocks[bi];
    for (uint32_t i = 0; i < b->ninsts; i++)
      if (f->insts[b->insts[i]].op == IR_CALL) return 1;
  }
  return 0;
}

static IrVal remap_get(uint32_t *map, IrVal v) {
  return v == IR_NONE ? IR_NONE : map[v];
}

static void remap_jargs(uint32_t *map, IrFunc *f, uint32_t off, int n) {
  for (int i = 0; i < n; i++) f->jargs[off + (uint32_t)i] = remap_get(map, f->jargs[off + (uint32_t)i]);
}

int ir_inline(IrFunc *f, IrFunc **pool, int npool) {
  int inlined = 0;
  int guard = 0;
  while (guard++ < 64) {
    int did = 0;
    for (uint32_t bi = 0; bi < f->nblocks && !did; bi++) {
      IrBlock *b = &f->blocks[bi];
      for (uint32_t ii = 0; ii < b->ninsts; ii++) {
        IrInstId iid = b->insts[ii];
        IrInst *in = &f->insts[iid];
        if (in->op != IR_CALL) continue;
        IrFunc *callee = pool_find(pool, npool, (int)in->imm);
        if (!callee || callee == f) continue;
        if (func_has_call(callee) || callee->nblocks == 0) continue;
        if (f->ninsts + callee->ninsts > 4000) continue;
        if ((int)callee->nparams != in->nargs) continue;
        IrVal cargs[4];
        int cn = in->nargs;
        for (int a = 0; a < cn && a < 4; a++) cargs[a] = in->args[a];

        uint32_t old_nvals = f->nvals;
        uint32_t *map = xcalloc(old_nvals ? old_nvals : 1, sizeof(uint32_t));
        for (uint32_t v = 0; v < old_nvals; v++) map[v] = v;

        uint32_t *cmap = xcalloc(callee->nvals ? callee->nvals : 1, sizeof(uint32_t));
        for (uint32_t v = 0; v < callee->nvals; v++) cmap[v] = IR_NONE;
        for (uint32_t i = 0; i < callee->nparams; i++) cmap[i] = in->args[i];
        for (uint32_t v = callee->nparams; v < callee->nvals; v++)
          cmap[v] = ir_value(f, (IrType)callee->vtype[v]);

        uint32_t tail = b->ninsts;
        IrBlockId cont = ir_block_new(f, 1);
        IrVal rp = f->blocks[cont].params[0];
        map[in->dst] = rp;

        for (uint32_t k = ii + 1; k < tail; k++) {
          IrInstId nid = f->blocks[bi].insts[k];
          IrInst ni = f->insts[nid];
          for (int a = 0; a < ni.nargs && a < 4; a++) ni.args[a] = remap_get(map, ni.args[a]);
          block_push(f, cont, inst_add(f, ni));
        }
        IrBlock *cb = &f->blocks[cont];
        cb->term = f->blocks[bi].term;
        cb->nsucc = f->blocks[bi].nsucc;
        for (uint32_t k = 0; k < cb->nsucc; k++) cb->succ[k] = f->blocks[bi].succ[k];
        if (cb->term != IR_NONE) {
          IrInst *t = &f->insts[cb->term];
          for (int a = 0; a < t->nargs && a < 4; a++) t->args[a] = remap_get(map, t->args[a]);
          if (t->op == IR_JMP) {
            remap_jargs(map, f, (uint32_t)t->imm, t->nargs);
          } else if (t->op == IR_BR) {
            uint32_t toff = (uint32_t)((uint64_t)t->imm >> 32);
            uint32_t eoff = (uint32_t)((uint64_t)t->imm & 0xffffffffu);
            remap_jargs(map, f, toff, (int)f->blocks[t->args[1]].nparams);
            remap_jargs(map, f, eoff, (int)f->blocks[t->args[2]].nparams);
          }
        }
        b = &f->blocks[bi];
        b->ninsts = ii;
        b->term = IR_NONE;
        b->nsucc = 0;

        IrBlockId *bmap = xcalloc(callee->nblocks, sizeof(IrBlockId));
        for (uint32_t k = 0; k < callee->nblocks; k++) {
          bmap[k] = ir_block_new(f, callee->blocks[k].nparams);
          for (uint32_t p = 0; p < callee->blocks[k].nparams; p++)
            cmap[callee->blocks[k].params[p]] = f->blocks[bmap[k]].params[p];
        }
        for (uint32_t k = 0; k < callee->nblocks; k++) {
          IrBlock *src = &callee->blocks[k];
          for (uint32_t j = 0; j < src->ninsts; j++) {
            IrInst ni = callee->insts[src->insts[j]];
            ni.dst = ni.dst == IR_NONE ? IR_NONE : cmap[ni.dst];
            for (int a = 0; a < ni.nargs && a < 4; a++) ni.args[a] = cmap[ni.args[a]];
            block_push(f, bmap[k], inst_add(f, ni));
          }
          IrBlockId tb = bmap[k];
          if (src->term == IR_NONE) continue;
          IrInst *ct = &callee->insts[src->term];
          if (ct->op == IR_JMP) {
            IrVal *ja = ct->nargs ? &callee->jargs[(uint32_t)ct->imm] : NULL;
            IrVal *tmp = xcalloc((size_t)(ct->nargs ? ct->nargs : 1), sizeof(IrVal));
            for (int a = 0; a < ct->nargs; a++) tmp[a] = cmap[ja[a]];
            ir_jmp(f, tb, bmap[ct->args[0]], tmp, ct->nargs);
            free(tmp);
          } else if (ct->op == IR_BR) {
            uint32_t toff = (uint32_t)((uint64_t)ct->imm >> 32);
            uint32_t eoff = (uint32_t)((uint64_t)ct->imm & 0xffffffffu);
            uint32_t tn = callee->blocks[ct->args[1]].nparams;
            uint32_t en = callee->blocks[ct->args[2]].nparams;
            IrVal *ta = xcalloc((size_t)(tn ? tn : 1), sizeof(IrVal));
            IrVal *ea = xcalloc((size_t)(en ? en : 1), sizeof(IrVal));
            for (uint32_t a = 0; a < tn; a++) ta[a] = cmap[callee->jargs[toff + a]];
            for (uint32_t a = 0; a < en; a++) ea[a] = cmap[callee->jargs[eoff + a]];
            ir_br(f, tb, cmap[ct->args[0]], bmap[ct->args[1]], ta, (int)tn,
                  bmap[ct->args[2]], ea, (int)en);
            free(ta);
            free(ea);
          } else if (ct->op == IR_RET) {
            IrVal rv = ct->nargs ? cmap[ct->args[0]] : IR_NONE;
            if (rv == IR_NONE) rv = ir_const(f, tb, 0);
            ir_jmp(f, tb, cont, &rv, 1);
          } else {
            ir_jmp(f, tb, cont, &rp, 1);
          }
        }

        ir_jmp(f, bi, bmap[0], cargs, cn);
        free(bmap);
        free(cmap);
        free(map);
        inlined++;
        did = 1;
        break;
      }
    }
    if (!did) break;
  }
  return inlined;
}

void ir_free(IrFunc *f) {
  if (!f) return;
  for (uint32_t i = 0; i < f->nblocks; i++) free(f->blocks[i].params);
  free(f->blocks);
  free(f->insts);
  free(f->vtype);
  free(f->jargs);
  free(f->params);
  free(f->name);
  free(f);
}
