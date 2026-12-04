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
#include "interp.h"
#include "parser.h"
#include "resolver.h"
#include "runtime.h"

static const char *g_runtime_lib = NULL;

void K_set_runtime_lib(const char *path) {
  g_runtime_lib = path;
}

#ifndef K_CC
#define K_CC "gcc"
#endif

#ifndef K_SRC_DIR
#define K_SRC_DIR "src"
#endif

#ifndef K_EXE_SUFFIX
#define K_EXE_SUFFIX ".exe"
#endif

#ifndef K_MACOS
#define K_MACOS 0
#endif

#ifndef K_PROJECT_DIR
#define K_PROJECT_DIR "."
#endif

static char *read_file(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *buf = xmalloc((size_t)n + 1);
  size_t got = fread(buf, 1, (size_t)n, f);
  fclose(f);
  buf[got] = 0;
  if (len) *len = got;
  return buf;
}

int K_load(const char *path, Arena *a, Program **out) {
  char *src = read_file(path, NULL);
  if (!src) {
    fprintf(stderr, "k: cannot read '%s'\n", path);
    return 0;
  }
  Parser parser;
  if (!parse(&parser, src, a, out)) {
    parser_report(&parser, path);
    return 0;
  }
  resolve_program(*out);
  return 1;
}

int K_emit_asm(Program *p, const char *path) {
  char *text = cg_generate(p);
  FILE *f = fopen(path, "wb");
  if (!f) {
    fprintf(stderr, "k: cannot write '%s'\n", path);
    free(text);
    return 0;
  }
  fputs(text, f);
  fclose(f);
  free(text);
  return 1;
}

static void write_main(const char *path) {
  FILE *f = fopen(path, "wb");
  if (!f) {
    fprintf(stderr, "k: cannot write '%s'\n", path);
    exit(1);
  }
  fputs("typedef unsigned long long Value;\n", f);
  fputs("extern void vm_init(void);\n", f);
  fputs("extern void K_install_import(void);\n", f);
  fputs("extern void K_set_args(int argc, char **argv);\n", f);
  fputs("extern void http_install(void);\n", f);
  fputs("extern void json_install(void);\n", f);
  fputs("extern void os_install(void);\n", f);
  fputs("extern void regex_install(void);\n", f);
  fputs("extern void csv_install(void);\n", f);
  fputs("extern void hash_install(void);\n", f);
  fputs("extern void mathx_install(void);\n", f);
  fputs("extern void server_install(void);\n", f);
  fputs("extern void path_install(void);\n", f);
  fputs("extern Value K_main(Value *args);\n", f);
  fputs("int main(int argc, char **argv) {\n", f);
  fputs("  vm_init();\n", f);
  fputs("  K_set_args(argc, argv);\n", f);
  fputs("  K_install_import();\n", f);
  fputs("  http_install();\n", f);
  fputs("  json_install();\n", f);
  fputs("  os_install();\n", f);
  fputs("  regex_install();\n", f);
  fputs("  csv_install();\n", f);
  fputs("  hash_install();\n", f);
  fputs("  mathx_install();\n", f);
  fputs("  server_install();\n", f);
  fputs("  path_install();\n", f);
  fputs("  (void)K_main(0);\n", f);
  fputs("  return 0;\n", f);
  fputs("}\n", f);
  fclose(f);
}

static char *with_suffix(const char *path, const char *suffix) {
  return xstrfmt("%s%s", path, suffix);
}

int K_build(Program *p, const char *outpath) {
  char *asmpath = with_suffix(outpath, ".s");
  char *mainpath = with_suffix(outpath, "_main.c");
  if (!K_emit_asm(p, asmpath)) {
    free(asmpath);
    free(mainpath);
    return 0;
  }
  write_main(mainpath);

  char *sources[64];
  int nsources = 0;
  if (!g_runtime_lib) {
    sources[nsources++] = xstrfmt("-I%s", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/runtime.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/regions.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/util.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/lexer.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/ast.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/parser.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/resolver.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/interp.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/codegen.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/vm.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/http.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/json.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/osmod.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/regex.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/csvmod.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/format.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/analyze.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/hashmod.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/mathx.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/server.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/pathmod.c", K_SRC_DIR);
    sources[nsources++] = xstrfmt("%s/driver.c", K_SRC_DIR);
  }

  char *argv[64];
  int k = 0;
  argv[k++] = K_CC;
  argv[k++] = "-O0";
#if K_MACOS
  argv[k++] = "-arch";
  argv[k++] = "x86_64";
#endif
  for (int i = 0; i < nsources; i++) argv[k++] = sources[i];
  argv[k++] = mainpath;
  argv[k++] = asmpath;
  if (g_runtime_lib) argv[k++] = (char *)g_runtime_lib;
  argv[k++] = "-lm";
#ifdef _WIN32
  argv[k++] = "-lws2_32";
#endif
  argv[k++] = "-o";
  argv[k++] = (char *)outpath;
  argv[k] = NULL;

  int code = run_argv(argv);
  if (code != 0) fprintf(stderr, "k: assembler/linker failed (%d)\n", code);

  for (int i = 0; i < nsources; i++) free(sources[i]);
  free(asmpath);
  free(mainpath);
  return code == 0;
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

int K_run_native(Program *p) {
  char *out = xstrfmt("K_run_%ld%s", current_pid(), K_EXE_SUFFIX);
  char *asmpath = with_suffix(out, ".s");
  char *mainpath = with_suffix(out, "_main.c");
  int built = K_build(p, out);
  int code = 0;
  if (built) {
    char *args[] = {out, NULL};
    code = run_argv(args);
  }
  remove_file(out);
  remove_file(asmpath);
  remove_file(mainpath);
  free(asmpath);
  free(mainpath);
  free(out);
  if (!built) return 0;
  if (code < 0) {
    fprintf(stderr, "k: program terminated abnormally (0x%08X)\n", (unsigned)code);
    return 0;
  }
  if (code != 0) {
    fprintf(stderr, "k: program exited with status %d\n", code);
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
  char *local = xstrfmt("%s.k", name);
  if (file_exists(local)) return local;
  free(local);

  const char *home = getenv("K_HOME");
  if (home) {
    char *installed = xstrfmt("%s/stdlib/%s.k", home, name);
    if (file_exists(installed)) return installed;
    free(installed);
  }
  char *stdlib = xstrfmt("%s/stdlib/%s.k", K_PROJECT_DIR, name);
  if (file_exists(stdlib)) return stdlib;
  free(stdlib);

  const char *search = getenv("K_PATH");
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
        char *candidate = xstrfmt("%s/%s.k", dir, name);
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
  if (!K_load(path, &arena, &p)) {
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

void K_install_import(void) {
  g_import_module = import_module;
}
