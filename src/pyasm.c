#include "pyasm.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

typedef struct {
  unsigned char *p;
  size_t n;
  size_t cap;
} Buf;

static void buf_need(Buf *b, size_t extra) {
  if (b->n + extra <= b->cap) return;
  size_t cap = b->cap ? b->cap : 256;
  while (cap < b->n + extra) cap *= 2;
  b->p = (unsigned char *)realloc(b->p, cap);
  b->cap = cap;
}

static void b8(Buf *b, int v) {
  buf_need(b, 1);
  b->p[b->n++] = (unsigned char)v;
}

static void b32(Buf *b, int32_t v) {
  buf_need(b, 4);
  b->p[b->n++] = (unsigned char)(v & 0xff);
  b->p[b->n++] = (unsigned char)((v >> 8) & 0xff);
  b->p[b->n++] = (unsigned char)((v >> 16) & 0xff);
  b->p[b->n++] = (unsigned char)((v >> 24) & 0xff);
}

static void b64(Buf *b, int64_t v) {
  buf_need(b, 8);
  for (int i = 0; i < 8; i++) b->p[b->n++] = (unsigned char)((v >> (i * 8)) & 0xff);
}

typedef struct {
  char *name;
  int sec;
  int64_t off;
  int is_global;
  int sym;
} Label;

typedef struct {
  int64_t site;
  char *target;
  int kind;
} Patch;

typedef struct {
  Buf data;
  Patch *pat;
  int npat;
  int cappat;
} Sect;

typedef struct {
  Sect sec[3];
  Label *labels;
  int nlabels;
  int caplabels;
  char **ext;
  int next;
  int nex;
  int capex;
  char **glob;
  int nglob;
  int capglob;
  int line;
  char err[512];
  int failed;
} Asm;

static int set_err(Asm *a, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(a->err, sizeof(a->err), fmt, ap);
  va_end(ap);
  a->failed = 1;
  return 0;
}

static int cur_sec(Asm *a) { return a->next; }

static void patch_add(Asm *a, int64_t site, const char *target) {
  Sect *s = &a->sec[cur_sec(a)];
  if (s->npat == s->cappat) {
    s->cappat = s->cappat ? s->cappat * 2 : 32;
    s->pat = (Patch *)realloc(s->pat, sizeof(Patch) * (size_t)s->cappat);
  }
  s->pat[s->npat].site = site;
  s->pat[s->npat].target = xstrdup(target);
  s->pat[s->npat].kind = 4;
  s->npat++;
}

static void label_add(Asm *a, const char *name, int global) {
  for (int i = 0; i < a->nlabels; i++) {
    if (!strcmp(a->labels[i].name, name)) {
      a->labels[i].sec = cur_sec(a);
      a->labels[i].off = (int64_t)a->sec[cur_sec(a)].data.n;
      if (global) a->labels[i].is_global = 1;
      return;
    }
  }
  if (a->nlabels == a->caplabels) {
    a->caplabels = a->caplabels ? a->caplabels * 2 : 64;
    a->labels = (Label *)realloc(a->labels, sizeof(Label) * (size_t)a->caplabels);
  }
  a->labels[a->nlabels].name = xstrdup(name);
  a->labels[a->nlabels].sec = cur_sec(a);
  a->labels[a->nlabels].off = (int64_t)a->sec[cur_sec(a)].data.n;
  a->labels[a->nlabels].is_global = global;
  a->labels[a->nlabels].sym = 0;
  a->nlabels++;
}

static Label *label_find(Asm *a, const char *name) {
  for (int i = a->nlabels - 1; i >= 0; i--) {
    if (!strcmp(a->labels[i].name, name)) return &a->labels[i];
  }
  return NULL;
}

static void ext_add(Asm *a, const char *name) {
  if (label_find(a, name)) return;
  for (int i = 0; i < a->nex; i++) {
    if (!strcmp(a->ext[i], name)) return;
  }
  if (a->nex == a->capex) {
    a->capex = a->capex ? a->capex * 2 : 32;
    a->ext = (char **)realloc(a->ext, sizeof(char *) * (size_t)a->capex);
  }
  a->ext[a->nex++] = xstrdup(name);
}

enum { OP_NONE, OP_REG, OP_XMM, OP_IMM, OP_MEM, OP_LABEL };

typedef struct {
  int kind;
  int size;
  int num;
  int64_t imm;
  int base;
  int index;
  int scale_bits;
  int rip;
  int64_t disp;
  char sym[128];
  int has_sym;
} Op;

static const char *REG64[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                              "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
static const char *REG32[] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi",
                              "r8d", "r9d", "r10d", "r11d", "r12d", "r13d", "r14d", "r15d"};
static const char *REG16[] = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di",
                              "r8w", "r9w", "r10w", "r11w", "r12w", "r13w", "r14w", "r15w"};
static const char *REG8[] = {"al", "cl", "dl", "bl", "spl", "bpl", "sil", "dil",
                             "r8b", "r9b", "r10b", "r11b", "r12b", "r13b", "r14b", "r15b"};

static int reg_lookup(const char *s, int *size) {
  for (int i = 0; i < 16; i++) {
    if (!strcmp(s, REG64[i])) { *size = 8; return i; }
    if (!strcmp(s, REG32[i])) { *size = 4; return i; }
    if (!strcmp(s, REG16[i])) { *size = 2; return i; }
    if (!strcmp(s, REG8[i])) { *size = 1; return i; }
  }
  return -1;
}

static char *trim(char *s) {
  while (*s == ' ' || *s == '\t') s++;
  char *e = s + strlen(s);
  while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
  return s;
}

static int parse_imm(const char *s, int64_t *out) {
  char *end = NULL;
  if (!*s) return 0;
  if (s[0] == '-') {
    long long v = strtoll(s + 1, &end, 0);
    if (end && *end == 0) { *out = -v; return 1; }
    return 0;
  }
  if (s[0] == '+') s++;
  unsigned long long v = strtoull(s, &end, 0);
  if (end && *end == 0) { *out = (int64_t)v; return 1; }
  return 0;
}

