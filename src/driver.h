#ifndef K_DRIVER_H
#define K_DRIVER_H

#include "ast.h"

int K_load(const char *path, Arena *a, Program **out);
int K_emit_asm(Program *p, const char *path);
int K_build(Program *p, const char *outpath);
int K_run_native(Program *p);
int K_link_object(const unsigned char *obj, size_t obj_len, const char *outpath);
void K_set_runtime_lib(const char *path);
void K_install_import(void);

#endif
