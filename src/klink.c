#include "klink.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

#define IMAGE_BASE 0x140000000ULL

typedef struct {
  unsigned char *p;
  size_t n;
  size_t cap;
} Blob;

static void blob_need(Blob *b, size_t extra) {
  if (b->n + extra <= b->cap) return;
  size_t cap = b->cap ? b->cap : 1024;
  while (cap < b->n + extra) cap *= 2;
  b->p = (unsigned char *)realloc(b->p, cap);
  b->cap = cap;
}

static void blob_u8(Blob *b, int v) { blob_need(b, 1); b->p[b->n++] = (unsigned char)v; }
static void blob_u16(Blob *b, int v) { blob_u8(b, v & 0xff); blob_u8(b, (v >> 8) & 0xff); }
static void blob_u32(Blob *b, uint32_t v) {
  blob_u8(b, (int)(v & 0xff));
  blob_u8(b, (int)((v >> 8) & 0xff));
  blob_u8(b, (int)((v >> 16) & 0xff));
  blob_u8(b, (int)((v >> 24) & 0xff));
}
static void blob_u64(Blob *b, uint64_t v) { blob_u32(b, (uint32_t)v); blob_u32(b, (uint32_t)(v >> 32)); }
static void blob_pad(Blob *b, size_t align) { while (b->n % align) blob_u8(b, 0); }
static void blob_zero(Blob *b, size_t n) { for (size_t i = 0; i < n; i++) blob_u8(b, 0); }

