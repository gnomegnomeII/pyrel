#ifndef PYREL_ERRWRITE_H
#define PYREL_ERRWRITE_H

#include <stddef.h>

/* Writes to the process error handle without touching C stdio streams.
   Native executables start at pyrel_entry and never initialise those streams. */
void pyrel_write_stderr(const char *s, size_t n);

#endif
