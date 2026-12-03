#ifndef K_CODEGEN_H
#define K_CODEGEN_H

#include "ast.h"
#include "util.h"

typedef struct {
  Str out;
  Vec strings;
  Vec floats;
  int next_label;
  int slot_top;
  int frame_size;
  int ret_label;
  int breaks[64];
  int continues[64];
  int loop_depth;
} Cg;

void cg_init(Cg *cg);
char *cg_generate(Program *p);

#endif
