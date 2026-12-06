#include "runtime.h"
#include "regions.h"
#include "clockns.h"
#include "errwrite.h"
#include "ffi.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

VM *g_vm = NULL;
Value (*g_interp_call)(Value fn, Value *args, int n) = NULL;
Value (*g_import_module)(const char *name) = NULL;
Value (*g_vm_call)(Value fn, Value *args, int n) = NULL;

static Map g_cellmap;
static Value *g_cells;
static unsigned char *g_celldef;
static char **g_cellnames;
static int g_ncells;
static int g_capcells;
static Map g_literals;
static Map g_builtin_modules;

static int g_call_depth;
static int g_call_limit = 2000;

#define PYREL_TRACE_MAX 96

typedef struct {
  char name[80];
  char file[260];
  int line;
} PyrelFrame;

static PyrelFrame g_trace[PYREL_TRACE_MAX];
static int g_trace_n;
static char g_source_path[260];
static char g_err_file[260];
static int g_err_line;
static int g_err_col;

typedef struct {
  Value *frame;
  int count;
} Root;

static Root *g_roots;
static int g_nroots;

/* The arena never frees, so a root only matters to a collector that does not
   run. Pushing is a shared-structure write that would race with workers, and
   the collector reads g_roots only behind the early return in rt_collect. */
void rt_push_root(Value *frame, int count) {
  (void)frame;
  (void)count;
}

void rt_pop_root(void) {}

void rt_mark_tree(Obj *o);
static int value_equal(Value a, Value b, int depth);

void rt_set_source_path(const char *path) {
  if (!path || !*path) {
    g_source_path[0] = 0;
    return;
  }
  snprintf(g_source_path, sizeof(g_source_path), "%s", path);
}

const char *rt_source_path(void) {
  return g_source_path[0] ? g_source_path : "<source>";
}

void rt_set_location(const char *file, int line, int col) {
  snprintf(g_err_file, sizeof(g_err_file), "%s", file ? file : rt_source_path());
  g_err_line = line;
  g_err_col = col;
}

void rt_trace_push(const char *name, const char *file, int line) {
  if (g_trace_n >= PYREL_TRACE_MAX) return;
  PyrelFrame *f = &g_trace[g_trace_n++];
  snprintf(f->name, sizeof(f->name), "%s", name ? name : "?");
  snprintf(f->file, sizeof(f->file), "%s", file ? file : rt_source_path());
  f->line = line;
}

void rt_trace_pop(void) {
  if (g_trace_n > 0) g_trace_n--;
}

void rt_divzero(void) {
  char buf[600];
  int n = snprintf(buf, sizeof(buf), "pyrel: division by zero at %s:0:0\n", rt_source_path());
  if (n > 0) pyrel_write_stderr(buf, (size_t)n);
  exit(1);
}

void rt_fatal(const char *fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (n < 0) n = 0;
  if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
  pyrel_write_stderr("pyrel: ", 7);
  pyrel_write_stderr(buf, (size_t)n);
  pyrel_write_stderr("\n", 1);
  if (g_err_file[0] || g_err_line > 0) {
    n = snprintf(buf, sizeof(buf), "  at %s:%d:%d\n",
                 g_err_file[0] ? g_err_file : rt_source_path(), g_err_line, g_err_col);
    if (n > 0) pyrel_write_stderr(buf, (size_t)n);
  }
  for (int i = g_trace_n - 1; i >= 0; i--) {
    n = snprintf(buf, sizeof(buf), "  in %s at %s:%d\n",
                 g_trace[i].name, g_trace[i].file, g_trace[i].line);
    if (n > 0) pyrel_write_stderr(buf, (size_t)n);
  }
  exit(1);
}

/* Only the main thread owns this counter. Workers bound themselves with the
   bytecode frame limit and the interpreter's own frame depth, so a shared
   counter would buy nothing and cost a cacheline ping-pong per call. */
void rt_enter_call(void) {
  if (!pyrel_is_main_thread()) return;
  if (g_call_limit > 0 && ++g_call_depth > g_call_limit)
    rt_fatal("recursion limit exceeded (%d nested calls)", g_call_limit);
}

void rt_leave_call(void) {
  if (!pyrel_is_main_thread()) return;
  if (g_call_depth > 0) g_call_depth--;
}

static unsigned map_hash(const char *s) {
  unsigned h = 2166136261u;
  while (*s) {
    h ^= (unsigned char)*s++;
    h *= 16777619u;
  }
  return h;
}

Value *map_find(Map *m, const char *key) {
  if (!m->nbuckets) return NULL;
  unsigned h = map_hash(key) % (unsigned)m->nbuckets;
  for (MapEntry *e = m->buckets[h]; e; e = e->next) {
    if (!strcmp(e->key, key)) return &e->val;
  }
  return NULL;
}

MapEntry **map_entries(Map *m, int *count) {
  *count = m->count;
  if (!m->count) return NULL;
  MapEntry **out = xmalloc(sizeof(MapEntry *) * (size_t)m->count);
  int k = 0;
  for (int i = 0; i < m->nbuckets; i++) {
    for (MapEntry *e = m->buckets[i]; e; e = e->next) out[k++] = e;
  }
  return out;
}

void map_put(Map *m, const char *key, Value v) {
  if (!m->nbuckets) {
    m->nbuckets = 64;
    m->buckets = xcalloc((size_t)m->nbuckets, sizeof(MapEntry *));
  }
  unsigned h = map_hash(key) % (unsigned)m->nbuckets;
  for (MapEntry *e = m->buckets[h]; e; e = e->next) {
    if (!strcmp(e->key, key)) {
      e->val = v;
      return;
    }
  }
  MapEntry *e = pyrel_alloc(sizeof(*e));
  e->key = pyrel_strdup(key);
  e->val = v;
  e->next = m->buckets[h];
  m->buckets[h] = e;
  m->count++;
}

static void map_mark(Map *m) {
  if (!m->buckets) return;
  for (int i = 0; i < m->nbuckets; i++) {
    for (MapEntry *e = m->buckets[i]; e; e = e->next) {
      if (V_IS_OBJ(e->val) && e->val) rt_mark_tree((Obj *)(uintptr_t)e->val);
    }
  }
}

static Obj *alloc_obj(size_t size, ObjType type) {
  Obj *o = (Obj *)pyrel_alloc(size);
  o->type = type;
  o->mark = 0;
  o->magic = PYREL_OBJ_MAGIC;
  return o;
}

Obj *rt_check_obj(Value v, const char *ctx) {
  if ((v & 3u) != 0u || v == 0) rt_fatal("%s: value is not an object", ctx);
  Obj *o = (Obj *)(uintptr_t)v;
  if (!pyrel_owns(o, sizeof(Obj))) rt_fatal("%s: pointer outside the object region", ctx);
  if (o->magic != PYREL_OBJ_MAGIC) rt_fatal("%s: object header is corrupt", ctx);
  return o;
}

void rt_mark_tree(Obj *o) {
  if (!o || o->mark) return;
  o->mark = 1;
  switch (o->type) {
    case OBJ_LIST: {
      ListObj *l = (ListObj *)o;
      for (size_t i = 0; i < l->len; i++) {
        if (V_IS_OBJ(l->items[i]) && l->items[i]) rt_mark_tree((Obj *)(uintptr_t)l->items[i]);
      }
      break;
    }
    case OBJ_METHOD: {
      MethodObj *mm = (MethodObj *)o;
      if (V_IS_OBJ(mm->self) && mm->self) rt_mark_tree((Obj *)(uintptr_t)mm->self);
      if (V_IS_OBJ(mm->fn) && mm->fn) rt_mark_tree((Obj *)(uintptr_t)mm->fn);
      break;
    }
    case OBJ_CLASS:
      map_mark(&((ClassObj *)o)->attrs);
      break;
    case OBJ_INSTANCE: {
      InstanceObj *in = (InstanceObj *)o;
      map_mark(&in->fields);
      rt_mark_tree((Obj *)in->cls);
      break;
    }
    case OBJ_ITER:
      rt_mark_tree((Obj *)(uintptr_t)((IterObj *)o)->src);
      break;
    case OBJ_MODULE:
      map_mark(&((ModuleObj *)o)->attrs);
      break;
    case OBJ_DICT:
      map_mark(&((DictObj *)o)->entries);
      break;
    default:
      break;
  }
}

static Obj *find_obj(uintptr_t p) {
  for (Obj *o = g_vm->objects; o; o = o->next) {
    if ((uintptr_t)o == p) return o;
  }
  return NULL;
}

void rt_collect(void) {
  return;
  if (!g_vm || g_vm->collecting) return;
  g_vm->collecting = 1;
  map_mark(&g_cellmap);
  map_mark(&g_literals);
  for (int i = 0; i < g_nroots; i++) {
    for (int j = 0; j < g_roots[i].count; j++) {
      Value v = g_roots[i].frame[j];
      if (V_IS_OBJ(v) && v) rt_mark_tree((Obj *)(uintptr_t)v);
    }
  }

  char *high = g_vm->stack_bottom;
  char *low = (char *)__builtin_frame_address(0);
  if (low > high) {
    char *tmp = low;
    low = high;
    high = tmp;
  }
  for (char *p = low; p + 8 <= high; p += 8) {
    uintptr_t w;
    memcpy(&w, p, 8);
    if (w && (w & 7u) == 0) {
      Obj *o = find_obj(w);
      if (o) rt_mark_tree(o);
    }
  }

  Obj **link = &g_vm->objects;
  while (*link) {
    Obj *o = *link;
    if (o->mark) {
      o->mark = 0;
      link = &o->next;
    } else {
      *link = o->next;
      free(o);
    }
  }
  g_vm->allocations = 0;
  g_vm->collecting = 0;
}

void vm_init(void) {
  char marker;
  g_vm = xcalloc(1, sizeof(VM));
  g_vm->stack_bottom = &marker;
  g_vm->threshold = 4096;
  g_vm->flow = 0;
  rt_install_builtins();
  rt_install_modules();
}

Value rt_string_make(const char *s, size_t n) {
  StringObj *o = (StringObj *)alloc_obj(sizeof(*o), OBJ_STRING);
  /* Strings are immutable and never released, so the arena beats malloc: a
     bump pointer instead of a free-list walk, and no header to carry. The
     payload is written straight away, so the zero-fill is skipped. */
  o->data = (char *)pyrel_alloc_raw(n + 1);
  memcpy(o->data, s, n);
  o->data[n] = 0;
  o->len = n;
  return (Value)(uintptr_t)o;
}

Value rt_string_lit(const char *s) {
  static volatile int lock;
  while (__atomic_test_and_set(&lock, __ATOMIC_ACQUIRE)) {}
  Value *found = map_find(&g_literals, s);
  if (found) {
    Value v = *found;
    __atomic_clear(&lock, __ATOMIC_RELEASE);
    return v;
  }
  Value v = rt_string_make(s, strlen(s));
  map_put(&g_literals, s, v);
  __atomic_clear(&lock, __ATOMIC_RELEASE);
  return v;
}

Value rt_float(double d) {
  FloatObj *o = (FloatObj *)alloc_obj(sizeof(*o), OBJ_FLOAT);
  o->d = d;
  return (Value)(uintptr_t)o;
}

Value rt_list(Value *items, int n) {
  ListObj *o = (ListObj *)alloc_obj(sizeof(*o), OBJ_LIST);
  o->cap = (size_t)(n > 0 ? n : 4);
  o->items = xcalloc(o->cap, sizeof(Value));
  for (int i = 0; i < n; i++) o->items[i] = items[i];
  o->len = (size_t)n;
  return (Value)(uintptr_t)o;
}

Value rt_func(const char *name, int arity, void *native, void *ast) {
  FuncObj *o = (FuncObj *)alloc_obj(sizeof(*o), OBJ_FUNC);
  o->name = pyrel_strdup(name);
  o->arity = arity;
  o->native = native;
  o->ast = ast;
  return (Value)(uintptr_t)o;
}

Value rt_builtin(const char *name, BuiltinFn fn) {
  BuiltinObj *o = (BuiltinObj *)alloc_obj(sizeof(*o), OBJ_BUILTIN);
  o->name = pyrel_strdup(name);
  o->fn = fn;
  return (Value)(uintptr_t)o;
}

#define PYREL_BASE_MAX 8
#define PYREL_CLASS_VISIT_MAX 64

static ClassObj *class_base_at(ClassObj *c, int i) {
  if (!c->bases[i] && c->base_names[i]) {
    Value v = rt_global_get(c->base_names[i]);
    Obj *bo = V_IS_OBJ(v) ? rt_check_obj(v, "class base") : NULL;
    if (!bo || bo->type != OBJ_CLASS)
      rt_fatal("undefined base class '%s'", c->base_names[i]);
    if ((ClassObj *)bo == c) rt_fatal("class '%s' cannot inherit from itself", c->name);
    c->bases[i] = (ClassObj *)bo;
  }
  return c->bases[i];
}

static Value *class_find_visited(ClassObj *c, const char *name, ClassObj **seen, int depth) {
  if (!c || depth >= PYREL_CLASS_VISIT_MAX) return NULL;
  for (int i = 0; i < depth; i++) if (seen[i] == c) return NULL;
  seen[depth++] = c;
  Value *v = map_find(&c->attrs, name);
  if (v) return v;
  for (int i = 0; i < c->nbases; i++) {
    v = class_find_visited(class_base_at(c, i), name, seen, depth);
    if (v) return v;
  }
  return NULL;
}

static Value *class_find(ClassObj *c, const char *name) {
  ClassObj *seen[PYREL_CLASS_VISIT_MAX];
  return class_find_visited(c, name, seen, 0);
}

static int class_is_visited(ClassObj *c, ClassObj *target, ClassObj **seen, int depth) {
  if (!c || depth >= PYREL_CLASS_VISIT_MAX) return 0;
  for (int i = 0; i < depth; i++) if (seen[i] == c) return 0;
  seen[depth++] = c;
  if (c == target) return 1;
  for (int i = 0; i < c->nbases; i++)
    if (class_is_visited(class_base_at(c, i), target, seen, depth)) return 1;
  return 0;
}

