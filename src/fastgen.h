#ifndef PYREL_FASTGEN_H
#define PYREL_FASTGEN_H

#include "codegen.h"

typedef struct {
  char *name;
  int fn_id;
  int nparams;
  int impure;
  int memo;
  Block *body;
  int nslots;
} FastFn;

typedef struct {
  char *name;
  int fn_id;
  int nparams;
  int nslots;
  Block *body;
} FastCand;

void fg_select(FastCand *cands, int n, FastFn **out, int *nout);
FastFn *fg_by_id(FastFn *fns, int nfns, int fn_id);
void fg_emit(Cg *cg, FastFn *fns, int nfns);

#endif