static uint16_t rd16(const unsigned char *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const unsigned char *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr16(unsigned char *p, int v) { p[0] = (unsigned char)(v & 0xff); p[1] = (unsigned char)((v >> 8) & 0xff); }
static void wr32(unsigned char *p, uint32_t v) {
  p[0] = (unsigned char)(v & 0xff);
  p[1] = (unsigned char)((v >> 8) & 0xff);
  p[2] = (unsigned char)((v >> 16) & 0xff);
  p[3] = (unsigned char)((v >> 24) & 0xff);
}
static void wr64(unsigned char *p, uint64_t v) {
  for (int i = 0; i < 8; i++) p[i] = (unsigned char)((v >> (i * 8)) & 0xff);
}
static uint64_t rd64(const unsigned char *p) {
  uint64_t v = 0;
  for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
  return v;
}

typedef struct {
  char name[32];
  uint32_t vsize;
  uint32_t rawsize;
  uint32_t rawptr;
  uint32_t relptr;
  uint16_t nrel;
  uint32_t flags;
  int out_sec;
  uint32_t out_off;
} Sec;

typedef struct {
  char *name;
  uint32_t value;
  int16_t secnum;
  uint8_t storage;
  int obj;
  int secindex;
} Sym;

typedef struct {
  unsigned char *data;
  size_t len;
  int nsec;
  Sec *sec;
  int nsym;
  Sym *sym;
  const unsigned char *strtab;
  uint32_t strtab_len;
  int id;
} Obj;

typedef struct {
  char *name;
  char *dll;
  uint32_t hint_rva;
  uint32_t ilt_rva;
  uint32_t iat_rva;
  uint32_t thunk_rva;
  int dllgrp;
} Imp;

typedef struct {
  char *name;
  int desc_index;
  int first_imp;
  int nimp;
} DllGrp;

typedef struct {
  Obj *objs;
  int nobj;
  int capobj;
  Sym *gsym;
  int ngsym;
  int capgsym;
  Imp *imp;
  int nimp;
  int capimp;
  DllGrp dll[8];
  int ndll;
  Blob text;
  Blob rdata;
  Blob data;
  size_t bss_size;
  Blob idata;
  uint32_t text_thunk_off;
  uint32_t rdata_name_off;
  uint32_t text_rva;
  uint32_t rdata_rva;
  uint32_t data_rva;
  uint32_t bss_rva;
  uint32_t idata_rva;
  uint32_t entry_rva;
  char err[512];
  int failed;
} Link;

static int fail(Link *L, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(L->err, sizeof(L->err), fmt, ap);
  va_end(ap);
  L->failed = 1;
  return 0;
}

static int sec_map(const char *name) {
  if (!strncmp(name, ".text", 5)) return 0;
  if (!strncmp(name, ".rdata", 6)) return 1;
  if (!strncmp(name, ".data", 5)) return 2;
  if (!strncmp(name, ".bss", 4)) return 3;
  if (!strncmp(name, ".idata", 6)) return 4;
  return -1;
}

static Blob *out_blob(Link *L, int m) {
  if (m == 0) return &L->text;
  if (m == 1) return &L->rdata;
  if (m == 2) return &L->data;
  if (m == 4) return &L->idata;
  return NULL;
}

static uint32_t out_base(Link *L, int m) {
  if (m == 0) return L->text_rva;
  if (m == 1) return L->rdata_rva;
  if (m == 2) return L->data_rva;
  if (m == 3) return L->bss_rva;
  return L->idata_rva;
}

static int parse_obj(Link *L, const unsigned char *data, size_t len) {
  if (len < 20) return fail(L, "object too small");
  if (rd16(data) != 0x8664) return fail(L, "not an x86-64 COFF object");
  int nsec = rd16(data + 2);
  uint32_t symptr = rd32(data + 8);
  uint32_t nsyms = rd32(data + 12);
  uint16_t optsz = rd16(data + 16);
  if (20 + (size_t)optsz + (size_t)nsec * 40 > len) return fail(L, "truncated section table");

  if (L->nobj == L->capobj) {
    L->capobj = L->capobj ? L->capobj * 2 : 64;
    L->objs = (Obj *)realloc(L->objs, sizeof(Obj) * (size_t)L->capobj);
  }
  Obj *o = &L->objs[L->nobj];
  memset(o, 0, sizeof(*o));
  o->data = (unsigned char *)data;
  o->len = len;
  o->nsec = nsec;
  o->sec = (Sec *)xcalloc((size_t)(nsec ? nsec : 1), sizeof(Sec));
  o->id = L->nobj;

  const unsigned char *sp = data + 20 + optsz;
  const unsigned char *strp = NULL;
  uint32_t strl = 0;
  if (symptr && (size_t)symptr + (size_t)nsyms * 18 + 4 <= len) {
    const unsigned char *st = data + symptr + (size_t)nsyms * 18;
    strl = rd32(st);
    if (strl >= 4 && (size_t)symptr + (size_t)nsyms * 18 + strl <= len) strp = st;
  }

  for (int i = 0; i < nsec; i++) {
    const unsigned char *h = sp + (size_t)i * 40;
    char nm[32];
    memset(nm, 0, sizeof(nm));
    memcpy(nm, h, 8);
    if (nm[0] == '/' && strp) {
      uint32_t off = (uint32_t)atoi(nm + 1);
      if (off < strl) snprintf(nm, sizeof(nm), "%s", (const char *)(strp + off));
    }
    snprintf(o->sec[i].name, sizeof(o->sec[i].name), "%s", nm);
    o->sec[i].vsize = rd32(h + 8);
    o->sec[i].rawsize = rd32(h + 16);
    o->sec[i].rawptr = rd32(h + 20);
    o->sec[i].relptr = rd32(h + 24);
    o->sec[i].nrel = rd16(h + 32);
    o->sec[i].flags = rd32(h + 36);
  }

  o->nsym = (int)nsyms;
  o->sym = (Sym *)xcalloc((size_t)(nsyms ? nsyms : 1), sizeof(Sym));
  for (uint32_t i = 0; i < nsyms; i++) {
    const unsigned char *p = data + symptr + (size_t)i * 18;
    uint32_t z = rd32(p);
    if (z != 0) {
      char buf[9];
      memcpy(buf, p, 8);
      buf[8] = 0;
      o->sym[i].name = xstrdup(buf);
    } else {
      uint32_t off = rd32(p + 4);
      if (strp && off < strl) o->sym[i].name = xstrdup((const char *)(strp + off));
      else o->sym[i].name = xstrdup("?");
    }
    o->sym[i].value = rd32(p + 8);
    o->sym[i].secnum = (int16_t)rd16(p + 12);
    o->sym[i].storage = p[16];
    o->sym[i].obj = L->nobj;
    o->sym[i].secindex = o->sym[i].secnum > 0 ? o->sym[i].secnum - 1 : -1;
  }

  L->nobj++;
  return 1;
}

typedef struct {
  char **names;
  int n;
  int cap;
} ExportSet;

static void export_add(ExportSet *e, const char *n) {
  if (e->n == e->cap) {
    e->cap = e->cap ? e->cap * 2 : 512;
    e->names = (char **)realloc(e->names, sizeof(char *) * (size_t)e->cap);
  }
  e->names[e->n++] = xstrdup(n);
}

static int export_has(ExportSet *e, const char *n) {
  for (int i = 0; i < e->n; i++) if (!strcmp(e->names[i], n)) return 1;
  return 0;
}

static const unsigned char *rva_ptr(const unsigned char *d, size_t len, uint32_t rva) {
  if (len < 0x40) return NULL;
  uint32_t pe = rd32(d + 0x3c);
  if (pe + 24 > len) return NULL;
  uint16_t nsec = rd16(d + pe + 6);
  uint16_t optsz = rd16(d + pe + 20);
  size_t st = pe + 24 + optsz;
  if (st + (size_t)nsec * 40 > len) return NULL;
  for (int i = 0; i < nsec; i++) {
    const unsigned char *h = d + st + (size_t)i * 40;
    uint32_t vs = rd32(h + 8), va = rd32(h + 12), rs = rd32(h + 16), rp = rd32(h + 20);
    uint32_t sz = rs ? rs : vs;
    if (rva >= va && rva < va + sz) {
      uint32_t off = rp + (rva - va);
      if (off < len) return d + off;
      return NULL;
    }
  }
  return NULL;
}

static int load_exports(const char *path, ExportSet *e) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n < 64) { fclose(f); return 0; }
  unsigned char *d = (unsigned char *)xmalloc((size_t)n);
  size_t got = fread(d, 1, (size_t)n, f);
  fclose(f);
  if (got != (size_t)n) { free(d); return 0; }
  uint32_t pe = rd32(d + 0x3c);
  if (pe + 24 > got) { free(d); return 0; }
  const unsigned char *opt = d + pe + 24;
  uint16_t magic = rd16(opt);
  uint32_t exp_rva = 0, exp_size = 0;
  if (magic == 0x20b) { exp_rva = rd32(opt + 112); exp_size = rd32(opt + 116); }
  else if (magic == 0x10b) { exp_rva = rd32(opt + 96); exp_size = rd32(opt + 100); }
  if (!exp_rva || !exp_size) { free(d); return 0; }
  const unsigned char *dir = rva_ptr(d, got, exp_rva);
  if (!dir) { free(d); return 0; }
  uint32_t nnames = rd32(dir + 24);
  uint32_t names_rva = rd32(dir + 32);
  const unsigned char *names = rva_ptr(d, got, names_rva);
  if (!names) { free(d); return 0; }
  for (uint32_t i = 0; i < nnames && i < 65536; i++) {
    uint32_t off = rd32(names + (size_t)i * 4);
    const unsigned char *nm = rva_ptr(d, got, off);
    if (nm) export_add(e, (const char *)nm);
  }
  free(d);
  return 1;
}

