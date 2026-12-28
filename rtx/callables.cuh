// Keep heavy programs behind OptiX callable SBT records. A surface can call
// ambient or direct, each can trace. A direct callable may call CAL or XML.
#pragma once
struct CustomCall {
    const IntersectData* d;
    float3 direction;
    float omega;
    const NORMDAT* nd;
    float3 result;
};
extern "C" __device__ void __direct_callable__custom(CustomCall* q){
    q->result=custom_direct_impl(*q->d,q->direction,q->omega,*q->nd);
}
NX_CALL float3 custom_direct(const IntersectData& d,float3 direction,float omega,const NORMDAT& nd){
    CustomCall call={&d,direction,omega,&nd};
    optixDirectCall<void,CustomCall*>(NX_CUSTOM,&call);
    return call.result;
}
struct AmbientCall {float3 a,n,p,h;unsigned include;PerRayData_radiance* pld;};
extern "C" __device__ void __continuation_callable__ambient(AmbientCall* x){
    auto& r=*x->pld;
    float3 caustic=make_float3(0.f);
    if(params.scene.pm.nphotons){
        int kind=has_map(NX_CONTRIB_MAP)?NX_CONTRIB_MAP:has_map(NX_PRECOMP)?NX_PRECOMP:NX_GLOBAL;
        if(has_map(kind)&&(r.ambient_depth||params.opt.ambounce<0)){
            x->a*=density(kind,x->h,x->p,r,x->a);
            return;
        }
        if(!r.ambient_depth||!has_map(kind)){
            int k=has_map(NX_CONTRIB_MAP)?NX_CONTRIB_MAP:NX_CAUSTIC;
            if(has_map(k))caustic=x->a*density(k,x->h,x->p,r,x->a,k==NX_CONTRIB_MAP);
        }
    }
    x->a=ambient_impl(x->a,x->n,x->p,x->h,x->include,r)+caustic;
}
NX_CALL float3 multambient(float3 a,const float3& n,const float3& p,const float3& h,
                           const unsigned& include,PerRayData_radiance& prd){
    AmbientCall call={a,n,p,h,include,&prd};
    optixContinuationCall<void,AmbientCall*>(NX_AMBIENT,&call);
    return call.a;
}
struct LightCall {
    const NORMDAT* nd;const IntersectData* d;PerRayData_radiance* p;
    float3 result;
};
extern "C" __device__ void __continuation_callable__direct(LightCall* x){
    x->result=direct_impl(*x->nd,*x->d,*x->p);
}
NX_CALL float3 nx_direct(const NORMDAT& nd,const IntersectData& data,PerRayData_radiance& prd){
    if(has_map(NX_DIRECT_MAP)){
        float3 coefficient=nd.custom?custom_direct(data,nd.pnorm,M_PIf,nd):nd.mcolor*nd.rdiff;
        return coefficient*density(NX_DIRECT_MAP,nd.hit,nd.pnorm,prd,coefficient);
    }
    if(!params.scene.na&&!params.scene.nl)return make_float3(0.f);
    LightCall call={&nd,&data,&prd};
    optixContinuationCall<void,LightCall*>(NX_DIRECT,&call);
    return call.result;
}
extern "C" __device__ void __continuation_callable__normal(const IntersectData* d,PerRayData_radiance* p){
    *p=closest_hit_normal_radiance(*d,*p);
}
extern "C" __device__ void __continuation_callable__brdf(const IntersectData* d,PerRayData_radiance* p){
    brdf(*d,*p);
}
extern "C" __device__ void __continuation_callable__window(const IntersectData* d,PerRayData_radiance* p){
    window_radiance(*d,*p);
}
RT_METHOD void run_surface(int index,const IntersectData& d,PerRayData_radiance& p){
    optixContinuationCall<void,const IntersectData*,PerRayData_radiance*>(index,&d,&p);
}