Value rt_class(const char *name) {
  ClassObj *o = (ClassObj *)alloc_obj(sizeof(*o), OBJ_CLASS);
  o->name = pyrel_strdup(name);
  o->nbases = 0;
  for (int i = 0; i < PYREL_BASE_MAX; i++) {
    o->bases[i] = NULL;
    o->base_names[i] = NULL;
  }
  return (Value)(uintptr_t)o;
}

void rt_class_add_base(Value cls, const char *base_name) {
  Obj *o = rt_check_obj(cls, "class base");
  if (!o || o->type != OBJ_CLASS) rt_fatal("class base expects a class");
  ClassObj *c = (ClassObj *)o;
  if (c->nbases >= PYREL_BASE_MAX) rt_fatal("class '%s' has too many bases", c->name);
  c->base_names[c->nbases++] = pyrel_strdup(base_name);
}

Value rt_super(Value self, const char *name) {
  Obj *o = rt_check_obj(self, "super");
  if (!o || o->type != OBJ_INSTANCE) rt_fatal("super() expects an instance");
  ClassObj *cls = ((InstanceObj *)o)->cls;
  ClassObj *seen[PYREL_CLASS_VISIT_MAX];
  Value *v = NULL;
  for (int i = 0; i < cls->nbases && !v; i++) {
    ClassObj *base = class_base_at(cls, i);
    v = class_find_visited(base, name, seen, 0);
  }
  if (!v) rt_fatal("super(): no attribute '%s' on a base class", name);
  ObjType t = V_IS_OBJ(*v) ? ((Obj *)(uintptr_t)*v)->type : OBJ_STRING;
  if (t == OBJ_FUNC || t == OBJ_VMFUNC) return rt_method(self, *v);
  return *v;
}

Value rt_isinstance(Value obj, Value cls) {
  if (!V_IS_OBJ(obj) || !V_IS_OBJ(cls)) return PYREL_FALSE;
  Obj *co = rt_check_obj(cls, "isinstance");
  if (!co || co->type != OBJ_CLASS) rt_fatal("isinstance() expects a class");
  Obj *oo = rt_check_obj(obj, "isinstance");
  if (!oo || oo->type != OBJ_INSTANCE) return PYREL_FALSE;
  ClassObj *seen[PYREL_CLASS_VISIT_MAX];
  return class_is_visited(((InstanceObj *)oo)->cls, (ClassObj *)co, seen, 0)
         ? PYREL_TRUE : PYREL_FALSE;
}

Value rt_module(const char *name) {
  ModuleObj *o = (ModuleObj *)alloc_obj(sizeof(*o), OBJ_MODULE);
  o->name = pyrel_strdup(name);
  return (Value)(uintptr_t)o;
}

Value rt_dict_pairs(Value *pairs, int n) {
  DictObj *o = (DictObj *)alloc_obj(sizeof(*o), OBJ_DICT);
  for (int i = 0; i < n; i++) {
    char *key = rt_to_cstr(pairs[i * 2]);
    map_put(&o->entries, key, pairs[i * 2 + 1]);
    free(key);
  }
  return (Value)(uintptr_t)o;
}

Value rt_vmfunc(const char *name, int arity, void *chunk, int nslots) {
  VMFuncObj *o = (VMFuncObj *)alloc_obj(sizeof(*o), OBJ_VMFUNC);
  o->name = pyrel_strdup(name);
  o->arity = arity;
  o->nslots = nslots;
  o->chunk = chunk;
  return (Value)(uintptr_t)o;
}

void rt_module_adopt_globals(Value mod) {
  ModuleObj *o = (ModuleObj *)(uintptr_t)mod;
  for (int i = 0; i < g_ncells; i++)
    if (g_celldef[i]) map_put(&o->attrs, g_cellnames[i], g_cells[i]);
}

Value rt_instance(ClassObj *cls) {
  InstanceObj *o = (InstanceObj *)alloc_obj(sizeof(*o), OBJ_INSTANCE);
  o->cls = cls;
  return (Value)(uintptr_t)o;
}

Value rt_method(Value self, Value fn) {
  MethodObj *o = (MethodObj *)alloc_obj(sizeof(*o), OBJ_METHOD);
  o->self = self;
  o->fn = fn;
  return (Value)(uintptr_t)o;
}

Value rt_range(int64_t start, int64_t stop, int64_t step) {
  if (step == 0) rt_fatal("range() step cannot be zero");
  RangeObj *o = (RangeObj *)alloc_obj(sizeof(*o), OBJ_RANGE);
  o->start = start;
  o->stop = stop;
  o->step = step;
  return (Value)(uintptr_t)o;
}

int rt_global_cell(const char *name) {
  Value *v = map_find(&g_cellmap, name);
  if (v) return (int)V_INT(*v);
  if (g_ncells == g_capcells) {
    g_capcells = g_capcells ? g_capcells * 2 : 256;
    g_cells = xrealloc(g_cells, sizeof(Value) * (size_t)g_capcells);
    g_celldef = xrealloc(g_celldef, (size_t)g_capcells);
    g_cellnames = xrealloc(g_cellnames, sizeof(char *) * (size_t)g_capcells);
  }
  int idx = g_ncells++;
  g_cells[idx] = PYREL_NONE;
  g_celldef[idx] = 0;
  g_cellnames[idx] = xstrdup(name);
  map_put(&g_cellmap, name, V_FROM_INT(idx));
  return idx;
}

Value rt_gcell_get(int idx) {
  if (idx < 0 || idx >= g_ncells || !g_celldef[idx])
    rt_fatal("undefined name '%s'", (idx >= 0 && idx < g_ncells) ? g_cellnames[idx] : "?");
  return g_cells[idx];
}

void rt_gcell_set(int idx, Value v) {
  if (idx < 0 || idx >= g_ncells) rt_fatal("bad global cell %d", idx);
  if (!pyrel_is_main_thread())
    rt_fatal("cannot assign to global '%s' from a worker thread", g_cellnames[idx]);
  g_cells[idx] = v;
  g_celldef[idx] = 1;
}

Value rt_global_get(const char *name) {
  int idx = rt_global_cell(name);
  if (!g_celldef[idx]) rt_fatal("undefined name '%s'", name);
  return g_cells[idx];
}

void rt_global_set(const char *name, Value v) {
  rt_gcell_set(rt_global_cell(name), v);
}

static double as_double(Value v) {
  if (V_IS_INT(v)) return (double)V_INT(v);
  if (V_IS_OBJ(v) && ((Obj *)(uintptr_t)v)->type == OBJ_FLOAT) {
    return ((FloatObj *)(uintptr_t)v)->d;
  }
  rt_fatal("expected a number");
  return 0;
}

static int numeric(Value v) {
  return V_IS_INT(v) || (V_IS_OBJ(v) && ((Obj *)(uintptr_t)v)->type == OBJ_FLOAT);
}

/* Overflow leaves the integer domain instead of wrapping. A number that
   cannot be represented in 61 bits is still a correct number as a float. */
Value rt_add(Value a, Value b) {
  if (V_IS_INT(a) && V_IS_INT(b)) {
    int64_t r;
    if (!pyrel_add_ovf(V_INT(a), V_INT(b), &r) && pyrel_int_fits(r)) return V_FROM_INT(r);
    return rt_float((double)V_INT(a) + (double)V_INT(b));
  }
  if (numeric(a) && numeric(b)) return rt_float(as_double(a) + as_double(b));
  if (V_IS_OBJ(a) && V_IS_OBJ(b)) {
    Obj *x = rt_check_obj(a, "'+'");
    Obj *y = rt_check_obj(b, "'+'");
    if (x->type == OBJ_STRING && y->type == OBJ_STRING) {
      StringObj *p = (StringObj *)x;
      StringObj *q = (StringObj *)y;
      return rt_string_make_of(p->data, p->len, q->data, q->len);
    }
    if (x->type == OBJ_LIST && y->type == OBJ_LIST) {
      ListObj *p = (ListObj *)x;
      ListObj *q = (ListObj *)y;
      size_t total = 0;
      if (pyrel_size_ovf(p->len + q->len, sizeof(Value), 0, &total) ||
          p->len + q->len > 0x7FFFFFFF)
        rt_fatal("list concatenation is too large");
      Value *items = xmalloc(total);
      memcpy(items, p->items, p->len * sizeof(Value));
      memcpy(items + p->len, q->items, q->len * sizeof(Value));
      return rt_list(items, (int)(p->len + q->len));
    }
  }
  rt_fatal("unsupported operands for '+'");
  return PYREL_NONE;
}

Value rt_sub(Value a, Value b) {
  if (V_IS_INT(a) && V_IS_INT(b)) {
    int64_t r;
    if (!pyrel_sub_ovf(V_INT(a), V_INT(b), &r) && pyrel_int_fits(r)) return V_FROM_INT(r);
    return rt_float((double)V_INT(a) - (double)V_INT(b));
  }
  if (numeric(a) && numeric(b)) return rt_float(as_double(a) - as_double(b));
  rt_fatal("unsupported operands for '-'");
  return PYREL_NONE;
}

Value rt_mul(Value a, Value b) {
  if (V_IS_INT(a) && V_IS_INT(b)) {
    int64_t r;
    if (!pyrel_mul_ovf(V_INT(a), V_INT(b), &r) && pyrel_int_fits(r)) return V_FROM_INT(r);
    return rt_float((double)V_INT(a) * (double)V_INT(b));
  }
  if (numeric(a) && numeric(b)) return rt_float(as_double(a) * as_double(b));
  if (V_IS_OBJ(a)) {
    Obj *x = rt_check_obj(a, "'*'");
    if (x->type == OBJ_STRING && V_IS_INT(b)) {
      StringObj *p = (StringObj *)x;
      int64_t n = V_INT(b);
      size_t total = 0;
      if (n > 0 && pyrel_size_ovf(p->len, (size_t)n, 1, &total))
        rt_fatal("string repetition is too large");
      if (n <= 0) total = 1;
      char *buf = xmalloc(total);
      for (int64_t i = 0; i < n; i++) memcpy(buf + (size_t)i * p->len, p->data, p->len);
      buf[n > 0 ? p->len * (size_t)n : 0] = 0;
      Value v = rt_string_make(buf, n > 0 ? p->len * (size_t)n : 0);
      free(buf);
      return v;
    }
    if (x->type == OBJ_LIST && V_IS_INT(b)) {
      ListObj *p = (ListObj *)x;
      int64_t n = V_INT(b);
      int64_t count64 = 0;
      size_t total = 0;
      if (n > 0) {
        if (pyrel_mul_ovf((int64_t)p->len, n, &count64) ||
            !pyrel_bytes_fits(count64, sizeof(Value), &total) ||
            count64 > 2147483647LL)
          rt_fatal("list repetition is too large");
      }
      Value *items = xmalloc(total ? total : sizeof(Value));
      size_t k = 0;
      for (int64_t i = 0; i < n; i++) {
        for (size_t j = 0; j < p->len; j++) items[k++] = p->items[j];
      }
      return rt_list(items, (int)count64);
    }
  }
  rt_fatal("unsupported operands for '*'");
  return PYREL_NONE;
}

Value rt_div(Value a, Value b) {
  double d = as_double(b);
  if (d == 0.0) rt_fatal("division by zero");
  return rt_float(as_double(a) / d);
}

Value rt_mod(Value a, Value b) {
  if (V_IS_INT(a) && V_IS_INT(b)) {
    int64_t d = V_INT(b);
    if (!d) rt_fatal("modulo by zero");
    return V_FROM_INT(V_INT(a) % d);
  }
  double d = as_double(b);
  if (d == 0.0) rt_fatal("modulo by zero");
  return rt_float(fmod(as_double(a), d));
}

Value rt_pow(Value a, Value b) {
  if (V_IS_INT(a) && V_IS_INT(b) && V_INT(b) >= 0) {
    int64_t base = V_INT(a);
    int64_t exp = V_INT(b);
    int64_t result = 1;
    for (int64_t i = 0; i < exp; i++) {
      int64_t next;
      if (pyrel_mul_ovf(result, base, &next) || !pyrel_int_fits(next))
        return rt_float(pow(as_double(a), as_double(b)));
      result = next;
    }
    return V_FROM_INT(result);
  }
  return rt_float(pow(as_double(a), as_double(b)));
}

Value rt_floordiv(Value a, Value b) {
  if (V_IS_INT(a) && V_IS_INT(b)) {
    int64_t x = V_INT(a);
    int64_t y = V_INT(b);
    if (!y) rt_fatal("division by zero");
    int64_t q = x / y;
    int64_t r = x % y;
    if (r && ((r < 0) != (y < 0))) q--;
    return V_FROM_INT(q);
  }
  double d = as_double(b);
  if (d == 0.0) rt_fatal("division by zero");
  double q = floor(as_double(a) / d);
  if (!(q >= -9.2e18 && q <= 9.2e18)) rt_fatal("floordiv result out of range");
  return V_FROM_INT((int64_t)q);
}

static int64_t as_int_strict(Value v, const char *op) {
  if (!V_IS_INT(v)) rt_fatal("%s requires integers", op);
  return V_INT(v);
}

Value rt_bitand(Value a, Value b) {
  return V_FROM_INT(as_int_strict(a, "&") & as_int_strict(b, "&"));
}

Value rt_bitor(Value a, Value b) {
  return V_FROM_INT(as_int_strict(a, "|") | as_int_strict(b, "|"));
}

Value rt_bitxor(Value a, Value b) {
  return V_FROM_INT(as_int_strict(a, "^") ^ as_int_strict(b, "^"));
}

Value rt_shl(Value a, Value b) {
  int64_t n = as_int_strict(b, "<<");
  if (n < 0 || n > 63) rt_fatal("shift count out of range");
  return V_FROM_INT((int64_t)((uint64_t)as_int_strict(a, "<<") << n));
}

Value rt_shr(Value a, Value b) {
  int64_t n = as_int_strict(b, ">>");
  if (n < 0 || n > 63) rt_fatal("shift count out of range");
  return V_FROM_INT(as_int_strict(a, ">>") >> n);
}

