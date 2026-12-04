#ifndef PYREL_IRGEN_H
#define PYREL_IRGEN_H

#include "ast.h"
#include "ir.h"

typedef struct {
  char *name;
  int fn_id;
  int nparams;
  int nslots;
  Block *body;
} IrCand;

typedef struct {
  int fn_id;
  char *name;
  int nparams;
  int memo;
  int ok;
  IrFunc *ir;
} IrEntry;

typedef struct {
  IrEntry *e;
  int n;
} IrSet;

IrSet *irgen_build(IrCand *cands, int ncand);
IrEntry *irgen_entry(IrSet *s, int fn_id);
char *irgen_dump(IrSet *s);
void irgen_free(IrSet *s);

#endif
