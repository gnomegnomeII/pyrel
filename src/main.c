#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "codegen.h"
#include "driver.h"
#include "analyze.h"
#include "format.h"
#include "http.h"
#include "interp.h"
#include "kasm.h"
#include "parser.h"
#include "resolver.h"
#include "runtime.h"
#include "vm.h"

#ifndef K_EXE_SUFFIX
#define K_EXE_SUFFIX ".exe"
#endif

#ifndef K_LIB
#define K_LIB ""
#endif

static void usage(void) {
  fputs("k language\n\n", stdout);
  fputs("usage:\n", stdout);
  fputs("  k run <file.k> [--backend=interp|vm|native]\n", stdout);
  fputs("  k build <file.k> [-o <output>]\n", stdout);
  fputs("  k emit <file.k> [-o <output.s>]\n", stdout);
  fputs("  k asm <file.s> [-o <output.obj|output.exe>]\n", stdout);
  fputs("  k test <file.k> [more.k ...]\n", stdout);
  fputs("  k repl\n", stdout);
  fputs("  k check <file.k>\n", stdout);
  fputs("  k ir <file.k>\n", stdout);
  fputs("  k fmt <file.k> [-o <output>]\n", stdout);
}

static char *output_name(const char *path, const char *suffix) {
  const char *dot = strrchr(path, '.');
  size_t n = dot ? (size_t)(dot - path) : strlen(path);
  char *out = xmalloc(n + strlen(suffix) + 1);
  memcpy(out, path, n);
  strcpy(out + n, suffix);
  return out;
}

static void command_repl(void) {
  char line[4096];
  fputs("k language REPL. Type exit to quit.\n", stdout);
  for (;;) {
    fputs("k> ", stdout);
    fflush(stdout);
    if (!fgets(line, sizeof(line), stdin)) break;
    size_t n = strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    if (!strcmp(line, "exit") || !strcmp(line, "quit")) break;
    if (!n) continue;

    Arena arena;
    memset(&arena, 0, sizeof(arena));
    Parser parser;
    Program *program = NULL;
    if (!parse(&parser, line, &arena, &program)) {
      parser_report(&parser, "<repl>");
      continue;
    }
    resolve_program(program);
    interp_program(program);
  }
}

static int command_test(int argc, char **argv) {
  int failures = 0;
  for (int i = 2; i < argc; i++) {
    printf("test %s: ", argv[i]);
    fflush(stdout);
    Arena arena;
    memset(&arena, 0, sizeof(arena));
    Program *program = NULL;
    if (!K_load(argv[i], &arena, &program)) {
      failures++;
      continue;
    }
    interp_program(program);
    if (!K_run_native(program)) failures++;
    else fputs("ok\n", stdout);
  }
  return failures ? 1 : 0;
}

int main(int argc, char **argv) {
  if (K_LIB[0]) K_set_runtime_lib(K_LIB);
  if (argc < 2) {
    usage();
    return 0;
  }
  const char *cmd = argv[1];
  if (!strcmp(cmd, "--help") || !strcmp(cmd, "-h")) {
    usage();
    return 0;
  }

  vm_init();
  K_set_args(argc, argv);
  K_install_import();
  http_install();
  json_install();
  os_install();
  regex_install();
  csv_install();
  hash_install();
  mathx_install();
  server_install();
  path_install();

  if (!strcmp(cmd, "repl")) {
    command_repl();
    return 0;
  }

  if (!strcmp(cmd, "test")) {
    return argc > 2 ? command_test(argc, argv) : 1;
  }

  if (!strcmp(cmd, "asm")) {
    const char *src = NULL;
    const char *dst = NULL;
    for (int i = 2; i < argc; i++) {
      if (!strcmp(argv[i], "-o") && i + 1 < argc) dst = argv[++i];
      else if (!src) src = argv[i];
    }
    if (!src) {
      usage();
      return 1;
    }
    char *out = dst ? xstrdup(dst) : output_name(src, ".obj");
    char err[512];
    err[0] = 0;
    size_t olen = strlen(out);
    int want_exe = olen >= 4 && !strcmp(out + olen - 4, ".exe");
    int ok;
    if (want_exe) {
      unsigned char *obj = NULL;
      size_t obj_len = 0;
      FILE *f = fopen(src, "rb");
      if (!f) {
        fprintf(stderr, "kasm: cannot read %s\n", src);
        free(out);
        return 1;
      }
      fseek(f, 0, SEEK_END);
      long n = ftell(f);
      fseek(f, 0, SEEK_SET);
      char *text = xmalloc((size_t)n + 1);
      size_t got = fread(text, 1, (size_t)n, f);
      fclose(f);
      text[got] = 0;
      ok = kasm_assemble_buffer(text, &obj, &obj_len, err, sizeof(err));
      free(text);
      if (ok) {
        ok = K_link_object(obj, obj_len, out);
        kasm_free(obj);
      }
    } else {
      ok = kasm_assemble_file(src, out, err, sizeof(err));
    }
    if (!ok) {
      if (err[0]) fprintf(stderr, "kasm: %s\n", err);
      free(out);
      return 1;
    }
    free(out);
    return 0;
  }

  const char *path = NULL;
  const char *out = NULL;
  int backend = 0;
  for (int i = 2; i < argc; i++) {
    if (!strcmp(argv[i], "--backend=interp")) backend = 1;
    else if (!strcmp(argv[i], "--backend=vm")) backend = 2;
    else if (!strcmp(argv[i], "--backend=native")) backend = 0;
    else if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
    else if (!path) path = argv[i];
  }
  if (!path) {
    usage();
    return 1;
  }

  Arena arena;
  memset(&arena, 0, sizeof(arena));
  Program *program = NULL;
  if (!K_load(path, &arena, &program)) return 1;

  if (!strcmp(cmd, "check")) {
    int warnings = analyze_program(program, path);
    fprintf(stderr, "%d warning(s)\n", warnings);
    return 0;
  }
  if (!strcmp(cmd, "fmt")) {
    char *text = fmt_program(program);
    if (out) {
      FILE *f = fopen(out, "wb");
      if (!f) {
        fprintf(stderr, "k: cannot write '%s'\n", out);
        free(text);
        return 1;
      }
      fputs(text, f);
      fclose(f);
    } else {
      fputs(text, stdout);
    }
    free(text);
    return 0;
  }
  if (!strcmp(cmd, "ir")) {
    char *text = cg_ir_dump(program);
    fputs(text, stdout);
    free(text);
    return 0;
  }
  if (!strcmp(cmd, "emit")) {
    if (!out) out = output_name(path, ".s");
    return K_emit_asm(program, out) ? 0 : 1;
  }
  if (!strcmp(cmd, "build")) {
    if (!out) out = output_name(path, K_EXE_SUFFIX);
    return K_build(program, out) ? 0 : 1;
  }
  if (!strcmp(cmd, "run")) {
    if (backend == 1) {
      interp_program(program);
      return 0;
    }
    if (backend == 2) {
      vm_program(program);
      return 0;
    }
    return K_run_native(program) ? 0 : 1;
  }

  usage();
  return 1;
}
