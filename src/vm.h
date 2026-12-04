#ifndef PYREL_VM_H
#define PYREL_VM_H

#include "ast.h"
#include "runtime.h"

void vm_install(void);
Value vm_program(Program *p);

#endif
