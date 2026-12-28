/*
 * Private, process-local protocol for AcceleradRT and accelerad_rpict.
 * Both ends use the same 64-bit build and the original Radiance VIEW.
 * A session begins with NxViewInfo, then zero or more requests. A reply
 * contains an NxFrame followed by float RGB triples and float distances.
 * No pointers, handles or paths are accepted in the binary stream.
 */
#pragma once
#include <stdio.h>
#include "fvect.h"
#include "view.h"

#define NX_VIEW_V2 0x3254564eU
#define NX_VIEW_MAX 8192
#define NX_VIEW_PIXELS 16777216
typedef struct {
    unsigned version,flags;
    VIEW view;
    double origin[3],size;
    int width,height;
    int bounces,divisions;
    unsigned long long ray_calls,analysis_calls;
    unsigned locked,reserved;
} NxViewInfo;
typedef struct {
    unsigned version,serial;
    int width,height;
    int irradiance,backfaces,refine;
    VIEW view;
} NxViewRequest;
typedef struct {
    unsigned version,serial;
    int width,height;
} NxFrame;

#ifdef __cplusplus
extern "C" {
#endif
int nx_view_session(int check);
int nx_set_view_flags(int irradiance,int backfaces);
#ifdef __cplusplus
}
#endif
