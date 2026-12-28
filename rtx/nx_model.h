/*
 * Shared C / MSVC / NVRTC transfer types. Pointers in NxModel and NxParams
 * are always device addresses on launch. Keep all fields naturally aligned.
 * Derived material and light records from Accelerad, src/rt/optix_common.h.
 * See notices/Accelerad.txt and License.txt.
 */
#pragma once
#if defined(__CUDACC__)
typedef float3 NxVec;
typedef uint3 NxIndex;
#else
typedef struct {float x,y,z;} NxVec;
typedef struct {unsigned x,y,z;} NxIndex;
#endif
typedef unsigned long long NxU64;
typedef struct {float u,v;} NxUV;
typedef struct { NxIndex tri; unsigned group,surface; } NxArea;
typedef struct { NxVec extinction,albedo; float g,spacing; } NxVolume;
typedef struct {
    unsigned kind,channels,ninc,nout,iv,ov;
    unsigned root[3],cdf;
    float min_proj;
} NxDistribution;
typedef struct {
    NxDistribution lobe[4];
    NxVec reflection[2],transmission;
    float xyz[9];
} NxBSDF;
#ifdef __CUDACC__
typedef float2 NxPair;
#else
typedef struct {float x,y;} NxPair;
#endif
typedef struct { NxVec pos,dir; } NxSeed;
// At most 2^20 samples. Scaled positions are bounded by 2^40 and scaled
// normals by 2^41, so a single cluster fits a signed 64-bit sum.
typedef struct { NxU64 pos[3],dir[3]; } NxSeedSum;
#define NX_SUM_SCALE 1099511627776.0
typedef struct { NxVec p,v; float d; } NxSample;
typedef struct {
    NxVec pos,val;
    NxPair rad,gpos,gdir;
    int ndir,udir;
    unsigned corral,lvl;
    float weight;
    unsigned valid;
} NxRecord;
typedef struct {NxVec lo,hi; unsigned first,end,skip;} NxNode;
typedef struct {
    const NxRecord* records;
    const NxNode* tree;
    NxSeed* seeds;
    const NxSeed* parents;
    NxSample* samples;
    unsigned* status;
    unsigned* extra;
    unsigned nodes,level,side,secondary;
    unsigned nparent,ninput,start,step;
} NxAmbient;
enum { NX_MAIN, NX_LOCATIONS, NX_HEMISPHERE, NX_SUPER, NX_FILTER };