static const char *DLL_NAMES[] = {"ucrtbase.dll", "msvcrt.dll", "kernel32.dll", "ws2_32.dll"};
static ExportSet g_exp[4];
static int g_exp_loaded = 0;

static void load_all_exports(void) {
  if (g_exp_loaded) return;
  g_exp_loaded = 1;
  const char *sys = getenv("SystemRoot");
  char path[320];
  for (int i = 0; i < 4; i++) {
    if (!sys) sys = "C:\\Windows";
    snprintf(path, sizeof(path), "%s\\System32\\%s", sys, DLL_NAMES[i]);
    load_exports(path, &g_exp[i]);
  }
}

static const char *base_name(const char *n, char *buf, size_t cap) {
  snprintf(buf, cap, "%s", n);
  if (!strncmp(buf, "__imp_", 6)) memmove(buf, buf + 6, strlen(buf + 6) + 1);
  return buf;
}

static int pick_dll(const char *name) {
  load_all_exports();
  char b[256];
  base_name(name, b, sizeof(b));
  for (int i = 0; i < 4; i++) if (export_has(&g_exp[i], b)) return i;
  return -1;
}

static Sym *gsym_find(Link *L, const char *name) {
  for (int i = 0; i < L->ngsym; i++) if (!strcmp(L->gsym[i].name, name)) return &L->gsym[i];
  return NULL;
}

static Imp *imp_find(Link *L, const char *name) {
  for (int i = 0; i < L->nimp; i++) if (!strcmp(L->imp[i].name, name)) return &L->imp[i];
  return NULL;
}

static void imp_add(Link *L, const char *rawname) {
  char base[256];
  base_name(rawname, base, sizeof(base));
  if (imp_find(L, base)) return;
  int dll = pick_dll(base);
  if (dll < 0) {
    if (!L->failed) fail(L, "unresolved symbol: %s", base);
    dll = 0;
  }
  if (L->nimp == L->capimp) {
    L->capimp = L->capimp ? L->capimp * 2 : 64;
    L->imp = (Imp *)realloc(L->imp, sizeof(Imp) * (size_t)L->capimp);
  }
  Imp *im = &L->imp[L->nimp++];
  memset(im, 0, sizeof(*im));
  im->name = xstrdup(base);
  im->dll = xstrdup(DLL_NAMES[dll]);
}

static int sym_is_import(const Sym *s) { return s->storage == 2 && s->secnum == 0; }

static int collect_globals(Link *L) {
  for (int i = 0; i < L->nobj; i++) {
    Obj *o = &L->objs[i];
    for (int s = 0; s < o->nsym; s++) {
      Sym *sy = &o->sym[s];
      if (sy->storage != 2) continue;
      if (sy->secnum > 0) {
        if (!gsym_find(L, sy->name)) {
          if (L->ngsym == L->capgsym) {
            L->capgsym = L->capgsym ? L->capgsym * 2 : 256;
            L->gsym = (Sym *)realloc(L->gsym, sizeof(Sym) * (size_t)L->capgsym);
          }
          L->gsym[L->ngsym] = *sy;
          L->gsym[L->ngsym].name = xstrdup(sy->name);
          L->ngsym++;
        }
      }
    }
  }
  return 1;
}

