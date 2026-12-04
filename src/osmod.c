#include "runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

static Value bi_os_getenv(int argc, Value *args) {
  if (argc != 1) rt_fatal("os_getenv() takes a name");
  char *name = rt_to_cstr(args[0]);
  const char *value = getenv(name);
  free(name);
  if (!value) return PYREL_NONE;
  return rt_string_make(value, strlen(value));
}

static Value bi_os_cwd(int argc, Value *args) {
  (void)argc;
  (void)args;
  char buf[4096];
#ifdef _WIN32
  if (!_getcwd(buf, sizeof(buf))) rt_fatal("cannot read current directory");
#else
  if (!getcwd(buf, sizeof(buf))) rt_fatal("cannot read current directory");
#endif
  return rt_string_make(buf, strlen(buf));
}

static Value bi_os_chdir(int argc, Value *args) {
  if (argc != 1) rt_fatal("os_chdir() takes a path");
  char *path = rt_to_cstr(args[0]);
#ifdef _WIN32
  int ok = _chdir(path) == 0;
#else
  int ok = chdir(path) == 0;
#endif
  free(path);
  return ok ? PYREL_TRUE : PYREL_FALSE;
}

static Value bi_os_system(int argc, Value *args) {
  if (argc != 1) rt_fatal("os_system() takes a command");
  char *cmd = rt_to_cstr(args[0]);
  int code = system(cmd);
  free(cmd);
  return V_FROM_INT(code);
}

static Value bi_os_list_dir(int argc, Value *args) {
  const char *path = ".";
  char *owned = NULL;
  if (argc > 0) {
    owned = rt_to_cstr(args[0]);
    path = owned;
  }
  Value *items = NULL;
  int n = 0;
  int cap = 0;
#ifdef _WIN32
  char pattern[4096];
  snprintf(pattern, sizeof(pattern), "%s\\*", path);
  WIN32_FIND_DATAA data;
  HANDLE handle = FindFirstFileA(pattern, &data);
  if (handle != INVALID_HANDLE_VALUE) {
    do {
      if (!strcmp(data.cFileName, ".") || !strcmp(data.cFileName, "..")) continue;
      if (n == cap) {
        cap = cap ? cap * 2 : 16;
        items = xrealloc(items, sizeof(Value) * cap);
      }
      items[n++] = rt_string_make(data.cFileName, strlen(data.cFileName));
    } while (FindNextFileA(handle, &data));
    FindClose(handle);
  }
#else
  DIR *dir = opendir(path);
  if (dir) {
    struct dirent *entry;
    while ((entry = readdir(dir))) {
      if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
      if (n == cap) {
        cap = cap ? cap * 2 : 16;
        items = xrealloc(items, sizeof(Value) * cap);
      }
      items[n++] = rt_string_make(entry->d_name, strlen(entry->d_name));
    }
    closedir(dir);
  }
#endif
  Value r = rt_list(items, n);
  free(items);
  free(owned);
  return r;
}

static Value bi_os_remove(int argc, Value *args) {
  if (argc != 1) rt_fatal("os_remove() takes a path");
  char *path = rt_to_cstr(args[0]);
  int ok = remove(path) == 0;
  free(path);
  return ok ? PYREL_TRUE : PYREL_FALSE;
}

static Value bi_os_sleep(int argc, Value *args) {
  if (argc != 1) rt_fatal("os_sleep() takes milliseconds");
  long ms = (long)(((int64_t)args[0]) >> 2);
#ifdef _WIN32
  Sleep(ms);
#else
  usleep(ms * 1000);
#endif
  return PYREL_NONE;
}

void os_install(void) {
  rt_global_set("os_getenv", rt_builtin("os_getenv", bi_os_getenv));
  rt_global_set("os_cwd", rt_builtin("os_cwd", bi_os_cwd));
  rt_global_set("os_chdir", rt_builtin("os_chdir", bi_os_chdir));
  rt_global_set("os_system", rt_builtin("os_system", bi_os_system));
  rt_global_set("os_list_dir", rt_builtin("os_list_dir", bi_os_list_dir));
  rt_global_set("os_remove", rt_builtin("os_remove", bi_os_remove));
  rt_global_set("os_sleep", rt_builtin("os_sleep", bi_os_sleep));
}
