#include "regions.h"
#include "safe.h"

#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
static unsigned long pyrel_tid(void) { return (unsigned long)GetCurrentThreadId(); }
#else
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>
static unsigned long pyrel_tid(void) { return (unsigned long)pthread_self(); }
#endif

/* Every value the runtime hands out lives in one contiguous reservation.
   Reserving address space costs nothing: pages are committed only as the bump
   pointer walks over them, so an idle interpreter owns a handful of 64 KiB
   chunks instead of a static 768 MB image section. */
#define PYREL_RESERVE_BYTES ((size_t)8 << 30)
#define PYREL_RESERVE_MIN ((size_t)64 << 20)
#define PYREL_COMMIT_BLOCK ((size_t)64 << 10)
#define PYREL_GRAB ((size_t)16 << 10)
#define PYREL_SLOTS 96
#define PYREL_PROBE 8

typedef struct {
  _Atomic unsigned long owner;
  unsigned char *cur;
  unsigned char *end;
} PyrelSlot;

static unsigned char *g_base;
static size_t g_reserved;
static _Atomic size_t g_top;
static _Atomic size_t g_committed;
static PyrelSlot g_slots[PYREL_SLOTS];
static char g_commit_lock;
static char g_open_lock;

static void die(const char *what) {
  fprintf(stderr, "pyrel: %s\n", what);
  exit(1);
}

