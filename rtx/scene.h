#pragma once
#include "nx_api.h"
#include "ray.h"
typedef struct {
    const char *name;
    int first;
    NxBin bin;
    const void* expression;
    const char* parameters;
} NxModifier;
typedef struct {
    const NxModifier *mods;
    unsigned nmods,bins,values,immediate,castonly;
} NxRequest;
void nx_setup(const NxRequest* r);
void nx_prepare_trace(unsigned immediate);
void nx_prepare_contrib(void);
void nx_process(const NxRay *rays,NxOutput *out,NxRGB *bins,unsigned n);
void nx_stop(void);
static NxVec nx_vec(const RREAL *a){
    NxVec v={(float)a[0],(float)a[1],(float)a[2]};return v;
}
static void nx_copy(RREAL *a,NxVec v){a[0]=v.x;a[1]=v.y;a[2]=v.z;}
