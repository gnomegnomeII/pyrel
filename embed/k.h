#ifndef K_EMBED_H
#define K_EMBED_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct KRuntime KRuntime;

KRuntime *k_new(void);
int k_run_source(KRuntime *runtime, const char *source, const char *name);
int k_run_file(KRuntime *runtime, const char *path);
void k_free(KRuntime *runtime);

#ifdef __cplusplus
}
#endif

#endif