Value rt_bitnot(Value a) {
  return V_FROM_INT(~as_int_strict(a, "~"));
}

Value rt_buffer(int64_t size) {
  if (size < 0 || size > 1 << 28) rt_fatal("invalid buffer size");
  BufferObj *o = (BufferObj *)alloc_obj(sizeof(*o), OBJ_BUFFER);
  o->len = (size_t)size;
  o->data = xcalloc((size_t)size + 1, 1);
  return (Value)(uintptr_t)o;
}

static int string_contains(const char *hay, size_t hn, const char *needle, size_t nn) {
  if (!nn) return 1;
  if (nn > hn) return 0;
  for (size_t i = 0; i + nn <= hn; i++) {
    if (!memcmp(hay + i, needle, nn)) return 1;
  }
  return 0;
}

static const char *dict_key(Value idx, char *buf, size_t cap, char **owned);

Value rt_contains(Value item, Value container) {
  if (!V_IS_OBJ(container)) rt_fatal("right operand of 'in' is not a container");
  Obj *o = rt_check_obj(container, "'in'");
  if (o->type == OBJ_LIST) {
    ListObj *l = (ListObj *)o;
    for (size_t i = 0; i < l->len; i++) {
      if (value_equal(item, l->items[i], 0)) return PYREL_TRUE;
    }
    return PYREL_FALSE;
  }
  if (o->type == OBJ_STRING) {
    if (!V_IS_OBJ(item) || ((Obj *)(uintptr_t)item)->type != OBJ_STRING) {
      rt_fatal("'in' requires a string on the left");
    }
    StringObj *hay = (StringObj *)o;
    StringObj *needle = (StringObj *)(uintptr_t)item;
    return string_contains(hay->data, hay->len, needle->data, needle->len) ? PYREL_TRUE : PYREL_FALSE;
  }
  if (o->type == OBJ_DICT) {
    char buf[32];
    char *owned;
    const char *key = dict_key(item, buf, sizeof(buf), &owned);
    Value *v = map_find(&((DictObj *)o)->entries, key);
    free(owned);
    return v ? PYREL_TRUE : PYREL_FALSE;
  }
  if (o->type == OBJ_RANGE && V_IS_INT(item)) {
    RangeObj *r = (RangeObj *)o;
    int64_t x = V_INT(item);
    if (r->step > 0) {
      return (x >= r->start && x < r->stop && (x - r->start) % r->step == 0) ? PYREL_TRUE : PYREL_FALSE;
    }
    return (x <= r->start && x > r->stop && (x - r->start) % r->step == 0) ? PYREL_TRUE : PYREL_FALSE;
  }
  rt_fatal("right operand of 'in' is not a container");
  return PYREL_FALSE;
}

static int64_t slice_index(Value v, size_t len, int64_t def) {
  if (v == PYREL_NONE) return def;
  if (!V_IS_INT(v)) rt_fatal("slice indices must be integers");
  int64_t i = V_INT(v);
  if (i < 0) i += (int64_t)len;
  if (i < 0) i = 0;
  if (i > (int64_t)len) i = (int64_t)len;
  return i;
}

Value rt_slice(Value base, Value start, Value end) {
  Obj *o = rt_check_obj(base, "slice");
  if (o->type == OBJ_LIST) {
    ListObj *l = (ListObj *)o;
    int64_t a = slice_index(start, l->len, 0);
    int64_t b = slice_index(end, l->len, (int64_t)l->len);
    size_t n = b > a ? (size_t)(b - a) : 0;
    Value *items = xmalloc((n ? n : 1) * sizeof(Value));
    for (size_t i = 0; i < n; i++) items[i] = l->items[a + i];
    Value r = rt_list(items, (int)n);
    free(items);
    return r;
  }
  if (o->type == OBJ_STRING) {
    StringObj *s = (StringObj *)o;
    int64_t a = slice_index(start, s->len, 0);
    int64_t b = slice_index(end, s->len, (int64_t)s->len);
    size_t n = b > a ? (size_t)(b - a) : 0;
    return rt_string_make(s->data + a, n);
  }
  rt_fatal("object is not sliceable");
  return PYREL_NONE;
}

static int value_equal(Value a, Value b, int depth) {
  if (a == b) return 1;
  if (V_IS_INT(a) && V_IS_INT(b)) return V_INT(a) == V_INT(b);
  if (numeric(a) && numeric(b)) return as_double(a) == as_double(b);
  if (!V_IS_OBJ(a) || !V_IS_OBJ(b)) return 0;
  Obj *x = (Obj *)(uintptr_t)a;
  Obj *y = (Obj *)(uintptr_t)b;
  if (x->type != y->type) return 0;
  if (depth > 32) return 0;
  if (x->type == OBJ_STRING) {
    StringObj *p = (StringObj *)x;
    StringObj *q = (StringObj *)y;
    return p->len == q->len && !memcmp(p->data, q->data, p->len);
  }
  if (x->type == OBJ_LIST) {
    ListObj *p = (ListObj *)x;
    ListObj *q = (ListObj *)y;
    if (p->len != q->len) return 0;
    for (size_t i = 0; i < p->len; i++) {
      if (!value_equal(p->items[i], q->items[i], depth + 1)) return 0;
    }
    return 1;
  }
  return 0;
}

static int value_compare(Value a, Value b) {
  if (numeric(a) && numeric(b)) {
    double x = as_double(a);
    double y = as_double(b);
    return x < y ? -1 : (x > y ? 1 : 0);
  }
  if (V_IS_OBJ(a) && V_IS_OBJ(b)) {
    Obj *x = (Obj *)(uintptr_t)a;
    Obj *y = (Obj *)(uintptr_t)b;
    if (x->type == OBJ_STRING && y->type == OBJ_STRING) {
      StringObj *p = (StringObj *)x;
      StringObj *q = (StringObj *)y;
      int r = memcmp(p->data, q->data, p->len < q->len ? p->len : q->len);
      if (r) return r < 0 ? -1 : 1;
      if (p->len == q->len) return 0;
      return p->len < q->len ? -1 : 1;
    }
  }
  rt_fatal("unsupported operands for comparison");
  return 0;
}

Value rt_eq(Value a, Value b) { return value_equal(a, b, 0) ? PYREL_TRUE : PYREL_FALSE; }
Value rt_ne(Value a, Value b) { return value_equal(a, b, 0) ? PYREL_FALSE : PYREL_TRUE; }
Value rt_lt(Value a, Value b) { return value_compare(a, b) < 0 ? PYREL_TRUE : PYREL_FALSE; }
Value rt_le(Value a, Value b) { return value_compare(a, b) <= 0 ? PYREL_TRUE : PYREL_FALSE; }
Value rt_gt(Value a, Value b) { return value_compare(a, b) > 0 ? PYREL_TRUE : PYREL_FALSE; }
Value rt_ge(Value a, Value b) { return value_compare(a, b) >= 0 ? PYREL_TRUE : PYREL_FALSE; }

Value rt_neg(Value a) {
  if (V_IS_INT(a)) {
    int64_t x = V_INT(a);
    if (pyrel_int_fits(-x)) return V_FROM_INT(-x);
    return rt_float(-(double)x);
  }
  if (numeric(a)) return rt_float(-as_double(a));
  rt_fatal("unsupported operand for unary '-'");
  return PYREL_NONE;
}

Value rt_not(Value a) { return rt_truthy(a) ? PYREL_FALSE : PYREL_TRUE; }

int rt_truthy(Value v) {
  if (v == PYREL_FALSE || v == PYREL_NONE) return 0;
  if (V_IS_INT(v)) return V_INT(v) != 0;
  if (V_IS_OBJ(v)) {
    Obj *o = (Obj *)(uintptr_t)v;
    if (o->type == OBJ_STRING) return ((StringObj *)o)->len != 0;
    if (o->type == OBJ_LIST) return ((ListObj *)o)->len != 0;
    if (o->type == OBJ_FLOAT) return ((FloatObj *)o)->d != 0.0;
  }
  return 1;
}

static void write_short_float(Str *s, double d) {
  char buf[64];
  int n = snprintf(buf, sizeof(buf), "%g", d);
  if (n <= 0) return;
  char *e = strchr(buf, 'e');
  if (e && (e[1] == '+' || e[1] == '-') && strlen(e + 2) == 3 && e[2] == '0')
    memmove(e + 2, e + 3, strlen(e + 3) + 1);
  str_puts(s, buf);
}

static void write_value_depth(Str *s, Value v, int repr, int depth) {
  if (depth > 64) rt_fatal("value nesting too deep to print");
  if (v == PYREL_NONE) {
    str_puts(s, "None");
  } else if (v == PYREL_TRUE) {
    str_puts(s, "True");
  } else if (v == PYREL_FALSE) {
    str_puts(s, "False");
  } else if (V_IS_INT(v)) {
    str_printf(s, "%lld", (long long)V_INT(v));
  } else if (V_IS_OBJ(v)) {
    Obj *o = (Obj *)(uintptr_t)v;
    switch (o->type) {
      case OBJ_FLOAT: {
        double d = ((FloatObj *)o)->d;
        if (d == (double)(int64_t)d) str_printf(s, "%.1f", d);
        else write_short_float(s, d);
        break;
      }
      case OBJ_STRING: {
        StringObj *p = (StringObj *)o;
        if (!repr) {
          str_write(s, p->data, p->len);
        } else {
          str_putc(s, '\'');
          for (size_t i = 0; i < p->len; i++) {
            char c = p->data[i];
            if (c == '\n') str_puts(s, "\\n");
            else if (c == '\t') str_puts(s, "\\t");
            else if (c == '\\') str_puts(s, "\\\\");
            else if (c == '\'') str_puts(s, "\\'");
            else str_putc(s, c);
          }
          str_putc(s, '\'');
        }
        break;
      }
      case OBJ_LIST: {
        ListObj *p = (ListObj *)o;
        str_putc(s, '[');
        for (size_t i = 0; i < p->len; i++) {
          if (i) str_puts(s, ", ");
          write_value_depth(s, p->items[i], 1, depth + 1);
        }
        str_putc(s, ']');
        break;
      }
      case OBJ_FUNC:
        str_printf(s, "<function %s>", ((FuncObj *)o)->name);
        break;
      case OBJ_BUILTIN:
        str_printf(s, "<builtin %s>", ((BuiltinObj *)o)->name);
        break;
      case OBJ_METHOD:
        str_puts(s, "<bound method>");
        break;
      case OBJ_CLASS:
        str_printf(s, "<class %s>", ((ClassObj *)o)->name);
        break;
      case OBJ_INSTANCE:
        str_printf(s, "<%s instance>", ((InstanceObj *)o)->cls->name);
        break;
      case OBJ_RANGE: {
        RangeObj *r = (RangeObj *)o;
        str_printf(s, "range(%lld, %lld)", (long long)r->start, (long long)r->stop);
        break;
      }
      case OBJ_ITER:
        str_puts(s, "<iterator>");
        break;
      case OBJ_MODULE:
        str_printf(s, "<module %s>", ((ModuleObj *)o)->name);
        break;
      case OBJ_VMFUNC:
        str_printf(s, "<function %s>", ((VMFuncObj *)o)->name);
        break;
      case OBJ_BUFFER:
        str_printf(s, "<buffer %zu>", ((BufferObj *)o)->len);
        break;
      case OBJ_FFI_LIB:
        str_puts(s, "<ffi library>");
        break;
      case OBJ_FFI_FUNC:
        str_puts(s, "<ffi function>");
        break;
      case OBJ_RESULT:
        str_printf(s, "<Result %s>", ((ResultObj *)o)->is_err ? "err" : "ok");
        break;
      case OBJ_DICT: {
        DictObj *d = (DictObj *)o;
        str_putc(s, '{');
        int count = 0;
        for (int i = 0; i < d->entries.nbuckets; i++) {
          for (MapEntry *e = d->entries.buckets[i]; e; e = e->next) {
            if (count++) str_puts(s, ", ");
            str_printf(s, "'%s': ", e->key);
            write_value_depth(s, e->val, 1, depth + 1);
          }
        }
        str_putc(s, '}');
        break;
      }
    }
  } else {
    str_puts(s, "<value>");
  }
}

void rt_write_value(Str *s, Value v, int repr) {
  write_value_depth(s, v, repr, 0);
}

char *rt_to_cstr(Value v) {
  Str s;
  str_init(&s);
  rt_write_value(&s, v, 0);
  return str_take(&s);
}

/* Subscripting a dict is the single hottest runtime operation in the tree —
   globals, modules and every interpreted object go through it. The generic
   writer path builds a Str, formats into it, then frees it, which costs more
   than the hash probe by an order of magnitude. String and int keys cover
   essentially all callers, and string payloads are always NUL-terminated, so
   they can be handed to map_find as-is. */
static const char *dict_key(Value idx, char *buf, size_t cap, char **owned) {
  *owned = NULL;
  if (V_IS_OBJ(idx)) {
    Obj *o = (Obj *)(uintptr_t)idx;
    if (o->type == OBJ_STRING) return ((StringObj *)o)->data;
  } else if (V_IS_INT(idx)) {
    snprintf(buf, cap, "%lld", (long long)V_INT(idx));
    return buf;
  }
  *owned = rt_to_cstr(idx);
  return *owned;
}

Value rt_index(Value obj, Value idx) {
  Obj *o = rt_check_obj(obj, "index");
  if (o->type == OBJ_BUFFER) {
    if (!V_IS_INT(idx)) rt_fatal("index must be an integer");
    int64_t bi = V_INT(idx);
    if (bi < 0 || (size_t)bi >= ((BufferObj *)o)->len) rt_fatal("buffer index out of range");
    return V_FROM_INT(((BufferObj *)o)->data[bi]);
  }
  if (o->type == OBJ_DICT) {
    char buf[32];
    char *owned;
    const char *key = dict_key(idx, buf, sizeof(buf), &owned);
    Value *v = map_find(&((DictObj *)o)->entries, key);
    free(owned);
    if (!v) rt_fatal("dictionary key not found");
    return *v;
  }
  if (!V_IS_INT(idx)) rt_fatal("index must be an integer");
  int64_t i = V_INT(idx);
  if (o->type == OBJ_LIST) {
    ListObj *l = (ListObj *)o;
    if (i < 0) i += (int64_t)l->len;
    if (i < 0 || (size_t)i >= l->len) rt_fatal("list index out of range");
    return l->items[i];
  }
  if (o->type == OBJ_STRING) {
    StringObj *l = (StringObj *)o;
    if (i < 0) i += (int64_t)l->len;
    if (i < 0 || (size_t)i >= l->len) rt_fatal("string index out of range");
    return rt_string_make(l->data + i, 1);
  }
  rt_fatal("object is not subscriptable");
  return PYREL_NONE;
}

