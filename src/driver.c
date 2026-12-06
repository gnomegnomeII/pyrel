#include "driver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <process.h>
static int run_argv(char **argv) {
  return (int)_spawnvp(_P_WAIT, argv[0], (const char *const *)argv);
}
#else
#include <sys/wait.h>
#include <unistd.h>
static int run_argv(char **argv) {
  pid_t pid = fork();
  if (pid == 0) {
    execvp(argv[0], argv);
    _exit(127);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
#endif

#include "codegen.h"
#include "driver.h"
#include "interp.h"
#include "pyasm.h"
#include "pylink.h"
#include "parser.h"
#include "resolver.h"
#include "runtime.h"
#include "util.h"

static const char *g_runtime_lib = NULL;
static char g_native_source[512] = "<source>";

void PYREL_set_runtime_lib(const char *path) {
  g_runtime_lib = path;
}

#ifndef PYREL_SRC_DIR
#define PYREL_SRC_DIR "src"
#endif

#ifndef PYREL_EXE_SUFFIX
#define PYREL_EXE_SUFFIX ".exe"
#endif

#ifndef PYREL_PROJECT_DIR
#define PYREL_PROJECT_DIR "."
#endif

static const char *PYREL_STUB_ASM =
  ".intel_syntax noprefix\n"
  ".code64\n"
  ".text\n"
  ".globl pyrel_entry\n"
  "pyrel_entry:\n"
  "push rbp\n"
  "mov rbp, rsp\n"
  "sub rsp, 96\n"
  "call vm_init\n"
  "lea rcx, [rip+pyrel_source_path]\n"
  "call rt_set_source_path\n"
  "call GetCommandLineA\n"
  "mov rcx, rax\n"
  "call PYREL_set_cmdline\n"
  "call PYREL_install_import\n"
  "call http_install\n"
  "call json_install\n"
  "call os_install\n"
  "call regex_install\n"
  "call csv_install\n"
  "call hash_install\n"
  "call mathx_install\n"
  "call server_install\n"
  "call path_install\n"
  "call parallel_install\n"
  "xor ecx, ecx\n"
  "call PYREL_main\n"
  /* Returning from the entry point skips the CRT exit path: no atexit hook
     runs and nothing flushes. Parallel workers parked in a condition-variable
     wait then deadlock the image teardown, so go through exit(). */
  "xor ecx, ecx\n"
  "call exit\n"
  "mov rsp, rbp\n"
  "pop rbp\n"
  "ret\n"
  ".globl ___chkstk_ms\n"
  "___chkstk_ms:\n"
  "push rcx\n"
  "push rax\n"
  "cmp rax, 0x1000\n"
  "lea rcx, [rsp+24]\n"
  "jb .Lstk_done\n"
  ".Lstk_probe:\n"
  "sub rcx, 0x1000\n"
  "or qword ptr [rcx], 0\n"
  "sub rax, 0x1000\n"
  "cmp rax, 0x1000\n"
  "ja .Lstk_probe\n"
  ".Lstk_done:\n"
  "sub rcx, rax\n"
  "or qword ptr [rcx], 0\n"
  "pop rax\n"
  "pop rcx\n"
  "ret\n";

static char *read_file(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
  long n = ftell(f);
  if (n < 0 || n > 268435456L || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
  char *buf = xmalloc((size_t)n + 1);
  size_t got = fread(buf, 1, (size_t)n, f);
  fclose(f);
  if (got != (size_t)n) { free(buf); return NULL; }
  buf[got] = 0;
  if (len) *len = got;
  return buf;
}

int PYREL_load(const char *path, Arena *a, Program **out) {
  char *src = read_file(path, NULL);
  if (!src) {
    fprintf(stderr, "pyrel: cannot read '%s'\n", path);
    return 0;
  }
  rt_set_source_path(path);
  snprintf(g_native_source, sizeof(g_native_source), "%s", path);
  Parser parser;
  if (!parse(&parser, src, a, out)) {
    parser_report(&parser, path);
    return 0;
  }
  resolve_program(*out);
  return 1;
}

int PYREL_emit_asm(Program *p, const char *path) {
  char *text = cg_generate(p);
  FILE *f = fopen(path, "wb");
  if (!f) {
    fprintf(stderr, "pyrel: cannot write '%s'\n", path);
    free(text);
    return 0;
  }
  fputs(text, f);
  fclose(f);
  free(text);
  return 1;
}

int PYREL_link_object(const unsigned char *obj, size_t obj_len, const char *outpath) {
  char err[512];
  err[0] = 0;
  unsigned char *stub = NULL;
  size_t stub_len = 0;
  Str stub_src;
  str_init(&stub_src);
  str_puts(&stub_src, ".section .rdata,\"dr\"\npyrel_source_path:\n");
  for (const unsigned char *p = (const unsigned char *)g_native_source; *p; p++) {
    char byte_line[32];
    snprintf(byte_line, sizeof(byte_line), ".byte %u\n", (unsigned)*p);
    str_puts(&stub_src, byte_line);
  }
  str_puts(&stub_src, ".byte 0\n");
  str_puts(&stub_src, PYREL_STUB_ASM);
  char *stub_text = str_take(&stub_src);
  if (!pyasm_assemble_buffer(stub_text, &stub, &stub_len, err, sizeof(err))) {
    fprintf(stderr, "pyrel: stub: %s\n", err);
    free(stub_text);
    return 0;
  }
  free(stub_text);

  PyrelObjInput in[2];
  in[0].data = stub;
  in[0].len = stub_len;
  in[1].data = obj;
  in[1].len = obj_len;

  int ok;
  if (g_runtime_lib) {
    ok = pylink_link_archive(in, 2, g_runtime_lib, outpath, err, sizeof(err));
  } else {
    ok = pylink_link(in, 2, outpath, err, sizeof(err));
  }
  if (!ok) fprintf(stderr, "pyrel: link: %s\n", err);
  pyasm_free(stub);
  return ok;
}

int PYREL_build(Program *p, const char *outpath) {
  char *text = cg_generate(p);
  if (!text) return 0;
  unsigned char *obj = NULL;
  size_t obj_len = 0;
  char err[512];
  err[0] = 0;
  if (!pyasm_assemble_buffer(text, &obj, &obj_len, err, sizeof(err))) {
    fprintf(stderr, "pyrel: assemble: %s\n", err);
    free(text);
    return 0;
  }
  free(text);
  int ok = PYREL_link_object(obj, obj_len, outpath);
  pyasm_free(obj);
  return ok;
}

static long current_pid(void) {
#ifdef _WIN32
  return (long)_getpid();
#else
  return (long)getpid();
#endif
}

static void remove_file(const char *path) {
  for (int i = 0; i < 20; i++) {
    if (!remove(path)) return;
#ifdef _WIN32
    Sleep(25);
#else
    usleep(25000);
#endif
  }
}

int PYREL_run_native(Program *p) {
  char *out = xstrfmt("pyrel_run_%ld%s", current_pid(), PYREL_EXE_SUFFIX);
  int built = PYREL_build(p, out);
  int code = 0;
  if (built) {
    char *args[] = {out, NULL};
    code = run_argv(args);
  }
  remove_file(out);
  free(out);
  if (!built) return 0;
  if (code < 0) {
    fprintf(stderr, "pyrel: program terminated abnormally (0x%08X)\n", (unsigned)code);
    return 0;
  }
  if (code != 0) {
    fprintf(stderr, "pyrel: program exited with status %d\n", code);
    return 0;
  }
  return 1;
}

static Map g_module_cache;

static int file_exists(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  fclose(f);
  return 1;
}

static char *find_module(const char *name) {
  char *local = xstrfmt("%s.pyl", name);
  if (file_exists(local)) return local;
  free(local);

  const char *home = getenv("PYREL_HOME");
  if (home) {
    char *installed = xstrfmt("%s/stdlib/%s.pyl", home, name);
    if (file_exists(installed)) return installed;
    free(installed);
  }
  char *stdlib = xstrfmt("%s/stdlib/%s.pyl", PYREL_PROJECT_DIR, name);
  if (file_exists(stdlib)) return stdlib;
  free(stdlib);

  const char *search = getenv("PYREL_PATH");
  if (search) {
#ifdef _WIN32
    const char sep = ';';
#else
    const char sep = ':';
#endif
    const char *p = search;
    while (*p) {
      const char *end = strchr(p, sep);
      size_t n = end ? (size_t)(end - p) : strlen(p);
      if (n) {
        char *dir = xstrndup(p, n);
        char *candidate = xstrfmt("%s/%s.pyl", dir, name);
        if (file_exists(candidate)) {
          free(dir);
          return candidate;
        }
        free(candidate);
        free(dir);
      }
      if (!end) break;
      p = end + 1;
    }
  }
  return NULL;
}

static Value import_module(const char *name) {
  Value *cached = map_find(&g_module_cache, name);
  if (cached) return *cached;

  char *path = find_module(name);
  if (!path) rt_fatal("cannot import module '%s'", name);
  Arena arena;
  memset(&arena, 0, sizeof(arena));
  Program *p = NULL;
  if (!PYREL_load(path, &arena, &p)) {
    free(path);
    rt_fatal("cannot load module '%s'", name);
  }
  free(path);
  interp_program(p);
  Value mod = rt_module(name);
  rt_module_adopt_globals(mod);
  map_put(&g_module_cache, name, mod);
  return mod;
}

void PYREL_install_import(void) {
  g_import_module = import_module;
}