static int parse_mem(Asm *a, const char *text, Op *op) {
  char buf[256];
  size_t n = strlen(text);
  if (n < 2 || text[0] != '[' || text[n - 1] != ']') return 0;
  if (n - 2 >= sizeof(buf)) return 0;
  memcpy(buf, text + 1, n - 2);
  buf[n - 2] = 0;

  memset(op, 0, sizeof(*op));
  op->kind = OP_MEM;
  op->base = -1;
  op->index = -1;
  op->scale_bits = 0;
  op->rip = 0;

  char *p = buf;
  int sign = 1;
  while (*p) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    if (*p == '+') { sign = 1; p++; continue; }
    if (*p == '-') { sign = -1; p++; continue; }
    char *start = p;
    while (*p && *p != '+' && *p != '-') p++;
    char save = *p;
    *p = 0;
    char *term = trim(start);
    if (*term) {
      char *star = strchr(term, '*');
      if (star) {
        *star = 0;
        char *rs = trim(term);
        char *sc = trim(star + 1);
        int size = 0;
        int r = reg_lookup(rs, &size);
        int64_t sv = 0;
        if (r >= 0 && parse_imm(sc, &sv)) {
          if (sv != 1 && sv != 2 && sv != 4 && sv != 8) return set_err(a, "bad scale %lld", (long long)sv);
          op->scale_bits = (int)(sv == 1 ? 0 : sv == 2 ? 1 : sv == 4 ? 2 : 3);
          op->index = r;
        } else {
          return 0;
        }
      } else if (!strcmp(term, "rip")) {
        op->rip = 1;
      } else {
        int size = 0;
        int r = reg_lookup(term, &size);
        if (r >= 0) {
          if (size != 8) return set_err(a, "memory base must be 64-bit: %s", term);
          if (op->base < 0) op->base = r;
          else if (op->index < 0) op->index = r;
          else return set_err(a, "too many registers in memory operand");
        } else {
          int64_t v = 0;
          if (parse_imm(term, &v)) {
            op->disp += sign * v;
          } else {
            if (op->has_sym) return set_err(a, "two symbols in memory operand");
            snprintf(op->sym, sizeof(op->sym), "%s", term);
            op->has_sym = 1;
          }
        }
      }
    }
    *p = save;
    if (!*p) break;
  }
  if (op->rip && !op->has_sym) return set_err(a, "rip-relative operand needs a symbol");
  if (op->has_sym && !op->rip) return set_err(a, "symbol in memory operand needs rip");
  return 1;
}

static int parse_operand(Asm *a, const char *text, Op *op) {
  memset(op, 0, sizeof(*op));
  op->base = -1;
  op->index = -1;
  char s[256];
  snprintf(s, sizeof(s), "%s", text);
  char *t = trim(s);
  if (!*t) return 0;
  static const char *pfx[] = {"qword ptr ", "dword ptr ", "word ptr ", "byte ptr ",
                              "qword ", "dword ", "word ", "byte "};
  for (int i = 0; i < 8; i++) {
    size_t pl = strlen(pfx[i]);
    if (!strncmp(t, pfx[i], pl)) { t = trim(t + pl); break; }
  }
  if (t[0] == '[') return parse_mem(a, t, op);
  if (!strncmp(t, "xmm", 3)) {
    char *end = NULL;
    long v = strtol(t + 3, &end, 10);
    if (end && *end == 0 && v >= 0 && v < 16) {
      op->kind = OP_XMM;
      op->num = (int)v;
      op->size = 16;
      return 1;
    }
    return 0;
  }
  int size = 0;
  int r = reg_lookup(t, &size);
  if (r >= 0) {
    op->kind = OP_REG;
    op->num = r;
    op->size = size;
    return 1;
  }
  int64_t v = 0;
  if (parse_imm(t, &v)) {
    op->kind = OP_IMM;
    op->imm = v;
    return 1;
  }
  op->kind = OP_LABEL;
  snprintf(op->sym, sizeof(op->sym), "%s", t);
  return 1;
}

static void emit_rex(Asm *a, int rex) {
  if (rex != 0x40) b8(&a->sec[cur_sec(a)].data, rex);
}

static void enc_mem(Asm *a, Op *m, int reg) {
  Sect *s = &a->sec[cur_sec(a)];
  Buf *b = &s->data;
  if (m->rip) {
    b8(b, (int)(0x05 | ((reg & 7) << 3)));
    patch_add(a, (int64_t)b->n, m->sym);
    b32(b, 0);
    return;
  }
  if (m->index >= 0) {
    int64_t d = m->disp;
    int mod = (d == 0 && (m->base & 7) != 5) ? 0 : ((d >= -128 && d <= 127) ? 1 : 2);
    b8(b, (mod << 6) | ((reg & 7) << 3) | 4);
    b8(b, (m->scale_bits << 6) | ((m->index & 7) << 3) | ((m->base < 0 ? 5 : m->base) & 7));
    if (mod == 1) b8(b, (int)d);
    else if (mod == 2) b32(b, (int32_t)d);
    return;
  }
  if (m->base < 0) {
    b8(b, ((reg & 7) << 3) | 4);
    b8(b, 0x25);
    b32(b, (int32_t)m->disp);
    return;
  }
  int base = m->base & 7;
  int64_t d = m->disp;
  if (base == 4) {
    int mod = (d == 0) ? 0 : ((d >= -128 && d <= 127) ? 1 : 2);
    b8(b, (mod << 6) | ((reg & 7) << 3) | 4);
    b8(b, 0x24);
    if (mod == 1) b8(b, (int)d);
    else if (mod == 2) b32(b, (int32_t)d);
    return;
  }
  if (d == 0 && base != 5) {
    b8(b, ((reg & 7) << 3) | base);
    return;
  }
  if (d >= -128 && d <= 127) {
    b8(b, 0x40 | ((reg & 7) << 3) | base);
    b8(b, (int)d);
    return;
  }
  b8(b, 0x80 | ((reg & 7) << 3) | base);
  b32(b, (int32_t)d);
}

