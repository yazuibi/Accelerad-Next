// Device-side CAL: immutable bytecode, bounded private stack, no device malloc.
// The direct callable isolates the expression interpreter from the recursive
// trace programs and is shared by patterns, texture coordinates and custom bins.
#pragma once
#include "port/noise.cuh"
struct CalContext {
    const NxPattern *pattern;
    float3 d,n,p;
    float distance,u,v;
    float3 input,pert,color,target;
    float extra[2];
    unsigned error;
};
RT_METHOD float component(float3 v,int i){return i==0?v.x:i==1?v.y:v.z;}
RT_METHOD double channel(CalContext& c,int i){
    const NxPattern *q=c.pattern;
    if(i<=3)return component(c.d,i-1);
    if(i<=6)return component(c.n,i-4);
    if(i<=9)return component(c.p,i-7);
    if(i==10||i==25)return c.distance;
    if(i==11)return clamp(-dot(c.d,c.n),-1.f,1.f);
    if(i==12)return q?q->scale:1.f;
    if(i<=15)return q?q->t[i-13]:0.f;
    if(i<=24)return q?q->m[(i-16)/3+3*((i-16)%3)]:double((i-16)%4==0);
    if(i<=27)return i==26?c.u:c.v;
    if(i<=30)return component(c.pert,i-28);
    if(i==31)return clamp(-dot(c.d,c.pert),-1.f,1.f);
    if(i<=34)return component(c.color,i-32);
    return component(c.target,i-35);
}
extern "C" __device__ double __direct_callable__cal(unsigned pc,CalContext* cp) {
    CalContext& ctx=*cp;
    double stack[NX_STACK],saved[NX_SAVED];
    unsigned cache[(NX_SAVED+31)/32]={},ret[NX_SAVED];
    int top=0,nret=0;
    while(pc<params.scene.ncode){
        NxInstruction x=params.scene.code[pc++];
        // Instruction and stack bounds have already been checked by the host.
        double b=0.,z=0.;
        switch(x.op){
            case OP_STOP:return stack[0];
            case OP_NUM:stack[top++]=x.value;continue;
            case OP_INPUT:stack[top++]=x.arg<3?component(ctx.input,x.arg):ctx.extra[x.arg-3];continue;
            case OP_FETCH:
                if(cache[x.arg/32]&(1u<<(x.arg&31)))stack[top++]=saved[x.arg];
                else{ret[nret++]=pc;pc=unsigned(x.value);}
                continue;
            case OP_KEEP:
                saved[x.arg]=stack[top-1];cache[x.arg/32]|=1u<<(x.arg&31);pc=ret[--nret];continue;
            case OP_CHAN:stack[top++]=channel(ctx,x.arg);continue;
            case OP_IF:if(stack[--top]<=0.)pc=x.arg;continue;
            case OP_JUMP:pc=x.arg;continue;
            case OP_SELECT:{
                double choice=stack[--top];
                if(choice<-.5||choice>=x.arg+.5){ctx.error=22;return 0.;}
                int k=int(choice+.5);
                if(!k){stack[top++]=double(x.arg);pc=unsigned(x.value);}
                else pc=params.scene.code[pc+k-1].arg;
                continue;
            }
            case OP_NEG:stack[top-1]=-stack[top-1];continue;
            case OP_NOISE_X:case OP_NOISE_Y:case OP_NOISE_Z:case OP_NOISE:case OP_FNOISE:{
                top-=3;double *pt=stack+top;
                if(x.op==OP_FNOISE)z=fnoise3(pt);
                else{
                    z=perlin_noise(pt[0],pt[1],pt[2]);
                    if(x.op!=OP_NOISE)z=noise3partial(z,pt,x.op-OP_NOISE_X);
                }
                stack[top++]=z;continue;
            }
        }
        if(x.arg==2)b=stack[--top];
        double a=stack[top-1];
        switch(x.op){
            case OP_ARG:{
                const NxPattern *p=ctx.pattern;
                if(!p||a>=p->nargs+.5){ctx.error=23;return 0.;}
                int k=int(a+.5);
                z=k<1?p->nargs:params.scene.data[p->first+k-1];break;
            }
            case OP_ADD:z=a+b;break;
            case OP_SUB:z=a-b;break;
            case OP_MUL:z=a*b;break;
            case OP_DIV:z=b!=0.?a/b:0.;break;
            case OP_POW:z=pow(a,b);break;
            case OP_ACOS:z=acos(a);break;
            case OP_ASIN:z=asin(a);break;
            case OP_ATAN:z=atan(a);break;
            case OP_ATAN2:z=atan2(a,b);break;
            case OP_CEIL:z=ceil(a);break;
            case OP_COS:z=cos(a);break;
            case OP_EXP:z=exp(a);break;
            case OP_FLOOR:z=floor(a);break;
            case OP_LOG:z=log(a);break;
            case OP_LOG10:z=log10(a);break;
            case OP_MAX:z=fmax(a,b);break;
            case OP_MIN:z=fmin(a,b);break;
            case OP_RAND:a*=1./(1.+a*a)+2.71828182845904;a+=.785398163397447-floor(a);
                a=1.e5/a;z=a-floor(a);break;
            case OP_SIN:z=sin(a);break;
            case OP_SQRT:z=sqrt(a);break;
            case OP_TAN:z=tan(a);break;
            case OP_ERF:z=erf(a);break;
            case OP_ERFC:z=erfc(a);break;
            default:ctx.error=20;return 0.;
        }
        stack[top-1]=isfinite(z)?z:0.;
    }
    ctx.error=21;return 0.;
}
RT_METHOD double evaluate(int expr,CalContext& ctx){
    double x=optixDirectCall<double,unsigned,CalContext*>(0,unsigned(expr),&ctx);
    if(ctx.error)nx_report(ctx.error);
    return x;
}
RT_METHOD CalContext context(const NxPattern* p,float3 d,float3 n,float3 hit,
                              float distance,float u,float v){
    CalContext c={};
    c.pattern=p;
    if(p){
        c.d=mul33(p->m,d);c.n=mul33(p->m,n);
        c.p=distance>=RAY_END*.99f?make_float3(0.f):
            mul33(p->m,hit)*p->scale+make_float3(p->t[0],p->t[1],p->t[2]);
        c.distance=distance*p->scale;
    } else {c.d=d;c.n=n;c.p=hit;c.distance=distance;}
    c.u=u;c.v=v;c.pert=c.n;return c;
}
// Tensor product of 1-D interpolants with Radiance's harmonic extrapolation.
// Equivalent to datavalue() in src/rt/data.c. 1..5 axes, either spacing order.
RT_METHOD float interpolate(const NxTexture& tex,const float values[5]){
    const float* storage=params.scene.data;
    unsigned strides[5],start=tex.first,stride=1;
    float2 w[5];
    for(int j=int(tex.nd)-1;j>=0;--j){
        const NxAxis& a=tex.axis[j];float v=values[j];
        if(a.n==1){w[j]={1.f,0.f};strides[j]=0;continue;}
        unsigned i=0;float t;
        if(a.offset==0xffffffffu){
            float x=(v-a.origin)/a.size*(a.n-1);
            i=unsigned(clamp(x,0.f,float(a.n-2)));t=x-i;
        }else{
            const float* pts=storage+a.offset;
            unsigned upper=a.n-1;
            while(upper>i+1){
                unsigned mid=(i+upper)>>1;
                if((v>=pts[mid])==(a.size>0.f))i=mid;
                else upper=mid;
            }
            t=(v-pts[i])/(pts[i+1]-pts[i]);
        }
        w[j]=t>2.f?make_float2(-1.f,2.f)/(t+1.f):
             t< -1.f?make_float2(2.f,-1.f)/(-t):make_float2(1.f-t,t);
        strides[j]=stride;start+=stride*i;stride*=a.n;
    }
    float sum=0.f;
    for(unsigned mask=0;mask<(1u<<tex.nd);++mask){
        unsigned k=start;float weight=1.f;
        for(unsigned j=0;j<tex.nd;j++){
            if(mask&(1u<<j)){k+=strides[j];weight*=w[j].y;}
            else weight*=w[j].x;
        }
        sum+=weight*storage[k];
    }
    return sum;
}
RT_METHOD float3 nx_pattern(const NxPattern& p,CalContext& c){
    if(p.tex>=0){
        float coord[5];
        for(unsigned j=0;j<params.scene.textures[p.tex].nd;++j)
            coord[j]=float(evaluate(p.coord[j],c));
        float a[3]={};
        for(int j=0;j<(p.inputs?p.inputs:p.n);j++)a[j]=interpolate(params.scene.textures[p.tex+j],coord);
        c.input=make_float3(a[0],a[1],a[2]);
    }
    float v[3];
    for(int j=0;j<p.n;j++)v[j]=float(evaluate(p.expr[j],c));
    return p.n==1?make_float3(v[0]):make_float3(v[0],v[1],v[2]);
}
RT_METHOD float3 inverse_vector(const NxPattern& p,float3 x){
    return make_float3(dot(x,make_float3(p.m[0],p.m[3],p.m[6])),
                       dot(x,make_float3(p.m[1],p.m[4],p.m[7])),
                       dot(x,make_float3(p.m[2],p.m[5],p.m[8])));
}
RT_METHOD float3 nx_letter(const NxPattern& p,float3 pos){
    float3 v=pos-make_float3(p.t[0],p.t[1],p.t[2]);
    float x=dot(v,make_float3(p.m[0],p.m[1],p.m[2]));
    float y=dot(v,make_float3(p.m[3],p.m[4],p.m[5]));
    bool found=false;
    if(x>=0&&y>=0){
        float line=floorf(y);y=(line+1-y)*255.f;
        const float* values=params.scene.data+p.first;
        for(int k=0;k<p.n;){
            float row=values[k++],left=values[k++];
            int n=int(values[k++]);
            if(row>line)break;
            if(row==line&&x>=left&&x<left+255.f){
                bool inside=false;
                for(int j=0,last=n-1;j<n;last=j++){
                    float x0=values[k+last*2],y0=values[k+last*2+1];
                    float x1=values[k+j*2],y1=values[k+j*2+1];
                    if((y0>y)!=(y1>y)&&x-left<x0+(y-y0)*(x1-x0)/(y1-y0))inside=!inside;
                }
                if(inside){found=true;break;}
            }
            k+=2*n;
        }
    }
    int a=found?0:3;
    return make_float3(p.a[a],p.a[a+1],p.a[a+2]);
}