typedef struct {
    NxVec pos,color;
    float solid_angle;
    int function,casts_shadow,contrib_index,contrib_function,object;
    unsigned group;
} DistantLight;
typedef struct {
    float spec,rough,trans,tspec;
    unsigned ambincl;
    float second;
} NxNormal;
typedef struct {
    float maxrad,siz,flen;
    NxVec aim;
    int function;
} NxLight;
typedef struct {
    unsigned type;
    int proxy;
    NxVec color;
    unsigned mask;
    union {NxNormal n; float r_index; NxLight l;} params;
    int contrib_index,contrib_function,object,pattern;
    int fn,alt,child0,child1;
    NxVec back,trans;
    float index2,asymmetry;
    unsigned groups;
} MaterialData;
enum NxPatternType {
    NX_IDENTITY, NX_CIE, NX_PEREZ, NX_ISOTROPIC, NX_UTAH, NX_UTAH_COLOR,
    NX_DATA, NX_IMAGE, NX_EXPRESSION, NX_CUMULATIVE, NX_TEXTURE, NX_TEXTURE_DATA, NX_TEXT, NX_PATTERN_MIX
};
typedef struct {
    int kind,parent;
    float a[12],m[9],t[3];
    int tex,expr[10],coord[5],nargs,first,n,inputs;
    float scale;
} NxPattern;
enum NxOp {
    OP_STOP,OP_NUM,OP_CHAN,OP_ARG,OP_INPUT,OP_NEG,OP_ADD,OP_SUB,OP_MUL,OP_DIV,OP_POW,
    OP_IF,OP_JUMP,OP_SELECT,OP_ACOS,OP_ASIN,OP_ATAN,OP_ATAN2,OP_CEIL,OP_COS,OP_EXP,
    OP_FLOOR,OP_LOG,OP_LOG10,OP_MAX,OP_MIN,OP_RAND,OP_SIN,OP_SQRT,OP_TAN,OP_ERF,
    OP_ERFC,OP_NOISE_X,OP_NOISE_Y,OP_NOISE_Z,OP_NOISE,OP_FNOISE,OP_FETCH,OP_KEEP
};
#define NX_STACK 64
#define NX_SAVED 96
typedef struct {int op,arg; double value;} NxInstruction;
typedef struct {float origin,size;unsigned n,offset;} NxAxis;
typedef struct {NxAxis axis[5];unsigned nd,first;} NxTexture;
enum NxBasis {
    NX_CONSTANT, NX_TREGENZA, NX_REINHART, NX_REINHARTB, NX_KLEMS_FULL,
    NX_KLEMS_HALF, NX_KLEMS_QUARTER, NX_UNIFORM, NX_SHIRLEY, NX_FORMULA
};
typedef struct {
    int kind,count,rhs,dim;
    NxVec normal,up;
    int expr,value;
} NxBin;
typedef struct {
    unsigned material;
    int object,pattern,surface;
} NxFace;
enum { NX_BALL=1, NX_FRUSTUM=2, NX_ANNULUS=3, NX_CURVE_SURFACE=0x40000000 };
/* A curve has one stable surface ID even in area-source and relay tables.
 * NxArea.tri.y == ~0u selects the NxCurve stored at NxArea.tri.x. */
typedef struct {
    NxVec p,axis;
    float r0,r1,height,sign;
    unsigned kind;
    NxFace face;
} NxCurve;
typedef struct {
    NxVec origin,dir;
    float limit;
    int valid;
} NxRay;
typedef struct {
    NxVec color,mirror,normal,snormal,hit,pattern;
    float distance,mirrored,geometric,u,v;
    int object,material,source;
    unsigned count,error;
} NxOutput;
typedef struct { double x,y,z; } NxRGB;
/* Only allocated for rtrace -ot/-oT. One primary in flight so that completion
 * order is the print order. Children finish before their parent. */
