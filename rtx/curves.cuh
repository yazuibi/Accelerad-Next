// Analytic, open-sided Radiance primitives. The scene builder bakes the
// instance transforms; both top-level instances use identity transforms.
// Hit kind 1 is in the OptiX custom range and disjoint from native triangles.
#pragma once
RT_METHOD bool nx_curve_hit(){return optixGetHitKind()==1u;}
RT_METHOD float3 nx_curve_normal(){
    return make_float3(__uint_as_float(optixGetAttribute_0()),__uint_as_float(optixGetAttribute_1()),
                       __uint_as_float(optixGetAttribute_2()));
}
RT_METHOD bool nx_report_curve(double t,double x,double y,double z,float sign){
    const float distance=float(t);
    if(!isfinite(distance)||!(distance>optixGetRayTmin()&&distance<=optixGetRayTmax()))return false;
    double length2=x*x+y*y+z*z;
    if(!(length2>0.))return false;
    double scale=double(sign)/sqrt(length2);
    return optixReportIntersection(distance,1u,__float_as_uint(float(x*scale)),__float_as_uint(float(y*scale)),
                                   __float_as_uint(float(z*scale)));
}
extern "C" __global__ void __intersection__curve(){
    const NxCurve& c=params.scene.curves[optixGetPrimitiveIndex()];
    const float3 o=optixGetObjectRayOrigin(),d=optixGetObjectRayDirection();
    // Keep coefficient and root calculations in double precision. This avoids
    // the cancellation in float b*b-a*c for distant, small-radius objects.
    double x=double(o.x)-c.p.x,y=double(o.y)-c.p.y,z=double(o.z)-c.p.z;
    double dx=d.x,dy=d.y,dz=d.z;
    double ax=c.axis.x,ay=c.axis.y,az=c.axis.z;
    if(c.kind==NX_BALL){ax=ay=az=0.;}
    else{
        double inv=1./sqrt(ax*ax+ay*ay+az*az);
        ax*=inv;ay*=inv;az*=inv;
    }
    const double h=ax*x+ay*y+az*z,dh=ax*dx+ay*dy+az*dz;
    if(c.kind==NX_ANNULUS){
        if(dh==0.)return;
        double t=-h/dh;
        x+=t*dx;y+=t*dy;z+=t*dz;
        double r=x*x+y*y+z*z;
        if(r>=double(c.r0)*c.r0&&r<=double(c.r1)*c.r1)nx_report_curve(t,ax,ay,az,c.sign);
        return;
    }
    x-=h*ax;y-=h*ay;z-=h*az;
    dx-=dh*ax;dy-=dh*ay;dz-=dh*az;
    const double slope=c.kind==NX_FRUSTUM?(double(c.r1)-c.r0)/c.height:0.;
    const double radius=c.r0+h*slope,dr=dh*slope;
    const double a=dx*dx+dy*dy+dz*dz-dr*dr;
    const double b=x*dx+y*dy+z*dz-radius*dr;
    const double k=x*x+y*y+z*z-radius*radius;
    double lo=0.,hi=0.;
    if(a==0.){
        if(b==0.)return;
        lo=hi=-.5*k/b;
    }else{
        double disc=fma(-a,k,b*b);
        if(!(disc>=0.))return;
        double q=-b-copysign(sqrt(disc),b);
        if(q==0.)lo=hi=-b/a;
        else{
            lo=q/a;hi=k/q;
            if(lo>hi){double tmp=lo;lo=hi;hi=tmp;}
        }
    }
    for(int i=0;i<2;i++){
        double t=i?hi:lo;
        if(i&&float(lo)==float(hi))break;
        if(!(t>optixGetRayTmin()&&t<=optixGetRayTmax()))continue;
        double hit=h+t*dh;
        if(c.kind==NX_FRUSTUM&&(hit<0.||hit>c.height))continue;
        double m=(c.r0+slope*hit)*slope;
        if(nx_report_curve(t,x+t*dx-m*ax,y+t*dy-m*ay,z+t*dz-m*az,c.sign))return;
    }
}
