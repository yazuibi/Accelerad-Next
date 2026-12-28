#pragma once
#define RT_METHOD static __forceinline__ __device__
#define RT_HOSTDEVICE __device__
#ifndef M_PIf
#define M_PIf 3.14159265358979323846f
#define M_1_PIf 0.31830988618379067154f
#define M_PI_2f 1.57079632679489661923f
#define M_PI_4f 0.78539816339744830962f
#endif
RT_METHOD float3 make_float3(float x){return {x,x,x};}
RT_METHOD float2 make_float2(float x){return {x,x};}
#define NX_VEC_OP(op) \
RT_METHOD float3 operator op(float3 a,float3 b){return {a.x op b.x,a.y op b.y,a.z op b.z};} \
RT_METHOD float3 operator op(float3 a,float b){return a op make_float3(b);} \
RT_METHOD float3 operator op(float a,float3 b){return make_float3(a) op b;} \
RT_METHOD float2 operator op(float2 a,float2 b){return {a.x op b.x,a.y op b.y};} \
RT_METHOD float2 operator op(float2 a,float b){return a op make_float2(b);} \
RT_METHOD float2 operator op(float a,float2 b){return make_float2(a) op b;} \
RT_METHOD float3& operator op##=(float3& a,float3 b){a=a op b;return a;} \
RT_METHOD float3& operator op##=(float3& a,float b){a=a op b;return a;} \
RT_METHOD float2& operator op##=(float2& a,float b){a=a op b;return a;}
NX_VEC_OP(+)
NX_VEC_OP(-)
NX_VEC_OP(*)
NX_VEC_OP(/)
#undef NX_VEC_OP
RT_METHOD float3 operator-(float3 a){return {-a.x,-a.y,-a.z};}
RT_METHOD float dot(float3 a,float3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
RT_METHOD float dot(float2 a,float2 b){return a.x*b.x+a.y*b.y;}
RT_METHOD float3 cross(float3 a,float3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
RT_METHOD float length(float3 a){return sqrtf(dot(a,a));}
RT_METHOD float3 normalize(float3 a){float s=dot(a,a);return s>1e-30f?a*rsqrtf(s):make_float3(0.f);}
RT_METHOD float3 reflect(float3 d,float3 n){return d-2.f*dot(d,n)*n;}
RT_METHOD float3 faceforward(float3 n,float3 i,float3 nref){return dot(i,nref)>=0.f?n:-n;}
RT_METHOD float fmaxf(float3 a){return fmaxf(fmaxf(a.x,a.y),a.z);}
RT_METHOD float3 fmaxf(float3 a,float3 b){return {fmaxf(a.x,b.x),fmaxf(a.y,b.y),fmaxf(a.z,b.z)};}
RT_METHOD float clamp(float x,float a,float b){return fminf(b,fmaxf(x,a));}
RT_METHOD float3 mul33(const float *m,float3 p){
    return {p.x*m[0]+p.y*m[1]+p.z*m[2],p.x*m[3]+p.y*m[4]+p.z*m[5],p.x*m[6]+p.y*m[7]+p.z*m[8]};
}
struct rand_state { unsigned x; };
RT_METHOD unsigned nx_hash(unsigned x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
RT_METHOD float urandom(rand_state *s) {
    s->x += 0x9e3779b9u;
    return (float((nx_hash(s->x)>>9)+1))*(1.f/8388609.f);
}
RT_METHOD float3 make_float3(float x,float2 yz){return {x,yz.x,yz.y};}
RT_METHOD float3 make_float3(float2 xy,float z){return {xy.x,xy.y,z};}
#ifndef NX_COMPUTE
RT_METHOD unsigned nx_index(){return optixGetLaunchIndex().x;}
RT_METHOD void nx_report(unsigned code){
    if(params.mode==NX_MAIN)params.result[nx_index()].error=code;
    else if(params.amb.status)atomicCAS(params.amb.status,0u,code);
}
#endif
enum {RADIANCE_RAY, SHADOW_RAY, AMBIENT_RAY};
struct Ray {
    float3 origin,direction;
    int ray_type;
    float tmin,tmax;
};
RT_METHOD Ray make_Ray(float3 o,float3 d,int t,float a,float b){return {o,d,t,a,b};}
#define RAY_END 1.e10f
#define RAY_COUNT
#define LIGHTS
#define ANTIMATTER
#define CONTRIB
#define CONTRIB_DOUBLE
#define RT_EXCEPTION_INF 1
#define RT_EXCEPTION_NAN 2
#define RT_EXCEPTION_CUSTOM 16
RT_METHOD float length(float2 a){return sqrtf(dot(a,a));}
