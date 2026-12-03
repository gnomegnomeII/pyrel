#include "k.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "analyze.h"
#include "driver.h"
#include "format.h"
#include "http.h"
#include "interp.h"
#include "parser.h"
#include "resolver.h"
#include "runtime.h"
#include "vm.h"
#include "csvmod.h"
#include "hashmod.h"
#include "json.h"
#include "mathx.h"
#include "regex.h"
#include "server.h"

struct KRuntime {
  int ready;
};

static void install_all(void) {
  K_install_import();
  http_install();
  json_install();
  os_install();
  regex_install();
  csv_install();
  hash_install();
  mathx_install();
  server_install();
}

KRuntime *k_new(void) {
  vm_init();
  install_all();
  KRuntime *runtime = xcalloc(1, sizeof(KRuntime));
  runtime->ready = 1;
  return runtime;
}

int k_run_source(KRuntime *runtime, const char *source, const char *name) {
  if (!runtime || !runtime->ready || !source) return 0;
  Arena arena;
  memset(&arena, 0, sizeof(arena));
  Parser parser;
  Program *program = NULL;
  if (!parse(&parser, source, &arena, &program)) {
    parser_report(&parser, name ? name : "<embedded>");
    return 0;
  }
  resolve_program(program);
  interp_program(program);
  return 1;
}

int k_run_file(KRuntime *runtime, const char *path) {
  if (!runtime || !runtime->ready || !path) return 0;
  Arena arena;
  memset(&arena, 0, sizeof(arena));
  Program *program = NULL;
  if (!K_load(path, &arena, &program)) return 0;
  interp_program(program);
  return 1;
}

void k_free(KRuntime *runtime) {
  free(runtime);
}