static int rm_rex(Op *o) {
  if (o->kind == OP_REG && o->num >= 8) return 1;
  if (o->kind == OP_XMM && o->num >= 8) return 1;
  if (o->kind == OP_MEM) {
    if (o->base >= 8) return 1;
    if (o->index >= 8) return 1;
  }
  return 0;
}

static void enc_rm(Asm *a, Op *rm, int reg) {
  Sect *s = &a->sec[cur_sec(a)];
  if (rm->kind == OP_REG || rm->kind == OP_XMM) {
    b8(&s->data, 0xC0 | ((reg & 7) << 3) | (rm->num & 7));
  } else if (rm->kind == OP_IMM) {
    /* An immediate where a register or memory operand belongs used to fall
       through to enc_mem and silently encode [disp32], which assembles into a
       load from address 0 rather than an error. */
    set_err(a, "immediate operand where a register or memory operand is required");
  } else {
    enc_mem(a, rm, reg);
  }
}

static void alu(Asm *a, Op *dst, Op *src, int op_rr, int op_rm, int ext) {
  int w = (dst->kind == OP_REG) ? dst->size == 8 : (src->kind == OP_REG ? src->size == 8 : 1);
  int rex = 0x40 | (w ? 8 : 0);
  Sect *s = &a->sec[cur_sec(a)];
  if (src->kind == OP_IMM) {
    if (dst->kind == OP_REG) rex |= (dst->num >= 8) ? 1 : 0;
    else rex |= rm_rex(dst) ? 1 : 0;
    emit_rex(a, rex);
    if (dst->kind == OP_REG && dst->size == 1) {
      b8(&s->data, 0x80);
      enc_rm(a, dst, ext);
      b8(&s->data, (int)src->imm);
    } else {
      b8(&s->data, 0x81);
      enc_rm(a, dst, ext);
      b32(&s->data, (int32_t)src->imm);
    }
    return;
  }
  if (dst->kind == OP_REG) {
    rex |= (dst->num >= 8) ? 4 : 0;
    rex |= rm_rex(src) ? 1 : 0;
    emit_rex(a, rex);
    b8(&s->data, op_rm);
    enc_rm(a, src, dst->num);
  } else {
    rex |= (src->num >= 8) ? 4 : 0;
    rex |= rm_rex(dst) ? 1 : 0;
    emit_rex(a, rex);
    b8(&s->data, op_rr);
    enc_rm(a, dst, src->num);
  }
}

static int mnemonic_cc(const char *m) {
  static const char *cc[] = {"o", "no", "b", "ae", "e", "ne", "be", "a",
                             "s", "ns", "p", "np", "l", "ge", "le", "g"};
  if (!strcmp(m, "z")) return 4;
  if (!strcmp(m, "nz")) return 5;
  if (!strcmp(m, "c")) return 2;
  if (!strcmp(m, "nc")) return 3;
  for (int i = 0; i < 16; i++) {
    if (!strcmp(m, cc[i])) return i;
  }
  return -1;
}

static void data_bytes(Asm *a, const char *text) {
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s", text);
  char *p = tmp;
  while (*p) {
    while (*p == ',' || *p == ' ' || *p == '\t') p++;
    if (!*p) break;
    char *end = NULL;
    long v = strtol(p, &end, 0);
    if (end == p) break;
    b8(&a->sec[cur_sec(a)].data, (int)v);
    p = end;
  }
}

static void data_quads(Asm *a, const char *text, int size) {
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s", text);
  char *p = tmp;
  while (*p) {
    while (*p == ',' || *p == ' ' || *p == '\t') p++;
    if (!*p) break;
    char *end = NULL;
    if (size == 8) {
      double d = strtod(p, &end);
      if (end == p) break;
      int64_t bits = 0;
      memcpy(&bits, &d, 8);
      b64(&a->sec[cur_sec(a)].data, bits);
      p = end;
    } else {
      long long v = strtoll(p, &end, 0);
      if (end == p) break;
      if (size == 4) b32(&a->sec[cur_sec(a)].data, (int32_t)v);
      else if (size == 2) {
        b8(&a->sec[cur_sec(a)].data, (int)(v & 0xff));
        b8(&a->sec[cur_sec(a)].data, (int)((v >> 8) & 0xff));
      } else {
        b8(&a->sec[cur_sec(a)].data, (int)(v & 0xff));
      }
      p = end;
    }
  }
}

static void rel_call(Asm *a, Op *t, int opcode) {
  Sect *s = &a->sec[cur_sec(a)];
  if (t->kind == OP_LABEL) {
    b8(&s->data, opcode);
    patch_add(a, (int64_t)s->data.n, t->sym);
    b32(&s->data, 0);
    return;
  }
  int w = 8;
  int rex = 0x40 | (w ? 8 : 0) | (rm_rex(t) ? 1 : 0);
  emit_rex(a, rex);
  b8(&s->data, 0xFF);
  enc_rm(a, t, opcode == 0xE8 ? 2 : 4);
}

static void sse_rr(Asm *a, Op *dst, Op *src, const unsigned char *pfx, int plen, int opc, int w) {
  Sect *s = &a->sec[cur_sec(a)];
  for (int i = 0; i < plen; i++) b8(&s->data, pfx[i]);
  int rex = 0x40 | (w ? 8 : 0) | ((dst->num >= 8) ? 4 : 0) | (rm_rex(src) ? 1 : 0);
  emit_rex(a, rex);
  b8(&s->data, opc);
  enc_rm(a, src, dst->num);
}