void rt_setitem(Value obj, Value idx, Value v) {
  Obj *h = rt_check_obj(obj, "indexed assignment");
  if (h->type == OBJ_DICT) {
    char buf[32];
    char *owned;
    const char *key = dict_key(idx, buf, sizeof(buf), &owned);
    map_put(&((DictObj *)(uintptr_t)obj)->entries, key, v);
    free(owned);
    return;
  }
  if (((Obj *)(uintptr_t)obj)->type == OBJ_BUFFER) {
    if (!V_IS_INT(idx)) rt_fatal("index must be an integer");
    BufferObj *b = (BufferObj *)(uintptr_t)obj;
    int64_t i = V_INT(idx);
    if (i < 0 || (size_t)i >= b->len) rt_fatal("buffer index out of range");
    b->data[i] = (unsigned char)(V_IS_INT(v) ? V_INT(v) : 0);
    return;
  }
  if (((Obj *)(uintptr_t)obj)->type != OBJ_LIST) {
    rt_fatal("object does not support indexed assignment");
  }
  if (!V_IS_INT(idx)) rt_fatal("index must be an integer");
  ListObj *l = (ListObj *)(uintptr_t)obj;
  int64_t i = V_INT(idx);
  if (i < 0) i += (int64_t)l->len;
  if (i < 0 || (size_t)i >= l->len) rt_fatal("list index out of range");
  l->items[i] = v;
}

Value rt_iter(Value v) {
  IterObj *o = (IterObj *)alloc_obj(sizeof(*o), OBJ_ITER);
  o->src = v;
  o->idx = 0;
  return (Value)(uintptr_t)o;
}

Value rt_iter_next(Value it) {
  Obj *h = rt_check_obj(it, "iterator");
  if (h->type != OBJ_ITER) rt_fatal("invalid iterator");
  IterObj *o = (IterObj *)h;
  if (!V_IS_OBJ(o->src)) rt_fatal("object is not iterable");
  Obj *src = rt_check_obj(o->src, "iterator source");
  if (src->type == OBJ_LIST) {
    ListObj *l = (ListObj *)src;
    if ((size_t)o->idx >= l->len) return PYREL_NONE;
    return l->items[o->idx++];
  }
  if (src->type == OBJ_STRING) {
    StringObj *l = (StringObj *)src;
    if ((size_t)o->idx >= l->len) return PYREL_NONE;
    return rt_string_make(l->data + o->idx++, 1);
  }
  if (src->type == OBJ_RANGE) {
    RangeObj *r = (RangeObj *)src;
    int64_t step = 0;
    int64_t v = 0;
    if (pyrel_mul_ovf(o->idx, r->step, &step) || pyrel_add_ovf(r->start, step, &v))
      return PYREL_NONE;
    int within = r->step > 0 ? v < r->stop : v > r->stop;
    if (!within) return PYREL_NONE;
    o->idx++;
    return V_FROM_INT(v);
  }
  rt_fatal("object is not iterable");
  return PYREL_NONE;
}

static Value bi_print(int argc, Value *args) {
  for (int i = 0; i < argc; i++) {
    if (i) putchar(' ');
    char *s = rt_to_cstr(args[i]);
    fputs(s, stdout);
    free(s);
  }
  putchar('\n');
  return PYREL_NONE;
}

static Value bi_input(int argc, Value *args) {
  if (argc && args[0] != PYREL_NONE) {
    char *s = rt_to_cstr(args[0]);
    fputs(s, stdout);
    free(s);
    fflush(stdout);
  }
  char buf[8192];
  if (!fgets(buf, sizeof(buf), stdin)) return rt_string_lit("");
  size_t n = strlen(buf);
  while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
  return rt_string_make(buf, n);
}

static Value bi_len(int argc, Value *args) {
  if (argc != 1) rt_fatal("len() takes exactly one argument");
  if (!V_IS_OBJ(args[0])) rt_fatal("object has no len()");
  Obj *o = (Obj *)(uintptr_t)args[0];
  if (o->type == OBJ_STRING) return V_FROM_INT((int64_t)((StringObj *)o)->len);
  if (o->type == OBJ_LIST) return V_FROM_INT((int64_t)((ListObj *)o)->len);
  if (o->type == OBJ_DICT) return V_FROM_INT(((DictObj *)o)->entries.count);
  if (o->type == OBJ_BUFFER) return V_FROM_INT((int64_t)((BufferObj *)o)->len);
  if (o->type == OBJ_RANGE) {
    RangeObj *r = (RangeObj *)o;
    int64_t n = r->step > 0 ? r->stop - r->start : r->start - r->stop;
    n = n / (r->step > 0 ? r->step : -r->step);
    if ((r->stop - r->start) % r->step) n++;
    return V_FROM_INT(n > 0 ? n : 0);
  }
  rt_fatal("object has no len()");
  return PYREL_NONE;
}

static Value bi_range(int argc, Value *args) {
  if (argc < 1 || argc > 3) rt_fatal("range() takes 1 to 3 arguments");
  if (!V_IS_INT(args[0])) rt_fatal("range() arguments must be integers");
  int64_t a = V_INT(args[0]);
  int64_t b = argc > 1 ? V_INT(args[1]) : 0;
  int64_t step = argc > 2 ? V_INT(args[2]) : 1;
  if (argc == 1) {
    b = a;
    a = 0;
  }
  if (!V_IS_INT(args[argc - 1])) rt_fatal("range() arguments must be integers");
  return rt_range(a, b, step);
}

static Value bi_str(int argc, Value *args) {
  if (argc != 1) rt_fatal("str() takes exactly one argument");
  char *s = rt_to_cstr(args[0]);
  Value v = rt_string_lit(s);
  free(s);
  return v;
}

static Value bi_select(int argc, Value *args) {
  if (argc != 3) rt_fatal("select() takes a condition and two values");
  return rt_truthy(args[0]) ? args[1] : args[2];
}

static Value bi_bool(int argc, Value *args) {
  if (argc != 1) rt_fatal("bool() takes exactly one argument");
  return rt_truthy(args[0]) ? PYREL_TRUE : PYREL_FALSE;
}

static Value bi_int(int argc, Value *args) {
  if (argc != 1) rt_fatal("int() takes exactly one argument");
  if (V_IS_INT(args[0])) return args[0];
  char *s = rt_to_cstr(args[0]);
  char *end = NULL;
  long long n = strtoll(s, &end, 10);
  if (end == s) {
    free(s);
    rt_fatal("invalid integer literal");
  }
  free(s);
  return V_FROM_INT(n);
}

static Value bi_float(int argc, Value *args) {
  if (argc != 1) rt_fatal("float() takes exactly one argument");
  if (V_IS_INT(args[0])) return rt_float((double)V_INT(args[0]));
  char *s = rt_to_cstr(args[0]);
  char *end = NULL;
  double d = strtod(s, &end);
  if (end == s) {
    free(s);
    rt_fatal("invalid float literal");
  }
  free(s);
  return rt_float(d);
}

static Value bi_type(int argc, Value *args) {
  if (argc != 1) rt_fatal("type() takes exactly one argument");
  const char *name = "object";
  if (args[0] == PYREL_NONE) name = "NoneType";
  else if (V_IS_INT(args[0])) name = "int";
  else if (args[0] == PYREL_TRUE || args[0] == PYREL_FALSE) name = "bool";
  else if (V_IS_OBJ(args[0])) {
    switch (((Obj *)(uintptr_t)args[0])->type) {
      case OBJ_STRING: name = "str"; break;
      case OBJ_FLOAT: name = "float"; break;
      case OBJ_LIST: name = "list"; break;
      case OBJ_FUNC: name = "function"; break;
      case OBJ_BUILTIN: name = "builtin"; break;
      case OBJ_CLASS: name = "class"; break;
      case OBJ_INSTANCE: name = "instance"; break;
      case OBJ_RANGE: name = "range"; break;
      case OBJ_MODULE: name = "module"; break;
      case OBJ_DICT: name = "dict"; break;
      case OBJ_VMFUNC: name = "function"; break;
      case OBJ_BUFFER: name = "buffer"; break;
      default: name = "object"; break;
    }
  }
  return rt_string_lit(name);
}

static Value bi_abs(int argc, Value *args) {
  if (argc != 1) rt_fatal("abs() takes exactly one argument");
  if (V_IS_INT(args[0])) {
    int64_t n = V_INT(args[0]);
    return V_FROM_INT(n < 0 ? -n : n);
  }
  return rt_float(fabs(as_double(args[0])));
}

static Value bi_minmax(int argc, Value *args, int want_max) {
  if (!argc) rt_fatal("min()/max() needs at least one argument");
  if (argc == 1 && V_IS_OBJ(args[0]) && ((Obj *)(uintptr_t)args[0])->type == OBJ_LIST) {
    ListObj *l = (ListObj *)(uintptr_t)args[0];
    if (!l->len) rt_fatal("min()/max() of empty sequence");
    Value best = l->items[0];
    for (size_t i = 1; i < l->len; i++) {
      int c = value_compare(l->items[i], best);
      if (want_max ? c > 0 : c < 0) best = l->items[i];
    }
    return best;
  }
  Value best = args[0];
  for (int i = 1; i < argc; i++) {
    int c = value_compare(args[i], best);
    if (want_max ? c > 0 : c < 0) best = args[i];
  }
  return best;
}

static Value bi_min(int argc, Value *args) { return bi_minmax(argc, args, 0); }
static Value bi_max(int argc, Value *args) { return bi_minmax(argc, args, 1); }

static Value bi_sum(int argc, Value *args) {
  if (argc != 1) rt_fatal("sum() takes exactly one argument");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST) {
    rt_fatal("sum() expects a list");
  }
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  Value acc = V_FROM_INT(0);
  for (size_t i = 0; i < l->len; i++) acc = rt_add(acc, l->items[i]);
  return acc;
}

static Value bi_append(int argc, Value *args) {
  if (argc != 2) rt_fatal("append() takes one argument");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST) {
    rt_fatal("append() expects a list");
  }
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  if (l->len == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 4;
    l->items = xrealloc(l->items, l->cap * sizeof(Value));
  }
  l->items[l->len++] = args[1];
  return PYREL_NONE;
}

static Value bi_pop(int argc, Value *args) {
  if (argc != 1) rt_fatal("pop() takes no arguments");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST) {
    rt_fatal("pop() expects a list");
  }
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  if (!l->len) rt_fatal("pop() from empty list");
  return l->items[--l->len];
}

static Value bi_clear(int argc, Value *args) {
  if (argc != 1) rt_fatal("clear() takes no arguments");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST) {
    rt_fatal("clear() expects a list");
  }
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  l->len = 0;
  return PYREL_NONE;
}

static Value bi_reverse(int argc, Value *args) {
  if (argc != 1) rt_fatal("reverse() takes no arguments");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST) {
    rt_fatal("reverse() expects a list");
  }
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  for (size_t i = 0; i < l->len / 2; i++) {
    Value t = l->items[i];
    l->items[i] = l->items[l->len - 1 - i];
    l->items[l->len - 1 - i] = t;
  }
  return PYREL_NONE;
}

static Value bi_upper(int argc, Value *args) {
  if (argc != 1) rt_fatal("upper() takes no arguments");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_STRING) {
    rt_fatal("upper() expects a string");
  }
  StringObj *s = (StringObj *)(uintptr_t)args[0];
  char *buf = xmalloc(s->len + 1);
  for (size_t i = 0; i < s->len; i++) buf[i] = (char)toupper((unsigned char)s->data[i]);
  buf[s->len] = 0;
  Value v = rt_string_make(buf, s->len);
  free(buf);
  return v;
}

static Value bi_lower(int argc, Value *args) {
  if (argc != 1) rt_fatal("lower() takes no arguments");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_STRING) {
    rt_fatal("lower() expects a string");
  }
  StringObj *s = (StringObj *)(uintptr_t)args[0];
  char *buf = xmalloc(s->len + 1);
  for (size_t i = 0; i < s->len; i++) buf[i] = (char)tolower((unsigned char)s->data[i]);
  buf[s->len] = 0;
  Value v = rt_string_make(buf, s->len);
  free(buf);
  return v;
}

static Value bi_strip(int argc, Value *args) {
  if (argc != 1) rt_fatal("strip() takes no arguments");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_STRING) {
    rt_fatal("strip() expects a string");
  }
  StringObj *s = (StringObj *)(uintptr_t)args[0];
  size_t a = 0;
  size_t b = s->len;
  while (a < b && isspace((unsigned char)s->data[a])) a++;
  while (b > a && isspace((unsigned char)s->data[b - 1])) b--;
  return rt_string_make(s->data + a, b - a);
}

static Value math_sqrt(int argc, Value *args) {
  if (argc != 1) rt_fatal("sqrt() takes exactly one argument");
  double d = as_double(args[0]);
  if (d < 0) rt_fatal("sqrt() of negative number");
  return rt_float(sqrt(d));
}

static Value math_pow(int argc, Value *args) {
  if (argc != 2) rt_fatal("pow() takes exactly two arguments");
  return rt_float(pow(as_double(args[0]), as_double(args[1])));
}

static Value math_floor(int argc, Value *args) {
  if (argc != 1) rt_fatal("floor() takes exactly one argument");
  return V_FROM_INT((int64_t)floor(as_double(args[0])));
}

