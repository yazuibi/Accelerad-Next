// Native GPU evaluation of WINDOW matrices and tensor trees. Coordinate
// conventions follow src/common/bsdf_m.c, bsdf_t.c and src/rt/m_bsdf.c.
#pragma once
RT_METHOD bool is_bsdf(unsigned t){return t==MAT_BSDF||t==MAT_ABSDF;}
RT_METHOD float thickness(const IntersectData& d){
    if(d.mat.type!=MAT_BSDF)return 0.f;
    CalContext c=from_surface(d,d.world_shading_normal);
    return float(evaluate(c.pattern->expr[0],c))/c.pattern->scale;
}
RT_METHOD int xml_index(unsigned offset,float3 v,float* area){
    const float* a=params.scene.data+offset;int n=int(a[0]),j=0;
    float z=fabsf(v.z),hi=1.f;
    for(int i=0;i<n;i++){
        float lo=a[2*i+1];int count=int(a[2*i+2]);
        if(z>lo||i==n-1){
            float angle=atan2f(v.y,v.x)*(.5f*M_1_PIf);
            if(angle<0.f)angle+=1.f;
            if(area)*area=M_PIf*(hi*hi-lo*lo)/count;
            return j+int(angle*count+.5f)%count;
        }
        j+=count;hi=lo;
    }
    return -1;
}
RT_METHOD float3 xml_direction(unsigned offset,unsigned j,rand_state* rng){
    const float* a=params.scene.data+offset;int n=int(a[0]);
    float high=1.f;
    for(int i=0;i<n;++i){
        float low=a[2*i+1];unsigned count=unsigned(a[2*i+2]);
        if(j<count){
            float angle=2.f*M_PIf*(j+urandom(rng)-.5f)/count;
            float z2=low*low+(high*high-low*low)*urandom(rng),r=sqrtf(fmaxf(0.f,1.f-z2));
            return make_float3(cosf(angle)*r,sinf(angle)*r,sqrtf(z2));
        }
        high=low;j-=count;
    }
    return make_float3(0.f);
}
RT_METHOD float2 unit_square(float x,float y){
    float r=sqrtf(x*x+y*y),phi=atan2f(y,x);
    if(phi< -M_PI_4f)phi+=2.f*M_PIf;
    float a,b;
    if(phi<M_PI_4f){a=r;b=phi*r/M_PI_4f;}
    else if(phi<3.f*M_PI_4f){b=r;a=(M_PI_2f-phi)*r/M_PI_4f;}
    else if(phi<5.f*M_PI_4f){a=-r;b=(M_PIf-phi)*r/M_PI_4f;}
    else{b=-r;a=(phi-3.f*M_PI_2f)*r/M_PI_4f;}
    return .5f+.5f*make_float2(a,b);
}
RT_METHOD float tensor(unsigned offset,unsigned dim,const float* v,float* area){
    float local[4];
    for(unsigned j=0;j<dim;++j)local[j]=clamp(v[j],0.f,.99999994f);
    float width=1.f;
    for(int depth=0;depth<=48;++depth){
        const float* node=params.scene.data+offset;
        int logsize=int(node[0]);
        if(logsize>=0){
            unsigned index=0,n=1u<<logsize;
            for(unsigned k=0;k<dim;k++)index=index*n+unsigned(local[k]*n);
            if(area)*area=M_PIf*width*width/float(n*n);
            return node[1+index];
        }
        unsigned branch=0;
        for(unsigned k=0;k<dim;k++){
            local[k]*=2.f;
            if(local[k]>=1.f){branch|=1u<<k;local[k]-=1.f;}
        }
        offset=__float_as_uint(node[1+branch]);width*=.5f;
    }
    nx_report(30);return 0.f;
}
struct BSQuery { const NxBSDF* xml; float3 in,out; float3 value;float area; };
RT_METHOD int xml_selection(const NxBSDF& b,bool front,bool through,bool& reverse){
    reverse=false;
    int id=(front?0:1)+(through?2:0);
    if(through&&!b.lobe[id].kind){reverse=true;id^=1;}
    return id;
}
// Direct-call boundary keeps complex tree code out of the recursive stack.
extern "C" __device__ void __direct_callable__window(BSQuery* q){
    const auto& b=*q->xml;
    float3 v=q->in,l=q->out;
    bool reverse,through=(v.z>0)!=(l.z>0);
    const auto& lob=b.lobe[xml_selection(b,v.z>0,through,reverse)];
    if(!lob.kind)return;
    if(reverse){float3 t=v;v=l;l=t;}
    if(lob.kind==2){
        int i=xml_index(lob.iv,-v,nullptr),j=xml_index(lob.ov,l,&q->area);
        if(unsigned(i)>=lob.ninc||unsigned(j)>=lob.nout)return;
        const float* data=params.scene.data+lob.root[0]+(i*lob.nout+j)*lob.channels;
        q->value=lob.channels==1?make_float3(*data):make_float3(data[0],data[1],data[2]);
        return;
    }
    float grid[4];
    if(lob.kind==3){
        float phi=-atan2f(-v.y,-v.x),co=cosf(phi),si=sinf(phi);
        float2 o=unit_square(co*l.x-si*l.y,si*l.x+co*l.y);
        grid[0]=(.5f-FTINY)-.5f*sqrtf(v.x*v.x+v.y*v.y);grid[1]=o.x;grid[2]=o.y;
    }else{
        float2 i=unit_square(-v.x,-v.y),o=unit_square(l.x,l.y);
        grid[0]=i.x;grid[1]=i.y;grid[2]=o.x;grid[3]=o.y;
    }
    float y=tensor(lob.root[0],lob.kind,grid,&q->area);
    q->value=make_float3(y);
    if(lob.channels==3){
        float u=tensor(lob.root[1],lob.kind,grid,nullptr),vv=tensor(lob.root[2],lob.kind,grid,nullptr);
        if(vv>FTINY){
            float X=y*9.f*u/(4.f*vv),Z=y*(12.f-3.f*u-20.f*vv)/(4.f*vv);
            q->value=fmaxf(make_float3(0.f),mul33(b.xyz,make_float3(X,y,Z)));
        }
    }
}
RT_METHOD float3 xml_lookup(const NxBSDF& b,float3 v,float3 l,float* area=nullptr){
    BSQuery q={&b,v,l,make_float3(0.f),0.f};
    optixDirectCall<void,BSQuery*>(1,&q);
    if(area)*area=q.area;
    return q.value;
}
struct WindowAxes {
    float3 x,y,z;
    __device__ float3 local(float3 a)const{return make_float3(dot(x,a),dot(y,a),dot(z,a));}
    __device__ float3 world(float3 a)const{return a.x*x+a.y*y+a.z*z;}
};
RT_METHOD WindowAxes xml_frame(const IntersectData& d){
    float3 z=d.world_shading_normal;
    float3 up=material_axis(d,z,d.mat.type==MAT_BSDF?1:0);
    return {cross(up,z),up,z};
}
RT_METHOD float3 xml_through(const NxBSDF& b,float3 v){
    bool rev;
    const auto& lob=b.lobe[xml_selection(b,v.z>0,true,rev)];
    if(!lob.kind)return make_float3(0.f);
    float area=0.f;
    float3 color=xml_lookup(b,v,-v,&area);
    if(area>1.5f*lob.min_proj||bright(color)*area<=.001f)return make_float3(0.f);
    return area*color;
}
RT_METHOD float3 xml_direct(const IntersectData& d,float3 dir,float omega,const NORMDAT& nd){
    const NxBSDF& b=params.scene.bsdf[d.mat.alt];
    WindowAxes frame=xml_frame(d);
    float3 out=frame.local(-d.ray_direction),in=frame.local(dir);
    bool same=(out.z>0)==(in.z>0);
    float3 diff=same?nd.mcolor:nd.prdir;
    float area;
    float3 lobe=xml_lookup(b,in,out,&area);
    if(!same&&d.mat.type==MAT_ABSDF&&fmaxf(nd.scolor)>0.f&&
       dot(in+out,in+out)<area*M_1_PIf)lobe=make_float3(0.f);
    return (diff*M_1_PIf+lobe*d.pigment)*(fabsf(in.z)*omega);
}
RT_METHOD float3 xml_sample(const NxBSDF& b,float3 v,bool through,rand_state* rng,
                            float3& dir,float& area){
    bool reverse;
    const auto& l=b.lobe[xml_selection(b,v.z>0,through,reverse)];
    if(!l.kind)return make_float3(0.f);
    float sign=((v.z>0)!=through)?1.f:-1.f;
    if(l.kind==2&&!reverse){
        int i=xml_index(l.iv,-v,nullptr);
        if(unsigned(i)>=l.ninc)return make_float3(0.f);
        const float* cdf=params.scene.data+l.cdf+i*l.nout;
        float total=cdf[l.nout-1];if(!(total>0.f))return make_float3(0.f);
        float target=urandom(rng)*total;
        unsigned lo=0,hi=l.nout-1;
        while(lo<hi){unsigned mid=(lo+hi)/2;if(cdf[mid]<target)lo=mid+1;else hi=mid;}
        dir=xml_direction(l.ov,lo,rng);dir.z*=sign;
        float3 rgb=xml_lookup(b,v,dir,&area);
        float prob=(cdf[lo]-(lo?cdf[lo-1]:0.f))/total;
        return prob>0.f?rgb*(area/prob):make_float3(0.f);
    }
    // Tree and reciprocal matrix sampling use the projected hemisphere measure.
    float a=2.f*M_PIf*urandom(rng),z=sqrtf(urandom(rng)),r=sqrtf(1.f-z*z);
    dir=make_float3(r*cosf(a),r*sinf(a),sign*z);
    return M_PIf*xml_lookup(b,v,dir,&area);
}
RT_METHOD void window_radiance(IntersectData d,PerRayData_radiance& p){
    const NxBSDF& b=params.scene.bsdf[d.mat.alt];
    WindowAxes frame=xml_frame(d);float3 v=frame.local(-d.ray_direction);
    bool front=v.z>0.f;
    float thick=thickness(d);
    if(fabsf(thick)>FTINY&&(!p.depth||((thick>0.f)!=front))){
        specular(d,p,make_float3(1.f),d.ray_direction,false,false);return;
    }
    NORMDAT nd={};nd.custom=&d;nd.hit=d.hit;
    nd.normal=front?d.world_geometric_normal:-d.world_geometric_normal;
    nd.pnorm=front?frame.z:-frame.z;
    nd.mcolor=b.reflection[front?0:1]*d.pigment+(front?d.mat.color:d.mat.back*d.pigment);
    nd.prdir=(b.transmission+d.mat.trans)*d.pigment;
    if(d.mat.type==MAT_ABSDF){
        nd.scolor=xml_through(b,v)*d.pigment;
        specular(d,p,nd.scolor,d.ray_direction,false,false);
    }
    if(fmaxf(nd.mcolor)>FTINY)p.result+=multambient(nd.mcolor,nd.normal,nd.pnorm,d.hit,d.mat.params.n.ambincl,p);
    if(fmaxf(nd.prdir)>FTINY)p.result+=multambient(nd.prdir,-nd.normal,-nd.pnorm,
            d.hit-d.world_geometric_normal*thick,d.mat.params.n.ambincl,p);
    int n=params.opt.specjitter>1.5f?max(1,int(params.opt.specjitter*p.weight+.5f)):1;
    for(int t=0;t<2;t++){
        IntersectData child=d;if(t)child.hit-=d.world_geometric_normal*thick;
        for(int i=0;i<n;i++){
            float3 l=make_float3(0.f);float area=0;
            float3 coeff=xml_sample(b,v,t!=0,p.state,l,area)*d.pigment/n;
            if(fmaxf(coeff)<=FTINY)continue;
            if(t&&fmaxf(nd.scolor)>0.f&&dot(l+v,l+v)<area*M_1_PIf)continue;
            specular(child,p,coeff,normalize(frame.world(l)),false,true,1);
        }
    }
    p.result+=nx_direct(nd,d,p);
}
RT_METHOD void window_shadow(const IntersectData& d,PerRayData_shadow& p){
    float3 c=make_float3(1.f);
    if(d.mat.type==MAT_BSDF){
        if(fabsf(thickness(d))<=FTINY)return;
    }else c=xml_through(params.scene.bsdf[d.mat.alt],xml_frame(d).local(-d.ray_direction))*d.pigment;
    if(fmaxf(c)<=FTINY)return;
    p.rcoef*=c;
    nx_trace(make_Ray(d.hit,d.ray_direction,SHADOW_RAY,
        ray_start(d.hit,d.ray_direction,d.world_geometric_normal,RAY_START),RAY_END),p);
    p.result*=c;
}
