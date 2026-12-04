#ifndef PYREL_CLOCKNS_H
#define PYREL_CLOCKNS_H

#include <stdint.h>

/* Monotonic nanoseconds. Resolution follows the platform timer, not the
   1 ms granularity of clock(). */
int64_t pyrel_now_ns(void);

#endif
