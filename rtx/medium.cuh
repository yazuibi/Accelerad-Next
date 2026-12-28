// Modern GPU path for dielectric.c, m_mist.c, rayparticipate() and srcscatter().
// No photon maps. The named-source list is the same bounded 32 source set.
#pragma once
RT_METHOD float3 extinction(float3 t){
    t=fmaxf(t,make_float3(1.e-40f));
    return fmaxf(make_float3(0.f),make_float3(-logf(t.x),-logf(t.y),-logf(t.z)));
}
RT_METHOD float3 attenuation(float3 ext,float d){
    return make_float3(expf(-ext.x*d),expf(-ext.y*d),expf(-ext.z*d));
}
RT_METHOD NxVolume solid_medium(const IntersectData& d,bool interior){
    if(!interior&&d.mat.type==MAT_DIELECTRIC)return params.opt.volume;
    NxVolume m={};
    m.extinction=extinction(interior?d.mat.color:d.mat.back*d.pigment);
    return m;
}
template<class P> RT_METHOD void boundary_before(const IntersectData& d,P& p){
    // A sensor may be inside a solid or an unclosed mist when the ray starts.
    if(d.mat.type==MAT_INTERFACE||d.mat.type==MAT_DIELECTRIC){
        p.medium=solid_medium(d,dot(d.world_geometric_normal,d.ray_direction)>0.f);
    }else if(d.mat.type==MAT_MIST&&dot(d.world_geometric_normal,d.ray_direction)>0.f){
        if((d.mat.groups&~p.sources)!=0u||
           fmaxf(d.mat.color+params.opt.volume.extinction-p.medium.extinction)>FTINY){
            p.medium.extinction+=d.mat.color;
            p.sources|=d.mat.groups;
            if(d.mat.back.x>=0.f)p.medium.albedo=d.mat.back;
            if(d.mat.asymmetry<=1.f)p.medium.g=d.mat.asymmetry;
        }
    }
}
template<class P> RT_METHOD void mist(const IntersectData& d,P& p){
    if(dot(d.world_geometric_normal,d.ray_direction)<0.f){
        p.medium.extinction+=d.mat.color;
        p.sources|=d.mat.groups;
        if(d.mat.back.x>=0.f)p.medium.albedo=d.mat.back;
        if(d.mat.asymmetry<=1.f)p.medium.g=d.mat.asymmetry;
    }else{
        p.medium.extinction=fmaxf(params.opt.volume.extinction,p.medium.extinction-d.mat.color);
        p.sources&=~d.mat.groups;
        if(d.mat.back.x>=0.f)p.medium.albedo=params.opt.volume.albedo;
        if(d.mat.asymmetry<=1.f)p.medium.g=params.opt.volume.g;
    }
}
RT_METHOD float3 shadow_extinction(const NxVolume& m,float dist){
    return attenuation(m.extinction*(1.f-m.albedo),dist);
}
NX_CALL float3 scatter(const Ray& ray,const PerRayData_radiance& p,float dist,float3 atten){
    const NxVolume& m=p.medium;
    float3 result=(1.f-atten)*m.albedo*params.opt.ambval;
    if(m.g>=1.f-FTINY||dist>=RAY_END*.99f)return result;
    int n=m.spacing>FTINY?int(clamp(dist/m.spacing+.5f,1.f,4096.f)):1;
    if(has_map(NX_VOLUME)){
        result=make_float3(0.f);
        for(int k=0;k<n;k++){
            float t=dist*(k+urandom(p.state))/n;
            float3 weight=attenuation(m.extinction,t)*m.extinction*m.albedo*(dist/n);
            if(fmaxf(weight)<=0.f)break;
            result+=weight*density(NX_VOLUME,ray.origin+t*ray.direction,ray.direction,p,weight);
        }
    }
    if(!p.sources)return result;
    for(unsigned i=0;i<params.scene.nl+params.scene.na;i++){
        bool near=i>=params.scene.nl;
        unsigned j=i-params.scene.nl;
        unsigned mask=near?params.scene.area[j].group:params.scene.lights[i].group;
        if(!(p.sources&mask))continue;
        for(int k=0;k<n;k++){
            float t=dist*(k+urandom(p.state))/n;
            float3 weight=attenuation(m.extinction,t)*m.extinction*m.albedo;
            if(fmaxf(weight)<FTINY)break;
            float3 pos=ray.origin+t*ray.direction,dir;
            float omega,limit=RAY_END;
            PerRayData_shadow q={};
            q.hops=p.hops;q.mask=p.mask;q.inside=p.inside;
            q.medium=p.medium;q.sources=p.sources;
            if(near){
                uint3 tri=params.scene.area[j].tri;
                q.target=-int(params.scene.area[j].surface)-1;
                if(tri.y==~0u){
                    float u=urandom(p.state),v=urandom(p.state);
                    omega=curve_light(params.scene.curves[tri.x],pos,0,u,v,dir,limit);
                }else{
                    float3 a=params.scene.vertices[tri.x]-pos,b=params.scene.vertices[tri.y]-pos,
                           c=params.scene.vertices[tri.z]-pos;
                    omega=solid_angle(a,b,c);float3 dest=(a+b+c)/3.f;
                    limit=length(dest)*1.0001f;dir=normalize(dest);
                }
            }else{
                DistantLight light=params.scene.lights[i];
                dir=normalize(light.pos);omega=light.solid_angle;q.target=i;
            }
            if(!(omega>0.f))continue;
            float f=fmaxf(1.e-6f,1.f+m.g*m.g-2.f*m.g*dot(ray.direction,dir));
            float phase=(1.f-m.g*m.g)*rsqrtf(f)/f;
            weight*=phase*omega*dist*(.25f*M_1_PIf)/n;
            q.rcoef=p.rcoef*weight;
            Ray s=make_Ray(pos,dir,SHADOW_RAY,ray_start(pos,RAY_START),limit);
            nx_trace(s,q);
            result+=weight*q.result;
        }
    }
    return result;
}
struct Fresnel {
    float refl,trans;
    float3 mirror,refract;
    bool entering;
};
RT_METHOD Fresnel refraction(const IntersectData& d){
    Fresnel f={};
    f.entering=dot(d.world_geometric_normal,d.ray_direction)<0.f;
    float3 n=f.entering?d.world_shading_normal:-d.world_shading_normal;
    float3 g=f.entering?d.world_geometric_normal:-d.world_geometric_normal;
    if(dot(n,d.ray_direction)>=0.f)n=g;
    float eta=d.mat.params.r_index/d.mat.index2;
    if(f.entering)eta=1.f/eta;
    float c1=clamp(-dot(n,d.ray_direction),1.e-6f,1.f);
    float k=1.f-eta*eta*(1.f-c1*c1);
    f.refl=1.f;
    f.mirror=reflect(d.ray_direction,n);
    if(dot(f.mirror,g)<0.f)f.mirror=reflect(d.ray_direction,g);
    if(k>FTINY){
        float c2=sqrtf(k);
        float a=(c1-eta*c2)/(c1+eta*c2),b=(c2-eta*c1)/(c2+eta*c1);
        f.refl=.5f*(a*a+b*b);f.trans=(1.f-f.refl)*eta*eta;
        f.refract=normalize(eta*d.ray_direction+(eta*c1-c2)*n);
        if(dot(f.refract,g)>0.f)f.refract=normalize(eta*d.ray_direction+(eta*c1-c2)*g);
    }
    return f;
}
RT_METHOD void refract_surface(const IntersectData& d,PerRayData_radiance& p){
    Fresnel f=refraction(d);
    for(int j=0;j<2;++j){
        float k=j?f.refl:f.trans;
        if(k<=0.f)continue;
        PerRayData_radiance q={};
        if(!rayorigin(q,p,make_float3(k),1,0))continue;
        if(!j)q.medium=solid_medium(d,f.entering);
        float3 dir=j?f.mirror:f.refract;
        setupPayload(q);
        nx_trace(make_Ray(d.hit,dir,RADIANCE_RAY,ray_start(d.hit,dir,d.world_geometric_normal,RAY_START),q.tmax),q);
        p.result+=k*q.result;
        if(j){p.mirror=k*q.result;p.mirror_distance=d.t+rayDistance(q);}
        else p.distance=d.t+rayDistance(q);
        resolvePayload(p,q);
    }
}
RT_METHOD void refract_shadow(const IntersectData& d,PerRayData_shadow& p){
    Fresnel f=refraction(d);if(f.trans<=0.f)return;
    p.medium=solid_medium(d,f.entering);p.rcoef*=double(f.trans);
    nx_trace(make_Ray(d.hit,f.refract,SHADOW_RAY,
        ray_start(d.hit,f.refract,d.world_geometric_normal,RAY_START),RAY_END),p);
    p.result*=f.trans;
}
