// GPU port of m_brdf.c, m_direct.c and ashikhmin.c (Radiance, License.txt).
#pragma once
RT_METHOD bool is_brdf(unsigned t){
    return t==MAT_BRTDF||t==MAT_MFUNC||t==MAT_TFUNC||t==MAT_PFUNC||
           t==MAT_MDATA||t==MAT_PDATA||t==MAT_TDATA||t==MAT_ASHIKHMIN;
}
RT_METHOD CalContext from_surface(const IntersectData& d,float3 n){
    const NxPattern& f=params.scene.patterns[d.mat.fn];
    CalContext c=context(&f,d.ray_direction,d.world_geometric_normal,d.hit,d.t,d.u,d.v);
    c.pert=mul33(f.m,n);c.color=d.mat.color;return c;
}
RT_METHOD float3 vector_expr(const NxPattern& f,CalContext& c,int j){
    float3 a;
    a.x=float(evaluate(f.expr[j],c));a.y=float(evaluate(f.expr[j+1],c));a.z=float(evaluate(f.expr[j+2],c));
    return a;
}
RT_METHOD float schlick(float x){float f=1.f-clamp(x,0.f,1.f);return f*f*f*f*f;}
RT_METHOD float3 ashik_direct(const IntersectData& d,float3 l,float omega,const NORMDAT& nd){
    float cosine=dot(nd.pnorm,l);
    if(cosine<=FTINY)return make_float3(0.f);
    float3 c=nd.mcolor*(M_1_PIf*(1.f-schlick(cosine)));
    float3 h=normalize(l-d.ray_direction);
    float u=dot(nd.tangent,h),v=dot(cross(nd.pnorm,nd.tangent),h);
    float z=clamp(dot(h,nd.pnorm),0.f,1.f);
    float xpower=d.mat.params.n.rough,ypower=d.mat.params.n.second;
    float exponent=(xpower*u*u+ypower*v*v)/fmaxf(1.f-z*z,1.e-16f);
    c+=nd.scolor*(powf(z,exponent)*sqrtf((1.f+xpower)*(1.f+ypower))
                /(8.f*M_PIf*fmaxf(FTINY,dot(l,h))*fmaxf(cosine,nd.pdot)));
    return c*(cosine*omega);
}
RT_METHOD float3 xml_direct(const IntersectData&,float3,float,const NORMDAT&);
NX_CALL float3 custom_direct_impl(const IntersectData& d,float3 dir,float omega,const NORMDAT& nd){
    unsigned type=d.mat.type;
    if(type==MAT_BSDF||type==MAT_ABSDF)return xml_direct(d,dir,omega,nd);
    if(type==MAT_ASHIKHMIN)return ashik_direct(d,dir,omega,nd);
    float cosL=dot(nd.pnorm,dir);
    bool transmit=cosL<0.f;
    float3 diff=make_float3(0.f);
    if(type==MAT_BRTDF)diff=transmit?nd.prdir:nd.mcolor;
    else diff=nd.mcolor*(transmit?nd.tdiff:nd.rdiff);
    float3 res=diff*M_1_PIf;
    float k=transmit?nd.tspec:nd.rspec;
    if(k>FTINY){
        CalContext c=from_surface(d,nd.pnorm);
        const NxPattern& f=*c.pattern;
        float3 l=mul33(f.m,dir);
        c.input=l;c.extra[0]=omega;
        float3 sp;
        if(type==MAT_BRTDF){
            float t[3]={};
            for(int j=0;j<3;j++)if(f.expr[6+j]>=0)t[j]=float(evaluate(f.expr[6+j],c));
            sp=make_float3(t[0],t[1],t[2]);
        }else{
            if(f.tex>=0){
                const auto& tex=params.scene.textures[f.tex];
                float coord[5];
                for(unsigned j=0;j<tex.nd;j++)coord[j]=float(evaluate(f.coord[j],c));
                c.input=make_float3(interpolate(tex,coord),l.x,l.y);
                c.extra[0]=l.z;c.extra[1]=omega;
            }
            sp=make_float3(float(evaluate(f.expr[0],c)));
            if(transmit||type==MAT_MFUNC||type==MAT_MDATA)sp*=nd.mcolor;
        }
        if(bright(sp)>FTINY)res+=sp*k;
    }
    return res*(fabsf(cosL)*omega);
}
RT_METHOD void specular(const IntersectData& d,PerRayData_radiance& p,
                        float3 coeff,float3 dir,bool mirror,bool turn,unsigned diffuse=0){
    PerRayData_radiance q={};
    if(dot(dir,dir)<.5f||!rayorigin(q,p,coeff,turn?1:0,diffuse))return;
    if(!turn&&q.tmax<RAY_END)q.tmax-=d.t;
    setupPayload(q);
    nx_trace(make_Ray(d.hit,dir,RADIANCE_RAY,ray_start(d.hit,dir,d.world_geometric_normal,RAY_START),q.tmax),q);
    float3 col=coeff*q.result;p.result+=col;
    if(mirror){p.mirror+=col;p.mirror_distance=d.t+rayDistance(q);}
    else if(!diffuse)p.distance=d.t+rayDistance(q);
    resolvePayload(p,q);
}
RT_METHOD void brdf(const IntersectData& d,PerRayData_radiance& p){
    NORMDAT nd={};nd.custom=&d;nd.hit=d.hit;
    bool front=dot(d.world_geometric_normal,d.ray_direction)<0.f;
    nd.normal=front?d.world_geometric_normal:-d.world_geometric_normal;
    nd.pnorm=front?d.world_shading_normal:-d.world_shading_normal;
    nd.pdot=fmaxf(.001f,-dot(nd.pnorm,d.ray_direction));
    float3 albedo=d.mat.color,trans=make_float3(0.f);
    if(d.mat.type==MAT_ASHIKHMIN){
        nd.mcolor=albedo;nd.scolor=d.mat.back+(1.f-d.mat.back)*schlick(nd.pdot);
        nd.tangent=material_axis(d,nd.pnorm);
        if(bright(d.mat.back)<=params.opt.specthresh+FTINY)albedo+=nd.scolor;
        else{
            float a=d.mat.params.n.rough+1.f,b=d.mat.params.n.second+1.f;
            float phi=2.f*M_PIf*urandom(p.state);
            float2 w=make_float2(cosf(phi)*rsqrtf(a),sinf(phi)*rsqrtf(b));
            w/=length(w);
            float z=powf(urandom(p.state),1.f/(a*w.x*w.x+b*w.y*w.y));
            float3 h=nd.pnorm*z+(nd.tangent*w.x+cross(nd.pnorm,nd.tangent)*w.y)*sqrtf(fmaxf(0.f,1.f-z*z));
            float3 out=reflect(d.ray_direction,h);float ldot=dot(out,nd.pnorm);
            if(dot(out,nd.normal)>0.f&&ldot>0.f)
                specular(d,p,nd.scolor*(ldot/fmaxf(ldot,nd.pdot)),out,false,true,1);
        }
    }else if(d.mat.type==MAT_BRTDF){
        CalContext c=from_surface(d,nd.pnorm);
        const NxPattern& f=*c.pattern;
        nd.mcolor=albedo=front?albedo:d.mat.back*d.pigment;
        nd.prdir=trans=d.mat.trans*d.pigment;
        nd.rspec=nd.tspec=1.f;
        specular(d,p,vector_expr(f,c,3),d.ray_direction,false,false);
        specular(d,p,vector_expr(f,c,0),reflect(d.ray_direction,nd.pnorm),true,true);
    }else{
        nd.mcolor=albedo;nd.rspec=d.mat.params.n.spec;
        nd.trans=d.mat.params.n.trans*(1.f-nd.rspec);
        nd.tspec=nd.trans*d.mat.params.n.tspec;
        nd.tdiff=nd.trans-nd.tspec;nd.rdiff=1.f-nd.rspec-nd.trans;
        trans=albedo*nd.trans;albedo*=1.f-nd.trans;
    }
    if(fmaxf(albedo)>FTINY)p.result+=multambient(albedo,nd.normal,nd.pnorm,nd.hit,d.mat.params.n.ambincl,p);
    if(fmaxf(trans)>FTINY)p.result+=multambient(trans,-nd.normal,-nd.pnorm,nd.hit,d.mat.params.n.ambincl,p);
    p.result+=nx_direct(nd,d,p);
}
RT_METHOD void redirect(const IntersectData& d,PerRayData_radiance& p){
    CalContext c=from_surface(d,d.world_shading_normal);
    const auto& f=*c.pattern;
    for(int i=0;i<f.n;i+=4){
        float k=float(evaluate(f.expr[i],c));if(k<=FTINY)continue;
        float3 dir=normalize(inverse_vector(f,vector_expr(f,c,i+1)));
        specular(d,p,make_float3(k),dir,false,false);
    }
}
RT_METHOD void redirect_shadow(const IntersectData& d,PerRayData_shadow& p){
    CalContext c=from_surface(d,d.world_shading_normal);
    const auto& f=*c.pattern;
    c.target=c.d;
    for(int i=0;i<f.n;i+=4){
        float k=float(evaluate(f.expr[i],c));if(k<=FTINY)continue;
        float3 dir=normalize(inverse_vector(f,vector_expr(f,c,i+1)));
        if(dot(dir,dir)<.5f)continue;
        PerRayData_shadow q=p;q.rcoef*=k;
        nx_trace(make_Ray(d.hit,dir,SHADOW_RAY,ray_start(d.hit,dir,d.world_geometric_normal,RAY_START),RAY_END),q);
        p.result+=k*q.result;
    }
}
