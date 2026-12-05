#include "ffi.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

static char g_err[256];

static void set_err(const char *s) {
  if (!s) s = "unknown dynamic-link error";
  snprintf(g_err, sizeof(g_err), "%s", s);
}

const char *pyrel_ffi_error(void) { return g_err; }

void *pyrel_ffi_open(const char *path, char *err, size_t errcap) {
  if (!path || !*path) {
    set_err("empty library path");
    if (err && errcap) snprintf(err, errcap, "%s", g_err);
    return NULL;
  }
#ifdef _WIN32
  HMODULE h = LoadLibraryA(path);
  if (!h) {
    snprintf(g_err, sizeof(g_err), "LoadLibraryA failed for %s", path);
    if (err && errcap) snprintf(err, errcap, "%s", g_err);
    return NULL;
  }
  return (void *)h;
#else
  void *h = dlopen(path, RTLD_LAZY);
  if (!h) {
    const char *d = dlerror();
    snprintf(g_err, sizeof(g_err), "%s", d ? d : "dlopen failed");
    if (err && errcap) snprintf(err, errcap, "%s", g_err);
    return NULL;
  }
  return h;
#endif
}

void *pyrel_ffi_libc(char *err, size_t errcap) {
#ifdef _WIN32
  const char *names[] = {"msvcrt.dll", "ucrtbase.dll"};
#elif defined(__APPLE__)
  const char *names[] = {"/usr/lib/libSystem.B.dylib", "libSystem.B.dylib"};
#else
  const char *names[] = {"libc.so.6", "libc.so"};
#endif
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    void *h = pyrel_ffi_open(names[i], err, errcap);
    if (h) return h;
  }
  return NULL;
}

void *pyrel_ffi_sym(void *lib, const char *name) {
  if (!lib || !name || !*name) {
    set_err("null library or symbol name");
    return NULL;
  }
#ifdef _WIN32
  FARPROC p = GetProcAddress((HMODULE)lib, name);
  if (!p) {
    snprintf(g_err, sizeof(g_err), "GetProcAddress failed for %s", name);
    return NULL;
  }
  return (void *)p;
#else
  dlerror();
  void *p = dlsym(lib, name);
  const char *d = dlerror();
  if (d || !p) {
    snprintf(g_err, sizeof(g_err), "%s", d ? d : "dlsym failed");
    return NULL;
  }
  return p;
#endif
}

/* The ABI passes the first six integer/pointer arguments in registers on both
   x64 conventions. Unused slots are zero, so calling a narrower function with
   six slots is harmless. Callees still have to match the declared types. */
uint64_t pyrel_ffi_call(void *proc, const uint64_t *args, int argc) {
  union {
    void *p;
    uint64_t (*f)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
  } fn;
  uint64_t a[6] = {0, 0, 0, 0, 0, 0};
  if (!proc) {
    set_err("null function pointer");
    return 0;
  }
  for (int i = 0; i < argc && i < 6; i++) a[i] = args[i];
  fn.p = proc;
  return fn.f(a[0], a[1], a[2], a[3], a[4], a[5]);
}
