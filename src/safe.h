#ifndef PYREL_SAFE_H
#define PYREL_SAFE_H

#include <stdint.h>

/* A tagged int has to survive the 2-bit tag shift, so the usable range is
   2^60 either side of zero. Anything outside it becomes a float instead of
   silently wrapping into a different number. */
#define PYREL_INT_MAXV ((int64_t)1152921504606846975LL)
#define PYREL_INT_MINV (-(int64_t)1152921504606846976LL)

static inline int pyrel_int_fits(int64_t x) {
  return x >= PYREL_INT_MINV && x <= PYREL_INT_MAXV;
}

static inline int pyrel_add_ovf(int64_t a, int64_t b, int64_t *out) {
  return __builtin_add_overflow(a, b, out);
}

static inline int pyrel_sub_ovf(int64_t a, int64_t b, int64_t *out) {
  return __builtin_sub_overflow(a, b, out);
}

static inline int pyrel_mul_ovf(int64_t a, int64_t b, int64_t *out) {
  return __builtin_mul_overflow(a, b, out);
}

/* Used by every arena allocation: a size that wraps is a refused request, not
   a smaller buffer. */
static inline int pyrel_size_ovf(size_t n, size_t elem, size_t extra, size_t *out) {
  size_t total = 0;
  if (__builtin_mul_overflow(n, elem, &total)) return 1;
  if (__builtin_add_overflow(total, extra, &total)) return 1;
  *out = total;
  return 0;
}

#endif
