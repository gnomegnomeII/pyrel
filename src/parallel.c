#include "runtime.h"
#include "regions.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#define PJ_MAX_THREADS 64
#define PJ_CHUNK 64

typedef struct {
  Value fn;
  Value *items;
  Value *out;
  int n;
  int kind;
  Value init;
  int chunk;
  int nchunks;
  volatile long next;
} Job;

static Job *g_job;
static int g_nworkers;
static int g_want = -1;
static int g_active;
static unsigned g_gen;
static int g_ready;
static volatile int g_quit;
static int g_shutdown_hooked;

#ifdef _WIN32
static CRITICAL_SECTION g_lock;
static CONDITION_VARIABLE g_cv_go;
static CONDITION_VARIABLE g_cv_done;
static HANDLE g_threads[PJ_MAX_THREADS];
#else
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv_go = PTHREAD_COND_INITIALIZER;
static pthread_cond_t g_cv_done = PTHREAD_COND_INITIALIZER;
static pthread_t g_threads[PJ_MAX_THREADS];
#endif

static int pj_isint(Value v) { return (v & 3u) == 1u; }
static int pj_int(Value v) { return (int)(((int64_t)v) >> 2); }

static int pj_cpus(void) {
#ifdef _WIN32
  SYSTEM_INFO si;
  GetSystemInfo(&si);
  int n = (int)si.dwNumberOfProcessors;
#else
  int n = (int)sysconf(_SC_NPROCESSORS_ONLN);
#endif
  if (n < 1) n = 1;
  if (n > PJ_MAX_THREADS) n = PJ_MAX_THREADS;
  return n;
}

static void pj_lock(void) {
#ifdef _WIN32
  EnterCriticalSection(&g_lock);
#else
  pthread_mutex_lock(&g_lock);
#endif
}

static void pj_unlock(void) {
#ifdef _WIN32
  LeaveCriticalSection(&g_lock);
#else
  pthread_mutex_unlock(&g_lock);
#endif
}

static void pj_wait_go(void) {
#ifdef _WIN32
  SleepConditionVariableCS(&g_cv_go, &g_lock, INFINITE);
#else
  pthread_cond_wait(&g_cv_go, &g_lock);
#endif
}

static void pj_wake_all(void) {
#ifdef _WIN32
  WakeAllConditionVariable(&g_cv_go);
#else
  pthread_cond_broadcast(&g_cv_go);
#endif
}

static void pj_wake_done(void) {
#ifdef _WIN32
  WakeAllConditionVariable(&g_cv_done);
#else
  pthread_cond_broadcast(&g_cv_done);
#endif
}

static void pj_wait_done(void) {
#ifdef _WIN32
  SleepConditionVariableCS(&g_cv_done, &g_lock, INFINITE);
#else
  pthread_cond_wait(&g_cv_done, &g_lock);
#endif
}

static void pj_thread_init(void) {
  if (!g_vm) g_vm = (VM *)xcalloc(1, sizeof(VM));
}

static void pj_run_chunk(Job *j, int base, int end) {
  if (j->kind == 0) {
    for (int i = base; i < end; i++) {
      Value a = j->items[i];
      j->out[i] = rt_call(j->fn, &a, 1);
    }
    return;
  }
  if (j->kind == 1) {
    for (int i = base; i < end; i++) {
      Value a = j->items[i];
      Value r = rt_call(j->fn, &a, 1);
      j->out[i] = rt_truthy(r) ? V_FROM_INT(1) : V_FROM_INT(0);
    }
    return;
  }
  if (j->kind == 3) {
    for (int i = base; i < end; i++) {
      Value a = j->items[i];
      rt_call(j->fn, &a, 1);
    }
    return;
  }
  Value acc = j->items[base];
  for (int i = base + 1; i < end; i++) {
    Value pair[2];
    pair[0] = acc;
    pair[1] = j->items[i];
    acc = rt_call(j->fn, pair, 2);
  }
  j->out[base / j->chunk] = acc;
}

static void pj_drain(Job *j) {
  for (;;) {
    long c;
#ifdef _WIN32
    c = InterlockedIncrement(&j->next) - 1;
#else
    c = __atomic_add_fetch(&j->next, 1, __ATOMIC_SEQ_CST) - 1;
#endif
    if (c >= j->nchunks) return;
    int base = (int)c * j->chunk;
    int end = base + j->chunk;
    if (end > j->n) end = j->n;
    pj_run_chunk(j, base, end);
  }
}

#ifdef _WIN32
static DWORD WINAPI pj_worker(LPVOID arg) {
  unsigned seen = (unsigned)(uintptr_t)arg;
  pj_thread_init();
  for (;;) {
    pj_lock();
    while (g_gen == seen && !g_quit) pj_wait_go();
    if (g_quit) {
      pj_unlock();
      return 0;
    }
    seen = g_gen;
    Job *job = g_job;
    pj_unlock();
    if (job) pj_drain(job);
    pj_lock();
    g_active--;
    if (g_active == 0) pj_wake_done();
    pj_unlock();
  }
  return 0;
}
#else
static void *pj_worker(void *arg) {
  unsigned seen = (unsigned)(uintptr_t)arg;
  pj_thread_init();
  for (;;) {
    pj_lock();
    while (g_gen == seen && !g_quit) pj_wait_go();
    if (g_quit) {
      pj_unlock();
      return NULL;
    }
    seen = g_gen;
    Job *job = g_job;
    pj_unlock();
    if (job) pj_drain(job);
    pj_lock();
    g_active--;
    if (g_active == 0) pj_wake_done();
    pj_unlock();
  }
  return NULL;
}
#endif