typedef struct {
    NxVec origin,dir,point,normal,snormal,color,mirror,pattern,coefficient;
    float distance,mirrored,geometric,weight,u,v;
    int object;
    unsigned level;
} NxEvent;
typedef struct {
    NxEvent *events;
    unsigned *used;
    unsigned capacity,follow;
} NxEvents;
enum { NX_GLOBAL, NX_PRECOMP, NX_CAUSTIC, NX_VOLUME, NX_DIRECT_MAP, NX_CONTRIB_MAP, NX_MAPS };
#define NX_GATHER_LIMIT 512
typedef struct {NxVec pos,normal,flux;unsigned axis,primary,caustic;} NxPhoton;
typedef struct {NxVec pos,direction,color;int start,bin,pattern;} NxPrimary;
typedef struct {unsigned offset,count,minimum,gather;float radius2;} NxPhotonMap;
typedef struct {unsigned id;float d2;} NxNear;
typedef struct {
    const NxPhoton *photons;
    const NxPrimary *primaries;
    unsigned nphotons,nprimary,stride,has_direction;
    NxPhotonMap maps[NX_MAPS];
} NxPhotonStore;
/* Affine image of a real emitter. prev is one-based, zero ends the path. */
typedef struct {
    NxVec x,y,z,t;
    unsigned first,last,prev;
} NxRelay;
typedef struct {
    const NxVec *vertices,*normals;
    const NxUV *uv;
    const NxIndex *indices;
    const NxArea *area;
    const NxFace *faces;
    const MaterialData *materials;
    const DistantLight *lights;
    const NxPattern *patterns;
    const NxBin *basis;
    const NxInstruction *code;
    const NxTexture *textures;
    const float *data;
    const NxBSDF *bsdf;
    unsigned nv,nf,na,nm,nl,np,nb,ncode,nt,nvalues,nbsdf;
    NxPhotonStore pm;
    const NxRelay *relays;
    unsigned nrelay,planes;
    const NxCurve *curves;
    unsigned ncurves,curve_lights;
} NxModel;
typedef struct {
    NxVec CIE_rgbf,ambval;
    float specthresh,specjitter,dstrsrc,srcsizerat,minweight,ambacc;
    int maxdepth,ambdiv,ambounce,ambvwt,ambdiv_final,ambres;
    int backvis,directvis,do_irrad,immediate,castonly;
    unsigned seed,contrib,bins,hops;
    float minarad,maxarad;
    int ambssamp,clusters,iterations,scale,grid,seeds_per_thread;
    float threshold,position_weight;
    NxVolume volume;
} NxOptions;
typedef struct {
    NxU64 gas,offset;
    NxModel scene;
    NxOptions opt;
    NxAmbient amb;
    const NxRay* rays;
    NxOutput* result;
    NxRGB* coeff;
    unsigned count,mode;
    unsigned navsum;
    float avsum;
    NxEvents log;
    NxNear* nearest;
} NxParams;
enum NxCallable {
    NX_CAL, NX_XML, NX_MODIFIER, NX_ACCUMULATE, NX_CUSTOM, NX_PHOTON,
    NX_AMBIENT, NX_DIRECT, NX_NORMAL, NX_BRDF, NX_WINDOW, NX_NCALLS
};
#define NX_MAX_TRACE 31
#define NX_DEFAULT_TRACE 12
#define NX_VERSION "0.4.1-preview"

/* All copies are consumed by CUDA / OptiX and produced in C or C++.
 * Fail compilation on either side before a stale layout can reach the GPU. */
#if defined(__cplusplus)
# define NX_LAYOUT(T,N) static_assert(sizeof(T)==N,#T " transfer size mismatch")
#else
# define NX_LAYOUT(T,N) _Static_assert(sizeof(T)==N,#T " transfer size mismatch")
#endif
NX_LAYOUT(NxVec,12); NX_LAYOUT(NxIndex,12); NX_LAYOUT(NxUV,8);
NX_LAYOUT(NxArea,20); NX_LAYOUT(NxVolume,32); NX_LAYOUT(NxDistribution,44);
NX_LAYOUT(NxBSDF,248); NX_LAYOUT(NxSample,28); NX_LAYOUT(NxSeed,24); NX_LAYOUT(NxSeedSum,48);
NX_LAYOUT(NxNode,36); NX_LAYOUT(NxRecord,72); NX_LAYOUT(NxAmbient,88);
NX_LAYOUT(DistantLight,52); NX_LAYOUT(MaterialData,120); NX_LAYOUT(NxPattern,188);
NX_LAYOUT(NxInstruction,16); NX_LAYOUT(NxTexture,88); NX_LAYOUT(NxBin,48);
NX_LAYOUT(NxFace,16); NX_LAYOUT(NxRay,32); NX_LAYOUT(NxOutput,112);
NX_LAYOUT(NxRGB,24); NX_LAYOUT(NxEvent,140); NX_LAYOUT(NxEvents,24);
NX_LAYOUT(NxPhoton,48); NX_LAYOUT(NxPrimary,48); NX_LAYOUT(NxNear,8);
NX_LAYOUT(NxPhotonStore,152); NX_LAYOUT(NxRelay,60); NX_LAYOUT(NxCurve,60); NX_LAYOUT(NxModel,344);
NX_LAYOUT(NxOptions,180); NX_LAYOUT(NxParams,704);
#undef NX_LAYOUT