static void scan_imports(Link *L) {
  for (int i = 0; i < L->nobj; i++) {
    Obj *o = &L->objs[i];
    for (int s = 0; s < o->nsym; s++) {
      Sym *sy = &o->sym[s];
      if (!sym_is_import(sy)) continue;
      if (!gsym_find(L, sy->name)) imp_add(L, sy->name);
    }
  }
}

static uint32_t import_rdata_reserve(Link *L);

static int member_is_object(const char *name, size_t len) {
  if (len > 2 && !strncmp(name + len - 2, ".o", 2)) return 1;
  if (len > 4 && !strncmp(name + len - 4, ".obj", 4)) return 1;
  return 0;
}

static void assign_layout(Link *L) {
  uint32_t text_size = 0;
  uint32_t rdata_size = 0;
  uint32_t data_size = 0;
  size_t bss = 0;

  for (int i = 0; i < L->nobj; i++) {
    Obj *o = &L->objs[i];
    for (int s = 0; s < o->nsec; s++) {
      int m = sec_map(o->sec[s].name);
      size_t sz = o->sec[s].vsize ? o->sec[s].vsize : o->sec[s].rawsize;
      if (m < 0) { o->sec[s].out_sec = -1; continue; }
      if (m == 3) {
        o->sec[s].out_off = (uint32_t)(bss + (16 - (bss % 16)) % 16);
        bss = o->sec[s].out_off + (o->sec[s].vsize ? o->sec[s].vsize : sz);
        o->sec[s].out_sec = 3;
        continue;
      }
      uint32_t *szp = m == 0 ? &text_size : m == 1 ? &rdata_size : m == 2 ? &data_size : NULL;
      if (!szp) { o->sec[s].out_sec = -1; continue; }
      *szp += (uint32_t)((16 - (*szp % 16)) % 16);
      o->sec[s].out_off = *szp;
      *szp += (uint32_t)sz;
      o->sec[s].out_sec = m;
    }
  }

  uint32_t text_content = (text_size + 15u) & ~15u;
  uint32_t thunk_bytes = (uint32_t)L->nimp * 16u;
  text_size = text_content + thunk_bytes;
  L->text.p = (unsigned char *)xcalloc(text_size ? text_size : 16, 1);
  L->text.n = text_content;
  L->text.cap = text_size;
  L->text_thunk_off = text_content;

  uint32_t rdata_content = (rdata_size + 15u) & ~15u;
  rdata_size = rdata_content + import_rdata_reserve(L);
  L->rdata.p = (unsigned char *)xcalloc(rdata_size ? rdata_size : 16, 1);
  L->rdata.n = rdata_content;
  L->rdata.cap = rdata_size;
  L->rdata_name_off = rdata_content;

  data_size = (data_size + 15u) & ~15u;
  L->data.p = (unsigned char *)xcalloc(data_size ? data_size : 16, 1);
  L->data.n = data_size;
  L->data.cap = data_size;

  L->bss_size = bss;

  L->text_rva = 0x1000;
  L->rdata_rva = L->text_rva + ((text_size + 0xfffu) & ~0xfffu);
  L->data_rva = L->rdata_rva + (((rdata_size ? rdata_size : 1) + 0xfffu) & ~0xfffu);
  L->bss_rva = L->data_rva + (((data_size ? data_size : 1) + 0xfffu) & ~0xfffu);
  L->idata_rva = L->bss_rva + (((uint32_t)(L->bss_size ? L->bss_size : 1) + 0xfffu) & ~0xfffu);
}

static void copy_sections(Link *L) {
  for (int i = 0; i < L->nobj; i++) {
    Obj *o = &L->objs[i];
    for (int s = 0; s < o->nsec; s++) {
      if (o->sec[s].out_sec < 0 || o->sec[s].out_sec == 3) continue;
      if (!o->sec[s].rawsize) continue;
      if ((size_t)o->sec[s].rawptr + o->sec[s].rawsize > o->len) continue;
      Blob *dst = out_blob(L, o->sec[s].out_sec);
      if (!dst) continue;
      size_t cp = o->sec[s].rawsize;
      if (o->sec[s].vsize && cp > o->sec[s].vsize) cp = o->sec[s].vsize;
      if ((size_t)o->sec[s].out_off + cp > dst->cap) {
        if (o->sec[s].out_off >= dst->cap) continue;
        cp = dst->cap - o->sec[s].out_off;
      }
      memcpy(dst->p + o->sec[s].out_off, o->data + o->sec[s].rawptr, cp);
    }
  }
}

static uint32_t sec_out_rva(Link *L, Sym *s) {
  Obj *o = &L->objs[s->obj];
  int si = s->secindex;
  if (si < 0 || si >= o->nsec) return 0;
  int m = o->sec[si].out_sec;
  if (m < 0) return 0;
  return out_base(L, m) + o->sec[si].out_off + s->value;
}

