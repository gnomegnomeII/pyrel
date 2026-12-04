#ifndef PYREL_IR_H
#define PYREL_IR_H

#include <stdint.h>

#include "ast.h"
#include "util.h"

typedef uint32_t IrVal;
typedef uint32_t IrBlockId;
typedef uint32_t IrInstId;

#define IR_NONE 0xffffffffu

typedef enum {
  IR_T_VOID = 0,
  IR_T_I64 = 1
} IrType;

typedef enum {
  IR_CONST,
  IR_ADD,
  IR_SUB,
  IR_MUL,
  IR_DIV,
  IR_MOD,
  IR_AND,
  IR_OR,
  IR_XOR,
  IR_SHL,
  IR_SHR,
  IR_NEG,
  IR_NOT,
  IR_CMP,
  IR_CALL,
  IR_RET,
  IR_JMP,
  IR_BR
} IrOp;

typedef enum {
  IR_CC_EQ,
  IR_CC_NE,
  IR_CC_LT,
  IR_CC_LE,
  IR_CC_GT,
  IR_CC_GE
} IrCc;

typedef struct {
  uint8_t op;
  uint8_t cc;
  uint16_t nargs;
  IrVal dst;
  IrVal args[4];
  int64_t imm;
} IrInst;

typedef struct {
  IrVal *params;
  uint32_t nparams;
  IrInstId *insts;
  uint32_t ninsts;
  uint32_t instcap;
  IrInstId term;
  IrBlockId succ[2];
  uint32_t nsucc;
} IrBlock;

typedef struct {
  int fn_id;
  char *name;
  uint32_t nparams;
  IrVal *params;
  int memo;
  IrBlock *blocks;
  uint32_t nblocks;
  uint32_t blockcap;
  IrInst *insts;
  uint32_t ninsts;
  uint32_t instcap;
  uint8_t *vtype;
  uint32_t nvals;
  uint32_t valcap;
  IrVal *jargs;
  uint32_t njargs;
  uint32_t jargcap;
} IrFunc;

IrFunc *ir_new(int fn_id, const char *name);
IrBlockId ir_block_new(IrFunc *f, uint32_t nparams);
IrVal ir_param_val(IrFunc *f, IrBlockId b, uint32_t i);
IrVal ir_value(IrFunc *f, IrType t);
IrVal ir_const(IrFunc *f, IrBlockId b, int64_t v);
IrVal ir_emit(IrFunc *f, IrBlockId b, IrOp op, IrVal a, IrVal bb, int64_t imm);
IrVal ir_emit2(IrFunc *f, IrBlockId b, IrOp op, IrVal a, IrVal bb);
IrVal ir_cmp(IrFunc *f, IrBlockId b, IrCc cc, IrVal a, IrVal bb);
IrVal ir_call(IrFunc *f, IrBlockId b, int fn_id, IrVal *args, int n);
void ir_jmp(IrFunc *f, IrBlockId b, IrBlockId target, IrVal *args, int n);
void ir_br(IrFunc *f, IrBlockId b, IrVal cond, IrBlockId t, IrVal *targs, int tn,
           IrBlockId e, IrVal *eargs, int en);
void ir_ret(IrFunc *f, IrBlockId b, IrVal v);

char *ir_print(IrFunc *f);
int ir_fold(IrFunc *f);
int ir_dce(IrFunc *f);
int ir_prune(IrFunc *f);
int ir_inline(IrFunc *f, IrFunc **pool, int npool);
void ir_free(IrFunc *f);

typedef struct {
  int reg;
  int spill;
  int across_call;
} IrLoc;

typedef struct {
  IrLoc *loc;
  uint32_t saved_mask;
  int frame;
  int spill_bytes;
  int memo_args;
  int memo_out;
  int memo_res;
  int scratch;
} IrAlloc;

IrAlloc *ir_alloc(IrFunc *f);
char *ir_emit_asm(IrFunc *f, IrAlloc *a, int nslots_hint);

#endif
