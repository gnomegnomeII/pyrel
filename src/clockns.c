#include "clockns.h"

#ifdef _WIN32
#include <windows.h>

int64_t pyrel_now_ns(void) {
  static LARGE_INTEGER freq;
  static LARGE_INTEGER scale; /* nanoseconds per tick, when it divides evenly */
  LARGE_INTEGER now;
  if (freq.QuadPart == 0) {
    QueryPerformanceFrequency(&freq);
    /* Every Windows timer this runs on ticks at a power of ten (10 MHz in
       practice). When 1e9 divides by the frequency the conversion is one
       multiply, and two back-to-back reads no longer round to the same
       microsecond. A 64-bit divide per call was the whole cost of a
       nanosecond clock in a tight loop. */
    if (1000000000LL % freq.QuadPart == 0) scale.QuadPart = 1000000000LL / freq.QuadPart;
  }
  QueryPerformanceCounter(&now);
  if (scale.QuadPart) return now.QuadPart * scale.QuadPart;
  return (int64_t)((now.QuadPart * 1000000000LL) / freq.QuadPart);
}
#else
#include <time.h>

int64_t pyrel_now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}
#endif