static int build_imports(Link *L) {
  L->rdata.n = L->rdata_name_off;
  memset(L->rdata.p + L->rdata_name_off, 0, L->rdata.cap - L->rdata_name_off);
  L->text.n = L->text_thunk_off;
  if (L->text.cap > L->text_thunk_off)
    memset(L->text.p + L->text_thunk_off, 0, L->text.cap - L->text_thunk_off);

  for (int i = 0; i < L->nimp; i++) {
    Imp *im = &L->imp[i];
    int g = -1;
    for (int k = 0; k < L->ndll; k++) if (!strcmp(L->dll[k].name, im->dll)) { g = k; break; }
    if (g < 0) {
      if (L->ndll >= 8) return fail(L, "too many DLLs");
      g = L->ndll++;
      L->dll[g].name = xstrdup(im->dll);
      L->dll[g].desc_index = g;
      L->dll[g].first_imp = i;
      L->dll[g].nimp = 0;
    }
    im->dllgrp = g;
    L->dll[g].nimp++;
  }

  uint32_t desc_size = (uint32_t)(L->ndll + 1) * 20;
  uint32_t ilt_total = 0, iat_total = 0;
  for (int k = 0; k < L->ndll; k++) {
    ilt_total += (uint32_t)(L->dll[k].nimp + 1) * 8;
    iat_total += (uint32_t)(L->dll[k].nimp + 1) * 8;
  }

  uint32_t name_cursor = L->rdata_rva + (uint32_t)L->rdata.n;
  for (int k = 0; k < L->ndll; k++) {
    blob_pad(&L->rdata, 16);
    uint32_t dll_name_rva = L->rdata_rva + (uint32_t)L->rdata.n;
    for (size_t x = 0; x < strlen(L->dll[k].name); x++) blob_u8(&L->rdata, (unsigned char)L->dll[k].name[x]);
    blob_u8(&L->rdata, 0);
    L->dll[k].desc_index = (int)dll_name_rva;
  }
  name_cursor = L->rdata_rva + (uint32_t)L->rdata.n;

  for (int i = 0; i < L->nimp; i++) {
    Imp *im = &L->imp[i];
    blob_pad(&L->rdata, 2);
    name_cursor = L->rdata_rva + (uint32_t)L->rdata.n;
    im->hint_rva = name_cursor;
    blob_u16(&L->rdata, 0);
    for (size_t x = 0; x < strlen(im->name); x++) blob_u8(&L->rdata, (unsigned char)im->name[x]);
    blob_u8(&L->rdata, 0);
  }

  uint32_t desc_rva = L->idata_rva;
  uint32_t ilt_rva = desc_rva + desc_size;
  uint32_t iat_rva = ilt_rva + ilt_total;

  L->idata.n = 0;
  L->idata.p = (unsigned char *)xcalloc(desc_size + ilt_total + iat_total + 16, 1);
  L->idata.cap = desc_size + ilt_total + iat_total + 16;
  L->idata.n = L->idata.cap;
  memset(L->idata.p, 0, L->idata.cap);
  uint32_t cur_ilt = ilt_rva;
  uint32_t cur_iat = iat_rva;
  for (int k = 0; k < L->ndll; k++) {
    uint32_t de = desc_rva - L->idata_rva + (uint32_t)k * 20;
    wr32(L->idata.p + de, cur_ilt);
    wr32(L->idata.p + de + 12, (uint32_t)L->dll[k].desc_index);
    wr32(L->idata.p + de + 16, cur_iat);
    for (int i = 0; i < L->nimp; i++) {
      Imp *im = &L->imp[i];
      if (im->dllgrp != k) continue;
      im->ilt_rva = cur_ilt;
      im->iat_rva = cur_iat;
      uint64_t v = im->hint_rva;
      wr64(L->idata.p + (cur_ilt - L->idata_rva), v);
      wr64(L->idata.p + (cur_iat - L->idata_rva), v);
      cur_ilt += 8;
      cur_iat += 8;
    }
    cur_ilt += 8;
    cur_iat += 8;
  }

  uint32_t thunk = L->text_rva + L->text_thunk_off;
  for (int i = 0; i < L->nimp; i++) {
    Imp *im = &L->imp[i];
    im->thunk_rva = thunk;
    unsigned char *at = L->text.p + L->text_thunk_off + (size_t)i * 16;
    at[0] = 0xff;
    at[1] = 0x25;
    int32_t disp = (int32_t)(im->iat_rva - (thunk + 6));
    wr32(at + 2, (uint32_t)disp);
    thunk += 16;
  }
  L->text.n = L->text_thunk_off + (size_t)L->nimp * 16;
  return 1;
}

