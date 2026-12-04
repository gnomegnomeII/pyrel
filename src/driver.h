#ifndef PYREL_DRIVER_H
#define PYREL_DRIVER_H

#include "ast.h"

int PYREL_load(const char *path, Arena *a, Program **out);
int PYREL_emit_asm(Program *p, const char *path);
int PYREL_build(Program *p, const char *outpath);
int PYREL_run_native(Program *p);
int PYREL_link_object(const unsigned char *obj, size_t obj_len, const char *outpath);
void PYREL_set_runtime_lib(const char *path);
void PYREL_install_import(void);

#endif