static int encode_insn(Asm *a, const char *mn, Op *o, int n) {
  Sect *s = &a->sec[cur_sec(a)];
  Buf *b = &s->data;

  if (!strcmp(mn, "mov") && n == 2) {
    if (o[0].kind == OP_REG && o[1].kind == OP_IMM) {
      int w = o[0].size == 8;
      int rex = 0x40 | (w ? 8 : 0) | ((o[0].num >= 8) ? 1 : 0);
      emit_rex(a, rex);
      if (o[0].size == 1) {
        b8(b, 0xB0 + (o[0].num & 7));
        b8(b, (int)o[1].imm);
      } else if (o[0].size == 2) {
        b8(b, 0x66);
        b8(b, 0xB8 + (o[0].num & 7));
        b8(b, (int)(o[1].imm & 0xff));
        b8(b, (int)((o[1].imm >> 8) & 0xff));
      } else if (w) {
        b8(b, 0xB8 + (o[0].num & 7));
        b64(b, o[1].imm);
      } else {
        b8(b, 0xB8 + (o[0].num & 7));
        b32(b, (int32_t)o[1].imm);
      }
      return 1;
    }
    if (o[0].kind == OP_MEM && o[1].kind == OP_IMM) {
      int rex = 0x40 | 8 | (rm_rex(&o[0]) ? 1 : 0);
      emit_rex(a, rex);
      b8(b, 0xC7);
      enc_rm(a, &o[0], 0);
      b32(b, (int32_t)o[1].imm);
      return 1;
    }
    if (o[0].kind == OP_MEM && o[1].kind == OP_REG) {
      int rex = 0x40 | (o[1].size == 8 ? 8 : 0) | ((o[1].num >= 8) ? 4 : 0) | (rm_rex(&o[0]) ? 1 : 0);
      emit_rex(a, rex);
      b8(b, o[1].size == 1 ? 0x88 : 0x89);
      enc_rm(a, &o[0], o[1].num);
      return 1;
    }
    if (o[0].kind == OP_REG && o[1].kind == OP_MEM) {
      int rex = 0x40 | (o[0].size == 8 ? 8 : 0) | ((o[0].num >= 8) ? 4 : 0) | (rm_rex(&o[1]) ? 1 : 0);
      emit_rex(a, rex);
      b8(b, o[0].size == 1 ? 0x8A : 0x8B);
      enc_rm(a, &o[1], o[0].num);
      return 1;
    }
    if (o[0].kind == OP_REG && o[1].kind == OP_REG) {
      int rex = 0x40 | (o[0].size == 8 ? 8 : 0) | ((o[1].num >= 8) ? 4 : 0) | ((o[0].num >= 8) ? 1 : 0);
      emit_rex(a, rex);
      b8(b, o[0].size == 1 ? 0x88 : 0x89);
      b8(b, 0xC0 | ((o[1].num & 7) << 3) | (o[0].num & 7));
      return 1;
    }
    return set_err(a, "mov: bad operands");
  }

  if (!strcmp(mn, "movabs") && n == 2 && o[0].kind == OP_REG && o[1].kind == OP_IMM) {
    int rex = 0x40 | 8 | ((o[0].num >= 8) ? 1 : 0);
    emit_rex(a, rex);
    b8(b, 0xB8 + (o[0].num & 7));
    b64(b, o[1].imm);
    return 1;
  }

  if (!strcmp(mn, "movzx") && n == 2 && o[0].kind == OP_REG) {
    int src8 = o[1].kind == OP_REG ? o[1].size == 1 : 1;
    int rex = 0x40 | (o[0].size == 8 ? 8 : 0) | ((o[0].num >= 8) ? 4 : 0) | (rm_rex(&o[1]) ? 1 : 0);
    emit_rex(a, rex);
    b8(b, 0x0F);
    b8(b, src8 ? 0xB6 : 0xB7);
    enc_rm(a, &o[1], o[0].num);
    return 1;
  }

  if (!strcmp(mn, "movsx") && n == 2 && o[0].kind == OP_REG) {
    int src8 = o[1].kind == OP_REG ? o[1].size == 1 : 1;
    int rex = 0x40 | (o[0].size == 8 ? 8 : 0) | ((o[0].num >= 8) ? 4 : 0) | (rm_rex(&o[1]) ? 1 : 0);
    emit_rex(a, rex);
    b8(b, 0x0F);
    b8(b, src8 ? 0xBE : 0xBF);
    enc_rm(a, &o[1], o[0].num);
    return 1;
  }

  if (!strcmp(mn, "movsxd") && n == 2 && o[0].kind == OP_REG) {
    int rex = 0x40 | 8 | ((o[0].num >= 8) ? 4 : 0) | (rm_rex(&o[1]) ? 1 : 0);
    emit_rex(a, rex);
    b8(b, 0x63);
    enc_rm(a, &o[1], o[0].num);
    return 1;
  }

  if (!strcmp(mn, "lea") && n == 2 && o[0].kind == OP_REG && o[1].kind == OP_MEM) {
    int rex = 0x40 | (o[0].size == 8 ? 8 : 0) | ((o[0].num >= 8) ? 4 : 0) | (rm_rex(&o[1]) ? 1 : 0);
    emit_rex(a, rex);
    b8(b, 0x8D);
    enc_rm(a, &o[1], o[0].num);
    return 1;
  }

  if ((!strcmp(mn, "add") || !strcmp(mn, "sub") || !strcmp(mn, "and") ||
       !strcmp(mn, "or") || !strcmp(mn, "xor") || !strcmp(mn, "cmp") ||
       !strcmp(mn, "test")) && n == 2) {
    if (!strcmp(mn, "test") && o[1].kind == OP_IMM) {
      int w = o[0].kind == OP_REG ? o[0].size == 8 : 1;
      int rex = 0x40 | (w ? 8 : 0) | (o[0].kind == OP_REG ? ((o[0].num >= 8) ? 1 : 0) : (rm_rex(&o[0]) ? 1 : 0));
      emit_rex(a, rex);
      b8(b, 0xF7);
      enc_rm(a, &o[0], 0);
      b32(b, (int32_t)o[1].imm);
      return 1;
    }
    if (!strcmp(mn, "test")) alu(a, &o[0], &o[1], 0x85, 0x85, 0);
    else if (!strcmp(mn, "cmp")) alu(a, &o[0], &o[1], 0x39, 0x3B, 7);
    else if (!strcmp(mn, "add")) alu(a, &o[0], &o[1], 0x01, 0x03, 0);
    else if (!strcmp(mn, "sub")) alu(a, &o[0], &o[1], 0x29, 0x2B, 5);
    else if (!strcmp(mn, "and")) alu(a, &o[0], &o[1], 0x21, 0x23, 4);
    else if (!strcmp(mn, "or")) alu(a, &o[0], &o[1], 0x09, 0x0B, 1);
    else alu(a, &o[0], &o[1], 0x31, 0x33, 6);
    return 1;
  }

  if (!strcmp(mn, "imul") && n == 3 && o[0].kind == OP_REG && o[2].kind == OP_IMM) {
    int w = o[0].size == 8;
    int rex = 0x40 | (w ? 8 : 0) | ((o[0].num >= 8) ? 4 : 0) | (rm_rex(&o[1]) ? 1 : 0);
    emit_rex(a, rex);
    int64_t k = o[2].imm;
    if (k >= -128 && k <= 127) {
      b8(b, 0x6B);
      enc_rm(a, &o[1], o[0].num);
      b8(b, (int)k);
    } else if (k >= -2147483648LL && k <= 2147483647LL) {
      b8(b, 0x69);
      enc_rm(a, &o[1], o[0].num);
      b32(b, (int32_t)k);
    } else {
      return set_err(a, "imul immediate %lld does not fit in 32 bits", (long long)k);
    }
    return 1;
  }

  if (!strcmp(mn, "imul") && n == 2 && o[0].kind == OP_REG) {
    if (o[1].kind == OP_IMM)
      return set_err(a, "imul needs imul r, r/m or imul r, r/m, imm");
    int rex = 0x40 | 8 | ((o[0].num >= 8) ? 4 : 0) | (rm_rex(&o[1]) ? 1 : 0);
    emit_rex(a, rex);
    b8(b, 0x0F);
    b8(b, 0xAF);
    enc_rm(a, &o[1], o[0].num);
    return 1;
  }

  if ((!strcmp(mn, "idiv") || !strcmp(mn, "div") || !strcmp(mn, "neg") ||
       !strcmp(mn, "not") || !strcmp(mn, "inc") || !strcmp(mn, "dec")) && n == 1) {
    int ext = !strcmp(mn, "idiv") ? 7 : !strcmp(mn, "div") ? 6 : !strcmp(mn, "neg") ? 3 :
              !strcmp(mn, "not") ? 2 : !strcmp(mn, "inc") ? 0 : 1;
    int w = o[0].kind == OP_REG ? o[0].size == 8 : 1;
    int rex = 0x40 | (w ? 8 : 0) | (o[0].kind == OP_REG ? ((o[0].num >= 8) ? 1 : 0) : (rm_rex(&o[0]) ? 1 : 0));
    emit_rex(a, rex);
    if (!strcmp(mn, "inc") || !strcmp(mn, "dec")) b8(b, 0xFF);
    else b8(b, 0xF7);
    enc_rm(a, &o[0], ext);
    return 1;
  }

  if ((!strcmp(mn, "shl") || !strcmp(mn, "shr") || !strcmp(mn, "sar")) && n == 2) {
    int ext = !strcmp(mn, "shl") ? 4 : !strcmp(mn, "shr") ? 5 : 7;
    int w = o[0].kind == OP_REG ? o[0].size == 8 : 1;
    int rex = 0x40 | (w ? 8 : 0) | (o[0].kind == OP_REG ? ((o[0].num >= 8) ? 1 : 0) : (rm_rex(&o[0]) ? 1 : 0));
    emit_rex(a, rex);
    b8(b, (o[1].kind == OP_REG && !strcmp(REG8[o[1].num], "cl")) ? 0xD3 : 0xC1);
    enc_rm(a, &o[0], ext);
    if (!(o[1].kind == OP_REG && !strcmp(REG8[o[1].num], "cl"))) b8(b, (int)o[1].imm);
    return 1;
  }

  if (!strcmp(mn, "cqo") && n == 0) {
    b8(b, 0x48);
    b8(b, 0x99);
    return 1;
  }

  if (!strcmp(mn, "cdq") && n == 0) {
    b8(b, 0x99);
    return 1;
  }

  if (!strcmp(mn, "push") && n == 1 && o[0].kind == OP_REG) {
    int rex = 0x40 | ((o[0].num >= 8) ? 1 : 0);
    emit_rex(a, rex);
    b8(b, 0x50 + (o[0].num & 7));
    return 1;
  }

  if (!strcmp(mn, "pop") && n == 1 && o[0].kind == OP_REG) {
    int rex = 0x40 | ((o[0].num >= 8) ? 1 : 0);
    emit_rex(a, rex);
    b8(b, 0x58 + (o[0].num & 7));
    return 1;
  }

  if (!strcmp(mn, "call") && n == 1) { rel_call(a, &o[0], 0xE8); return 1; }
  if (!strcmp(mn, "jmp") && n == 1) {
    if (o[0].kind == OP_LABEL) rel_call(a, &o[0], 0xE9);
    else rel_call(a, &o[0], 0xE8);
    return 1;
  }

  if (!strcmp(mn, "ret") && n == 0) { b8(b, 0xC3); return 1; }
  if (!strcmp(mn, "nop") && n == 0) { b8(b, 0x90); return 1; }

  if (mn[0] == 'j' && n == 1 && o[0].kind == OP_LABEL) {
    int cc = mnemonic_cc(mn + 1);
    if (cc >= 0) {
      b8(b, 0x0F);
      b8(b, 0x80 + cc);
      patch_add(a, (int64_t)b->n, o[0].sym);
      b32(b, 0);
      return 1;
    }
  }

  if (!strncmp(mn, "set", 3) && n == 1) {
    int cc = mnemonic_cc(mn + 3);
    if (cc >= 0) {
      int rex = 0x40 | (rm_rex(&o[0]) ? 1 : 0);
      emit_rex(a, rex);
      b8(b, 0x0F);
      b8(b, 0x90 + cc);
      enc_rm(a, &o[0], 0);
      return 1;
    }
  }

  if (!strncmp(mn, "cmov", 4) && n == 2 && o[0].kind == OP_REG) {
    int cc = mnemonic_cc(mn + 4);
    if (cc >= 0) {
      int rex = 0x40 | 8 | ((o[0].num >= 8) ? 4 : 0) | (rm_rex(&o[1]) ? 1 : 0);
      emit_rex(a, rex);
      b8(b, 0x0F);
      b8(b, 0x40 + cc);
      enc_rm(a, &o[1], o[0].num);
      return 1;
    }
  }

  if (!strcmp(mn, "movsd") && n == 2) {
    static const unsigned char p[2] = {0xF2, 0x0F};
    if (o[0].kind == OP_XMM && o[1].kind == OP_MEM) { sse_rr(a, &o[0], &o[1], p, 2, 0x10, 0); return 1; }
    if (o[0].kind == OP_MEM && o[1].kind == OP_XMM) { sse_rr(a, &o[1], &o[0], p, 2, 0x11, 0); return 1; }
    if (o[0].kind == OP_XMM && o[1].kind == OP_XMM) { sse_rr(a, &o[0], &o[1], p, 2, 0x10, 0); return 1; }
    return set_err(a, "movsd: bad operands");
  }

  if ((!strcmp(mn, "addsd") || !strcmp(mn, "subsd") || !strcmp(mn, "mulsd") ||
       !strcmp(mn, "divsd") || !strcmp(mn, "sqrtsd")) && n == 2 && o[0].kind == OP_XMM) {
    static const unsigned char p[2] = {0xF2, 0x0F};
    int opc = !strcmp(mn, "addsd") ? 0x58 : !strcmp(mn, "mulsd") ? 0x59 :
              !strcmp(mn, "subsd") ? 0x5C : !strcmp(mn, "divsd") ? 0x5E : 0x51;
    sse_rr(a, &o[0], &o[1], p, 2, opc, 0);
    return 1;
  }

  if ((!strcmp(mn, "ucomisd") || !strcmp(mn, "comisd")) && n == 2 && o[0].kind == OP_XMM) {
    static const unsigned char p[2] = {0x66, 0x0F};
    sse_rr(a, &o[0], &o[1], p, 2, !strcmp(mn, "ucomisd") ? 0x2E : 0x2F, 0);
    return 1;
  }

  if (!strcmp(mn, "cvtsi2sd") && n == 2 && o[0].kind == OP_XMM) {
    static const unsigned char p[2] = {0xF2, 0x0F};
    sse_rr(a, &o[0], &o[1], p, 2, 0x2A, 1);
    return 1;
  }

  if (!strcmp(mn, "cvttsd2si") && n == 2 && o[0].kind == OP_REG && o[1].kind == OP_XMM) {
    int rex = 0x40 | 8 | ((o[0].num >= 8) ? 4 : 0) | ((o[1].num >= 8) ? 1 : 0);
    emit_rex(a, rex);
    b8(b, 0xF2);
    b8(b, 0x0F);
    b8(b, 0x2C);
    b8(b, 0xC0 | ((o[0].num & 7) << 3) | (o[1].num & 7));
    return 1;
  }

  if ((!strcmp(mn, "pxor") || !strcmp(mn, "xorpd")) && n == 2 && o[0].kind == OP_XMM) {
    static const unsigned char p[2] = {0x66, 0x0F};
    sse_rr(a, &o[0], &o[1], p, 2, !strcmp(mn, "pxor") ? 0xEF : 0x57, 0);
    return 1;
  }

  if ((!strcmp(mn, "movq") || !strcmp(mn, "movd")) && n == 2) {
    static const unsigned char p[2] = {0x66, 0x0F};
    if (o[0].kind == OP_XMM && o[1].kind == OP_REG) {
      sse_rr(a, &o[0], &o[1], p, 2, 0x6E, !strcmp(mn, "movq"));
      return 1;
    }
    if (o[0].kind == OP_REG && o[1].kind == OP_XMM) {
      sse_rr(a, &o[1], &o[0], p, 2, 0x7E, !strcmp(mn, "movq"));
      return 1;
    }
    return set_err(a, "movq/movd: bad operands");
  }

  return set_err(a, "unsupported instruction: %s", mn);
}