static int apply_relocs(Link *L) {
  for (int i = 0; i < L->nobj; i++) {
    Obj *o = &L->objs[i];
    for (int s = 0; s < o->nsec; s++) {
      Sec *sc = &o->sec[s];
      if (!sc->nrel) continue;
      int m = sc->out_sec;
      if (m < 0 || m == 3) continue;
      Blob *dst = out_blob(L, m);
      if (!dst) continue;
      for (int r = 0; r < sc->nrel; r++) {
        const unsigned char *p = o->data + sc->relptr + (size_t)r * 10;
        uint32_t va = rd32(p);
        uint32_t si = rd32(p + 4);
        uint16_t type = rd16(p + 8);
        if ((int)si >= o->nsym) continue;
        Sym *sy = &o->sym[si];
        uint64_t saddr = 0;
        int resolved = 0;
        if (sy->secnum > 0) {
          int sm = o->sec[sy->secnum - 1].out_sec;
          if (sm >= 0) {
            saddr = out_base(L, sm) + o->sec[sy->secnum - 1].out_off + sy->value;
            resolved = 1;
          }
        } else if (sy->storage == 2) {
          Sym *g = gsym_find(L, sy->name);
          if (g && g->secnum > 0) {
            saddr = sec_out_rva(L, g);
            resolved = 1;
          }
        }
        if (!resolved) {
          if (sy->storage != 2) continue;
          char b[256];
          base_name(sy->name, b, sizeof(b));
          Imp *im = imp_find(L, b);
          if (!im) {
            imp_add(L, b);
            im = imp_find(L, b);
          }
          if (!im) return fail(L, "unresolved symbol: %s", sy->name);
          if (!strncmp(sy->name, "__imp_", 6)) saddr = im->iat_rva;
          else if (type == 1 || type == 2) saddr = im->iat_rva;
          else saddr = im->thunk_rva;
        }
        size_t off = sc->out_off + va;
        if (off + 8 > dst->n) return fail(L, "relocation out of range");
        unsigned char *at = dst->p + off;
        uint32_t p_rva = out_base(L, m) + (uint32_t)off;
        switch (type) {
          case 1: wr64(at, IMAGE_BASE + saddr + rd64(at)); break;
          case 2: wr32(at, (uint32_t)(saddr + rd32(at))); break;
          case 3: wr32(at, (uint32_t)(saddr - IMAGE_BASE + rd32(at))); break;
          case 4: wr32(at, (uint32_t)(saddr - (p_rva + 4) + rd32(at))); break;
          case 5: wr32(at, (uint32_t)(saddr - (p_rva + 5) + rd32(at))); break;
          case 6: wr32(at, (uint32_t)(saddr - (p_rva + 6) + rd32(at))); break;
          case 7: wr32(at, (uint32_t)(saddr - (p_rva + 7) + rd32(at))); break;
          case 8: wr32(at, (uint32_t)(saddr - (p_rva + 8) + rd32(at))); break;
          case 9: wr32(at, (uint32_t)(saddr - (p_rva + 9) + rd32(at))); break;
          case 10: wr32(at, (uint32_t)(saddr - (p_rva + 10) + rd32(at))); break;
          case 11: wr32(at, (uint32_t)(saddr - out_base(L, m) + rd32(at))); break;
        }
      }
    }
  }
  return 1;
}

static uint32_t align_up(uint32_t v, uint32_t a) { return (v + a - 1) & ~(a - 1); }

static uint32_t import_rdata_reserve(Link *L) {
  const char *dlls[8];
  int ndll = 0;
  for (int i = 0; i < L->nimp; i++) {
    const char *d = L->imp[i].dll;
    int have = 0;
    for (int k = 0; k < ndll; k++) if (!strcmp(dlls[k], d)) { have = 1; break; }
    if (have) continue;
    if (ndll == 8) break;
    dlls[ndll++] = d;
  }
  uint32_t n = 0;
  for (int k = 0; k < ndll; k++) {
    n = (n + 15u) & ~15u;
    n += (uint32_t)strlen(dlls[k]) + 1;
  }
  for (int i = 0; i < L->nimp; i++) {
    n = (n + 1u) & ~1u;
    n += 2 + (uint32_t)strlen(L->imp[i].name) + 1;
  }
  return n;
}

