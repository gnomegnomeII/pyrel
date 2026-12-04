#ifndef PYREL_ASM_H
#define PYREL_ASM_H

#include <stddef.h>

int pyasm_assemble_text(const char *text, const char *obj_path,
                       char *err, size_t errcap);

int pyasm_assemble_file(const char *src_path, const char *obj_path,
                       char *err, size_t errcap);

int pyasm_assemble_buffer(const char *text, unsigned char **obj, size_t *obj_len,
                         char *err, size_t errcap);

void pyasm_free(void *p);

#endif
