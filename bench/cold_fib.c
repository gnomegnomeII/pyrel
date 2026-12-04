#include <stdio.h>
#include <time.h>

static long fib(long n) { if (n < 2) return n; return fib(n - 1) + fib(n - 2); }

int main(void) {
  struct timespec a, b;
  clock_gettime(CLOCK_MONOTONIC, &a);
  long r = fib(32);
  clock_gettime(CLOCK_MONOTONIC, &b);
  double us = (double)(b.tv_sec - a.tv_sec) * 1e6 + (double)(b.tv_nsec - a.tv_nsec) / 1e3;
  printf("result %ld\n", r);
  printf("us %.2f\n", us);
  return 0;
}