static void pj_spawn(int n) {
  if (g_quit) return;
  if (n == g_nworkers) return;
  if (g_nworkers > 0) {
    g_nworkers = n;
    return;
  }
  g_nworkers = n;
  for (int i = 0; i < n; i++) {
#ifdef _WIN32
    g_threads[i] = CreateThread(NULL, 0, pj_worker, (LPVOID)(uintptr_t)g_gen, 0, NULL);
    if (!g_threads[i]) {
      g_nworkers = i;
      break;
    }
#else
    if (pthread_create(&g_threads[i], NULL, pj_worker, (void *)(uintptr_t)g_gen) != 0) {
      g_nworkers = i;
      break;
    }
#endif
  }
}

/* Worker threads are parked in a condition-variable wait, which keeps them
   inside the loader's thread bookkeeping. ExitProcess cannot finish tearing the
   image down while they sit there, so the process hangs on its last instruction.
   The pool is therefore woken and joined from an atexit hook, and pyrel_entry ends
   with exit() rather than a bare ret so the hook actually runs. */
static void pj_shutdown(void) {
  if (!g_ready || g_quit) return;
  pj_lock();
  g_quit = 1;
  pj_wake_all();
  pj_unlock();
  int n = g_nworkers;
  g_nworkers = 0;
  if (n <= 0) return;
#ifdef _WIN32
  if (WaitForMultipleObjects((DWORD)n, g_threads, TRUE, 5000) == WAIT_TIMEOUT) {
    for (int i = 0; i < n; i++)
      if (g_threads[i]) TerminateThread(g_threads[i], 0);
  }
  for (int i = 0; i < n; i++) {
    if (g_threads[i]) CloseHandle(g_threads[i]);
    g_threads[i] = NULL;
  }
#else
  for (int i = 0; i < n; i++) pthread_join(g_threads[i], NULL);
#endif
}

static void pj_setup(void) {
  if (g_ready) return;
#ifdef _WIN32
  InitializeCriticalSection(&g_lock);
  InitializeConditionVariable(&g_cv_go);
  InitializeConditionVariable(&g_cv_done);
#endif
  int want = g_want;
  if (want < 0) want = pj_cpus() - 1;
  if (want < 1) want = 0;
  if (want > PJ_MAX_THREADS) want = PJ_MAX_THREADS;
  pj_spawn(want);
  g_ready = 1;
  if (!g_shutdown_hooked) {
    g_shutdown_hooked = 1;
    atexit(pj_shutdown);
  }
}

static void pj_run(Job *j, int chunk) {
  pj_setup();
  if (chunk <= 0) {
    int threads = g_nworkers + 1;
    chunk = j->n / (threads * 4);
    if (chunk < 1) chunk = 1;
    if (chunk > PJ_CHUNK) chunk = PJ_CHUNK;
  }
  j->chunk = chunk;
  j->nchunks = (j->n + j->chunk - 1) / j->chunk;
  j->next = 0;
  if (g_nworkers == 0 || j->nchunks <= 1) {
    pj_drain(j);
    return;
  }
  pj_lock();
  g_job = j;
  g_active = g_nworkers;
  g_gen++;
  pj_wake_all();
  pj_unlock();
  pj_drain(j);
  pj_lock();
  while (g_active > 0) pj_wait_done();
  g_job = NULL;
  pj_unlock();
}

static Value *pj_collect(Value xs, int *out_n) {
  if (V_IS_OBJ(xs)) {
    Obj *o = (Obj *)(uintptr_t)xs;
    if (o->type == OBJ_LIST) {
      ListObj *l = (ListObj *)o;
      *out_n = (int)l->len;
      return l->items;
    }
  }
  int cap = 16;
  int n = 0;
  Value *items = (Value *)xmalloc(sizeof(Value) * (size_t)cap);
  Value it = rt_iter(xs);
  for (;;) {
    Value v = rt_iter_next(it);
    if (v == PYREL_NONE) break;
    if (n == cap) {
      cap *= 2;
      items = (Value *)xrealloc(items, sizeof(Value) * (size_t)cap);
    }
    items[n++] = v;
    if (n > 50000000) rt_fatal("parallel: sequence too large");
  }
  *out_n = n;
  return items;
}

static void pj_release(Value *items, Value xs) {
  if (V_IS_OBJ(xs) && ((Obj *)(uintptr_t)xs)->type == OBJ_LIST) return;
  free(items);
}

