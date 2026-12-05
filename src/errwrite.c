#include "errwrite.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

void pyrel_write_stderr(const char *s, size_t n) {
  if (!s || !n) return;
  DWORD wrote = 0;
  HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
  if (h != INVALID_HANDLE_VALUE)
    WriteFile(h, s, (DWORD)n, &wrote, NULL);
}
#else
#include <unistd.h>

void pyrel_write_stderr(const char *s, size_t n) {
  while (s && n) {
    ssize_t wrote = write(2, s, n);
    if (wrote <= 0) return;
    s += wrote;
    n -= (size_t)wrote;
  }
}
#endif
