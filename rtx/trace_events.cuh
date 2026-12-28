#pragma once
// Each log has exactly one OptiX launch index. No atomics or extra allocations
// in picture, matrix or normal batch mode. Never log a prepass or a probe.
RT_METHOD void nx_extra(NxEvent& e,const PerRayData_radiance& p){
    e.mirror=p.mirror;e.weight=p.weight;e.distance=p.distance;e.mirrored=p.mirror_distance;
}
RT_METHOD void nx_extra(NxEvent& e,const PerRayData_shadow& p){
    e.weight=fmaxf(e.coefficient);e.distance=e.geometric;e.mirrored=RAY_END;
}
template<class P>
NX_CALL void nx_event(const Ray& ray,const P& p,double3 coefficient,const IntersectData* hit,int object,bool active){
    if(params.mode!=NX_MAIN||!params.log.events)return;
    unsigned index=*params.log.used;
    if(index>params.log.capacity)return;
    *params.log.used=index+1;
    if(index==params.log.capacity)return;
    NxEvent e={};
    e.origin=ray.origin;e.dir=ray.direction;e.object=object;e.color=p.result;
    e.coefficient=active?make_float3(float(coefficient.x),float(coefficient.y),float(coefficient.z)):make_float3(0.f);
    e.level=p.hops>0?p.hops-1:0;
    e.geometric=RAY_END;e.pattern=make_float3(1.f);
    if(hit){
        e.geometric=hit->t;e.point=hit->hit;e.normal=hit->world_geometric_normal;
        e.snormal=hit->world_shading_normal;e.pattern=hit->pigment;
        e.u=hit->u;e.v=hit->v;
    }
    nx_extra(e,p);
    params.log.events[index]=e;
}
