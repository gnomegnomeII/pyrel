#ifndef PYREL_EMBED_H
#define PYREL_EMBED_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PyrelRuntime PyrelRuntime;

PyrelRuntime *pyrel_new(void);
int pyrel_run_source(PyrelRuntime *runtime, const char *source, const char *name);
int pyrel_run_file(PyrelRuntime *runtime, const char *path);
void pyrel_free(PyrelRuntime *runtime);

#ifdef __cplusplus
}
#endif

#endif