static int region_open(void) {
  if (g_base) return 1;
  while (__atomic_test_and_set(&g_open_lock, __ATOMIC_ACQUIRE)) {}
  if (g_base) {
    __atomic_clear(&g_open_lock, __ATOMIC_RELEASE);
    return 1;
  }
  size_t want = PYREL_RESERVE_BYTES;
  for (;;) {
#ifdef _WIN32
    g_base = (unsigned char *)VirtualAlloc(NULL, want, MEM_RESERVE, PAGE_NOACCESS);
#else
    void *p = mmap(NULL, want, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    g_base = (p == MAP_FAILED) ? NULL : (unsigned char *)p;
#endif
    if (g_base) {
      g_reserved = want;
      break;
    }
    if (want <= PYREL_RESERVE_MIN) break;
    want >>= 1;
  }
  __atomic_clear(&g_open_lock, __ATOMIC_RELEASE);
  return g_base != NULL;
}

/* Pages become real only when the bump pointer is about to land on them.
   Publishing through g_committed (release) rather than g_top lets pyrel_owns
   prove a pointer is backed by memory this process actually owns. */
static void commit_to(size_t end) {
  if (end <= atomic_load_explicit(&g_committed, memory_order_acquire)) return;
  while (__atomic_test_and_set(&g_commit_lock, __ATOMIC_ACQUIRE)) {}
  size_t have = atomic_load_explicit(&g_committed, memory_order_relaxed);
  if (end > have) {
    size_t target = (end + PYREL_COMMIT_BLOCK - 1) & ~(PYREL_COMMIT_BLOCK - 1);
    if (target > g_reserved) target = g_reserved;
    if (target > have) {
#ifdef _WIN32
      if (!VirtualAlloc(g_base + have, target - have, MEM_COMMIT, PAGE_READWRITE))
        die("cannot commit object pages");
#else
      if (mprotect(g_base + have, target - have, PROT_READ | PROT_WRITE) != 0)
        die("cannot commit object pages");
#endif
      atomic_store_explicit(&g_committed, target, memory_order_release);
    }
  }
  __atomic_clear(&g_commit_lock, __ATOMIC_RELEASE);
}

/* A thread keeps a private bump window so the hot path never touches an atomic.
   The window is claimed once by thread id; TLS would be cheaper but a native
   image built by pylink carries an empty TLS directory, so the registry stays
   explicit. */
static PyrelSlot *slot_self(void) {
  unsigned long tid = pyrel_tid();
  if (!tid) tid = 1;
  size_t start = (size_t)((tid * 2654435761u) >> 7) % PYREL_SLOTS;
  for (int k = 0; k < PYREL_PROBE; k++) {
    PyrelSlot *s = &g_slots[(start + k) % PYREL_SLOTS];
    unsigned long o = atomic_load_explicit(&s->owner, memory_order_relaxed);
    if (o == tid) return s;
    if (o == 0) {
      unsigned long expect = 0;
      if (atomic_compare_exchange_strong(&s->owner, &expect, tid)) return s;
      if (expect == tid) return s;
    }
  }
  return NULL;
}

static void *region_take(size_t want) {
  size_t off = atomic_fetch_add_explicit(&g_top, want, memory_order_relaxed);
  if (off > g_reserved || want > g_reserved - off) die("object region exhausted");
  commit_to(off + want);
  return g_base + off;
}

void *pyrel_alloc_raw(size_t n) {
  size_t want = 0;
  if (pyrel_size_ovf(n, 1, 15, &want)) die("allocation size overflow");
  want &= ~(size_t)15;
  if (want == 0) want = 16;
  if (!g_base && !region_open()) die("cannot reserve the object region");

  PyrelSlot *s = slot_self();
  if (s) {
    unsigned char *p = s->cur;
    if (p && (size_t)(s->end - p) >= want) {
      s->cur = p + want;
      return p;
    }
    size_t cap = want > PYREL_GRAB ? want : PYREL_GRAB;
    unsigned char *base = (unsigned char *)region_take(cap);
    s->cur = base + want;
    s->end = base + cap;
    return base;
  }
  return region_take(want);
}

void *pyrel_alloc(size_t n) {
  void *p = pyrel_alloc_raw(n);
  size_t want = (n + 15) & ~(size_t)15;
  memset(p, 0, want ? want : 16);
  return p;
}

char *pyrel_strdup(const char *s) {
  size_t n = strlen(s);
  char *p = (char *)pyrel_alloc_raw(n + 1);
  memcpy(p, s, n + 1);
  return p;
}

size_t pyrel_used(void) {
  return atomic_load_explicit(&g_top, memory_order_relaxed);
}

size_t pyrel_committed(void) {
  return atomic_load_explicit(&g_committed, memory_order_relaxed);
}

int pyrel_is_main_thread(void) {
  static unsigned long main_tid;
  if (!main_tid) main_tid = pyrel_tid();
  return pyrel_tid() == main_tid;
}

unsigned long pyrel_thread_id(void) {
  return pyrel_tid();
}

/* Two compares replace the linear scan over every block ever handed out: the
   reservation is contiguous, so anything inside the committed high-water mark
   is memory this arena owns. */
int pyrel_owns(const void *p, size_t n) {
  if (!p || !n) return 0;
  uintptr_t base = (uintptr_t)g_base;
  uintptr_t a = (uintptr_t)p;
  if (!base || a < base) return 0;
  size_t off = (size_t)(a - base);
  size_t hi = atomic_load_explicit(&g_committed, memory_order_acquire);
  if (off >= hi) return 0;
  if ((uintptr_t)n > (uintptr_t)(hi - off)) return 0;
  return 1;
}

void *pyrel_stack_new(size_t bytes, size_t commit) {
  bytes = (bytes + 4095) & ~(size_t)4095;
  if (commit > bytes) commit = bytes;
#ifdef _WIN32
  unsigned char *p = (unsigned char *)VirtualAlloc(NULL, bytes, MEM_RESERVE, PAGE_NOACCESS);
  if (!p) return NULL;
  if (!VirtualAlloc(p, commit, MEM_COMMIT, PAGE_READWRITE)) {
    VirtualFree(p, 0, MEM_RELEASE);
    return NULL;
  }
  return p;
#else
  void *p = mmap(NULL, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED) return NULL;
  if (mprotect(p, commit, PROT_READ | PROT_WRITE) != 0) {
    munmap(p, bytes);
    return NULL;
  }
  return p;
#endif
}

int pyrel_stack_more(void *base, size_t committed, size_t need) {
  if (need <= committed) return 1;
  size_t target = (need + PYREL_COMMIT_BLOCK - 1) & ~(PYREL_COMMIT_BLOCK - 1);
  if (target <= committed) return 1;
  unsigned char *p = (unsigned char *)base + committed;
#ifdef _WIN32
  return VirtualAlloc(p, target - committed, MEM_COMMIT, PAGE_READWRITE) != NULL;
#else
  return mprotect(p, target - committed, PROT_READ | PROT_WRITE) == 0;
#endif
}
