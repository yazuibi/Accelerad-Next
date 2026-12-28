// Device adaptation of the Radiance in-core kd-tree search, density and bias
// estimators in pmapkdt.c, pmutil.c and pmapbias.c (R. Schregle et al.).
#pragma once
struct NxPhotonQuery {
    int kind;
    bool caustic;
    float3 pos,normal,factor;
    const PerRayData_radiance* ray;
    float3 value;
};
RT_METHOD void sift(NxNear* q,unsigned size,unsigned pos,NxNear item){
    while(pos*2+1<size){
        unsigned child=pos*2+1;
        if(child+1<size&&q[child].d2<q[child+1].d2)++child;
        if(q[child].d2<=item.d2)break;
        q[pos]=q[child];pos=child;
    }
    q[pos]=item;
}
RT_METHOD void retain(NxNear* q,unsigned& n,unsigned capacity,NxNear item){
    if(n==capacity){sift(q,n,0,item);return;}
    unsigned j=n++;
    while(j&&q[(j-1)/2].d2<item.d2){q[j]=q[(j-1)/2];j=(j-1)/2;}
    q[j]=item;
}
RT_METHOD void order_near(NxNear* q,unsigned n){
    while(n>1){
        NxNear end=q[n-1];q[--n]=q[0];sift(q,n,0,end);
    }
}
RT_METHOD float radius2(NxNear a,NxNear b){
    float r=.5f*(sqrtf(a.d2)+sqrtf(b.d2));
    return fmaxf(1.e-25f,r*r);
}
RT_METHOD float chance(float d,float var) {
    if(var<=0.f)return d==0.f?1.f:0.f;
    return expf(-.5f*d*d/var);
}
NX_CALL unsigned bandwidth(NxNear* q,unsigned n,unsigned minimum,const NxPhoton* tree,rand_state* rng){
    // Same quadratic weights as BIASCOMP_WGT. Running moments avoid an extra
    // per-ray history allocation. Nearest entries are sorted ascending.
    order_near(q,n);
    unsigned low=min(n-1,minimum),high=n-1;
    float3 flux=make_float3(0.f),sum=flux,squares=flux;
    float weight=0.f;
    for(unsigned i=0;i<low;i++){
        flux+=tree[q[i].id].flux;
        float3 y=flux/radius2(q[i],q[i+1]);
        float w=float((i+1)*(i+1));
        sum+=w*y;squares+=w*y*y;weight+=w;
    }
    while(high>low+1){
        unsigned mid=(low+high)/2;
        float3 test=flux;
        for(unsigned j=low;j<mid;j++)test+=tree[q[j].id].flux;
        float3 y=test/radius2(q[mid-1],q[mid]);
        float3 mean=sum/weight,var=squares/weight-mean*mean,delta=y-mean;
        float p=(chance(delta.x,var.x)+chance(delta.y,var.y)+chance(delta.z,var.z))/3.f;
        if(urandom(rng)>=p)high=mid;
        else{
            float w=float(mid*mid);
            weight+=w;sum+=w*y;squares+=w*y*y;
            low=mid;flux=test;
        }
    }
    return low;
}
RT_METHOD float3 divide_channels(float3 a,float3 b){
    return make_float3(b.x?a.x/b.x:0.f,b.y?a.y/b.y:0.f,b.z?a.z/b.z:0.f);
}
extern "C" __device__ void __direct_callable__photon(NxPhotonQuery* args){
    const auto& store=params.scene.pm;
    const auto& map=store.maps[args->kind];
    const auto& ray=*args->ray;
    if(!map.count||!params.nearest)return;
    const auto tree=store.photons+map.offset;
    auto q=params.nearest+size_t(nx_index())*store.stride;
    bool pre=args->kind==NX_PRECOMP,volume=args->kind==NX_VOLUME,bySource=args->kind==NX_CONTRIB_MAP;
    unsigned capacity=pre?1:map.gather+1,n=0;
    float cutoff=map.radius2;
    // A balanced heap tree below 2^30 nodes needs at most 30 deferred children.
    unsigned stack[32],sp=0,node=1;
    float split[32];
    while(node){
        const auto& p=tree[node-1];
        float3 d=args->pos-p.pos;
        float d2=dot(d,d);
        if(d2<cutoff && (!args->caustic||p.caustic) &&
           (!bySource||!params.opt.bins||store.primaries[p.primary].start>=0) &&
           (volume||dot(args->normal,p.normal)>.02f*urandom(ray.state))){
            retain(q,n,capacity,NxNear{node-1,d2});
            if(n==capacity)cutoff=q[0].d2;
        }
        float t=p.axis==0?d.x:p.axis==1?d.y:d.z;
        unsigned near=2*node+unsigned(t>=0.f),far=2*node+unsigned(t<0.f);
        if(far<=map.count&&t*t<cutoff){stack[sp]=far;split[sp++]=t*t;}
        node=near<=map.count?near:0;
        while(!node&&sp){--sp;if(split[sp]<cutoff)node=stack[sp];}
    }
    if(pre){if(n)args->value=tree[q[0].id].flux;return;}
    if(n<2)return;
    unsigned first=1,last=n;
    float r2=0.f;
    if(map.minimum!=map.gather){
        last=bandwidth(q,n,map.minimum,tree,ray.state);first=0;
        r2=radius2(q[last-1],q[last]);
    }else{
        NxNear second=n>2&&q[2].d2>q[1].d2?q[2]:q[1];r2=radius2(q[0],second);
    }
    float inv=M_1_PIf*M_1_PIf/r2;
    if(volume)inv*=.1875f*rsqrtf(r2);
    float3 sum=make_float3(0.f);
    for(unsigned i=first;i<last;i++){
        const auto& p=tree[q[i].id];
        float3 power=p.flux*inv;
        if(volume){
            float g=ray.medium.g;
            float d=fmaxf(1.e-8f,1.f+g*g-2.f*g*dot(args->normal,p.normal));
            power*=(1.f-g*g)*rsqrtf(d)/d;
        }
        sum+=power;
        if(bySource&&params.opt.bins){
            const auto& src=store.primaries[p.primary];
            // The coefficient program itself multiplies by RGB for -V+.
            if(!params.opt.contrib){
                float3 emit=src.color;
                if(src.pattern>=0&&store.has_direction)
                    emit*=nx_function(src.pattern,src.direction,-src.direction,src.pos);
                power=divide_channels(power,emit);
            }
            IntersectData d={};d.hit=src.pos;d.ray_direction=src.direction;
            d.world_geometric_normal=-src.direction;
            contribution(ray.rcoef*args->factor*power,make_float3(1.f),src.direction,src.start,src.bin,&d);
        }
    }
    args->value=sum;
}
RT_METHOD float3 density(int kind,float3 position,float3 normal,const PerRayData_radiance& p,
                         float3 factor,bool caustic=false){
    NxPhotonQuery q={kind,caustic,position,normal,factor,&p,make_float3(0.f)};
    optixDirectCall<void,NxPhotonQuery*>(NX_PHOTON,&q);
    return q.value;
}
RT_METHOD bool has_map(int kind){return params.scene.pm.maps[kind].count!=0;}