static void put16(Buf *b, int v) {
  b8(b, v & 0xff);
  b8(b, (v >> 8) & 0xff);
}

static void patch32(Buf *b, size_t site, int32_t v) {
  b->p[site] = (unsigned char)(v & 0xff);
  b->p[site + 1] = (unsigned char)((v >> 8) & 0xff);
  b->p[site + 2] = (unsigned char)((v >> 16) & 0xff);
  b->p[site + 3] = (unsigned char)((v >> 24) & 0xff);
}

static int ext_index(Asm *a, const char *name) {
  for (int i = 0; i < a->nex; i++) {
    if (!strcmp(a->ext[i], name)) return a->nlabels + i;
  }
  return -1;
}

static void sym_name(Buf *tab, Buf *str, const char *name) {
  size_t n = strlen(name);
  if (n <= 8) {
    for (size_t i = 0; i < 8; i++) b8(tab, i < n ? (unsigned char)name[i] : 0);
    return;
  }
  b32(tab, 0);
  b32(tab, (int32_t)str->n);
  for (size_t i = 0; i < n; i++) b8(str, (unsigned char)name[i]);
  b8(str, 0);
}

typedef struct {
  uint32_t site;
  uint32_t sym;
} PyrelRel;

static int is_global_name(Asm *a, const char *name) {
  for (int i = 0; i < a->nglob; i++) {
    if (!strcmp(a->glob[i], name)) return 1;
  }
  return 0;
}

