#ifndef K_KASM_H
#define K_KASM_H

#include <stddef.h>

int kasm_assemble_text(const char *text, const char *obj_path,
                       char *err, size_t errcap);

int kasm_assemble_file(const char *src_path, const char *obj_path,
                       char *err, size_t errcap);

int kasm_assemble_buffer(const char *text, unsigned char **obj, size_t *obj_len,
                         char *err, size_t errcap);

void kasm_free(void *p);

#endif
