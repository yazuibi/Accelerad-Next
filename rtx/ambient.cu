// CUDA-only companion to the OptiX pipeline. No tracing in this module.
// See notices/Accelerad.txt and notices/kmeans.txt.
#define NX_COMPUTE
#include "nx_model.h"
extern "C" { __constant__ NxParams params; }
#include "math.cuh"
RT_METHOD void nx_report(unsigned code){atomicCAS(params.amb.status,0u,code);}
#include "port/payload.cuh"
#include "port/encodedir.cuh"
#include "port/hessian.cuh"
RT_METHOD unsigned index1d(){return blockIdx.x*blockDim.x+threadIdx.x;}
RT_METHOD float error_metric(const NxSeed& a,const NxSeed& b,float alpha){
    // Accelerad's position + normal weighting (cuda_kmeans.cu, ic_error).
    return alpha*length(a.pos-b.pos)+sqrtf(fmaxf(0.f,2.f-2.f*dot(a.dir,b.dir)));
}
// Floating point atomic additions depend on scheduling. Quantize each
// component with a power-of-two scale. CUDA unsigned addition wraps
// modulo 2^64, including for encoded negative terms.
RT_METHOD void add3(NxU64 *dst,NxVec v,double factor){
    atomicAdd(dst,  NxU64(__double2ll_rn(double(v.x)*factor)));
    atomicAdd(dst+1,NxU64(__double2ll_rn(double(v.y)*factor)));
    atomicAdd(dst+2,NxU64(__double2ll_rn(double(v.z)*factor)));
}
RT_METHOD NxVec mean3(const NxU64 *sum,double divisor){
    return make_float3(float(double(static_cast<long long>(sum[0]))/divisor),
                       float(double(static_cast<long long>(sum[1]))/divisor),
                       float(double(static_cast<long long>(sum[2]))/divisor));
}
// Each block loads one tile of centers for all of its input samples.
extern "C" __global__ void nx_assign_fixed(const NxSeed* points,const NxSeed* centers,
            unsigned n,unsigned k,float alpha,unsigned* membership,
            NxSeedSum* sums,unsigned* sizes,unsigned* changes,double posScale){
    __shared__ NxSeed group[128];
    unsigned t=threadIdx.x,i=index1d(),which=0;
    NxSeed p=i<n?points[i]:NxSeed{};
    float best=3.4e38f;
    for(unsigned j=0;j<k;j+=128){
        if(j+t<k)group[t]=centers[j+t];
        __syncthreads();
        if(i<n)for(unsigned m=0;m<128&&j+m<k;++m){
            float d=error_metric(p,group[m],alpha);
            if(d<best){best=d;which=j+m;}
        }
        __syncthreads();
    }
    if(i>=n)return;
    if(membership[i]!=which){membership[i]=which;atomicAdd(changes,1u);}
    add3(sums[which].pos,p.pos,posScale);add3(sums[which].dir,p.dir,NX_SUM_SCALE);
    atomicAdd(sizes+which,1u);
}
extern "C" __global__ void nx_means_fixed(NxSeed* centers,const NxSeedSum* sums,const unsigned* sizes,unsigned k,double posScale){
    unsigned j=index1d();
    if(j>=k||!sizes[j])return;
    centers[j].pos=mean3(sums[j].pos,posScale*sizes[j]);
    float3 normal=normalize(mean3(sums[j].dir,NX_SUM_SCALE));
    if(dot(normal,normal)>.5f)centers[j].dir=normal;
}
// Project each cluster center back to a member on an actual surface.
extern "C" __global__ void nx_project(const NxSeed* points,const NxSeed* centers,
                unsigned n,float alpha,const unsigned* membership,NxU64* nearest){
    unsigned i=index1d();if(i>=n)return;
    unsigned j=membership[i];
    float d=error_metric(points[i],centers[j],alpha);
    atomicMin(nearest+j,(NxU64(__float_as_uint(d))<<32)|i);
}
extern "C" __global__ void nx_neighbours(unsigned batches){
    unsigned i=index1d();
    const NxAmbient& a=params.amb;
    unsigned n=a.side,total=n*n;
    if(i>=batches*total)return;
    int u=(i%total)/n,v=i%n;
    NxSample* samples=a.samples+i;
    float b=bright(samples->v),vsum=0.f;unsigned num=0;
    for(int du=-1;du<=1;du++)for(int dv=-1;dv<=1;dv++){
        if((du==0&&dv==0)||unsigned(u+du)>=n||unsigned(v+dv)>=n)continue;
        float b1=bright(samples[du*int(n)+dv].v);
        float diff=b-b1;
        vsum+=diff*diff/fmaxf(1.e-20f,b+b1);++num;
    }
    a.extra[i]=__float_as_uint(vsum/float(num));
}
extern "C" __global__ void nx_apportion(unsigned batches,unsigned budget){
    unsigned i=index1d();if(i>=batches)return;
    const NxAmbient& a=params.amb;
    unsigned n=a.side*a.side;
    unsigned* variance=a.extra+i*n;
    double remaining=0.;
    for(unsigned l=0;l<n;++l)remaining+=__uint_as_float(variance[l]);
    // Systematic allocation across the cells. No random walk or per-cell race.
    rand_state rng={nx_hash((a.start+i)^params.opt.seed^a.level)};
    double shift=urandom(&rng),target=shift;
    unsigned used=0;
    for(unsigned l=0;l<n;++l){
        if(remaining>FTINY)target+=__uint_as_float(variance[l])/remaining*budget;
        unsigned stop=min(budget,unsigned(target));
        variance[l]=stop-used;used=stop;
    }
}
extern "C" __global__ void nx_reduce(NxRecord* output,Matrix<3,3>* rows,float3* gradients,unsigned batches){
    unsigned i=index1d();if(i>=batches)return;
    const NxAmbient& a=params.amb;
    NxSeed s=a.parents[i];
    AMBHEMI hp={};
    hp.ns=a.side;hp.ux=getperpendicular(s.dir);hp.uy=cross(s.dir,hp.ux);
    hp.samples=a.samples+i*a.side*a.side;
    hp.row=rows+i*a.side;hp.grad=gradients+i*a.side;
    NxRecord r={};
    r.pos=s.pos;r.lvl=a.level;r.weight=ldexpf(1.f,-int(a.level));
    unsigned n=a.side*a.side;
    for(unsigned j=0;j<n;j++)r.val+=hp.samples[j].v;
    r.val/=float(n);
    nx_finish(hp,r,s.dir);
    if(!isfinite(r.val))atomicCAS(a.status,0u,17u);
    if(!isfinite(r.rad)||!isfinite(r.gdir)||!isfinite(r.gpos)||!r.udir||
            r.rad.x<=0||r.rad.y<r.rad.x){
        // Degenerate sample geometry: use a local, unextrapolated record.
        r.udir=encodedir(hp.ux);r.gdir=r.gpos=make_float2(0.f);
        r.rad=make_float2(params.opt.minarad);r.corral=0;
    }
    r.valid=r.ndir!=0&&r.udir!=0;
    output[i]=r;
}