static void align_section(Sect *s, int align) {
  while (s->data.n % (size_t)align) b8(&s->data, 0);
}

static int write_coff(Asm *a, Buf *out) {
  int nsect = 3;
  static const char *snames[3] = {".text", ".data", ".rdata"};
  static const uint32_t schar[3] = {0x60500020u, 0xC0500040u, 0x40500040u};

  for (int i = 0; i < a->nlabels; i++) a->labels[i].sym = i;

  PyrelRel *rels[3] = {NULL, NULL, NULL};
  int nrel[3] = {0, 0, 0};
  int crel[3] = {0, 0, 0};

  for (int s = 0; s < 3; s++) {
    Sect *sc = &a->sec[s];
    for (int i = 0; i < sc->npat; i++) {
      Patch *p = &sc->pat[i];
      Label *l = label_find(a, p->target);
      if (l && l->sec == s) {
        int32_t d = (int32_t)(l->off - (p->site + 4));
        patch32(&sc->data, (size_t)p->site, d);
        continue;
      }
      int sym;
      if (l) {
        sym = l->sym;
      } else {
        sym = ext_index(a, p->target);
        if (sym < 0) {
          ext_add(a, p->target);
          sym = ext_index(a, p->target);
        }
      }
      if (sym < 0) return set_err(a, "undefined symbol: %s", p->target);
      if (nrel[s] == crel[s]) {
        crel[s] = crel[s] ? crel[s] * 2 : 16;
        rels[s] = (PyrelRel *)realloc(rels[s], sizeof(PyrelRel) * (size_t)crel[s]);
      }
      rels[s][nrel[s]].site = (uint32_t)p->site;
      rels[s][nrel[s]].sym = (uint32_t)sym;
      nrel[s]++;
    }
  }

  int nsyms = a->nlabels + a->nex;

  Buf symtab;
  Buf strtab;
  memset(&symtab, 0, sizeof(symtab));
  memset(&strtab, 0, sizeof(strtab));
  b32(&strtab, 0);

  for (int i = 0; i < a->nlabels; i++) {
    Label *l = &a->labels[i];
    sym_name(&symtab, &strtab, l->name);
    b32(&symtab, (int32_t)l->off);
    put16(&symtab, l->sec + 1);
    put16(&symtab, 0);
    b8(&symtab, is_global_name(a, l->name) ? 2 : 3);
    b8(&symtab, 0);
  }
  for (int i = 0; i < a->nex; i++) {
    sym_name(&symtab, &strtab, a->ext[i]);
    b32(&symtab, 0);
    put16(&symtab, 0);
    put16(&symtab, 0);
    b8(&symtab, 2);
    b8(&symtab, 0);
  }
  patch32(&strtab, 0, (int32_t)strtab.n);

  size_t hdr_end = 20 + (size_t)40 * (size_t)nsect;
  size_t ptr_raw[3];
  size_t ptr_rel[3];
  size_t cur = hdr_end;
  for (int s = 0; s < 3; s++) {
    ptr_raw[s] = cur;
    cur += a->sec[s].data.n;
    while (cur % 4) cur++;
  }
  for (int s = 0; s < 3; s++) {
    ptr_rel[s] = cur;
    cur += (size_t)nrel[s] * 10;
  }
  size_t ptr_sym = cur;

  put16(out, 0x8664);
  put16(out, nsect);
  b32(out, 0);
  b32(out, (int32_t)ptr_sym);
  b32(out, nsyms);
  put16(out, 0);
  put16(out, 0);

  for (int s = 0; s < 3; s++) {
    char name[8];
    memset(name, 0, 8);
    memcpy(name, snames[s], strlen(snames[s]));
    for (int i = 0; i < 8; i++) b8(out, (unsigned char)name[i]);
    b32(out, 0);
    b32(out, 0);
    b32(out, (int32_t)a->sec[s].data.n);
    b32(out, (int32_t)ptr_raw[s]);
    b32(out, (int32_t)ptr_rel[s]);
    b32(out, 0);
    put16(out, nrel[s]);
    put16(out, 0);
    b32(out, (int32_t)schar[s]);
  }

  for (int s = 0; s < 3; s++) {
    for (size_t i = 0; i < a->sec[s].data.n; i++) b8(out, a->sec[s].data.p[i]);
    while (out->n % 4) b8(out, 0);
  }
  for (int s = 0; s < 3; s++) {
    for (int i = 0; i < nrel[s]; i++) {
      b32(out, (int32_t)rels[s][i].site);
      b32(out, (int32_t)rels[s][i].sym);
      put16(out, 4);
    }
  }
  for (size_t i = 0; i < symtab.n; i++) b8(out, symtab.p[i]);
  for (size_t i = 0; i < strtab.n; i++) b8(out, strtab.p[i]);

  free(symtab.p);
  free(strtab.p);
  for (int s = 0; s < 3; s++) free(rels[s]);
  return 1;
}

