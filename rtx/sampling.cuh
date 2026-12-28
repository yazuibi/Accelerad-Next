// OptiX 9 passes for seed projection and stratified hemisphere sampling.
// Adapted from ambient_sample_generator.cu. See notices/Accelerad.txt.
#pragma once
RT_METHOD float3 nx_cosine(float3 n,float x,float y) {
    float3 u=getperpendicular(n),v=cross(n,u);
    float2 s;
    SDsquare2disk(s,x,y);
    return normalize(u*s.x+v*s.y+n*sqrtf(fmaxf(0.f,1.f-dot(s,s))));
}
RT_METHOD void nx_location(unsigned i) {
    const auto& a=params.amb;
    NxSeed &dest=a.seeds[i];dest=NxSeed{};
    NxRay r={};
    rand_state rng={nx_hash(i^nx_hash(a.level)^params.opt.seed)};
    if(a.level){
        NxSeed parent=a.parents[i%a.nparent];
        r.origin=parent.pos;
        r.dir=nx_cosine(parent.dir,urandom(&rng),urandom(&rng));
    }else{
        unsigned sample=unsigned((NxU64(i)*a.ninput)/params.count);
        r=params.rays[sample];
        if(!r.valid)return;
        if(params.opt.immediate){dest.pos=r.origin;dest.dir=r.dir;return;}
        if(params.opt.grid>0){
            float z=1.f-2.f*((i+0.5f)/params.count);
            float phi=2.39996322973f*i,rxy=sqrtf(fmaxf(0.f,1.f-z*z));
            r.dir=make_float3(cosf(phi)*rxy,sinf(phi)*rxy,z);
            r.limit=RAY_END;
        }
    }
    unsigned lo=0,hi=0,kind=AMBIENT_RAY;
    float t0=ray_start(r.origin,RAY_START),t1=r.limit>FTINY?r.limit:RAY_END;
    if(t1>t0)optixTrace(params.gas,r.origin,r.dir,t0,t1,0.f,255,OPTIX_RAY_FLAG_NONE,0,1,0,lo,hi,kind);
}
RT_METHOD void nx_sample(unsigned i) {
    const auto& a=params.amb;
    unsigned n=a.side,idx=i/(n*n);
    NxSeed p=a.parents[idx];
    NxSample& sample=a.samples[i];
    unsigned count=params.mode==NX_SUPER?a.extra[i]:1u;
    if(!count)return;
    rand_state rng={nx_hash(i+a.start*n*n)^nx_hash(params.opt.seed+a.level+params.mode*64u)};
    for(unsigned b=0;b<count;++b){
        float x=0.1f+0.8f*urandom(&rng),y=0.1f+0.8f*urandom(&rng);
        float3 dir=nx_cosine(p.dir,((i%n)+y)/n,((i/n%n)+x)/n);
        PerRayData_radiance prd={};
        prd.medium=params.opt.volume;prd.state=&rng;
        prd.weight=ldexpf(1.f,-int(a.level+1));
        prd.tmax=RAY_END;
        prd.rcoef=make_double3(double(prd.weight));
        prd.depth=prd.ambient_depth=a.level+1;
        setupPayload(prd);
        Ray ray=make_Ray(p.pos,dir,RADIANCE_RAY,ray_start(p.pos,dir,p.dir,RAY_START),RAY_END);
        nx_trace(ray,prd);
        checkFinite(prd.result);
        bool first=params.mode!=NX_SUPER;
        float d=fmaxf(prd.distance,FTINY);
        if(first||d*sample.d<1.f){
            sample.d=1.f/d;
            sample.p=p.pos+dir*fminf(d,50.f*params.opt.maxarad+1000.f);
        }
        if(first)sample.v=prd.result;
        else sample.v+=(prd.result-sample.v)/float(b+2u);
    }
}
