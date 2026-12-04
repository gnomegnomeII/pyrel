#include "ir.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  int start;
  int end;
  int crosses;
} Interval;

static void bs_set(uint64_t *bs, uint32_t v) { bs[v >> 6] |= 1ull << (v & 63); }
static int bs_test(const uint64_t *bs, uint32_t v) { return (bs[v >> 6] >> (v & 63)) & 1; }

static void bs_or(uint64_t *dst, const uint64_t *src, uint32_t words) {
  for (uint32_t i = 0; i < words; i++) dst[i] |= src[i];
}

static void bs_andnot(uint64_t *dst, const uint64_t *src, uint32_t words) {
  for (uint32_t i = 0; i < words; i++) dst[i] &= ~src[i];
}

static int bs_eq(const uint64_t *a, const uint64_t *b, uint32_t words) {
  for (uint32_t i = 0; i < words; i++)
    if (a[i] != b[i]) return 0;
  return 1;
}

IrAlloc *ir_alloc(IrFunc *f) {
  IrAlloc *a = xcalloc(1, sizeof(IrAlloc));
  a->loc = xcalloc(f->nvals ? f->nvals : 1, sizeof(IrLoc));
  for (uint32_t i = 0; i < f->nvals; i++) {
    a->loc[i].reg = -1;
    a->loc[i].spill = -1;
  }
  if (!f->nblocks || !f->nvals) return a;

  uint32_t words = (f->nvals + 63) / 64;
  uint32_t nb = f->nblocks;
  uint64_t *use = xcalloc((size_t)nb * words, sizeof(uint64_t));
  uint64_t *def = xcalloc((size_t)nb * words, sizeof(uint64_t));
  uint64_t *lin = xcalloc((size_t)nb * words, sizeof(uint64_t));
  uint64_t *lout = xcalloc((size_t)nb * words, sizeof(uint64_t));
  uint32_t *bstart = xcalloc(nb, sizeof(uint32_t));
  uint32_t *bend = xcalloc(nb, sizeof(uint32_t));
  int *pos = xcalloc(f->ninsts ? f->ninsts : 1, sizeof(int));

  int cur = 0;
  for (uint32_t bi = 0; bi < nb; bi++) {
    IrBlock *b = &f->blocks[bi];
    bstart[bi] = (uint32_t)cur;
    for (uint32_t i = 0; i < b->nparams; i++) bs_set(def + (size_t)bi * words, b->params[i]);
    for (uint32_t ii = 0; ii < b->ninsts; ii++) {
      IrInstId id = b->insts[ii];
      pos[id] = cur++;
      IrInst *in = &f->insts[id];
      for (int k = 0; k < in->nargs && k < 4; k++) {
        IrVal v = in->args[k];
        if (v == IR_NONE) continue;
        if (!bs_test(def + (size_t)bi * words, v)) bs_set(use + (size_t)bi * words, v);
      }
      if (in->dst != IR_NONE) bs_set(def + (size_t)bi * words, in->dst);
    }
    if (b->term != IR_NONE) {
      IrInstId id = b->term;
      pos[id] = cur++;
      IrInst *t = &f->insts[id];
      if (t->op == IR_RET && t->nargs) {
        IrVal v = t->args[0];
        if (!bs_test(def + (size_t)bi * words, v)) bs_set(use + (size_t)bi * words, v);
      } else if (t->op == IR_BR) {
        IrVal v = t->args[0];
        if (!bs_test(def + (size_t)bi * words, v)) bs_set(use + (size_t)bi * words, v);
        uint32_t toff = (uint32_t)((uint64_t)t->imm >> 32);
        uint32_t eoff = (uint32_t)((uint64_t)t->imm & 0xffffffffu);
        uint32_t tn = f->blocks[t->args[1]].nparams;
        uint32_t en = f->blocks[t->args[2]].nparams;
        for (uint32_t k = 0; k < tn; k++) {
          IrVal x = f->jargs[toff + k];
          if (!bs_test(def + (size_t)bi * words, x)) bs_set(use + (size_t)bi * words, x);
        }
        for (uint32_t k = 0; k < en; k++) {
          IrVal x = f->jargs[eoff + k];
          if (!bs_test(def + (size_t)bi * words, x)) bs_set(use + (size_t)bi * words, x);
        }
      } else if (t->op == IR_JMP) {
        for (uint32_t k = 0; k < t->nargs; k++) {
          IrVal x = f->jargs[(uint32_t)t->imm + k];
          if (!bs_test(def + (size_t)bi * words, x)) bs_set(use + (size_t)bi * words, x);
        }
      }
    }
    bend[bi] = (uint32_t)(cur ? cur - 1 : 0);
    if (bend[bi] < bstart[bi]) bend[bi] = bstart[bi];
  }

  for (uint32_t iter = 0; iter <= nb + 1; iter++) {
    int changed = 0;
    for (uint32_t bi = nb; bi-- > 0;) {
      uint64_t *out = lout + (size_t)bi * words;
      uint64_t *in = lin + (size_t)bi * words;
      uint64_t *u = use + (size_t)bi * words;
      uint64_t *d = def + (size_t)bi * words;
      uint64_t *tmp = xcalloc(words ? words : 1, sizeof(uint64_t));
      IrBlock *b = &f->blocks[bi];
      for (uint32_t s = 0; s < b->nsucc; s++) bs_or(tmp, lin + (size_t)b->succ[s] * words, words);
      if (!bs_eq(tmp, out, words)) {
        memcpy(out, tmp, words * sizeof(uint64_t));
        changed = 1;
      }
      memcpy(tmp, out, words * sizeof(uint64_t));
      bs_andnot(tmp, d, words);
      bs_or(tmp, u, words);
      if (!bs_eq(tmp, in, words)) {
        memcpy(in, tmp, words * sizeof(uint64_t));
        changed = 1;
      }
      free(tmp);
    }
    if (!changed) break;
  }

  Interval *iv = xcalloc(f->nvals, sizeof(Interval));
  for (uint32_t v = 0; v < f->nvals; v++) {
    iv[v].start = INT_MAX;
    iv[v].end = -1;
    iv[v].crosses = 0;
  }
  for (uint32_t bi = 0; bi < nb; bi++) {
    IrBlock *b = &f->blocks[bi];
    for (uint32_t i = 0; i < b->nparams; i++) {
      IrVal v = b->params[i];
      if ((int)bstart[bi] < iv[v].start) iv[v].start = (int)bstart[bi];
      if (iv[v].end < 0) iv[v].end = (int)bend[bi];
    }
    for (uint32_t ii = 0; ii < b->ninsts; ii++) {
      IrInstId id = b->insts[ii];
      int p = pos[id];
      IrInst *in = &f->insts[id];
      if (in->dst != IR_NONE && p < iv[in->dst].start) iv[in->dst].start = p;
      for (int k = 0; k < in->nargs && k < 4; k++) {
        IrVal v = in->args[k];
        if (v != IR_NONE && p > iv[v].end) iv[v].end = p;
      }
    }
    if (b->term != IR_NONE) {
      int p = pos[b->term];
      IrInst *t = &f->insts[b->term];
      if (t->op == IR_RET && t->nargs) {
        IrVal v = t->args[0];
        if (p > iv[v].end) iv[v].end = p;
      } else if (t->op == IR_BR) {
        if (p > iv[t->args[0]].end) iv[t->args[0]].end = p;
        uint32_t toff = (uint32_t)((uint64_t)t->imm >> 32);
        uint32_t eoff = (uint32_t)((uint64_t)t->imm & 0xffffffffu);
        for (uint32_t k = 0; k < f->blocks[t->args[1]].nparams; k++) {
          IrVal v = f->jargs[toff + k];
          if (p > iv[v].end) iv[v].end = p;
        }
        for (uint32_t k = 0; k < f->blocks[t->args[2]].nparams; k++) {
          IrVal v = f->jargs[eoff + k];
          if (p > iv[v].end) iv[v].end = p;
        }
      } else if (t->op == IR_JMP) {
        for (uint32_t k = 0; k < t->nargs; k++) {
          IrVal v = f->jargs[(uint32_t)t->imm + k];
          if (p > iv[v].end) iv[v].end = p;
        }
      }
    }
  }
  for (uint32_t bi = 0; bi < nb; bi++) {
    for (uint32_t w = 0; w < words; w++) {
      uint64_t bits = lin[(size_t)bi * words + w] | lout[(size_t)bi * words + w];
      while (bits) {
        uint32_t bit = (uint32_t)__builtin_ctzll(bits);
        bits &= bits - 1;
        IrVal v = w * 64 + bit;
        if (iv[v].start > (int)bstart[bi]) iv[v].start = (int)bstart[bi];
        if (iv[v].end < (int)bend[bi]) iv[v].end = (int)bend[bi];
      }
    }
  }
  for (uint32_t bi = 0; bi < nb; bi++) {
    IrBlock *b = &f->blocks[bi];
    for (uint32_t s = 0; s < b->nsucc; s++) {
      IrBlockId t = b->succ[s];
      for (uint32_t i = 0; i < f->blocks[t].nparams; i++) {
        IrVal v = f->blocks[t].params[i];
        if (iv[v].start > (int)bstart[bi]) iv[v].start = (int)bstart[bi];
        if (iv[v].end < (int)bend[bi]) iv[v].end = (int)bend[bi];
      }
    }
  }

  for (uint32_t bi = 0; bi < nb; bi++) {
    IrBlock *b = &f->blocks[bi];
    for (uint32_t ii = 0; ii < b->ninsts; ii++) {
      IrInst *in = &f->insts[b->insts[ii]];
      if (in->op != IR_CALL) continue;
      int p = pos[b->insts[ii]];
      for (uint32_t v = 0; v < f->nvals; v++) {
        if (iv[v].start < p && iv[v].end > p) iv[v].crosses = 1;
      }
    }
  }

  uint32_t *order = xcalloc(f->nvals, sizeof(uint32_t));
  int norder = 0;
  for (uint32_t v = 0; v < f->nvals; v++) {
    if (iv[v].start == INT_MAX) continue;
    if (iv[v].end < iv[v].start) iv[v].end = iv[v].start;
    order[norder++] = v;
  }
  for (int i = 1; i < norder; i++) {
    uint32_t key = order[i];
    int j = i - 1;
    while (j >= 0 && iv[order[j]].start > iv[key].start) {
      order[j + 1] = order[j];
      j--;
    }
    order[j + 1] = key;
  }

  int active[256];
  int nactive = 0;
  int free_caller = 0xf;
  int free_callee = 0x1f;
  int spill = 0;
  for (int oi = 0; oi < norder; oi++) {
    uint32_t v = order[oi];
    for (int k = 0; k < nactive; k++) {
      IrVal av = (IrVal)active[k];
      if (iv[av].end < iv[v].start) {
        int r = a->loc[av].reg;
        if (r >= 0 && r < 4) free_caller |= 1 << r;
        else if (r >= 4) free_callee |= 1 << (r - 4);
        active[k] = active[--nactive];
        k--;
      }
    }
    int picked = -1;
    if (iv[v].crosses) {
      for (int r = 0; r < 5; r++)
        if (free_callee & (1 << r)) {
          free_callee &= ~(1 << r);
          picked = r + 4;
          break;
        }
    } else {
      for (int r = 0; r < 4; r++)
        if (free_caller & (1 << r)) {
          free_caller &= ~(1 << r);
          picked = r;
          break;
        }
      if (picked < 0) {
        for (int r = 0; r < 5; r++)
          if (free_callee & (1 << r)) {
            free_callee &= ~(1 << r);
            picked = r + 4;
            break;
          }
      }
    }
    if (picked >= 0) {
      a->loc[v].reg = picked;
      if (picked >= 4) a->saved_mask |= 1u << picked;
    } else {
      a->loc[v].spill = spill++;
    }
    if (nactive < 256) active[nactive++] = (int)v;
  }
  a->spill_bytes = spill * 8;

  free(order);
  free(iv);
  free(pos);
  free(bend);
  free(bstart);
  free(lout);
  free(lin);
  free(def);
  free(use);
  return a;
}
