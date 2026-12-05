#ifndef PYREL_RUNTIME_H
#define PYREL_RUNTIME_H

#include <stdint.h>
#include <stddef.h>
#include "util.h"
#include "safe.h"

typedef uint64_t Value;

#define PYREL_TRUE ((Value)3)
#define PYREL_FALSE ((Value)7)
#define PYREL_NONE ((Value)11)

#define V_IS_INT(v) (((v) & 3u) == 1u)
#define V_IS_BOOL(v) ((v) == PYREL_TRUE || (v) == PYREL_FALSE)
#define V_IS_NONE(v) ((v) == PYREL_NONE)
#define V_IS_OBJ(v) (((v) & 3u) == 0u)
#define V_INT(v) ((int64_t)(v) >> 2)
#define V_FROM_INT(n) ((((uint64_t)(int64_t)(n)) << 2) | 1u)

typedef enum {
  OBJ_STRING,
  OBJ_FLOAT,
  OBJ_LIST,
  OBJ_FUNC,
  OBJ_BUILTIN,
  OBJ_METHOD,
  OBJ_CLASS,
  OBJ_INSTANCE,
  OBJ_RANGE,
  OBJ_ITER,
  OBJ_MODULE,
  OBJ_DICT,
  OBJ_VMFUNC,
  OBJ_BUFFER,
  OBJ_FFI_LIB,
  OBJ_FFI_FUNC,
  OBJ_RESULT
} ObjType;

typedef struct Obj {
  ObjType type;
  unsigned mark;
  struct Obj *next;
  uint32_t magic;
} Obj;

#define PYREL_OBJ_MAGIC 0x4C525950u

/* Proves a value is a live object header before anything reads through it.
   A wild or stale pointer fails here instead of faulting somewhere else. */
Obj *rt_check_obj(Value v, const char *ctx);

typedef struct {
  Obj h;
  int is_err;
  Value value;
} ResultObj;

typedef struct {
  Obj h;
  void *handle;
} FfiLibObj;

typedef struct {
  Obj h;
  void *proc;
} FfiFuncObj;

typedef struct {
  Obj h;
  char *data;
  size_t len;
} StringObj;

typedef struct {
  Obj h;
  double d;
} FloatObj;

typedef struct {
  Obj h;
  Value *items;
  size_t len;
  size_t cap;
  /* append() is the hot method on any list; binding it once beats building a
     fresh method object on every call in a loop. */
  Value append_m;
} ListObj;

typedef struct {
  Obj h;
  const char *name;
  int arity;
  void *native;
  void *ast;
} FuncObj;

typedef Value (*BuiltinFn)(int argc, Value *args);

typedef struct {
  Obj h;
  const char *name;
  BuiltinFn fn;
} BuiltinObj;

typedef struct {
  Obj h;
  Value self;
  Value fn;
} MethodObj;

typedef struct MapEntry {
  char *key;
  Value val;
  struct MapEntry *next;
} MapEntry;

typedef struct {
  MapEntry **buckets;
  int nbuckets;
  int count;
} Map;

typedef struct ClassObj ClassObj;

typedef struct ClassObj {
  Obj h;
  const char *name;
  Map attrs;
  ClassObj *bases[8];
  char *base_names[8];
  int nbases;
} ClassObj;

typedef struct {
  Obj h;
  ClassObj *cls;
  Map fields;
} InstanceObj;

typedef struct {
  Obj h;
  int64_t start;
  int64_t stop;
  int64_t step;
} RangeObj;

typedef struct {
  Obj h;
  Value src;
  int64_t idx;
} IterObj;

typedef struct {
  Obj h;
  const char *name;
  Map attrs;
} ModuleObj;

typedef struct {
  Obj h;
  Map entries;
} DictObj;

typedef struct {
  Obj h;
  const char *name;
  int arity;
  int nslots;
  void *chunk;
} VMFuncObj;

typedef struct {
  Obj h;
  unsigned char *data;
  size_t len;
} BufferObj;

typedef struct {
  Obj *objects;
  int allocations;
  int threshold;
  int collecting;
  Value ret;
  int flow;
  char *stack_bottom;
} VM;