static Value math_ceil(int argc, Value *args) {
  if (argc != 1) rt_fatal("ceil() takes exactly one argument");
  return V_FROM_INT((int64_t)ceil(as_double(args[0])));
}

static Value math_round(int argc, Value *args) {
  if (argc != 1) rt_fatal("round() takes exactly one argument");
  return V_FROM_INT((int64_t)llround(as_double(args[0])));
}

static Value time_now(int argc, Value *args) {
  (void)argc;
  (void)args;
  return V_FROM_INT((int64_t)time(NULL));
}

static Value time_ticks(int argc, Value *args) {
  (void)argc;
  (void)args;
  return V_FROM_INT((int64_t)clock());
}

static Value time_nanos(int argc, Value *args) {
  (void)argc;
  (void)args;
  return V_FROM_INT(pyrel_now_ns());
}

static Value sys_exit(int argc, Value *args) {
  int code = argc && V_IS_INT(args[0]) ? (int)V_INT(args[0]) : 0;
  exit(code);
  return PYREL_NONE;
}

void rt_install_modules(void) {
  Value math = rt_module("math");
  Map *a = &((ModuleObj *)(uintptr_t)math)->attrs;
  map_put(a, "pi", rt_float(3.141592653589793));
  map_put(a, "e", rt_float(2.718281828459045));
  map_put(a, "sqrt", rt_builtin("sqrt", math_sqrt));
  map_put(a, "pow", rt_builtin("pow", math_pow));
  map_put(a, "floor", rt_builtin("floor", math_floor));
  map_put(a, "ceil", rt_builtin("ceil", math_ceil));
  map_put(a, "round", rt_builtin("round", math_round));
  map_put(&g_builtin_modules, "math", math);

  Value sys = rt_module("sys");
  a = &((ModuleObj *)(uintptr_t)sys)->attrs;
  map_put(a, "version", rt_string_lit("pyrel 1.0"));
  map_put(a, "platform", rt_string_lit("windows"));
  map_put(a, "exit", rt_builtin("exit", sys_exit));
  map_put(&g_builtin_modules, "sys", sys);

  Value timing = rt_module("time");
  a = &((ModuleObj *)(uintptr_t)timing)->attrs;
  map_put(a, "now", rt_builtin("now", time_now));
  map_put(a, "ticks", rt_builtin("ticks", time_ticks));
  map_put(a, "nanos", rt_builtin("nanos", time_nanos));
  map_put(&g_builtin_modules, "time", timing);
}

void rt_register_module(const char *name, Value mod) {
  map_put(&g_builtin_modules, name, mod);
}

void rt_import_star(Value mod) {  if (!V_IS_OBJ(mod) || ((Obj *)(uintptr_t)mod)->type != OBJ_MODULE) {
    rt_fatal("'import *' expects a module");
  }
  int n = 0;
  MapEntry **entries = map_entries(&((ModuleObj *)(uintptr_t)mod)->attrs, &n);
  for (int i = 0; i < n; i++) rt_global_set(entries[i]->key, entries[i]->val);
  free(entries);
}

static Value bi_import(int argc, Value *args) {
  if (argc != 1) rt_fatal("import expects a module name");
  char *name = rt_to_cstr(args[0]);
  Value *builtin = map_find(&g_builtin_modules, name);
  if (builtin) {
    free(name);
    return *builtin;
  }
  if (!g_import_module) rt_fatal("cannot import module '%s'", name);
  Value v = g_import_module(name);
  free(name);
  return v;
}

static Value bi_import_star(int argc, Value *args) {
  if (argc != 1) rt_fatal("from ... import * expects a module name");
  Value mod = bi_import(argc, args);
  rt_import_star(mod);
  return PYREL_NONE;
}

static Value bi_assert(int argc, Value *args) {
  if (argc < 1 || argc > 2) rt_fatal("assert() takes 1 or 2 arguments");
  if (!rt_truthy(args[0])) {
    if (argc == 2) {
      char *msg = rt_to_cstr(args[1]);
      rt_fatal("assertion failed: %s", msg);
    }
    rt_fatal("assertion failed");
  }
  return PYREL_NONE;
}

static Value bi_map(int argc, Value *args) {
  if (argc != 2) rt_fatal("map() takes a function and a list");
  if (!V_IS_OBJ(args[1]) || ((Obj *)(uintptr_t)args[1])->type != OBJ_LIST) {
    rt_fatal("map() expects a list");
  }
  ListObj *src = (ListObj *)(uintptr_t)args[1];
  Value *out = xmalloc((src->len ? src->len : 1) * sizeof(Value));
  for (size_t i = 0; i < src->len; i++) out[i] = rt_call(args[0], &src->items[i], 1);
  Value result = rt_list(out, (int)src->len);
  free(out);
  return result;
}

static Value bi_filter(int argc, Value *args) {
  if (argc != 2) rt_fatal("filter() takes a function and a list");
  if (!V_IS_OBJ(args[1]) || ((Obj *)(uintptr_t)args[1])->type != OBJ_LIST) {
    rt_fatal("filter() expects a list");
  }
  ListObj *src = (ListObj *)(uintptr_t)args[1];
  Value *out = xmalloc((src->len ? src->len : 1) * sizeof(Value));
  size_t n = 0;
  for (size_t i = 0; i < src->len; i++) {
    Value keep = rt_call(args[0], &src->items[i], 1);
    if (rt_truthy(keep)) out[n++] = src->items[i];
  }
  Value result = rt_list(out, (int)n);
  free(out);
  return result;
}

static Value bi_reduce(int argc, Value *args) {
  if (argc < 2 || argc > 3) rt_fatal("reduce() takes a function, a list and an optional initial value");
  if (!V_IS_OBJ(args[1]) || ((Obj *)(uintptr_t)args[1])->type != OBJ_LIST) {
    rt_fatal("reduce() expects a list");
  }
  ListObj *src = (ListObj *)(uintptr_t)args[1];
  size_t i = 0;
  Value acc = argc == 3 ? args[2] : PYREL_NONE;
  if (argc == 2) {
    if (!src->len) rt_fatal("reduce() of empty list");
    acc = src->items[0];
    i = 1;
  }
  Value pair[2];
  for (; i < src->len; i++) {
    pair[0] = acc;
    pair[1] = src->items[i];
    acc = rt_call(args[0], pair, 2);
  }
  return acc;
}

static Value bi_enumerate(int argc, Value *args) {
  if (argc != 1) rt_fatal("enumerate() takes one argument");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST) {
    rt_fatal("enumerate() expects a list");
  }
  ListObj *src = (ListObj *)(uintptr_t)args[0];
  Value *pairs = xmalloc((src->len ? src->len : 1) * sizeof(Value));
  for (size_t i = 0; i < src->len; i++) {
    Value pair[2] = {V_FROM_INT((int64_t)i), src->items[i]};
    pairs[i] = rt_list(pair, 2);
  }
  Value r = rt_list(pairs, (int)src->len);
  free(pairs);
  return r;
}

static Value bi_zip(int argc, Value *args) {
  if (argc != 2) rt_fatal("zip() takes two lists");
  if (!V_IS_OBJ(args[0]) || !V_IS_OBJ(args[1]) ||
      ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST ||
      ((Obj *)(uintptr_t)args[1])->type != OBJ_LIST) {
    rt_fatal("zip() expects two lists");
  }
  ListObj *a = (ListObj *)(uintptr_t)args[0];
  ListObj *b = (ListObj *)(uintptr_t)args[1];
  size_t n = a->len < b->len ? a->len : b->len;
  Value *pairs = xmalloc((n ? n : 1) * sizeof(Value));
  for (size_t i = 0; i < n; i++) {
    Value pair[2] = {a->items[i], b->items[i]};
    pairs[i] = rt_list(pair, 2);
  }
  Value r = rt_list(pairs, (int)n);
  free(pairs);
  return r;
}

/* Stable merge sort: equal keys keep their input order, which is what R's
   sort and order promise. Insertion sort was O(n^2) and a 200k-element list
   took seconds; this is O(n log n) with a 16-element insertion cutoff. */
static void sort_insertion(Value *a, size_t n) {
  for (size_t i = 1; i < n; i++) {
    Value v = a[i];
    size_t j = i;
    while (j > 0 && value_compare(a[j - 1], v) > 0) {
      a[j] = a[j - 1];
      j--;
    }
    a[j] = v;
  }
}

static void sort_merge(Value *a, Value *tmp, size_t n) {
  if (n <= 16) {
    sort_insertion(a, n);
    return;
  }
  size_t mid = n / 2;
  sort_merge(a, tmp, mid);
  sort_merge(a + mid, tmp, n - mid);
  size_t i = 0, j = mid, k = 0;
  while (i < mid && j < n) {
    if (value_compare(a[j], a[i]) < 0) tmp[k++] = a[j++];
    else tmp[k++] = a[i++];
  }
  while (i < mid) tmp[k++] = a[i++];
  while (j < n) tmp[k++] = a[j++];
  memcpy(a, tmp, n * sizeof(Value));
}

/* Sorting a list of tagged ints is the common case by a wide margin, and the
   generic path pays a function call plus a type dispatch per comparison.
   Detecting an all-int list up front lets the comparisons run on raw int64s. */
static void sort_ints(int64_t *a, int64_t *tmp, size_t n) {
  if (n <= 16) {
    for (size_t i = 1; i < n; i++) {
      int64_t v = a[i];
      size_t j = i;
      while (j > 0 && a[j - 1] > v) {
        a[j] = a[j - 1];
        j--;
      }
      a[j] = v;
    }
    return;
  }
  size_t mid = n / 2;
  sort_ints(a, tmp, mid);
  sort_ints(a + mid, tmp, n - mid);
  size_t i = 0, j = mid, k = 0;
  while (i < mid && j < n) {
    if (a[j] < a[i]) tmp[k++] = a[j++];
    else tmp[k++] = a[i++];
  }
  while (i < mid) tmp[k++] = a[i++];
  while (j < n) tmp[k++] = a[j++];
  memcpy(a, tmp, n * sizeof(int64_t));
}

static int all_ints(ListObj *l) {
  for (size_t i = 0; i < l->len; i++) {
    if (!V_IS_INT(l->items[i])) return 0;
  }
  return 1;
}

static Value bi_sorted(int argc, Value *args) {
  if (argc != 1) rt_fatal("sorted() takes one argument");
  Obj *h = rt_check_obj(args[0], "sorted()");
  if (h->type != OBJ_LIST) rt_fatal("sorted() expects a list");
  ListObj *src = (ListObj *)h;
  size_t n = src->len;
  if (n > 1 && all_ints(src)) {
    int64_t *vals = xmalloc(n * sizeof(int64_t));
    int64_t *tmp = xmalloc(n * sizeof(int64_t));
    for (size_t i = 0; i < n; i++) vals[i] = V_INT(src->items[i]);
    sort_ints(vals, tmp, n);
    Value *items = xmalloc(n * sizeof(Value));
    for (size_t i = 0; i < n; i++) items[i] = V_FROM_INT(vals[i]);
    free(vals);
    free(tmp);
    Value r = rt_list(items, (int)n);
    free(items);
    return r;
  }
  Value *items = xmalloc((n ? n : 1) * sizeof(Value));
  memcpy(items, src->items, n * sizeof(Value));
  if (n > 1) {
    Value *tmp = xmalloc(n * sizeof(Value));
    sort_merge(items, tmp, n);
    free(tmp);
  }
  Value r = rt_list(items, (int)n);
  free(items);
  return r;
}

static Value bi_reversed(int argc, Value *args) {
  if (argc != 1) rt_fatal("reversed() takes one argument");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST) {
    rt_fatal("reversed() expects a list");
  }
  ListObj *src = (ListObj *)(uintptr_t)args[0];
  Value *items = xmalloc((src->len ? src->len : 1) * sizeof(Value));
  for (size_t i = 0; i < src->len; i++) items[i] = src->items[src->len - 1 - i];
  Value r = rt_list(items, (int)src->len);
  free(items);
  return r;
}

static Value bi_join(int argc, Value *args) {
  if (argc != 2) rt_fatal("join() takes a separator and a list");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_STRING ||
      !V_IS_OBJ(args[1]) || ((Obj *)(uintptr_t)args[1])->type != OBJ_LIST) {
    rt_fatal("join() expects a string and a list");
  }
  StringObj *sep = (StringObj *)(uintptr_t)args[0];
  ListObj *list = (ListObj *)(uintptr_t)args[1];
  Str out;
  str_init(&out);
  for (size_t i = 0; i < list->len; i++) {
    if (i) str_write(&out, sep->data, sep->len);
    char *part = rt_to_cstr(list->items[i]);
    str_puts(&out, part);
    free(part);
  }
  Value r = rt_string_make(out.data, out.len);
  free(out.data);
  return r;
}

static Value bi_split(int argc, Value *args) {
  if (argc < 1 || argc > 2) rt_fatal("split() takes a string and an optional separator");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_STRING) {
    rt_fatal("split() expects a string");
  }
  StringObj *s = (StringObj *)(uintptr_t)args[0];
  const char *sep = " ";
  size_t seplen = 1;
  if (argc == 2) {
    if (!V_IS_OBJ(args[1]) || ((Obj *)(uintptr_t)args[1])->type != OBJ_STRING) {
      rt_fatal("split() separator must be a string");
    }
    StringObj *sp = (StringObj *)(uintptr_t)args[1];
    sep = sp->data;
    seplen = sp->len;
  }
  if (!seplen) rt_fatal("split() separator must not be empty");
  Value *parts = xmalloc(sizeof(Value) * 8);
  size_t n = 0;
  size_t cap = 8;
  size_t i = 0;
  while (i <= s->len) {
    size_t j = i;
    while (j + seplen <= s->len && memcmp(s->data + j, sep, seplen)) j++;
    if (n == cap) {
      size_t bytes = 0;
      if (cap > 1073741823u || pyrel_size_ovf(cap * 2, sizeof(Value), 0, &bytes))
        rt_fatal("split() produced too many parts");
      cap *= 2;
      parts = xrealloc(parts, bytes);
    }
    parts[n++] = rt_string_make(s->data + i, j - i);
    i = j + seplen;
    if (j + seplen > s->len) break;
  }
  Value r = rt_list(parts, (int)n);
  free(parts);
  return r;
}

