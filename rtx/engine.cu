/*
 * Accelerad Next. Native OptiX 9 ray generation, hit dispatch and miss programs.
 * Reuses the upstream BRDF, direct, indirect, sky and binning routines from
 * src/rt. See port/ and notices/Accelerad.txt for the adapted routines.
 */
#include <optix.h>
#include <optix_device.h>
#include "nx_model.h"
extern "C" { __constant__ NxParams params; }
#define NX_CALL static __noinline__ __device__
#include "math.cuh"
#include "port/types.cuh"
#include "port/payload.cuh"
#include "port/sky.cuh"
#include "port/bins.cuh"
#include "cal.cuh"

RT_METHOD float3 single_pattern(const NxPattern& p,float3 d,float3 n,float3 hit,
                                  float distance,float u,float v,float3& pert){
    switch(p.kind){
        case NX_IDENTITY:return make_float3(1.f);
        case NX_TEXT:return nx_letter(p,hit);
        case NX_CIE:return nx_skybright(d,p);
        case NX_PEREZ:return nx_perezlum(d,p);
        case NX_ISOTROPIC:return make_float3(p.a[0]);
        case NX_UTAH:case NX_UTAH_COLOR:return nx_utah(d,p);
        case NX_IMAGE:case NX_EXPRESSION:case NX_DATA:case NX_TEXTURE:case NX_TEXTURE_DATA:{
            CalContext c=context(&p,d,n,hit,distance,u,v);
            float3 a=nx_pattern(p,c);
            if(p.kind==NX_TEXTURE||p.kind==NX_TEXTURE_DATA){
                pert+=inverse_vector(p,a);
                return make_float3(1.f);
            }
            return a;
        }
        default:nx_report(3);return make_float3(0.f);
    }
}
// A pattern mix blends modifiers and continues with its parent. It cannot
// use the material dispatch path, which would split the illumination rays.
NX_CALL float3 function_impl(int index,float3 d,float3 n,float3 hit,float distance,
                             float u,float v,float3* pert){
    struct State{int parent,other;float ratio;float3 saved,first,normal;};
    State stack[12];int top=0;
    float3 color=make_float3(1.f),normal=make_float3(0.f);
    for(int step=0;step<4096;step++){
        if(index<0){
            if(!top){*pert=normal;return color;}
            State& state=stack[top-1];
            if(state.other!=-2){
                state.first=color;
                state.normal+=state.ratio*normal;
                index=state.other;state.other=-2;
                color=make_float3(1.f);normal=make_float3(0.f);
            }else{
                color=state.saved*(state.ratio*state.first+(1.f-state.ratio)*color);
                normal=state.normal+(1.f-state.ratio)*normal;
                index=state.parent;--top;
            }
            continue;
        }
        const NxPattern& p=params.scene.patterns[index];
        if(p.kind==NX_PATTERN_MIX){
            if(top>=12){nx_report(24);break;}
            float coef=single_pattern(params.scene.patterns[p.expr[0]],d,n,hit,distance,u,v,normal).x;
            stack[top++]={p.parent,p.expr[2],clamp(coef,0.f,1.f),color,make_float3(0.f),normal};
            index=p.expr[1];color=make_float3(1.f);normal=make_float3(0.f);
        }else{
            color*=single_pattern(p,d,n,hit,distance,u,v,normal);
            index=p.parent;
        }
    }
    nx_report(4);return make_float3(0.f);
}
struct PatternCall {
    int index;float3 d,n,hit;float distance,u,v;float3 color,offset;
};
extern "C" __device__ void __direct_callable__modifier(PatternCall* q){
    q->color=function_impl(q->index,q->d,q->n,q->hit,q->distance,q->u,q->v,&q->offset);
}
RT_METHOD float3 nx_function(int index,float3 d,float3 n,float3 hit=make_float3(0.f),
                            float distance=RAY_END,float u=0.f,float v=0.f,float3* pert=nullptr){
    if(index<0)return make_float3(1.f);
    PatternCall q={index,d,n,hit,distance,u,v};
    optixDirectCall<void,PatternCall*>(NX_MODIFIER,&q);
    if(pert)*pert+=q.offset;
    return q.color;
}
NX_CALL int nx_bin(float3 dir,const NxBin& b,const IntersectData* surf) {
    switch(b.kind) {
        case NX_CONSTANT:return b.value;
        case NX_TREGENZA:return nx_tregenza(dir,b);
        case NX_REINHART:return nx_reinhart(dir,b);
        case NX_REINHARTB:return nx_reinhartb(dir,b);
        case NX_KLEMS_FULL:return nx_klems_full(dir,b);
        case NX_KLEMS_HALF:return nx_klems_half(dir,b);
        case NX_KLEMS_QUARTER:return nx_klems_quarter(dir,b);
        case NX_UNIFORM:return nx_uniform(dir,b);
        case NX_SHIRLEY:return nx_disk2square(dir,b);
        case NX_FORMULA:{
            CalContext c=context(nullptr,dir,surf?surf->world_geometric_normal:-dir,
                    surf?surf->hit:make_float3(0.f),surf?surf->t:RAY_END,surf?surf->u:0.f,surf?surf->v:0.f);
            double val=evaluate(b.expr,c);
            if(val<=-.5)return -1;
            if(val>=double(b.count)+.5){nx_report(6);return -1;}
            return int(val+.5);
        }
        default:nx_report(5);return -1;
    }
}
struct BinCall {
    double3 factor;float3 rgb,direction;int start,bid;const IntersectData* surf;
};
extern "C" __device__ void __direct_callable__accumulate(BinCall* q) {
    double3 factor=q->factor;
    float3 rgb=q->rgb,direction=q->direction;
    int start=q->start,bid=q->bid;
    const IntersectData* surf=q->surf;
    if(!params.coeff||start<0||bid<0)return;
    const NxBin& b=params.scene.basis[bid];
    int bin=nx_bin(direction,b,surf);
    if(bin<0)return;
    if(bin>=b.count||unsigned(start+bin)>=params.opt.bins){nx_report(6);return;}
    if(params.opt.contrib)factor*=rgb;
    NxRGB& c=params.coeff[NxU64(nx_index())*params.opt.bins+start+bin];
    c.x+=factor.x; c.y+=factor.y; c.z+=factor.z;
}
RT_METHOD void contribution(double3 factor,float3 rgb,float3 direction,int start,int bid,const IntersectData* surf=nullptr){
    if(!params.coeff||start<0||bid<0)return;
    BinCall q={factor,rgb,direction,start,bid,surf};
    optixDirectCall<void,BinCall*>(NX_ACCUMULATE,&q);
}
#include "port/background.cuh"