extern VM *g_vm;
extern Value (*g_interp_call)(Value fn, Value *args, int n);
extern Value (*g_import_module)(const char *name);
extern Value (*g_vm_call)(Value fn, Value *args, int n);

void vm_init(void);
Value rt_string_lit(const char *s);
Value rt_string_make(const char *s, size_t n);
Value rt_string_make_of(const char *a, size_t na, const char *b, size_t nb);
Value rt_float(double d);
Value rt_list(Value *items, int n);
Value rt_func(const char *name, int arity, void *native, void *ast);
Value rt_builtin(const char *name, BuiltinFn fn);
Value rt_class(const char *name);
void rt_class_add_base(Value cls, const char *base_name);
Value rt_module(const char *name);
Value rt_dict_pairs(Value *pairs, int n);
Value rt_vmfunc(const char *name, int arity, void *chunk, int nslots);
Value rt_buffer(int64_t size);
void rt_module_adopt_globals(Value mod);
Value rt_instance(ClassObj *cls);
Value rt_method(Value self, Value fn);
Value rt_range(int64_t start, int64_t stop, int64_t step);
Value rt_global_get(const char *name);
void rt_global_set(const char *name, Value v);
int rt_global_cell(const char *name);
Value rt_gcell_get(int idx);
void rt_gcell_set(int idx, Value v);

Value rt_add(Value a, Value b);
Value rt_sub(Value a, Value b);
Value rt_mul(Value a, Value b);
Value rt_div(Value a, Value b);
Value rt_mod(Value a, Value b);
Value rt_pow(Value a, Value b);
Value rt_floordiv(Value a, Value b);
Value rt_bitand(Value a, Value b);
Value rt_bitor(Value a, Value b);
Value rt_bitxor(Value a, Value b);
Value rt_shl(Value a, Value b);
Value rt_shr(Value a, Value b);
Value rt_bitnot(Value a);
Value rt_contains(Value item, Value container);
Value rt_slice(Value base, Value start, Value end);
Value rt_eq(Value a, Value b);
Value rt_ne(Value a, Value b);
Value rt_lt(Value a, Value b);
Value rt_le(Value a, Value b);
Value rt_gt(Value a, Value b);
Value rt_ge(Value a, Value b);
Value rt_neg(Value a);
Value rt_not(Value a);
int rt_truthy(Value v);

Value rt_index(Value obj, Value idx);
void rt_setitem(Value obj, Value idx, Value v);
Value rt_getattr(Value obj, const char *name);
void rt_setattr(Value obj, const char *name, Value v);
Value rt_call(Value fn, Value *args, int n);
int rt_memo_hit(int64_t fn, int nargs, int64_t *args, int64_t *out);
void rt_memo_put(int64_t fn, int nargs, int64_t *args, int64_t value);
void rt_enter_call(void);
void rt_leave_call(void);
void rt_set_source_path(const char *path);
const char *rt_source_path(void);
void rt_set_location(const char *file, int line, int col);
void rt_trace_push(const char *name, const char *file, int line);
void rt_trace_pop(void);
void rt_divzero(void);
Value rt_super(Value self, const char *name);
Value rt_isinstance(Value obj, Value cls);
Value rt_iter(Value v);
Value rt_iter_next(Value it);

void rt_install_builtins(void);
void rt_collect(void);
void rt_push_root(Value *frame, int count);
void rt_pop_root(void);
char *rt_to_cstr(Value v);
void rt_write_value(Str *s, Value v, int repr);
void rt_fatal(const char *fmt, ...);

Value *map_find(Map *m, const char *key);
void map_put(Map *m, const char *key, Value v);
MapEntry **map_entries(Map *m, int *count);
void rt_install_modules(void);
void PYREL_set_args(int argc, char **argv);
void PYREL_set_cmdline(const char *cmd);
void rt_import_star(Value mod);void json_install(void);
void os_install(void);
void regex_install(void);
void csv_install(void);
void hash_install(void);
void mathx_install(void);
void server_install(void);
void path_install(void);
void parallel_install(void);
void rt_register_module(const char *name, Value mod);
Value rt_import(Value name);

#endif
