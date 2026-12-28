#pragma once
#include <stddef.h>
#include "nx_model.h"
#ifdef __cplusplus
extern "C" {
#endif
/* All API errors here return nonzero. The rendering front ends must fail closed. */
int nx_arguments(int *argc,char **argv);
int nx_diagnostics(int operation);
/* Lock all computational launches for the lifetime of this process. */
void nx_lock_preparation(void);
typedef struct { NxU64 rays,analysis;unsigned locked,triangle_gas,curve_gas,instance_as; } NxStatus;
NxStatus nx_status(void);
int nx_upload(const NxModel *model,const NxOptions *options,int verbose);
typedef struct {
    void* data;
    int (*next)(void*,NxRecord*);
    int (*save)(void*,const NxRecord*,unsigned);
} NxAmbientIO;
int nx_file(NxAmbientIO io);
int nx_record_events(int follow);
int nx_read_events(NxEvent** events,unsigned *count);
int nx_offset(NxU64 first);
int nx_seed(const NxRay *rays,unsigned count);
int nx_launch(const NxRay *rays,NxOutput *results,NxRGB *bins,unsigned n);
void nx_close(void);
const char *nx_message(void);
unsigned nx_limit(unsigned bins);
extern int nx_prepare_only;
extern int nx_dump_only;
#ifdef __cplusplus
}
#endif
