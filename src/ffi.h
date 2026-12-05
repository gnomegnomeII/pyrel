#ifndef PYREL_FFI_H
#define PYREL_FFI_H

#include <stddef.h>
#include <stdint.h>

/* A deliberately narrow bridge to C shared libraries. The runtime passes
   integers and string pointers only, and bounds the argument count. */
void *pyrel_ffi_open(const char *path, char *err, size_t errcap);
void *pyrel_ffi_libc(char *err, size_t errcap);
void *pyrel_ffi_sym(void *lib, const char *name);
uint64_t pyrel_ffi_call(void *proc, const uint64_t *args, int argc);
const char *pyrel_ffi_error(void);

#endif
