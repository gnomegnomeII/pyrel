#include <stdarg.h>
#include <stdio.h>

#if defined(_WIN32) && defined(__MINGW32__)

int snprintf(char *buf, size_t n, const char *fmt, ...);

int snprintf(char *buf, size_t n, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(buf, n, fmt, ap);
  va_end(ap);
  return r;
}

#endif
