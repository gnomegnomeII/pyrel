#ifndef PYREL_INTERP_H
#define PYREL_INTERP_H

#include "ast.h"
#include "runtime.h"

void interp_install(void);
Value interp_program(Program *p);

#endif