static int write_pe(Link *L, unsigned char **out, size_t *out_len) {
  uint32_t all_vsize[5];
  uint32_t all_flags[5] = {0x60000020u, 0x40000040u, 0xC0000040u, 0xC0000080u, 0xC0000040u};
  const char *all_names[5] = {".text", ".rdata", ".data", ".bss", ".idata"};
  uint32_t all_rva[5];
  all_vsize[0] = (uint32_t)L->text.n;
  all_vsize[1] = (uint32_t)L->rdata.n;
  all_vsize[2] = (uint32_t)L->data.n;
  all_vsize[3] = (uint32_t)L->bss_size;
  all_vsize[4] = (uint32_t)L->idata.n;
  all_rva[0] = L->text_rva;
  all_rva[1] = L->rdata_rva;
  all_rva[2] = L->data_rva;
  all_rva[3] = L->bss_rva;
  all_rva[4] = L->idata_rva;

  for (int i = 1; i < 5; i++)
    if (all_vsize[i] == 0) all_vsize[i] = 1;

  int src_index[5];
  uint32_t vsize[5];
  uint32_t flags[5];
  const char *names[5];
  uint32_t rva[5];
  int nsec = 0;
  for (int i = 0; i < 5; i++) {
    if (i != 0 && all_vsize[i] == 0) continue;
    src_index[nsec] = i;
    vsize[nsec] = all_vsize[i];
    flags[nsec] = all_flags[i];
    names[nsec] = all_names[i];
    rva[nsec] = all_rva[i];
    nsec++;
  }

  Blob img;
  memset(&img, 0, sizeof(img));
  int hdr_size = 0x40 + 4 + 20 + 240 + 40 * nsec;
  int file_align = 0x200;
  int headers = (hdr_size + file_align - 1) & ~(file_align - 1);

  uint32_t rawptr[5];
  uint32_t rawsize[5];
  uint32_t cursor = (uint32_t)headers;
  for (int i = 0; i < nsec; i++) {
    rawptr[i] = cursor;
    rawsize[i] = src_index[i] == 3 ? 0 : align_up(vsize[i], (uint32_t)file_align);
    cursor += rawsize[i];
  }
  uint32_t image_size = align_up(rva[nsec - 1] + vsize[nsec - 1], 0x1000);

  blob_zero(&img, (size_t)headers);
  img.p[0] = 'M';
  img.p[1] = 'Z';
  wr32(img.p + 0x3c, 0x40);
  memcpy(img.p + 0x40, "PE\0\0", 4);

  unsigned char *coff = img.p + 0x44;
  wr16(coff, 0x8664);
  wr16(coff + 2, nsec);
  wr32(coff + 4, 0);
  wr32(coff + 8, 0);
  wr32(coff + 12, 0);
  wr16(coff + 16, 240);
  wr16(coff + 18, 0x0022);

  unsigned char *opt = img.p + 0x58;
  wr16(opt, 0x20b);
  opt[2] = 1;
  opt[3] = 0;
  {
    uint32_t code_bytes = 0, init_bytes = 0, uninit_bytes = 0;
    for (int i = 0; i < nsec; i++) {
      if (src_index[i] == 0) code_bytes += align_up(vsize[i], (uint32_t)file_align);
      else if (src_index[i] == 3) uninit_bytes += vsize[i];
      else init_bytes += align_up(vsize[i], (uint32_t)file_align);
    }
    wr32(opt + 4, code_bytes);
    wr32(opt + 8, init_bytes);
    wr32(opt + 12, uninit_bytes);
  }
  wr32(opt + 16, L->entry_rva);
  wr32(opt + 20, rva[0]);
  wr64(opt + 24, IMAGE_BASE);
  wr32(opt + 32, 0x1000);
  wr32(opt + 36, (uint32_t)file_align);
  wr16(opt + 40, 6);
  wr16(opt + 42, 0);
  wr16(opt + 44, 0);
  wr16(opt + 46, 0);
  wr16(opt + 48, 6);
  wr16(opt + 50, 0);
  wr32(opt + 52, 0);
  wr32(opt + 56, image_size);
  wr32(opt + 60, (uint32_t)headers);
  wr32(opt + 64, 0);
  wr16(opt + 68, 3);
  wr16(opt + 70, 0);
  wr64(opt + 72, 0x100000);
  wr64(opt + 80, 0x1000);
  wr64(opt + 88, 0x100000);
  wr64(opt + 96, 0x1000);
  wr32(opt + 104, 0);
  wr32(opt + 108, 16);
  wr32(opt + 112 + 8, L->idata_rva);
  wr32(opt + 112 + 12, (uint32_t)((L->ndll + 1) * 20));

  unsigned char *sh = img.p + 0x58 + 240;
  for (int i = 0; i < nsec; i++) {
    unsigned char *h = sh + (size_t)i * 40;
    memcpy(h, names[i], strlen(names[i]));
    wr32(h + 8, vsize[i]);
    wr32(h + 12, rva[i]);
    wr32(h + 16, rawsize[i]);
    wr32(h + 20, rawsize[i] ? rawptr[i] : 0);
    wr32(h + 24, 0);
    wr32(h + 28, 0);
    wr16(h + 32, 0);
    wr16(h + 34, 0);
    wr32(h + 36, flags[i]);
  }

  for (int i = 0; i < nsec; i++) {
    if (!rawsize[i]) continue;
    img.n = rawptr[i];
    blob_need(&img, rawsize[i]);
    img.n = rawptr[i] + rawsize[i];
    memset(img.p + rawptr[i], 0, rawsize[i]);
    Blob *src = src_index[i] == 0 ? &L->text : src_index[i] == 1 ? &L->rdata : src_index[i] == 2 ? &L->data : src_index[i] == 4 ? &L->idata : NULL;
    if (src && src->n) memcpy(img.p + rawptr[i], src->p, src->n < rawsize[i] ? src->n : rawsize[i]);
  }

  *out = img.p;
  *out_len = img.n;
  return 1;
}