static int section_index(const char *name) {
  if (!strncmp(name, ".rdata", 6)) return 2;
  if (!strncmp(name, ".data", 5)) return 1;
  if (!strncmp(name, ".bss", 4)) return 1;
  return 0;
}

static void add_global(Asm *a, const char *name) {
  if (is_global_name(a, name)) return;
  if (a->nglob == a->capglob) {
    a->capglob = a->capglob ? a->capglob * 2 : 16;
    a->glob = (char **)realloc(a->glob, sizeof(char *) * (size_t)a->capglob);
  }
  a->glob[a->nglob++] = xstrdup(name);
}

static void data_i64(Asm *a, const char *text) {
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s", text);
  char *p = tmp;
  while (*p) {
    while (*p == ',' || *p == ' ' || *p == '\t') p++;
    if (!*p) break;
    char *end = NULL;
    unsigned long long v = strtoull(p, &end, 0);
    if (end == p) break;
    b64(&a->sec[cur_sec(a)].data, (int64_t)v);
    p = end;
  }
}

static void assemble_line(Asm *a, char *line) {
  char *hash = strchr(line, '#');
  if (hash) *hash = 0;
  char *s = trim(line);
  if (!*s) return;

  for (;;) {
    char *colon = NULL;
    int depth = 0;
    for (char *p = s; *p; p++) {
      if (*p == '[') depth++;
      else if (*p == ']') depth--;
      else if (*p == ':' && depth == 0) { colon = p; break; }
      else if (*p == ' ' || *p == '\t') break;
    }
    if (!colon) break;
    *colon = 0;
    label_add(a, trim(s), 0);
    s = trim(colon + 1);
    if (!*s) return;
  }

  if (*s == '.') {
    char name[64];
    int i = 0;
    while (s[i] && s[i] != ' ' && s[i] != '\t' && i < 63) { name[i] = s[i]; i++; }
    name[i] = 0;
    char *rest = trim(s + i);
    if (!strcmp(name, ".text")) { a->next = 0; return; }
    if (!strcmp(name, ".data")) { a->next = 1; return; }
    if (!strcmp(name, ".rdata")) { a->next = 2; return; }
    if (!strcmp(name, ".section")) {
      char *comma = strchr(rest, ',');
      if (comma) *comma = 0;
      a->next = section_index(trim(rest));
      return;
    }
    if (!strcmp(name, ".globl") || !strcmp(name, ".global")) { add_global(a, rest); return; }
    if (!strcmp(name, ".byte")) { data_bytes(a, rest); return; }
    if (!strcmp(name, ".double")) { data_quads(a, rest, 8); return; }
    if (!strcmp(name, ".quad")) { data_i64(a, rest); return; }
    if (!strcmp(name, ".long") || !strcmp(name, ".int")) { data_quads(a, rest, 4); return; }
    if (!strcmp(name, ".word")) { data_quads(a, rest, 2); return; }
    if (!strcmp(name, ".align") || !strcmp(name, ".p2align")) {
      int n = atoi(rest);
      int align;
      if (!strcmp(name, ".p2align")) {
        if (n < 0 || n > 20) n = 0;
        align = 1 << n;
      } else {
        if (n < 1 || n > 1048576) n = 1;
        align = n;
      }
      if (align < 1) align = 1;
      align_section(&a->sec[cur_sec(a)], align);
      return;
    }
    if (!strcmp(name, ".intel_syntax") || !strcmp(name, ".code64") ||
        !strcmp(name, ".code32") || !strcmp(name, ".att_syntax")) return;
    return;
  }

  char mn[32];
  int i = 0;
  while (s[i] && s[i] != ' ' && s[i] != '\t' && i < 31) { mn[i] = s[i]; i++; }
  mn[i] = 0;
  for (int j = 0; mn[j]; j++) {
    if (mn[j] >= 'A' && mn[j] <= 'Z') mn[j] = (char)(mn[j] - 'A' + 'a');
  }
  char *rest = trim(s + i);
  Op ops[4];
  int n = 0;
  if (*rest) {
    char *p = rest;
    while (*p && n < 4) {
      int depth = 0;
      char *start = p;
      while (*p) {
        if (*p == '[') depth++;
        else if (*p == ']') depth--;
        else if (*p == ',' && depth == 0) break;
        p++;
      }
      char save = *p;
      *p = 0;
      if (!parse_operand(a, start, &ops[n])) return;
      n++;
      if (!save) break;
      *p = save;
      p++;
    }
  }
  encode_insn(a, mn, ops, n);
}

