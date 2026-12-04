#ifndef PYREL_LINK_H
#define PYREL_LINK_H

#include <stddef.h>

typedef struct {
  const unsigned char *data;
  size_t len;
} PyrelObjInput;

int pylink_link(PyrelObjInput *objs, int nobj, const char *outpath,
               char *err, size_t errcap);

int pylink_link_buffer(PyrelObjInput *objs, int nobj, unsigned char **exe,
                      size_t *exe_len, char *err, size_t errcap);

int pylink_link_archive(PyrelObjInput *pre, int npre, const char *archive_path,
                       const char *outpath, char *err, size_t errcap);

#endif