#include "port/encodedir.cuh"
enum {NX_PROBE=4};
#include "port/cache.cuh"
RT_METHOD void reset_result(const Ray& ray,PerRayData_radiance& p) {
    p.result=p.mirror=make_float3(0.f);
    p.distance=p.mirror_distance=ray.tmax;p.nx_source=-1;
}
RT_METHOD void reset_result(const Ray&,PerRayData_shadow& p){p.result=make_float3(0.f);}
template<class P> RT_METHOD P& payload(){
    NxU64 addr=NxU64(optixGetPayload_0())|(NxU64(optixGetPayload_1())<<32);
    return *reinterpret_cast<P*>(addr);
}
template<class P> RT_METHOD void nx_trace(const Ray& ray,P& prd) {
    reset_result(ray,prd);
    if(prd.hops>=params.opt.hops){nx_report(7);return;}
    if(!(ray.tmax>ray.tmin))return;
    prd.hops++;
    {
        NxU64 addr=reinterpret_cast<NxU64>(&prd);
        unsigned lo=unsigned(addr),hi=unsigned(addr>>32),kind=unsigned(ray.ray_type);
        optixTrace(params.gas,ray.origin,ray.direction,ray.tmin,ray.tmax,0.f,255,
                   OPTIX_RAY_FLAG_NONE,0,1,0,lo,hi,kind);
    }
    prd.hops--;
}
#include "photon_lookup.cuh"
#include "curves.cuh"
#include "port/material_normal.cuh"
#include "port/material_glass.cuh"
#include "port/material_light.cuh"
#include "medium.cuh"
#include "advanced.cuh"
#include "bsdf.cuh"
#include "callables.cuh"

