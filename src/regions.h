#ifndef PYREL_REGIONS_H
#define PYREL_REGIONS_H

#include <stddef.h>

void *pyrel_alloc(size_t n);
void *pyrel_alloc_raw(size_t n);
char *pyrel_strdup(const char *s);
size_t pyrel_used(void);
size_t pyrel_committed(void);
int pyrel_is_main_thread(void);
unsigned long pyrel_thread_id(void);

/* Frame stacks get their own reservation and never move: the interpreter
   caches a frame base per activation, and a moving stack would invalidate it
   the first time recursion went deeper than the current capacity. */
void *pyrel_stack_new(size_t bytes, size_t commit);
int pyrel_stack_more(void *base, size_t committed, size_t need);

/* True when [p, p+n) lies inside a block this arena handed out. */
int pyrel_owns(const void *p, size_t n);

#endif