int pyasm_assemble_buffer(const char *text, unsigned char **obj, size_t *obj_len,
                         char *err, size_t errcap) {
  Asm a;
  memset(&a, 0, sizeof(a));
  a.next = 0;
  char *copy = xstrdup(text);
  char *p = copy;
  while (p && *p) {
    char *nl = strchr(p, '\n');
    if (nl) *nl = 0;
    a.line++;
    assemble_line(&a, p);
    if (a.failed) break;
    if (!nl) break;
    p = nl + 1;
  }
  free(copy);
  if (a.failed) {
    if (err && errcap) snprintf(err, errcap, "line %d: %s", a.line, a.err);
    return 0;
  }
  Buf out;
  memset(&out, 0, sizeof(out));
  if (!write_coff(&a, &out)) {
    if (err && errcap) snprintf(err, errcap, "%s", a.err);
    return 0;
  }
  *obj = out.p;
  *obj_len = out.n;
  return 1;
}

int pyasm_assemble_text(const char *text, const char *obj_path,
                       char *err, size_t errcap) {
  unsigned char *obj = NULL;
  size_t len = 0;
  if (!pyasm_assemble_buffer(text, &obj, &len, err, errcap)) return 0;
  FILE *f = fopen(obj_path, "wb");
  if (!f) {
    if (err && errcap) snprintf(err, errcap, "cannot write %s", obj_path);
    free(obj);
    return 0;
  }
  fwrite(obj, 1, len, f);
  fclose(f);
  free(obj);
  return 1;
}

int pyasm_assemble_file(const char *src_path, const char *obj_path,
                       char *err, size_t errcap) {
  FILE *f = fopen(src_path, "rb");
  if (!f) {
    if (err && errcap) snprintf(err, errcap, "cannot read %s", src_path);
    return 0;
  }
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); if (err && errcap) snprintf(err, errcap, "cannot seek %s", src_path); return 0; }
  long n = ftell(f);
  if (n < 0 || n > 268435456L || fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    if (err && errcap) snprintf(err, errcap, "cannot size %s", src_path);
    return 0;
  }
  char *buf = (char *)xmalloc((size_t)n + 1);
  size_t got = fread(buf, 1, (size_t)n, f);
  fclose(f);
  if (got != (size_t)n) {
    free(buf);
    if (err && errcap) snprintf(err, errcap, "short read from %s", src_path);
    return 0;
  }
  buf[got] = 0;
  int ok = pyasm_assemble_text(buf, obj_path, err, errcap);
  free(buf);
  return ok;
}

void pyasm_free(void *p) { free(p); }