static Value bi_join_fn(int argc, Value *args) {
  if (argc != 2) rt_fatal("join() takes a list and a separator");
  Value swapped[2] = {args[1], args[0]};
  return bi_join(2, swapped);
}

static Value bi_list_where(int argc, Value *args) {
  if (argc != 2) rt_fatal("where() takes a predicate");
  Value swapped[2] = {args[1], args[0]};
  return bi_filter(2, swapped);
}

static Value bi_list_select(int argc, Value *args) {
  if (argc != 2) rt_fatal("select() takes a selector");
  Value swapped[2] = {args[1], args[0]};
  return bi_map(2, swapped);
}

static Value bi_list_orderby(int argc, Value *args) {
  (void)argc;
  return bi_sorted(1, args);
}

static Value bi_list_first(int argc, Value *args) {
  (void)argc;
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  return l->len ? l->items[0] : PYREL_NONE;
}

static Value bi_list_last(int argc, Value *args) {
  (void)argc;
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  return l->len ? l->items[l->len - 1] : PYREL_NONE;
}

static Value bi_list_count(int argc, Value *args) {
  (void)argc;
  return bi_len(1, args);
}

static Value bi_list_any(int argc, Value *args) {
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  if (argc == 1) {
    for (size_t i = 0; i < l->len; i++) if (rt_truthy(l->items[i])) return PYREL_TRUE;
    return PYREL_FALSE;
  }
  if (argc == 2) {
    for (size_t i = 0; i < l->len; i++) {
      if (rt_truthy(rt_call(args[1], &l->items[i], 1))) return PYREL_TRUE;
    }
    return PYREL_FALSE;
  }
  rt_fatal("any() takes an optional predicate");
  return PYREL_FALSE;
}

static Value bi_list_all(int argc, Value *args) {
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  if (argc == 1) {
    for (size_t i = 0; i < l->len; i++) if (!rt_truthy(l->items[i])) return PYREL_FALSE;
    return PYREL_TRUE;
  }
  if (argc == 2) {
    for (size_t i = 0; i < l->len; i++) {
      if (!rt_truthy(rt_call(args[1], &l->items[i], 1))) return PYREL_FALSE;
    }
    return PYREL_TRUE;
  }
  rt_fatal("all() takes an optional predicate");
  return PYREL_FALSE;
}

static Value bi_format(int argc, Value *args) {
  if (argc < 1) rt_fatal("format() takes a template");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_STRING) {
    rt_fatal("format() template must be a string");
  }
  StringObj *t = (StringObj *)(uintptr_t)args[0];
  Str out;
  str_init(&out);
  size_t i = 0;
  while (i < t->len) {
    if (t->data[i] == '{' && i + 1 < t->len) {
      size_t j = i + 1;
      while (j < t->len && t->data[j] >= '0' && t->data[j] <= '9') j++;
      if (j > i + 1 && j < t->len && t->data[j] == '}') {
        int64_t idx = 0;
        int too_big = 0;
        for (size_t k = i + 1; k < j; k++) {
          if (idx > (INT64_MAX - 9) / 10) { too_big = 1; break; }
          idx = idx * 10 + (t->data[k] - '0');
        }
        if (too_big || idx >= argc - 1)
          rt_fatal("format() argument index out of range");
        {
          char *text = rt_to_cstr(args[(int)idx + 1]);
          str_puts(&out, text);
          free(text);
          i = j + 1;
          continue;
        }
      }
    }
    str_putc(&out, t->data[i++]);
  }
  Value r = rt_string_make(out.data, out.len);
  free(out.data);
  return r;
}

static Value bi_rand(int argc, Value *args) {
  (void)argc;
  (void)args;
  return rt_float((double)rand() / (double)RAND_MAX);
}

static Value bi_seed(int argc, Value *args) {
  if (argc != 1 || !V_IS_INT(args[0])) rt_fatal("seed() takes an integer");
  srand((unsigned)V_INT(args[0]));
  return PYREL_NONE;
}

static Value bi_exp(int argc, Value *args) {
  if (argc != 1) rt_fatal("exp() takes one argument");
  return rt_float(exp(as_double(args[0])));
}

static Value bi_log(int argc, Value *args) {
  if (argc != 1) rt_fatal("log() takes one argument");
  double d = as_double(args[0]);
  if (d <= 0.0) rt_fatal("log() of non-positive number");
  return rt_float(log(d));
}

static Value bi_sqrt(int argc, Value *args) {
  if (argc != 1) rt_fatal("sqrt() takes one argument");
  double d = as_double(args[0]);
  if (d < 0.0) rt_fatal("sqrt() of negative number");
  return rt_float(sqrt(d));
}

static DictObj *as_dict(Value v) {
  if (!V_IS_OBJ(v) || ((Obj *)(uintptr_t)v)->type != OBJ_DICT) rt_fatal("expected a dictionary");
  return (DictObj *)(uintptr_t)v;
}

static Value bi_keys(int argc, Value *args) {
  if (argc != 1) rt_fatal("keys() takes one argument");
  DictObj *d = as_dict(args[0]);
  Value *out = xmalloc((size_t)(d->entries.count ? d->entries.count : 1) * sizeof(Value));
  int n = 0;
  for (int i = 0; i < d->entries.nbuckets; i++) {
    for (MapEntry *e = d->entries.buckets[i]; e; e = e->next) out[n++] = rt_string_lit(e->key);
  }
  Value r = rt_list(out, n);
  free(out);
  return r;
}

static Value bi_values(int argc, Value *args) {
  if (argc != 1) rt_fatal("values() takes one argument");
  DictObj *d = as_dict(args[0]);
  Value *out = xmalloc((size_t)(d->entries.count ? d->entries.count : 1) * sizeof(Value));
  int n = 0;
  for (int i = 0; i < d->entries.nbuckets; i++) {
    for (MapEntry *e = d->entries.buckets[i]; e; e = e->next) out[n++] = e->val;
  }
  Value r = rt_list(out, n);
  free(out);
  return r;
}

static Value bi_get(int argc, Value *args) {
  if (argc < 2 || argc > 3) rt_fatal("get() takes a dictionary, a key and an optional default");
  DictObj *d = as_dict(args[0]);
  char *key = rt_to_cstr(args[1]);
  Value *v = map_find(&d->entries, key);
  free(key);
  if (v) return *v;
  return argc == 3 ? args[2] : PYREL_NONE;
}

static Value bi_delete(int argc, Value *args) {
  if (argc != 2) rt_fatal("delete() takes a dictionary and a key");
  DictObj *d = as_dict(args[0]);
  char *key = rt_to_cstr(args[1]);
  unsigned h = 2166136261u;
  for (char *p = key; *p; p++) {
    h ^= (unsigned char)*p;
    h *= 16777619u;
  }
  if (!d->entries.nbuckets || !d->entries.buckets) {
    free(key);
    return PYREL_NONE;
  }
  int bucket = (int)(h % (unsigned)d->entries.nbuckets);
  MapEntry **link = &d->entries.buckets[bucket];
  while (*link) {
    if (!strcmp((*link)->key, key)) {
      *link = (*link)->next;
      d->entries.count--;
      break;
    }
    link = &(*link)->next;
  }
  free(key);
  return PYREL_NONE;
}

void PYREL_set_args(int argc, char **argv) {
  Value *items = xcalloc((size_t)(argc > 0 ? argc : 1), sizeof(Value));
  for (int i = 0; i < argc; i++) items[i] = rt_string_make(argv[i], strlen(argv[i]));
  Value list = rt_list(items, argc);
  free(items);
  Value *sysmod = map_find(&g_builtin_modules, "sys");
  if (sysmod) map_put(&((ModuleObj *)(uintptr_t)*sysmod)->attrs, "argv", list);
}

void PYREL_set_cmdline(const char *cmd) {
  if (!cmd) {
    PYREL_set_args(0, NULL);
    return;
  }
  size_t len = strlen(cmd);
  char *buf = (char *)xmalloc(len + 1);
  memcpy(buf, cmd, len + 1);
  int cap = 16;
  int argc = 0;
  char **argv = (char **)xmalloc(sizeof(char *) * (size_t)cap);
  char *p = buf;
  for (;;) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    char *out = (char *)xmalloc(strlen(p) + 1);
    size_t n = 0;
    int quoted = 0;
    while (*p) {
      if (!quoted && (*p == ' ' || *p == '\t')) break;
      if (*p == '\\') {
        size_t bs = 0;
        while (p[bs] == '\\') bs++;
        if (p[bs] == '"') {
          for (size_t i = 0; i < bs / 2; i++) out[n++] = '\\';
          if (bs % 2) {
            out[n++] = '"';
            p += bs + 1;
            continue;
          }
          p += bs;
          continue;
        }
        for (size_t i = 0; i < bs; i++) out[n++] = '\\';
        p += bs;
        continue;
      }
      if (*p == '"') {
        quoted = !quoted;
        p++;
        continue;
      }
      out[n++] = *p++;
    }
    out[n] = 0;
    if (argc == cap) {
      cap *= 2;
      argv = (char **)xrealloc(argv, sizeof(char *) * (size_t)cap);
    }
    argv[argc++] = out;
  }
  free(buf);
  PYREL_set_args(argc, argv);
  for (int i = 0; i < argc; i++) free(argv[i]);
  free(argv);
}

static Value bi_read_file(int argc, Value *args) {
  if (argc != 1) rt_fatal("read_file() takes a path");
  char *path = rt_to_cstr(args[0]);
  FILE *f = fopen(path, "rb");
  if (!f) {
    free(path);
    rt_fatal("cannot read file");
  }
  if (fseek(f, 0, SEEK_END) != 0) {
    fclose(f);
    free(path);
    rt_fatal("cannot seek file");
  }
  long n = ftell(f);
  if (n < 0 || n > 268435456L || fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    free(path);
    rt_fatal("cannot size file");
  }
  char *buf = xmalloc((size_t)n + 1);
  size_t got = fread(buf, 1, (size_t)n, f);
  fclose(f);
  if (got != (size_t)n) {
    free(buf);
    free(path);
    rt_fatal("short read from file");
  }
  buf[got] = 0;
  Value r = rt_string_make(buf, got);
  free(buf);
  free(path);
  return r;
}

static Value bi_write_file(int argc, Value *args) {
  if (argc != 2) rt_fatal("write_file() takes a path and contents");
  char *path = rt_to_cstr(args[0]);
  char *text = rt_to_cstr(args[1]);
  FILE *f = fopen(path, "wb");
  if (!f) rt_fatal("cannot write file");
  fputs(text, f);
  fclose(f);
  free(path);
  free(text);
  return PYREL_NONE;
}

static Value bi_append_file(int argc, Value *args) {
  if (argc != 2) rt_fatal("append_file() takes a path and contents");
  char *path = rt_to_cstr(args[0]);
  char *text = rt_to_cstr(args[1]);
  FILE *f = fopen(path, "ab");
  if (!f) rt_fatal("cannot append to file");
  fputs(text, f);
  fclose(f);
  free(path);
  free(text);
  return PYREL_NONE;
}

static Value bi_file_exists(int argc, Value *args) {
  if (argc != 1) rt_fatal("file_exists() takes a path");
  char *path = rt_to_cstr(args[0]);
  FILE *f = fopen(path, "rb");
  if (f) fclose(f);
  free(path);
  return f ? PYREL_TRUE : PYREL_FALSE;
}

static Value bi_buffer(int argc, Value *args) {
  if (argc != 1) rt_fatal("buffer() takes a size");
  return rt_buffer(V_INT(args[0]));
}

static Value bi_bytes(int argc, Value *args) {
  if (argc != 1 || !V_IS_OBJ(args[0]) ||
      ((Obj *)(uintptr_t)args[0])->type != OBJ_BUFFER) {
    rt_fatal("bytes() takes a buffer");
  }
  BufferObj *b = (BufferObj *)(uintptr_t)args[0];
  Value *items = xmalloc((b->len ? b->len : 1) * sizeof(Value));
  for (size_t i = 0; i < b->len; i++) items[i] = V_FROM_INT(b->data[i]);
  Value r = rt_list(items, (int)b->len);
  free(items);
  return r;
}

static Value bi_frombytes(int argc, Value *args) {
  if (argc != 1 || !V_IS_OBJ(args[0]) ||
      ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST) {
    rt_fatal("frombytes() takes a list of bytes");
  }
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  Value r = rt_buffer((int64_t)l->len);
  BufferObj *b = (BufferObj *)(uintptr_t)r;
  for (size_t i = 0; i < l->len; i++) {
    b->data[i] = (unsigned char)(V_IS_INT(l->items[i]) ? V_INT(l->items[i]) : 0);
  }
  return r;
}

/* UTF-8 is decoded here rather than assumed to be a byte array. Every
   decoder call is bounded and rejects overlong forms, surrogates and code
   points above U+10FFFF before any value is handed back to user code. */
static int utf8_decode(const unsigned char *s, size_t len, size_t *pos, uint32_t *cp) {
  size_t i = *pos;
  unsigned char c = s[i];
  size_t need;
  uint32_t v;

  if (c < 0x80) {
    *cp = c;
    *pos = i + 1;
    return 1;
  }
  if ((c & 0xE0) == 0xC0) {
    if (c < 0xC2) return 0;
    need = 1;
    v = c & 0x1Fu;
  } else if ((c & 0xF0) == 0xE0) {
    need = 2;
    v = c & 0x0Fu;
  } else if ((c & 0xF8) == 0xF0) {
    if (c > 0xF4) return 0;
    need = 3;
    v = c & 0x07u;
  } else {
    return 0;
  }
  if (i + need >= len) return 0;
  for (size_t k = 1; k <= need; k++) {
    unsigned char d = s[i + k];
    if ((d & 0xC0) != 0x80) return 0;
    v = (v << 6) | (uint32_t)(d & 0x3Fu);
  }
  if ((need == 1 && v < 0x80) || (need == 2 && v < 0x800) ||
      (need == 3 && v < 0x10000)) return 0;
  if (v > 0x10FFFFu || (v >= 0xD800u && v <= 0xDFFFu)) return 0;
  *cp = v;
  *pos = i + need + 1;
  return 1;
}

