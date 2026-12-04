#ifndef K_KLINK_H
#define K_KLINK_H

#include <stddef.h>

typedef struct {
  const unsigned char *data;
  size_t len;
} KObjInput;

int klink_link(KObjInput *objs, int nobj, const char *outpath,
               char *err, size_t errcap);

int klink_link_buffer(KObjInput *objs, int nobj, unsigned char **exe,
                      size_t *exe_len, char *err, size_t errcap);

int klink_link_archive(KObjInput *pre, int npre, const char *archive_path,
                       const char *outpath, char *err, size_t errcap);

#endif
