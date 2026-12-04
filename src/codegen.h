#ifndef PYREL_CODEGEN_H
#define PYREL_CODEGEN_H

#include "ast.h"
#include "emit.h"
#include "util.h"

#define PYREL_MAX_SLOTS 128

typedef struct {
  Emit e;
  int slot_top;
  int frame_size;
  int ret_label;
  int breaks[64];
  int continues[64];
  int loop_depth;
  int slot_reg[PYREL_MAX_SLOTS];
  int saved_mask;
  int has_frame;
  int fast_frame;
  int memo_on;
  int memo_fn;
  int memo_nargs;
  int memo_off;
} Cg;

#define emit(cg, ...) emit_line(&(cg)->e, __VA_ARGS__)
#define new_label(cg) emit_label(&(cg)->e)
#define mark(cg, id) emit_mark(&(cg)->e, (id))
#define cg_string(cg, s) emit_string(&(cg)->e, (s))
#define cg_float(cg, d) emit_float(&(cg)->e, (d))

void cg_init(Cg *cg);
char *cg_generate(Program *p);
char *cg_ir_dump(Program *p);

#endif