int klink_link_buffer(KObjInput *objs, int nobj, unsigned char **exe,
                      size_t *exe_len, char *err, size_t errcap) {
  Link L;
  memset(&L, 0, sizeof(L));
  for (int i = 0; i < nobj; i++) {
    if (!parse_obj(&L, objs[i].data, objs[i].len)) {
      if (err && errcap) snprintf(err, errcap, "%s", L.err);
      return 0;
    }
  }
  collect_globals(&L);
  scan_imports(&L);
  assign_layout(&L);
  copy_sections(&L);

  if (!build_imports(&L)) {
    if (err && errcap) snprintf(err, errcap, "%s", L.err);
    return 0;
  }
  if (!apply_relocs(&L)) {
    if (err && errcap) snprintf(err, errcap, "%s", L.err);
    return 0;
  }

  Sym *entry = gsym_find(&L, "k_entry");
  if (!entry) {
    if (err && errcap) snprintf(err, errcap, "missing entry point k_entry");
    return 0;
  }
  L.entry_rva = sec_out_rva(&L, entry);

  if (!write_pe(&L, exe, exe_len)) {
    if (err && errcap) snprintf(err, errcap, "%s", L.err);
    return 0;
  }
  return 1;
}

int klink_link(KObjInput *objs, int nobj, const char *outpath,
               char *err, size_t errcap) {
  unsigned char *img = NULL;
  size_t len = 0;
  if (!klink_link_buffer(objs, nobj, &img, &len, err, errcap)) return 0;
  FILE *f = fopen(outpath, "wb");
  if (!f) {
    if (err && errcap) snprintf(err, errcap, "cannot write %s", outpath);
    free(img);
    return 0;
  }
  fwrite(img, 1, len, f);
  fclose(f);
  free(img);
  return 1;
}

int klink_link_archive(KObjInput *pre, int npre, const char *archive_path,
                       const char *outpath, char *err, size_t errcap) {
  FILE *f = fopen(archive_path, "rb");
  if (!f) {
    if (err && errcap) snprintf(err, errcap, "cannot read %s", archive_path);
    return 0;
  }
  fseek(f, 0, SEEK_END);
  long flen = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (flen < 8) {
    fclose(f);
    if (err && errcap) snprintf(err, errcap, "bad archive %s", archive_path);
    return 0;
  }
  unsigned char *d = (unsigned char *)xmalloc((size_t)flen);
  size_t got = fread(d, 1, (size_t)flen, f);
  fclose(f);
  if (got != (size_t)flen || memcmp(d, "!<arch>\n", 8)) {
    free(d);
    if (err && errcap) snprintf(err, errcap, "bad archive %s", archive_path);
    return 0;
  }

  int cap = npre + 256;
  int n = 0;
  KObjInput *in = (KObjInput *)xcalloc((size_t)cap, sizeof(KObjInput));
  for (int i = 0; i < npre; i++) in[n++] = pre[i];

  const char *longnames = NULL;
  size_t longlen = 0;
  size_t p = 8;
  while (p + 60 <= got) {
    const char *hdr = (const char *)(d + p);
    char namef[17];
    memcpy(namef, hdr, 16);
    namef[16] = 0;
    size_t msize = (size_t)atol(hdr + 48);
    size_t body = p + 60;
    if (body + msize > got) break;
    int take = 0;
    if (!strncmp(namef, "//", 2)) {
      longnames = (const char *)(d + body);
      longlen = msize;
    } else if (namef[0] == '/' && namef[1] >= '0' && namef[1] <= '9') {
      size_t off = (size_t)atol(namef + 1);
      if (longnames && off < longlen) {
        const char *nm = longnames + off;
        size_t nl = 0;
        while (nl < longlen - off && nm[nl] && nm[nl] != '/' && nm[nl] != '\n') nl++;
        take = member_is_object(nm, nl);
      }
    } else if (namef[0] != '/') {
      size_t nl = strlen(namef);
      while (nl && (namef[nl - 1] == ' ' || namef[nl - 1] == '/')) namef[--nl] = 0;
      take = member_is_object(namef, nl);
    }
    if (take && msize > 20) {
      if (n == cap) {
        cap *= 2;
        in = (KObjInput *)xrealloc(in, sizeof(KObjInput) * (size_t)cap);
      }
      in[n].data = d + body;
      in[n].len = msize;
      n++;
    }
    p = body + msize;
    if (p & 1) p++;
  }

  int ok = klink_link(in, n, outpath, err, errcap);
  free(in);
  free(d);
  return ok;
}