static StringObj *utf8_arg(Value v, const char *fn) {
  if (!V_IS_OBJ(v)) rt_fatal("%s() expects a string", fn);
  Obj *o = rt_check_obj(v, fn);
  if (!o || o->type != OBJ_STRING) rt_fatal("%s() expects a string", fn);
  return (StringObj *)o;
}

static int64_t utf8_count(const StringObj *s, int fatal_on_error) {
  const unsigned char *p = (const unsigned char *)s->data;
  size_t pos = 0;
  int64_t n = 0;
  while (pos < s->len) {
    uint32_t cp;
    if (!utf8_decode(p, s->len, &pos, &cp)) {
      if (fatal_on_error) rt_fatal("utf8: invalid byte sequence in string");
      return -1;
    }
    n++;
  }
  return n;
}

static Value bi_utf8_valid(int argc, Value *args) {
  if (argc != 1) rt_fatal("utf8_valid() takes exactly one argument");
  return utf8_count(utf8_arg(args[0], "utf8_valid"), 0) < 0 ? PYREL_FALSE : PYREL_TRUE;
}

static Value bi_utf8_len(int argc, Value *args) {
  if (argc != 1) rt_fatal("utf8_len() takes exactly one argument");
  return V_FROM_INT(utf8_count(utf8_arg(args[0], "utf8_len"), 1));
}

static Value bi_utf8_byte_len(int argc, Value *args) {
  if (argc != 1) rt_fatal("utf8_byte_len() takes exactly one argument");
  return V_FROM_INT((int64_t)utf8_arg(args[0], "utf8_byte_len")->len);
}

static Value bi_utf8_at(int argc, Value *args) {
  if (argc != 2) rt_fatal("utf8_at() takes a string and an index");
  StringObj *s = utf8_arg(args[0], "utf8_at");
  if (!V_IS_INT(args[1])) rt_fatal("utf8_at() index must be an integer");
  int64_t idx = V_INT(args[1]);
  if (idx < 0) rt_fatal("utf8_at() index out of range");
  const unsigned char *p = (const unsigned char *)s->data;
  size_t pos = 0;
  int64_t i = 0;
  while (pos < s->len) {
    uint32_t cp;
    if (!utf8_decode(p, s->len, &pos, &cp))
      rt_fatal("utf8_at(): invalid byte sequence in string");
    if (i == idx) return V_FROM_INT((int64_t)cp);
    i++;
  }
  rt_fatal("utf8_at() index out of range");
  return PYREL_NONE;
}

static Value bi_utf8_slice(int argc, Value *args) {
  if (argc != 3) rt_fatal("utf8_slice() takes a string, a start and an end");
  StringObj *s = utf8_arg(args[0], "utf8_slice");
  if (!V_IS_INT(args[1]) || !V_IS_INT(args[2]))
    rt_fatal("utf8_slice() indexes must be integers");
  int64_t start = V_INT(args[1]);
  int64_t end = V_INT(args[2]);
  int64_t count = utf8_count(s, 1);
  if (start < 0 || end < start || end > count)
    rt_fatal("utf8_slice() range out of bounds");
  const unsigned char *p = (const unsigned char *)s->data;
  size_t pos = 0;
  size_t from = 0;
  size_t to = 0;
  for (int64_t i = 0; i < end; i++) {
    uint32_t cp;
    if (!utf8_decode(p, s->len, &pos, &cp))
      rt_fatal("utf8_slice(): invalid byte sequence in string");
    if (i == start - 1) from = pos;
    if (i == end - 1) to = pos;
  }
  if (start == end) {
    from = to = 0;
    pos = 0;
    for (int64_t i = 0; i < start; i++) {
      uint32_t cp;
      if (!utf8_decode(p, s->len, &pos, &cp))
        rt_fatal("utf8_slice(): invalid byte sequence in string");
    }
    from = to = pos;
  }
  return rt_string_make((const char *)p + from, to - from);
}

static Value bi_ord(int argc, Value *args) {
  if (argc != 1) rt_fatal("ord() takes exactly one argument");
  StringObj *s = utf8_arg(args[0], "ord");
  if (!s->len) rt_fatal("ord() expects a non-empty string");
  size_t pos = 0;
  uint32_t cp;
  if (!utf8_decode((const unsigned char *)s->data, s->len, &pos, &cp))
    rt_fatal("ord(): invalid byte sequence in string");
  return V_FROM_INT((int64_t)cp);
}