RT_METHOD Ray current_ray(){
    return make_Ray(optixGetWorldRayOrigin(),optixGetWorldRayDirection(),optixGetPayload_2(),
                    optixGetRayTmin(),optixGetRayTmax());
}
RT_METHOD float3 geometric(uint3 t) {
    const float3 *v=params.scene.vertices;
    return normalize(cross(v[t.y]-v[t.x],v[t.z]-v[t.x]));
}
extern "C" __global__ void __anyhit__visibility() {
    const unsigned id=optixGetPrimitiveIndex();
    const bool curve=nx_curve_hit();
    const NxFace& f=curve?params.scene.curves[id].face:params.scene.faces[id];
    const MaterialData& m=params.scene.materials[f.material];
    if(!params.opt.backvis && m.type!=MAT_CLIP && m.type!=MAT_DIELECTRIC&&m.type!=MAT_MIST&&m.type!=MAT_INTERFACE&&
       dot(curve?nx_curve_normal():geometric(params.scene.indices[id]),optixGetWorldRayDirection())>0.f){
        optixIgnoreIntersection(); return;
    }
    if((optixGetPayload_2()==AMBIENT_RAY||optixGetPayload_2()==NX_PROBE) && (m.type==MAT_GLASS||m.type==MAT_DIELECTRIC||
        m.type==MAT_CLIP||m.type==MAT_ILLUM||m.type==MAT_MIST||m.type==MAT_INTERFACE)){optixIgnoreIntersection();return;}
    if(m.type==MAT_ILLUM && m.proxy<0 && (optixGetPayload_2()!=SHADOW_RAY||
        f.surface!=-payload<PerRayData_shadow>().target-1))optixIgnoreIntersection();
}
#include "trace_events.cuh"
extern "C" __global__ void __miss__environment(){
    Ray ray=current_ray();
    if(ray.ray_type==NX_PROBE){optixSetPayload_0(0);return;}
    if(ray.ray_type==AMBIENT_RAY)return;
    if(ray.ray_type==SHADOW_RAY){
        auto& p=payload<PerRayData_shadow>();
        if(p.relay)return;
        auto incoming=p.rcoef;
        float3 a=shadow_extinction(p.medium,ray.tmax);p.rcoef*=a;
        nx_miss(ray,p);p.result*=a;
        if(params.log.events&&p.target>=0&&unsigned(p.target)<params.scene.nl&&params.log.follow)
            nx_event(ray,p,incoming,nullptr,params.scene.lights[p.target].object,true);
    }else{
        auto& p=payload<PerRayData_radiance>();
        auto incoming=p.rcoef;
        float3 a=attenuation(p.medium.extinction,ray.tmax);p.rcoef*=a;
        nx_miss(ray,p);p.result=p.result*a+(1.f-a)*p.medium.albedo*params.opt.ambval;
        if(params.log.events)nx_event(ray,p,incoming,nullptr,p.nx_source,true);
    }
}
template<class P> RT_METHOD bool nx_skip(IntersectData& d,P& prd){
    if(d.mat.type==MAT_MIST){mist(d,prd);return true;}
    if(d.mat.type==MOD_ALIAS)return true;
    if(d.mat.type==MAT_CLIP){
        if(dot(d.world_geometric_normal,d.ray_direction)<0.f) prd.mask|=d.mat.mask;
        else {
            bool alt=(prd.mask&d.mat.mask)&&prd.inside>0&&d.mat.proxy>=0;
            prd.mask&=~d.mat.mask;
            if(alt){d.mat=params.scene.materials[d.mat.proxy];return false;}
        }
        return true;
    }
    if(d.mat.mask&prd.mask) {
        prd.inside+=dot(d.world_geometric_normal,d.ray_direction)<0.f?1:-1;
        return true;
    }
    return false;
}
RT_METHOD void shade(IntersectData d,PerRayData_radiance& p) {
    if(d.mat.type==MAT_MIRROR){
        if(d.mat.proxy!=-2&&!p.ambient_depth){
            if(d.mat.proxy<0)d.mat.type=MOD_ALIAS;
            else d.mat=params.scene.materials[d.mat.proxy];
        }else{
            if(dot(d.world_geometric_normal,d.ray_direction)>0.f)return;
            d.mat.type=MAT_METAL;
        }
    }
    if(nx_skip(d,p)) {
        float eps=ray_start(d.hit,d.ray_direction,d.world_geometric_normal,RAY_START);
        Ray next=make_Ray(d.hit,d.ray_direction,RADIANCE_RAY,eps,p.tmax<RAY_END?p.tmax-d.t:RAY_END);
        float old=p.tmax;p.tmax=next.tmax;
        nx_trace(next,p);p.distance+=d.t;p.tmax=old;return;
    }
    while(d.mat.type==MAT_ILLUM) {
        if(d.mat.proxy<0)return;
        d.mat=params.scene.materials[d.mat.proxy];
    }
    if(!p.depth&&params.opt.do_irrad&&
       (d.mat.type==MAT_PLASTIC||d.mat.type==MAT_METAL||d.mat.type==MAT_TRANS||
        d.mat.type==MAT_PLASTIC2||d.mat.type==MAT_METAL2||d.mat.type==MAT_TRANS2||is_brdf(d.mat.type)||is_bsdf(d.mat.type)))
        d.mat=params.scene.materials[0];
    p.distance=d.t;
    double3 input=p.rcoef;
    switch(d.mat.type) {
        case MAT_PLASTIC2:case MAT_METAL2:case MAT_TRANS2:
        case MAT_PLASTIC:case MAT_METAL:case MAT_TRANS:case MAT_MIRROR:
            run_surface(NX_NORMAL,d,p);break;
        case MAT_GLASS:p=closest_hit_glass_radiance(d,p);break;
        case MAT_DIELECTRIC:case MAT_INTERFACE:refract_surface(d,p);break;
        case MAT_DIRECT1:case MAT_DIRECT2:redirect(d,p);break;
        case MAT_BSDF:case MAT_ABSDF:run_surface(NX_WINDOW,d,p);break;
        case MAT_LIGHT:case MAT_GLOW:case MAT_SPOT:
            p=closest_hit_light_radiance(d,p);input=p.rcoef;break;
        default:if(is_brdf(d.mat.type))run_surface(NX_BRDF,d,p);else{nx_report(8);return;}
    }
    contribution(input,p.result,d.ray_direction,d.mat.contrib_index,d.mat.contrib_function,&d);
}
RT_METHOD void shade_shadow(IntersectData d,PerRayData_shadow& p){
    if(d.mat.type==MAT_MIRROR&&!(d.mat.mask&p.mask)){
        const NxRelay *r=p.relay?params.scene.relays+p.relay-1:nullptr;
        if(r&&unsigned(d.surface_id)>=r->first&&unsigned(d.surface_id)<r->last){
            float c=-dot(d.world_geometric_normal,d.ray_direction);
            if(c<=FTINY)return;
            float3 u=normalize(d.ray_direction+(2.f*c)*d.world_geometric_normal);
            PerRayData_shadow q=p;q.relay=r->prev;q.rcoef*=d.mat.color;
            nx_trace(make_Ray(d.hit,u,SHADOW_RAY,ray_start(d.hit,u,d.world_geometric_normal,RAY_START),RAY_END),q);
            p.result=d.mat.color*q.result;
            contribution(p.rcoef,p.result,d.ray_direction,d.mat.contrib_index,d.mat.contrib_function,&d);
            return;
        }
        if(d.mat.proxy==-2)return;
        if(d.mat.proxy<0)d.mat.type=MOD_ALIAS;
        else d.mat=params.scene.materials[d.mat.proxy];
    }
    if(nx_skip(d,p)) {
        Ray next=make_Ray(d.hit,d.ray_direction,SHADOW_RAY,
            ray_start(d.hit,d.ray_direction,d.world_geometric_normal,RAY_START),RAY_END);
        nx_trace(next,p);return;
    }
    if(p.relay||d.surface_id!=-p.target-1)while(d.mat.type==MAT_ILLUM) {
        if(d.mat.proxy<0)return;
        d.mat=params.scene.materials[d.mat.proxy];
    }
    double3 input=p.rcoef;
    switch(d.mat.type){
        case MAT_PLASTIC2:case MAT_METAL2:case MAT_TRANS2:
        case MAT_PLASTIC:case MAT_METAL:case MAT_TRANS:case MAT_MIRROR:
            p=closest_hit_normal_shadow(d,p);break;
        case MAT_GLASS:p=closest_hit_glass_shadow(d,p);break;
        case MAT_DIELECTRIC:case MAT_INTERFACE:refract_shadow(d,p);break;
        case MAT_DIRECT1:case MAT_DIRECT2:redirect_shadow(d,p);break;
        case MAT_BSDF:case MAT_ABSDF:window_shadow(d,p);break;
        case MAT_BRTDF:{
            CalContext c=from_surface(d,faceforward(d.world_shading_normal,-d.ray_direction,d.world_geometric_normal));
            float3 k=vector_expr(*c.pattern,c,3);
            if(fmaxf(k)>FTINY){
                p.rcoef*=k;
                nx_trace(make_Ray(d.hit,d.ray_direction,SHADOW_RAY,ray_start(d.hit,RAY_START),RAY_END),p);
                p.result*=k;
            }
            break;
        }
        case MAT_LIGHT:case MAT_GLOW:case MAT_SPOT:case MAT_ILLUM:
            if(p.relay)return;
            p=closest_hit_light_shadow(d,p);input=p.rcoef;break;
        default:if(!is_brdf(d.mat.type))nx_report(9);return;
    }
    contribution(input,p.result,d.ray_direction,d.mat.contrib_index,d.mat.contrib_function,&d);
}
#include "mixture.cuh"
extern "C" __global__ void __closesthit__surface(){
    const unsigned id=optixGetPrimitiveIndex();
    const bool curve=nx_curve_hit();
    const NxFace f=curve?params.scene.curves[id].face:params.scene.faces[id];
    const Ray ray=current_ray();
    IntersectData d={};
    d.mat=params.scene.materials[f.material];d.surface_id=f.surface;
    d.ray_direction=ray.direction; d.ray_type=ray.ray_type;
    d.t=ray.tmax;d.hit=ray.origin+ray.direction*d.t;
    if(curve){
        d.world_geometric_normal=d.world_shading_normal=nx_curve_normal();
        // Original analytic primitives set both local surface coordinates to zero.
        d.u=d.v=0.f;
    }else{
        const uint3 t=params.scene.indices[id];
        const float2 uv=optixGetTriangleBarycentrics();
        // Reconstruct on the triangle, preserving constant plane coordinates.
        // origin + t * direction alone can put a secondary ray outside a thin wall.
        const float3 *v=params.scene.vertices;
        const float3 origin=v[t.x],e1=v[t.y]-origin,e2=v[t.z]-origin;
        d.hit=origin+(uv.x*e1+uv.y*e2);
        const float a=1.f-uv.x-uv.y;
        const float3 *n=params.scene.normals;
        const NxUV *tc=params.scene.uv;
        d.world_geometric_normal=geometric(t);
        d.world_shading_normal=normalize(n[t.x]*a+n[t.y]*uv.x+n[t.z]*uv.y);
        if(dot(d.world_shading_normal,d.world_shading_normal)<0.1f)
            d.world_shading_normal=d.world_geometric_normal;
        if(dot(d.world_shading_normal,d.world_geometric_normal)<0.f)
            d.world_shading_normal=-d.world_shading_normal;
        d.u=a*tc[t.x].u+uv.x*tc[t.y].u+uv.y*tc[t.z].u;
        d.v=a*tc[t.x].v+uv.x*tc[t.y].v+uv.y*tc[t.z].v;
    }
    if(ray.ray_type==AMBIENT_RAY){
        if(d.mat.type==MAT_PLASTIC||d.mat.type==MAT_METAL||d.mat.type==MAT_TRANS||is_brdf(d.mat.type)||
           d.mat.type==MAT_PLASTIC2||d.mat.type==MAT_METAL2||d.mat.type==MAT_TRANS2){
            if(d.mat.params.n.ambincl||params.opt.do_irrad){
                NxSeed& seed=params.amb.seeds[nx_index()];
                seed.pos=d.hit;
                seed.dir=dot(d.world_geometric_normal,ray.direction)>0.f?-d.world_shading_normal:d.world_shading_normal;
            }
        }
        return;
    }
    float3 offset=make_float3(0.f);
    float3 pattern=nx_function(f.pattern,ray.direction,d.world_geometric_normal,d.hit,d.t,d.u,d.v,&offset);
    if(dot(offset,offset)>0.f){
        float3 adjusted=normalize(d.world_shading_normal+offset);
        if(dot(adjusted,adjusted)>.5f)d.world_shading_normal=adjusted;
    }
    d.mat.color*=pattern;d.pigment=pattern;
    if(ray.ray_type==SHADOW_RAY) {
        auto& p=payload<PerRayData_shadow>();
        auto incoming=p.rcoef;
        boundary_before(d,p);
        float3 a=shadow_extinction(p.medium,d.t);p.rcoef*=a;
        shade_mix(d,p);p.result*=a;
        bool target=!p.relay&&d.surface_id==-p.target-1;
        if(params.log.events&&(!target||params.log.follow))nx_event(ray,p,incoming,&d,f.object,target);
        return;
    }
    PerRayData_radiance &p=payload<PerRayData_radiance>();
    if(params.mode==NX_MAIN&&!params.opt.immediate&&p.hops==1){
        NxOutput &out=params.result[nx_index()];
        out.geometric=d.t;out.normal=d.world_geometric_normal;out.snormal=d.world_shading_normal;
        out.hit=d.hit;out.object=f.object;out.material=d.mat.object;out.pattern=pattern;
        out.u=d.u;out.v=d.v;
        if(params.opt.castonly){p.distance=d.t;return;}
    }
    const auto incoming=p.rcoef;
    boundary_before(d,p);
    float3 att=attenuation(p.medium.extinction,d.t);
    float3 added=fmaxf(p.medium.albedo)>0.f?scatter(ray,p,d.t,att):make_float3(0.f);
    p.rcoef*=att;
    shade_mix(d,p);
    p.result=p.result*att+added;p.mirror*=att;
    if(params.log.events)nx_event(ray,p,incoming,&d,f.object,true);
}
#include "sampling.cuh"
extern "C" __global__ void __raygen__main() {
    unsigned i=nx_index();
    if(i>=params.count)return;
    if(params.mode==NX_LOCATIONS){nx_location(i);return;}
    if(params.mode==NX_HEMISPHERE||params.mode==NX_SUPER){nx_sample(i);return;}
    NxOutput &out=params.result[i];
    out=NxOutput{};out.object=out.material=out.source=-1;
    out.distance=out.mirrored=out.geometric=RAY_END;out.pattern=make_float3(1.f);
    NxRay r=params.rays[i];
    if(!r.valid)return;
    rand_state state={nx_hash(unsigned(params.offset+i)^nx_hash(unsigned((params.offset+i)>>32))^params.opt.seed)};
    PerRayData_radiance prd={};
    prd.medium=params.opt.volume;
    prd.state=&state;prd.weight=1.f;prd.tmax=r.limit>FTINY?r.limit:RAY_END;
    prd.distance=prd.mirror_distance=RAY_END;prd.rcoef=make_double3(1.);
    setupPayload(prd);
    if(params.opt.immediate){
        IntersectData d={};
        d.mat=params.scene.materials[0];d.ray_direction=-r.dir;
        d.hit=r.origin;d.world_geometric_normal=d.world_shading_normal=r.dir;d.surface_id=-1;
        out.hit=r.origin;out.geometric=0.f;out.normal=out.snormal=r.dir;
        run_surface(NX_NORMAL,d,prd);
    } else {
        Ray ray=make_Ray(r.origin,r.dir,RADIANCE_RAY,ray_start(r.origin,RAY_START),prd.tmax);
        nx_trace(ray,prd);
    }
    checkFinite(prd.result);
    out.color=prd.result;out.mirror=prd.mirror;out.distance=prd.distance;
    out.mirrored=prd.mirror_distance;out.count=prd.ray_count;
}
