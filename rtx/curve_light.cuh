// Aggregate finite curved emitters by actual object, not by an artificial
// triangulation. Image sources are rigid reflections (including translation).
#pragma once
RT_METHOD unsigned curve_samples(const NxCurve& c,float3 hit,unsigned path,float weight){
    unsigned base=c.kind==NX_FRUSTUM?8u:1u;
    if(params.opt.srcsizerat<=FTINY)return base;
    float3 center=image_source(path,c.p+c.axis*(.5f*c.height),true);
    float span=(2.f*c.r1+c.height)*weight;
    float dist=params.opt.srcsizerat*length(center-hit);
    float ratio=span/fmaxf(dist,1.e-10f);
    return unsigned(fminf(128.f,fmaxf(float(base),ceilf(ratio*ratio))));
}
RT_METHOD float curve_light(const NxCurve& c,float3 hit,unsigned path,float u,float v,
                            float3& direction,float& maximum){
    const float3 center=image_source(path,c.p,true);
    float3 p=center-hit;
    float3 z=normalize(image_source(path,c.axis,false));
    // For spherical lights sample the exact subtended cone from a point
    // outside, or the full directional sphere for an inward-facing bubble.
    if(c.kind==NX_BALL){
        float d=length(p),r=c.r0;
        bool inside=d<r;
        if(inside!=(c.sign<0.f)||d==r)return 0.f;
        if(d>0.f)z=p/d;
        float3 x=getperpendicular(z),y=cross(z,x);
        float a=1.f;
        if(!inside){
            float sr=r/d;
            a=sr*sr/(1.f+sqrtf(fmaxf(0.f,1.f-sr*sr)));
        }else a=2.f;
        float w=u*a;
        float phi=2.f*M_PIf*v;
        direction=normalize((1.f-w)*z+sqrtf(fmaxf(0.f,w*(2.f-w)))*(cosf(phi)*x+sinf(phi)*y));
        maximum=(d+r)*1.0001f;
        return 2.f*M_PIf*a;
    }
    float3 x=getperpendicular(z),y=cross(z,x);
    float phi=2.f*M_PIf*v;
    float3 radial=cosf(phi)*x+sinf(phi)*y;
    float3 normal=z;
    float area;
    if(c.kind==NX_ANNULUS){
        float r2=(c.r1-c.r0)*(c.r1+c.r0);
        p+=sqrtf(c.r0*c.r0+u*r2)*radial;
        area=M_PIf*r2;
    }else{
        // Uniform side area, including the limit r0==r1. No end caps.
        float dr=c.r1-c.r0,h=c.height;
        float r=sqrtf(c.r0*c.r0+u*dr*(c.r0+c.r1));
        float axial=u*(c.r0+c.r1)/fmaxf(c.r0+r,1.e-30f);
        p+=h*axial*z+r*radial;
        float slant=sqrtf(h*h+dr*dr);
        normal=c.sign*(h*radial-dr*z)/slant;
        area=M_PIf*(c.r0+c.r1)*slant;
    }
    float d2=dot(p,p);
    if(!(d2>0.f))return 0.f;
    float distance=sqrtf(d2);
    maximum=distance*1.0001f;
    direction=p/distance;
    return area*fmaxf(0.f,-dot(normal,direction))/d2;
}