static Value bi_chr(int argc, Value *args) {
  if (argc != 1) rt_fatal("chr() takes exactly one argument");
  if (!V_IS_INT(args[0])) rt_fatal("chr() expects an integer");
  uint32_t cp = (uint32_t)V_INT(args[0]);
  if (V_INT(args[0]) < 0 || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu))
    rt_fatal("chr() code point out of range");
  char buf[4];
  size_t n = 0;
  if (cp < 0x80u) {
    buf[n++] = (char)cp;
  } else if (cp < 0x800u) {
    buf[n++] = (char)(0xC0u | (cp >> 6));
    buf[n++] = (char)(0x80u | (cp & 0x3Fu));
  } else if (cp < 0x10000u) {
    buf[n++] = (char)(0xE0u | (cp >> 12));
    buf[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    buf[n++] = (char)(0x80u | (cp & 0x3Fu));
  } else {
    buf[n++] = (char)(0xF0u | (cp >> 18));
    buf[n++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    buf[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    buf[n++] = (char)(0x80u | (cp & 0x3Fu));
  }
  return rt_string_make(buf, n);
}

static Value bi_utf8_from_bytes(int argc, Value *args) {
  if (argc != 1) rt_fatal("utf8_from_bytes() takes exactly one argument");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST)
    rt_fatal("utf8_from_bytes() expects a list of bytes");
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  char *buf = xmalloc(l->len ? l->len : 1);
  for (size_t i = 0; i < l->len; i++) {
    if (!V_IS_INT(l->items[i]) || V_INT(l->items[i]) < 0 || V_INT(l->items[i]) > 255) {
      free(buf);
      rt_fatal("utf8_from_bytes() values must be bytes");
    }
    buf[i] = (char)V_INT(l->items[i]);
  }
  Value v = rt_string_make(buf, l->len);
  free(buf);
  return v;
}

static Value ffi_lib_value(void *handle) {
  FfiLibObj *o = (FfiLibObj *)alloc_obj(sizeof(*o), OBJ_FFI_LIB);
  o->handle = handle;
  return (Value)(uintptr_t)o;
}

static FfiLibObj *ffi_lib_arg(Value v) {
  if (!V_IS_OBJ(v)) rt_fatal("ffi_sym() expects a library handle");
  Obj *o = rt_check_obj(v, "ffi_sym");
  if (!o || o->type != OBJ_FFI_LIB) rt_fatal("ffi_sym() expects a library handle");
  return (FfiLibObj *)o;
}

static FfiFuncObj *ffi_func_arg(Value v, const char *fn) {
  if (!V_IS_OBJ(v)) rt_fatal("%s() expects a function handle", fn);
  Obj *o = rt_check_obj(v, fn);
  if (!o || o->type != OBJ_FFI_FUNC) rt_fatal("%s() expects a function handle", fn);
  return (FfiFuncObj *)o;
}

static Value bi_list_each(int argc, Value *args) {
  if (argc != 2) rt_fatal("each() takes a function");
  if (!V_IS_OBJ(args[0]) || ((Obj *)(uintptr_t)args[0])->type != OBJ_LIST)
    rt_fatal("each() expects a list");
  ListObj *l = (ListObj *)(uintptr_t)args[0];
  for (size_t i = 0; i < l->len; i++) {
    Value arg = l->items[i];
    rt_call(args[1], &arg, 1);
  }
  return PYREL_NONE;
}

static Value bi_ffi_open(int argc, Value *args) {
  if (argc != 1) rt_fatal("ffi_open() takes exactly one path");
  StringObj *s = utf8_arg(args[0], "ffi_open");
  char err[256];
  void *h = pyrel_ffi_open(s->data, err, sizeof(err));
  if (!h) rt_fatal("ffi_open(): %s", pyrel_ffi_error());
  return ffi_lib_value(h);
}

static Value bi_ffi_libc(int argc, Value *args) {
  (void)args;
  if (argc) rt_fatal("ffi_libc() takes no arguments");
  char err[256];
  void *h = pyrel_ffi_libc(err, sizeof(err));
  if (!h) rt_fatal("ffi_libc(): %s", pyrel_ffi_error());
  return ffi_lib_value(h);
}

static Value bi_ffi_sym(int argc, Value *args) {
  if (argc != 2) rt_fatal("ffi_sym() takes a library and a symbol name");
  FfiLibObj *lib = ffi_lib_arg(args[0]);
  StringObj *name = utf8_arg(args[1], "ffi_sym");
  void *proc = pyrel_ffi_sym(lib->handle, name->data);
  if (!proc) rt_fatal("ffi_sym(): %s", pyrel_ffi_error());
  FfiFuncObj *o = (FfiFuncObj *)alloc_obj(sizeof(*o), OBJ_FFI_FUNC);
  o->proc = proc;
  return (Value)(uintptr_t)o;
}

static int ffi_word(Value v, uint64_t *out) {
  if (V_IS_INT(v)) {
    *out = (uint64_t)(int64_t)V_INT(v);
    return 1;
  }
  if (V_IS_BOOL(v)) {
    *out = (uint64_t)(v == PYREL_TRUE);
    return 1;
  }
  if (V_IS_OBJ(v)) {
    Obj *o = rt_check_obj(v, "ffi_call");
    if (o->type == OBJ_STRING) {
      *out = (uint64_t)(uintptr_t)((StringObj *)o)->data;
      return 1;
    }
  }
  return 0;
}

static Value ffi_do_call(int argc, Value *args, const char *fn, int narrow) {
  if (argc != 2) rt_fatal("%s() takes a function handle and a list of arguments", fn);
  FfiFuncObj *f = ffi_func_arg(args[0], fn);
  if (!V_IS_OBJ(args[1]) || ((Obj *)(uintptr_t)args[1])->type != OBJ_LIST)
    rt_fatal("%s() expects a list of arguments", fn);
  ListObj *l = (ListObj *)(uintptr_t)args[1];
  if (l->len > 6) rt_fatal("%s() supports at most six arguments", fn);
  uint64_t words[6] = {0, 0, 0, 0, 0, 0};
  for (size_t i = 0; i < l->len; i++) {
    if (!ffi_word(l->items[i], &words[i]))
      rt_fatal("%s() accepts only integers, booleans and strings", fn);
  }
  uint64_t raw = pyrel_ffi_call(f->proc, words, (int)l->len);
  if (narrow) return V_FROM_INT((int64_t)(int32_t)(uint32_t)raw);
  return V_FROM_INT((int64_t)raw);
}

static Value bi_ffi_call(int argc, Value *args) {
  return ffi_do_call(argc, args, "ffi_call", 1);
}

static Value bi_ffi_call64(int argc, Value *args) {
  return ffi_do_call(argc, args, "ffi_call64", 0);
}

static Value make_result(int is_err, Value value) {
  ResultObj *o = (ResultObj *)alloc_obj(sizeof(*o), OBJ_RESULT);
  o->is_err = is_err;
  o->value = value;
  return (Value)(uintptr_t)o;
}

static ResultObj *result_arg(Value v, const char *fn) {
  if (!V_IS_OBJ(v)) rt_fatal("%s() expects a Result", fn);
  Obj *o = rt_check_obj(v, fn);
  if (!o || o->type != OBJ_RESULT) rt_fatal("%s() expects a Result", fn);
  return (ResultObj *)o;
}

static Value bi_ok(int argc, Value *args) {
  if (argc > 1) rt_fatal("ok() takes at most one argument");
  return make_result(0, argc ? args[0] : PYREL_NONE);
}

static Value bi_err(int argc, Value *args) {
  if (argc > 1) rt_fatal("err() takes at most one argument");
  return make_result(1, argc ? args[0] : PYREL_NONE);
}

static Value bi_is_ok(int argc, Value *args) {
  if (argc != 1) rt_fatal("is_ok() takes exactly one argument");
  return result_arg(args[0], "is_ok")->is_err ? PYREL_FALSE : PYREL_TRUE;
}

static Value bi_is_err(int argc, Value *args) {
  if (argc != 1) rt_fatal("is_err() takes exactly one argument");
  return result_arg(args[0], "is_err")->is_err ? PYREL_TRUE : PYREL_FALSE;
}

static Value bi_unwrap(int argc, Value *args) {
  if (argc != 1) rt_fatal("unwrap() takes exactly one argument");
  ResultObj *r = result_arg(args[0], "unwrap");
  if (r->is_err) {
    char *s = rt_to_cstr(r->value);
    rt_fatal("unwrap() called on an error: %s", s);
  }
  return r->value;
}

static Value bi_unwrap_err(int argc, Value *args) {
  if (argc != 1) rt_fatal("unwrap_err() takes exactly one argument");
  ResultObj *r = result_arg(args[0], "unwrap_err");
  if (!r->is_err) rt_fatal("unwrap_err() called on an ok value");
  return r->value;
}

static Value bi_super(int argc, Value *args) {
  if (argc != 2) rt_fatal("super() takes an instance and an attribute name");
  StringObj *name = utf8_arg(args[1], "super");
  return rt_super(args[0], name->data);
}

static Value bi_isinstance(int argc, Value *args) {
  if (argc != 2) rt_fatal("isinstance() takes an object and a class");
  return rt_isinstance(args[0], args[1]);
}

Value rt_import(Value name) {
  return bi_import(1, &name);
}

void rt_install_builtins(void) {
  rt_global_set("print", rt_builtin("print", bi_print));
  rt_global_set("puts", rt_builtin("puts", bi_print));
  rt_global_set("input", rt_builtin("input", bi_input));
  rt_global_set("len", rt_builtin("len", bi_len));
  rt_global_set("utf8_valid", rt_builtin("utf8_valid", bi_utf8_valid));
  rt_global_set("utf8_len", rt_builtin("utf8_len", bi_utf8_len));
  rt_global_set("utf8_byte_len", rt_builtin("utf8_byte_len", bi_utf8_byte_len));
  rt_global_set("utf8_at", rt_builtin("utf8_at", bi_utf8_at));
  rt_global_set("utf8_slice", rt_builtin("utf8_slice", bi_utf8_slice));
  rt_global_set("utf8_from_bytes", rt_builtin("utf8_from_bytes", bi_utf8_from_bytes));
  rt_global_set("ffi_open", rt_builtin("ffi_open", bi_ffi_open));
  rt_global_set("ffi_libc", rt_builtin("ffi_libc", bi_ffi_libc));
  rt_global_set("ffi_sym", rt_builtin("ffi_sym", bi_ffi_sym));
  rt_global_set("ffi_call", rt_builtin("ffi_call", bi_ffi_call));
  rt_global_set("ffi_call64", rt_builtin("ffi_call64", bi_ffi_call64));
  rt_global_set("ok", rt_builtin("ok", bi_ok));
  rt_global_set("err", rt_builtin("err", bi_err));
  rt_global_set("is_ok", rt_builtin("is_ok", bi_is_ok));
  rt_global_set("is_err", rt_builtin("is_err", bi_is_err));
  rt_global_set("unwrap", rt_builtin("unwrap", bi_unwrap));
  rt_global_set("unwrap_err", rt_builtin("unwrap_err", bi_unwrap_err));
  rt_global_set("super", rt_builtin("super", bi_super));
  rt_global_set("isinstance", rt_builtin("isinstance", bi_isinstance));
  rt_global_set("ord", rt_builtin("ord", bi_ord));
  rt_global_set("chr", rt_builtin("chr", bi_chr));
  rt_global_set("range", rt_builtin("range", bi_range));
  rt_global_set("str", rt_builtin("str", bi_str));
  rt_global_set("int", rt_builtin("int", bi_int));
  rt_global_set("float", rt_builtin("float", bi_float));
  rt_global_set("bool", rt_builtin("bool", bi_bool));
  rt_global_set("select", rt_builtin("select", bi_select));
  rt_global_set("type", rt_builtin("type", bi_type));
  rt_global_set("abs", rt_builtin("abs", bi_abs));
  rt_global_set("min", rt_builtin("min", bi_min));
  rt_global_set("max", rt_builtin("max", bi_max));
  rt_global_set("sum", rt_builtin("sum", bi_sum));
  rt_global_set("assert", rt_builtin("assert", bi_assert));
  rt_global_set("enumerate", rt_builtin("enumerate", bi_enumerate));
  rt_global_set("zip", rt_builtin("zip", bi_zip));
  rt_global_set("sorted", rt_builtin("sorted", bi_sorted));
  rt_global_set("reversed", rt_builtin("reversed", bi_reversed));
  rt_global_set("join", rt_builtin("join", bi_join_fn));
  rt_global_set("split", rt_builtin("split", bi_split));
  rt_global_set("format", rt_builtin("format", bi_format));
  rt_global_set("rand", rt_builtin("rand", bi_rand));
  rt_global_set("seed", rt_builtin("seed", bi_seed));
  rt_global_set("exp", rt_builtin("exp", bi_exp));
  rt_global_set("log", rt_builtin("log", bi_log));
  rt_global_set("sqrt", rt_builtin("sqrt", bi_sqrt));
  rt_global_set("keys", rt_builtin("keys", bi_keys));
  rt_global_set("values", rt_builtin("values", bi_values));
  rt_global_set("get", rt_builtin("get", bi_get));
  rt_global_set("delete", rt_builtin("delete", bi_delete));
  rt_global_set("read_file", rt_builtin("read_file", bi_read_file));
  rt_global_set("write_file", rt_builtin("write_file", bi_write_file));
  rt_global_set("append_file", rt_builtin("append_file", bi_append_file));
  rt_global_set("file_exists", rt_builtin("file_exists", bi_file_exists));
  rt_global_set("buffer", rt_builtin("buffer", bi_buffer));
  rt_global_set("bytes", rt_builtin("bytes", bi_bytes));
  rt_global_set("frombytes", rt_builtin("frombytes", bi_frombytes));
  rt_global_set("map", rt_builtin("map", bi_map));
  rt_global_set("filter", rt_builtin("filter", bi_filter));
  rt_global_set("reduce", rt_builtin("reduce", bi_reduce));
  rt_global_set("True", PYREL_TRUE);
  rt_global_set("False", PYREL_FALSE);
  rt_global_set("None", PYREL_NONE);
  (void)bi_import;
  rt_global_set("__import__", rt_builtin("__import__", bi_import));
  rt_global_set("__import_star__", rt_builtin("__import_star__", bi_import_star));
}

typedef struct {
  uint64_t hash;
  int64_t fn;
  int64_t args[4];
  int64_t value;
} MemoSlot;

static MemoSlot *g_memo;
static size_t g_memo_cap;
static size_t g_memo_used;

#define MEMO_MAX_CAP ((size_t)1 << 20)

static uint64_t memo_hash(int64_t fn, int nargs, const int64_t *args) {
  uint64_t h = 0xcbf29ce484222325ull;
  h = (h ^ (uint64_t)fn) * 0x100000001b3ull;
  h = (h ^ (uint64_t)nargs) * 0x100000001b3ull;
  for (int i = 0; i < nargs; i++) h = (h ^ (uint64_t)args[i]) * 0x100000001b3ull;
  h ^= h >> 33;
  h *= 0xff51afd7ed558ccdull;
  h ^= h >> 33;
  return h ? h : 1;
}

static int memo_grow(void) {
  size_t cap = g_memo_cap ? g_memo_cap * 2 : 256;
  if (cap > MEMO_MAX_CAP) return 0;
  MemoSlot *tab = xcalloc(cap, sizeof(MemoSlot));
  if (g_memo) {
    for (size_t i = 0; i < g_memo_cap; i++) {
      MemoSlot *s = &g_memo[i];
      if (!s->hash) continue;
      size_t j = (size_t)s->hash & (cap - 1);
      while (tab[j].hash) j = (j + 1) & (cap - 1);
      tab[j] = *s;
    }
    free(g_memo);
  }
  g_memo = tab;
  g_memo_cap = cap;
  return 1;
}

int rt_memo_hit(int64_t fn, int nargs, int64_t *args, int64_t *out) {
  if (!g_memo_cap || nargs < 0 || nargs > 4) return 0;
  uint64_t h = memo_hash(fn, nargs, args);
  size_t mask = g_memo_cap - 1;
  size_t i = (size_t)h & mask;
  for (size_t probe = 0; probe < g_memo_cap; probe++) {
    MemoSlot *s = &g_memo[i];
    if (!s->hash) return 0;
    if (s->hash == h && s->fn == fn && !memcmp(s->args, args, sizeof(int64_t) * (size_t)nargs)) {
      *out = s->value;
      return 1;
    }
    i = (i + 1) & mask;
  }
  return 0;
}

void rt_memo_put(int64_t fn, int nargs, int64_t *args, int64_t value) {
  if (nargs < 0 || nargs > 4) return;
  if (g_memo_used * 10 >= g_memo_cap * 7) {
    if (!memo_grow()) return;
  }
  uint64_t h = memo_hash(fn, nargs, args);
  size_t mask = g_memo_cap - 1;
  size_t i = (size_t)h & mask;
  for (size_t probe = 0; probe < g_memo_cap; probe++) {
    MemoSlot *s = &g_memo[i];
    if (!s->hash) {
      s->hash = h;
      s->fn = fn;
      memset(s->args, 0, sizeof(s->args));
      memcpy(s->args, args, sizeof(int64_t) * (size_t)nargs);
      s->value = value;
      g_memo_used++;
      return;
    }
    if (s->hash == h && s->fn == fn && !memcmp(s->args, args, sizeof(int64_t) * (size_t)nargs)) {
      s->value = value;
      return;
    }
    i = (i + 1) & mask;
  }
}

Value rt_call(Value fn, Value *args, int n) {
  if (V_IS_OBJ(fn)) {
    Obj *o = rt_check_obj(fn, "call");
    if (o->type == OBJ_VMFUNC && g_vm_call) {
      VMFuncObj *vf = (VMFuncObj *)o;
      if (n != vf->arity)
        rt_fatal("%s() expects %d arguments, got %d", vf->name, vf->arity, n);
      return g_vm_call(fn, args, n);
    }
    if (o->type == OBJ_BUILTIN) return ((BuiltinObj *)o)->fn(n, args);
    if (o->type == OBJ_FUNC) {
      FuncObj *f = (FuncObj *)o;
      if (n != f->arity)
        rt_fatal("%s() expects %d arguments, got %d", f->name, f->arity, n);
      if (f->native) {
        rt_enter_call();
        rt_trace_push(f->name, rt_source_path(), 0);
        Value r = ((Value (*)(Value *))f->native)(args);
        rt_trace_pop();
        rt_leave_call();
        return r;
      }
      if (f->ast && g_interp_call) return g_interp_call(fn, args, n);
      rt_fatal("function has no implementation");
    }
    if (o->type == OBJ_METHOD) {
      MethodObj *m = (MethodObj *)o;
      Value *full = xmalloc((size_t)(n + 1) * sizeof(Value));
      full[0] = m->self;
      for (int i = 0; i < n; i++) full[i + 1] = args[i];
      Value r = rt_call(m->fn, full, n + 1);
      free(full);
      return r;
    }
    if (o->type == OBJ_CLASS) {
      ClassObj *c = (ClassObj *)o;
      Value inst = rt_instance(c);
      Value *init = class_find(c, "__init__");
      if (init) rt_call(rt_method(inst, *init), args, n);
      return inst;
    }
  }
  rt_fatal("object is not callable");
  return PYREL_NONE;
}

Value rt_getattr(Value obj, const char *name) {
  Obj *o = rt_check_obj(obj, "attribute");
  if (o->type == OBJ_INSTANCE) {
    InstanceObj *in = (InstanceObj *)o;
    Value *v = map_find(&in->fields, name);
    if (!v) v = class_find(in->cls, name);
    if (!v) rt_fatal("'%s' object has no attribute '%s'", in->cls->name, name);
    ObjType t = V_IS_OBJ(*v) ? ((Obj *)(uintptr_t)*v)->type : OBJ_STRING;
    if (t == OBJ_FUNC || t == OBJ_VMFUNC) return rt_method(obj, *v);
    return *v;
  }
  if (o->type == OBJ_CLASS) {
    Value *v = class_find((ClassObj *)o, name);
    if (!v) rt_fatal("class has no attribute '%s'", name);
    return *v;
  }
  if (o->type == OBJ_MODULE) {
    Value *v = map_find(&((ModuleObj *)o)->attrs, name);
    if (!v) rt_fatal("module '%s' has no attribute '%s'", ((ModuleObj *)o)->name, name);
    return *v;
  }
  if (o->type == OBJ_LIST) {
    if (!strcmp(name, "each")) return rt_method(obj, rt_builtin("each", bi_list_each));
    if (!strcmp(name, "append")) {
      ListObj *l = (ListObj *)o;
      if (!l->append_m) l->append_m = rt_method(obj, rt_builtin("append", bi_append));
      return l->append_m;
    }
    if (!strcmp(name, "pop")) return rt_method(obj, rt_builtin("pop", bi_pop));
    if (!strcmp(name, "clear")) return rt_method(obj, rt_builtin("clear", bi_clear));
    if (!strcmp(name, "reverse")) return rt_method(obj, rt_builtin("reverse", bi_reverse));
    if (!strcmp(name, "where")) return rt_method(obj, rt_builtin("where", bi_list_where));
    if (!strcmp(name, "select")) return rt_method(obj, rt_builtin("select", bi_list_select));
    if (!strcmp(name, "orderby")) return rt_method(obj, rt_builtin("orderby", bi_list_orderby));
    if (!strcmp(name, "first")) return rt_method(obj, rt_builtin("first", bi_list_first));
    if (!strcmp(name, "last")) return rt_method(obj, rt_builtin("last", bi_list_last));
    if (!strcmp(name, "count")) return rt_method(obj, rt_builtin("count", bi_list_count));
    if (!strcmp(name, "any")) return rt_method(obj, rt_builtin("any", bi_list_any));
    if (!strcmp(name, "all")) return rt_method(obj, rt_builtin("all", bi_list_all));
  }
  if (o->type == OBJ_STRING) {
    if (!strcmp(name, "upper")) return rt_method(obj, rt_builtin("upper", bi_upper));
    if (!strcmp(name, "lower")) return rt_method(obj, rt_builtin("lower", bi_lower));
    if (!strcmp(name, "strip")) return rt_method(obj, rt_builtin("strip", bi_strip));
    if (!strcmp(name, "join")) return rt_method(obj, rt_builtin("join", bi_join));
    if (!strcmp(name, "split")) return rt_method(obj, rt_builtin("split", bi_split));
  }
  rt_fatal("object has no attribute '%s'", name);
  return PYREL_NONE;
}

void rt_setattr(Value obj, const char *name, Value v) {
  Obj *o = rt_check_obj(obj, "attribute assignment");
  if (o->type == OBJ_INSTANCE) {
    map_put(&((InstanceObj *)o)->fields, name, v);
    return;
  }
  if (o->type == OBJ_CLASS) {
    map_put(&((ClassObj *)o)->attrs, name, v);
    return;
  }
  if (o->type == OBJ_MODULE) {
    map_put(&((ModuleObj *)o)->attrs, name, v);
    return;
  }
  rt_fatal("object does not support attribute assignment");
}

Value rt_string_make_of(const char *a, size_t na, const char *b, size_t nb) {
  char *buf = xmalloc(na + nb + 1);
  memcpy(buf, a, na);
  memcpy(buf + na, b, nb);
  buf[na + nb] = 0;
  Value v = rt_string_make(buf, na + nb);
  free(buf);
  return v;
}
