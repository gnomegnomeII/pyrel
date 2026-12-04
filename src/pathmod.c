#include "runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

static Value bi_path_join(int argc, Value *args) {
  if (argc < 1) rt_fatal("path_join() takes at least one part");
  Str out;
  str_init(&out);
  for (int i = 0; i < argc; i++) {
    char *part = rt_to_cstr(args[i]);
    if (i && out.len && out.data[out.len - 1] != '/' && out.data[out.len - 1] != '\\' &&
        part[0] != '/' && part[0] != '\\') {
      str_putc(&out, '/');
    }
    str_puts(&out, part);
    free(part);
  }
  Value r = rt_string_make(out.data, out.len);
  free(out.data);
  return r;
}

static int path_isdir(const char *path) {
#ifdef _WIN32
  DWORD attr = GetFileAttributesA(path);
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static Value bi_path_isdir(int argc, Value *args) {
  if (argc != 1) rt_fatal("path_isdir() takes a path");
  char *path = rt_to_cstr(args[0]);
  int ok = path_isdir(path);
  free(path);
  return ok ? PYREL_TRUE : PYREL_FALSE;
}

static Value bi_path_dirname(int argc, Value *args) {
  if (argc != 1) rt_fatal("path_dirname() takes a path");
  char *path = rt_to_cstr(args[0]);
  size_t n = strlen(path);
  size_t cut = n;
  for (size_t i = n; i > 0; i--) {
    if (path[i - 1] == '/' || path[i - 1] == '\\') {
      cut = i - 1;
      break;
    }
  }
  Value r = rt_string_make(path, cut);
  free(path);
  return r;
}

static Value bi_path_basename(int argc, Value *args) {
  if (argc != 1) rt_fatal("path_basename() takes a path");
  char *path = rt_to_cstr(args[0]);
  size_t n = strlen(path);
  size_t start = 0;
  for (size_t i = n; i > 0; i--) {
    if (path[i - 1] == '/' || path[i - 1] == '\\') {
      start = i;
      break;
    }
  }
  Value r = rt_string_make(path + start, n - start);
  free(path);
  return r;
}

static Value bi_path_extname(int argc, Value *args) {
  if (argc != 1) rt_fatal("path_extname() takes a path");
  char *path = rt_to_cstr(args[0]);
  size_t n = strlen(path);
  size_t dot = n;
  for (size_t i = n; i > 0; i--) {
    if (path[i - 1] == '.') {
      dot = i - 1;
      break;
    }
    if (path[i - 1] == '/' || path[i - 1] == '\\') break;
  }
  Value r = dot == n ? rt_string_lit("") : rt_string_make(path + dot, n - dot);
  free(path);
  return r;
}

static Value bi_path_absolute(int argc, Value *args) {
  if (argc != 1) rt_fatal("path_absolute() takes a path");
  char *path = rt_to_cstr(args[0]);
  char buf[4096];
#ifdef _WIN32
  char *full = _fullpath(buf, path, sizeof(buf));
#else
  char *full = realpath(path, buf);
#endif
  Value r = full ? rt_string_make(full, strlen(full)) : rt_string_make(path, strlen(path));
  free(path);
  return r;
}

void path_install(void) {
  rt_global_set("path_join", rt_builtin("path_join", bi_path_join));
  rt_global_set("path_isdir", rt_builtin("path_isdir", bi_path_isdir));
  rt_global_set("path_dirname", rt_builtin("path_dirname", bi_path_dirname));
  rt_global_set("path_basename", rt_builtin("path_basename", bi_path_basename));
  rt_global_set("path_extname", rt_builtin("path_extname", bi_path_extname));
  rt_global_set("path_absolute", rt_builtin("path_absolute", bi_path_absolute));
}
