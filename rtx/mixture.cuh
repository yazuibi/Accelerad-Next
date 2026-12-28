// Flatten nested foreground/background materials with a small explicit stack.
// Each nonzero branch receives its share of the contribution and ray weight.
#pragma once
RT_METHOD bool mixed(unsigned t){return t==MIX_FUNC||t==MIX_TEXT||t==MIX_DATA||t==MIX_PICT;}
RT_METHOD void leaf(IntersectData& d,PerRayData_shadow& p){shade_shadow(d,p);}
RT_METHOD void leaf(IntersectData& d,PerRayData_radiance& p){shade(d,p);}
RT_METHOD void branch(PerRayData_shadow& p,float k){p.rcoef*=k;}
RT_METHOD void branch(PerRayData_radiance& p,float k){p.rcoef*=k;p.weight*=k;p.ray_count=0;}
RT_METHOD void combine(PerRayData_shadow& p,const PerRayData_shadow& q,float k){
    p.result+=q.result*k;
}
RT_METHOD void combine(PerRayData_radiance& p,const PerRayData_radiance& q,float k){
    p.result+=q.result*k;p.mirror+=q.mirror*k;
    if(k>=.5f||p.distance>=RAY_END){p.distance=q.distance;p.mirror_distance=q.mirror_distance;}
    p.ray_count+=q.ray_count;
}
template<class P> RT_METHOD void shade_mix(IntersectData d,P& p){
    // Common and mixed materials share one dispatch site in the OptiX program.
    struct Branch {int mat,pattern;float k;};
    Branch stack[16];int top=1;
    stack[0]={-2,-1,1.f};
    P original=p;
    while(top){
        Branch b=stack[--top];
        if(b.k<=FTINY)continue;
        IntersectData child=d;
        if(b.mat==-1)child.mat.type=MOD_ALIAS;
        else if(b.mat>=0){
            child.mat=params.scene.materials[b.mat];
            float3 offset=make_float3(0.f);
            child.pigment*=nx_function(b.pattern,d.ray_direction,d.world_geometric_normal,d.hit,d.t,d.u,d.v,&offset);
            child.mat.color*=child.pigment;
            if(dot(offset,offset)>0.f)child.world_shading_normal=normalize(d.world_shading_normal+offset);
        }
        if(mixed(child.mat.type)){
            if(top+2>16){nx_report(24);return;}
            float ratio=clamp(nx_function(child.mat.fn,d.ray_direction,d.world_geometric_normal,d.hit,d.t,d.u,d.v).x,0.f,1.f);
            stack[top++]={child.mat.alt,child.mat.child1,b.k*(1.f-ratio)};
            stack[top++]={child.mat.proxy,child.mat.child0,b.k*ratio};
            continue;
        }
        P q=original;
        if(b.mat!=-2)branch(q,b.k);
        leaf(child,q);
        if(b.mat==-2){p=q;return;}
        combine(p,q,b.k);
    }
    contribution(original.rcoef,p.result,d.ray_direction,d.mat.contrib_index,d.mat.contrib_function,&d);
}