static Value bi_pmap(int argc, Value *args) {
  if (argc != 2) rt_fatal("parallel.map takes (fn, sequence)");
  int n = 0;
  Value *items = pj_collect(args[1], &n);
  if (n == 0) {
    pj_release(items, args[1]);
    return rt_list(NULL, 0);
  }
  Value *out = (Value *)xcalloc((size_t)n, sizeof(Value));
  Job j;
  memset(&j, 0, sizeof(j));
  j.fn = args[0];
  j.items = items;
  j.out = out;
  j.n = n;
  j.kind = 0;
  pj_run(&j, 0);
  Value r = rt_list(out, n);
  free(out);
  pj_release(items, args[1]);
  return r;
}

static Value bi_pfilter(int argc, Value *args) {
  if (argc != 2) rt_fatal("parallel.filter takes (fn, sequence)");
  int n = 0;
  Value *items = pj_collect(args[1], &n);
  if (n == 0) {
    pj_release(items, args[1]);
    return rt_list(NULL, 0);
  }
  Value *flags = (Value *)xcalloc((size_t)n, sizeof(Value));
  Job j;
  memset(&j, 0, sizeof(j));
  j.fn = args[0];
  j.items = items;
  j.out = flags;
  j.n = n;
  j.kind = 1;
  pj_run(&j, 0);
  int keep = 0;
  for (int i = 0; i < n; i++)
    if (pj_isint(flags[i]) && pj_int(flags[i])) keep++;
  Value *kept = (Value *)xcalloc((size_t)(keep ? keep : 1), sizeof(Value));
  int k = 0;
  for (int i = 0; i < n; i++)
    if (pj_isint(flags[i]) && pj_int(flags[i])) kept[k++] = items[i];
  Value r = rt_list(kept, k);
  free(kept);
  free(flags);
  pj_release(items, args[1]);
  return r;
}

static Value bi_pforeach(int argc, Value *args) {
  if (argc != 2) rt_fatal("parallel.for_each takes (fn, sequence)");
  int n = 0;
  Value *items = pj_collect(args[1], &n);
  if (n == 0) {
    pj_release(items, args[1]);
    return PYREL_NONE;
  }
  Value *out = (Value *)xcalloc((size_t)n, sizeof(Value));
  Job j;
  memset(&j, 0, sizeof(j));
  j.fn = args[0];
  j.items = items;
  j.out = out;
  j.n = n;
  j.kind = 3;
  pj_run(&j, 0);
  free(out);
  pj_release(items, args[1]);
  return PYREL_NONE;
}

static Value bi_preduce(int argc, Value *args) {
  if (argc < 2) rt_fatal("parallel.reduce takes (fn, sequence, initial)");
  int n = 0;
  Value *items = pj_collect(args[1], &n);
  if (n == 0) {
    pj_release(items, args[1]);
    if (argc > 2) return args[2];
    return PYREL_NONE;
  }
  int threads = g_ready && g_nworkers > 0 ? g_nworkers + 1 : 1;
  if (g_want >= 0) threads = g_want + 1;
  int chunk = n / (threads * 4);
  if (chunk < 1) chunk = 1;
  if (chunk > 8192) chunk = 8192;
  int nchunks = (n + chunk - 1) / chunk;
  Value *parts = (Value *)xcalloc((size_t)nchunks, sizeof(Value));
  Job j;
  memset(&j, 0, sizeof(j));
  j.fn = args[0];
  j.items = items;
  j.out = parts;
  j.n = n;
  j.kind = 2;
  pj_run(&j, chunk);
  Value acc = argc > 2 ? args[2] : parts[0];
  int start = argc > 2 ? 0 : 1;
  for (int i = start; i < nchunks; i++) {
    Value pair[2];
    pair[0] = acc;
    pair[1] = parts[i];
    acc = rt_call(args[0], pair, 2);
  }
  free(parts);
  pj_release(items, args[1]);
  return acc;
}

static Value bi_pworkers(int argc, Value *args) {
  (void)argc;
  (void)args;
  pj_setup();
  return V_FROM_INT(g_nworkers + 1);
}

static Value bi_pset_workers(int argc, Value *args) {
  if (argc != 1) rt_fatal("parallel.set_workers takes a count");
  if (!V_IS_INT(args[0])) rt_fatal("parallel.set_workers expects an integer");
  int n = pj_int(args[0]) - 1;
  if (n < 0) n = 0;
  if (n > PJ_MAX_THREADS) n = PJ_MAX_THREADS;
  if (g_ready && n != g_nworkers) rt_fatal("parallel.set_workers must run before the first job");
  g_want = n;
  return PYREL_NONE;
}

void parallel_install(void) {
  Value mod = rt_module("parallel");
  Map *a = &((ModuleObj *)(uintptr_t)mod)->attrs;
  map_put(a, "map", rt_builtin("map", bi_pmap));
  map_put(a, "filter", rt_builtin("filter", bi_pfilter));
  map_put(a, "for_each", rt_builtin("for_each", bi_pforeach));
  map_put(a, "reduce", rt_builtin("reduce", bi_preduce));
  map_put(a, "workers", rt_builtin("workers", bi_pworkers));
  map_put(a, "set_workers", rt_builtin("set_workers", bi_pset_workers));
  rt_register_module("parallel", mod);
}
