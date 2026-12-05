#ifndef PYREL_AST_H
#define PYREL_AST_H

#include <stdint.h>
#include "util.h"

typedef enum {
  OP_ADD,
  OP_SUB,
  OP_MUL,
  OP_DIV,
  OP_MOD,
  OP_POW,
  OP_FLOORDIV,
  OP_IN,
  OP_EQ,
  OP_NE,
  OP_LT,
  OP_LE,
  OP_GT,
  OP_GE,
  OP_AND,
  OP_OR,
  OP_BITOR,
  OP_BITXOR,
  OP_BITAND,
  OP_SHL,
  OP_SHR
} BinOp;

typedef enum {
  UN_NEG,
  UN_NOT,
  UN_BITNOT
} UnOp;

typedef enum {
  EX_INT,
  EX_FLOAT,
  EX_STR,
  EX_BOOL,
  EX_NONE,
  EX_VAR,
  EX_BIN,
  EX_UN,
  EX_CALL,
  EX_INDEX,
  EX_LIST,
  EX_ATTR,
  EX_LAMBDA,
  EX_SLICE,
  EX_DICT
} ExprKind;

typedef struct Expr Expr;

struct Expr {
  ExprKind kind;
  int line;
  int col;
  int slot;
  int cell;
  union {
    int64_t i;
    double f;
    char *s;
    int b;
    struct {
      int op;
      Expr *left;
      Expr *right;
    } bin;
    struct {
      int op;
      Expr *value;
    } un;
    struct {
      Expr *callee;
      Expr **args;
      int argc;
    } call;
    struct {
      Expr *base;
      Expr *index;
    } index;
    struct {
      Expr *base;
      Expr *start;
      Expr *end;
    } slice;
    struct {
      Expr **keys;
      Expr **values;
      int n;
    } dict;
    struct {
      Expr **items;
      int n;
    } list;
    struct {
      Expr *base;
      char *name;
    } attr;
    struct {
      char **params;
      int nparams;
      Expr *body;
      int fn_id;
      int nslots;
    } lambda;
  } as;
};

typedef enum {
  S_EXPR,
  S_ASSIGN,
  S_SETATTR,
  S_SETITEM,
  S_IF,
  S_WHILE,
  S_FOR,
  S_DEF,
  S_RETURN,
  S_BREAK,
  S_CONTINUE,
  S_PASS,
  S_CLASS,
  S_IMPORT,
  S_BLOCK
} StmtKind;

typedef struct Stmt Stmt;

typedef struct {
  Stmt **items;
  int n;
  int cap;
} Block;

typedef struct {
  Expr *cond;
  Block *body;
} Elif;

typedef struct {
  char *name;
  Expr *value;
  int slot;
  int cell;
} AssignData;

typedef struct {
  Expr *cond;
  Block *body;
  Elif *elifs;
  int nelifs;
  Block *otherwise;
} IfData;

typedef struct {
  Expr *cond;
  Block *body;
} LoopData;

typedef struct {
  char *var;
  Expr *iter;
  Block *body;
  int slot;
  int cell;
} ForData;

typedef struct {
  char *name;
  char **params;
  int nparams;
  Block *body;
  int fn_id;
  int nslots;
} DefData;

typedef struct {
  char *name;
  char **bases;
  int nbases;
  Block *body;
} ClassData;

typedef struct {
  char *module;
  char **names;
  char **aliases;
  int nnames;
  int star;
  int bind_module;
} ImportData;

struct Stmt {
  StmtKind kind;
  int line;
  int col;
  int slot;
  int cell;
  union {
    Expr *expr;
    AssignData assign;
    struct {
      Expr *base;
      char *name;
      Expr *value;
    } setattr;
    struct {
      Expr *base;
      Expr *index;
      Expr *value;
    } setitem;
    IfData cond;
    LoopData loop;
    ForData forloop;
    DefData def;
    ClassData cls;
    ImportData import;
    Block *block;
  } as;
};

typedef struct {
  Block *body;
} Program;

Expr *expr_new(Arena *a, ExprKind kind, int line, int col);
Stmt *stmt_new(Arena *a, StmtKind kind, int line, int col);
Block *block_new(Arena *a);
void block_add(Block *b, Stmt *s);
Program *program_new(Arena *a, Block *body);

#endif
