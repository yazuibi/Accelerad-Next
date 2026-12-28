/*
 * Accelerad Next scene adapter. Uses the original object table, octree reader,
 * mesh decoder and polygon triangulator. Geometric conversions follow
 * optix_radiance.c (Nathaniel Jones, MIT, see notices/Accelerad.txt).
 */
#include "accelerad_copyright.h"
#include "scene.h"
#include "otypes.h"
#include "source.h"
#include "ambient.h"
#include "func.h"
#include "data.h"
#include "face.h"
#include "cone.h"
#include "mesh.h"
#include "instance.h"
#include "triangulate.h"
#include "paths.h"
#include "otspecial.h"
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <share.h>
#include <errno.h>

typedef struct {
    NxVec *v,*n;
    NxUV *tc;
    NxIndex *idx;
    NxArea *area;
    int *area_id;unsigned cids,ngroups;
    const char* groups[32];
    NxFace *faces;
    NxCurve *curves;
    unsigned ncurves,ccurves,curve_lights;
    MaterialData *mat;
    DistantLight *lights;
    NxPattern *pat;
    NxBin *basis;
    NxRelay *relays;
    unsigned nrelay,crelay,planes;
    NxBSDF *bsdf;
    const char** bname;
    unsigned nbsdf,cbsdf,cbname;
    NxInstruction *code;
    NxTexture *textures;
    float *data;
    unsigned ncode,ccode,nt,ctex,nvalues,cvalues;
    unsigned nv,nf,nm,nl,na,np,nclips;
    unsigned cv,cn,ct,ci,ca,cf,cm,cl,cp;
    unsigned instances,meshes,skipped;
    const NxRequest *r;
    int *map,*pmap;
    unsigned capacity;
} Scene;
typedef struct {int *v;unsigned cap;} BoundIndices;
typedef struct {
    MAT4 matrix;
    int flip,override;
    int local,override_pattern;
    MAT4 inverse;
    double invscale;
    BoundIndices materials,patterns;
} Placement;
typedef struct {
    Scene *s;
    Placement *xf;
    int mat,id,pattern;
    unsigned first;
} Surface;
static int active=0;
static void *reserve(void* old,unsigned *cap,size_t elem,unsigned need){
    if(need>*cap){
        unsigned n=*cap?*cap:64;
        if(need>INT_MAX/2u)error(USER,"scene exceeds addressable GPU index range");
        while(n<need)n*=2;
        old=realloc(old,elem*n);
        if(!old)error(SYSTEM,"out of memory staging GPU scene");
        *cap=n;
    }
    return old;
}
#define FIT(a,c,k) s->a=reserve(s->a,&s->c,sizeof(*s->a),k)
static void resize_map(Scene *s) {
    if(s->capacity>=(unsigned)nobjects)return;
    unsigned old=s->capacity,mirror=old;
    FIT(map,capacity,(unsigned)nobjects);
    s->pmap=reserve(s->pmap,&mirror,sizeof(int),(unsigned)nobjects);
    for(unsigned k=old;k<s->capacity;k++)s->map[k]=s->pmap[k]=-1;
}
static void dispose(Scene *s){
    free(s->v);free(s->n);free(s->tc);free(s->idx);free(s->faces);free(s->curves);
    free(s->area);free(s->area_id);free(s->mat);free(s->lights);free(s->pat);free(s->basis);
    free(s->map);free(s->pmap);
    free(s->code);free(s->textures);free(s->data);free(s->bsdf);free(s->relays);free(s->bname);
}
static int matches(const char* name,const char* base){
    const char* f=name;
    while(*name){if(*name=='/'||*name=='\\')f=name+1;name++;}
    return !_stricmp(f,base);
}
#include "expression.h"
#include "xml_bsdf.h"
static int pattern(Scene *s,OBJREC *rec,int level) {
    if(level>=32)objerror(rec,USER,"GPU modifier chain is too deep");
    int id=objndx(rec);
    if(s->pmap[id]!=-1)return s->pmap[id]==-2?-1:s->pmap[id];
    if(rec->otype==MOD_ALIAS && rec->oargs.nsargs) {
        OBJECT alias=lastmod(id,rec->oargs.sarg[0]);
        if(alias<0)objerror(rec,USER,"invalid alias");
        if(rec->omod!=OVOID)return pattern(s,objptr(rec->omod),level+1);
        return pattern(s,objptr(alias),level+1);
    }
    int parent=rec->omod<0?-1:pattern(s,objptr(rec->omod),level+1);
    if(ismixture(rec->otype)){
        if(rec->oargs.nsargs<4)objerror(rec,USER,"incomplete mixture");
        int branch[2]={-1,-1},shading=0;
        for(int i=0;i<2;i++){
            char *name=rec->oargs.sarg[i];
            if(!strcmp(name,VOIDID))continue;
            OBJECT mod=lastmod(id,name);
            if(mod==OVOID)objerror(rec,USER,"unknown mixture branch");
            OBJREC *child=objptr(mod);
            OBJREC *bm=findmaterial(child);
            if(bm&&!ismixture(bm->otype))shading=1;
            branch[i]=pattern(s,child,level+1);
            if(bm&&ismixture(bm->otype)&&branch[i]<0)shading=1;
        }
        if(!shading){
            NxPattern p={0};p.kind=NX_PATTERN_MIX;p.parent=parent;p.tex=-1;
            p.expr[0]=compile_mixture(s,rec);
            p.expr[1]=branch[0];p.expr[2]=branch[1];
            FIT(pat,cp,s->np+1);s->pat[s->np]=p;
            return s->pmap[id]=(int)s->np++;
        }
        if(rec->omod!=OVOID)objerror(rec,USER,"material mixture must have a void modifier");
    }
    if(!ispattern(rec->otype)&&!istexture(rec->otype)){
        s->pmap[id]=parent<0?-2:parent;return parent;
    }
    char **a=rec->oargs.sarg;
    int n=rec->oargs.nsargs,nr=rec->oargs.nfargs;
    NxPattern p={0};p.parent=parent;p.tex=-1;
    if(rec->otype==TEX_FUNC && n>=3 && (matches(a[2],"tmesh.cal")||
       (n>=4 && matches(a[3],"tmesh.cal"))))return parent;
    if(rec->otype==PAT_BFUNC&&n>=2){
        if(matches(a[1],"skybright.cal")&&!strcmp(a[0],"skybr")&&nr>=7)p.kind=NX_CIE;
        else if(matches(a[1],"perezlum.cal")&&!strcmp(a[0],"skybright")&&nr>=10)p.kind=NX_PEREZ;
        else if(matches(a[1],"isotrop_sky.cal")&&nr>=1)p.kind=NX_ISOTROPIC;
        else if(matches(a[1],"utah.cal")&&nr>=4)p.kind=NX_UTAH;
    }else if(rec->otype==PAT_CFUNC&&n>=4&&matches(a[3],"utah.cal")&&nr>=4)p.kind=NX_UTAH_COLOR;
    if(p.kind==NX_IDENTITY)compile_pattern(s,rec,&p);
    if(p.kind==NX_TEXT){FIT(pat,cp,s->np+1);s->pat[s->np]=p;return s->pmap[id]=(int)s->np++;}
    for(int i=0;i<nr&&i<12;i++)p.a[i]=(float)rec->oargs.farg[i];
    // CAL expressions can begin with a unary minus. Only inspect arguments
    // after the actual function file and coordinates for transforms.
    int start=rec->otype==PAT_BFUNC?2:4;
    if(p.kind==NX_DATA || p.kind==NX_TEXTURE_DATA || p.kind==NX_IMAGE){
        start=(p.kind==NX_IMAGE?5:2*p.n+1)+s->textures[p.tex].nd;
    }
    if(start>n)objerror(rec,USER,"missing function or transformation arguments");
    XF x;
    if(invxf(&x,n-start,a+start)!=n-start||fabs(x.sca)<FTINY)objerror(rec,USER,"invalid pattern transform");
    p.scale=(float)fabs(x.sca);
    for(int j=0;j<3;j++) {
        p.t[j]=(float)x.xfm[3][j];
        for(int i=0;i<3;i++)p.m[3*j+i]=(float)(x.xfm[i][j]/fabs(x.sca));
    }
    FIT(pat,cp,s->np+1);
    s->pat[s->np]=p;
    return s->pmap[id]=(int)s->np++;
}
static void bins(Scene *s,OBJREC* r,int *start,int *bin){
    *start=*bin=-1;
    for(unsigned i=0;i<s->r->nmods;i++)if(!strcmp(s->r->mods[i].name,r->oname)){
        *start=s->r->mods[i].first;*bin=(int)i;break;
    }
}
static int material(Scene *s,OBJREC* rec);
static int reference(Scene *s,OBJREC *r,const char *name){
    if(!strcmp(name,VOIDID))return -1;
    OBJECT idx=lastmod(objndx(r),(char*)name);
    if(idx<0)objerror(r,USER,"missing material reference");
    OBJREC *target=findmaterial(objptr(idx));
    if(!target)objerror(r,USER,"invalid material reference");
    return material(s,target);
}
static int material(Scene *s,OBJREC *r){
    int id=r==&Lamb?-1:objndx(r);
    if(id>=0){
        if(s->map[id]>=0)return s->map[id];
        if(s->map[id]==-2)objerror(r,USER,"material reference cycle");
        s->map[id]=-2;
    }
    int n=r->oargs.nfargs,ns=r->oargs.nsargs;
    RREAL *a=r->oargs.farg;
    MaterialData m={0};
    m.type=(unsigned)r->otype;m.object=id;m.proxy=-1;m.pattern=-1;
    m.fn=m.alt=m.child0=m.child1=-1;
    if(m.type!=MAT_CLIP&&!ismixture(m.type)&&m.type!=MAT_MIST&&m.type!=MAT_DIRECT1&&
        m.type!=MAT_DIRECT2&&m.type!=MAT_BSDF&&m.type!=MAT_ABSDF){
        if(n<3)objerror(r,USER,"missing material color");
        m.color=nx_vec(a);
    }
    bins(s,r,&m.contrib_index,&m.contrib_function);
    if(id<0)m.contrib_index=m.contrib_function=-1;
    switch(m.type){
    case MIX_FUNC:case MIX_DATA:case MIX_PICT:case MIX_TEXT:
        if(ns<4)objerror(r,USER,"missing mixture arguments");
        m.fn=compile_mixture(s,r);
        m.color=(NxVec){1,1,1};
        m.proxy=reference(s,r,r->oargs.sarg[0]);
        m.alt=reference(s,r,r->oargs.sarg[1]);
        if(m.proxy<0&&m.alt<0)objerror(r,USER,"mixture has no material");
        for(int j=0;j<2;j++){
            if(!strcmp(r->oargs.sarg[j],VOIDID))continue;
            int k=lastmod(id,r->oargs.sarg[j]);
            if(!j)m.child0=pattern(s,objptr(k),0);
            else m.child1=pattern(s,objptr(k),0);
        }
        break;
    case MAT_MIST:
        if(ns>32||(n!=0&&n!=3&&n!=6&&n!=7))objerror(r,USER,"invalid mist arguments");
        if(n>=3)m.color=nx_vec(a);
        m.back=n>=6?nx_vec(a+3):(NxVec){-1,-1,-1};
        m.asymmetry=n>=7?(float)a[6]:2.f;
        if(n>=7&&fabs(a[6])>1.)objerror(r,USER,"invalid mist eccentricity");
        for(int j=0;j<ns;++j){
            unsigned g=0;
            while(g<s->ngroups&&strcmp(s->groups[g],r->oargs.sarg[j]))++g;
            if(g>=32)objerror(r,USER,"exceeded 32 named GPU mist sources");
            if(g==s->ngroups)s->groups[s->ngroups++]=r->oargs.sarg[j];
            m.groups|=1u<<g;
        }
        break;
    case MAT_DIRECT1:case MAT_DIRECT2:
        m.color=(NxVec){1,1,1};m.fn=compile_material(s,r);break;
    case MAT_BRTDF:
        if(n<9)objerror(r,USER,"incomplete BRTDfunc");
        m.back=nx_vec(a+3);m.trans=nx_vec(a+6);
        m.fn=compile_material(s,r);
        m.params.n.ambincl=1;break;
    case MAT_PFUNC:case MAT_TFUNC:case MAT_MFUNC:case MAT_PDATA:case MAT_MDATA:case MAT_TDATA:
        if(n<(m.type==MAT_TFUNC||m.type==MAT_TDATA?6:4))objerror(r,USER,"missing BRDF coefficients");
        m.params.n.ambincl=1;m.params.n.spec=(float)a[3];
        if(m.type==MAT_TFUNC||m.type==MAT_TDATA){m.params.n.trans=(float)a[4];m.params.n.tspec=(float)a[5];}
        m.fn=compile_material(s,r);
        break;
    case MAT_BSDF:case MAT_ABSDF:
        if(ns<(m.type==MAT_BSDF?6:5)||n>9||n%3)objerror(r,USER,"invalid XML BSDF arguments");
        m.fn=compile_material(s,r);m.alt=pack_bsdf(s,r->oargs.sarg[m.type==MAT_BSDF]);
        if(n>=3)m.color=nx_vec(a);
        if(n>=6)m.back=nx_vec(a+3);
        if(n>=9)m.trans=nx_vec(a+6);
        m.params.n.ambincl=1;
        break;
    case MAT_ASHIKHMIN:
        if(n!=8||a[6]<0||a[7]<0)objerror(r,USER,"invalid Ashikhmin coefficients");
        m.back=nx_vec(a+3);m.params.n.rough=(float)a[6];m.params.n.second=(float)a[7];
        m.fn=compile_material(s,r);m.params.n.ambincl=1;break;
    case MAT_PLASTIC2:case MAT_METAL2:case MAT_TRANS2:
        if(n!=(m.type==MAT_TRANS2?8:6))objerror(r,USER,"invalid anisotropic material");
        m.fn=compile_material(s,r);m.params.n.spec=(float)a[3];
        m.params.n.rough=(float)a[4];m.params.n.second=(float)a[5];
        if(m.type==MAT_TRANS2){m.params.n.trans=(float)a[6];m.params.n.tspec=(float)a[7];}
        m.params.n.ambincl=1;
        break;
    case MAT_PLASTIC:case MAT_METAL:case MAT_TRANS:case MAT_MIRROR:
        if(m.type==MAT_MIRROR){
            if(ns>1||n!=3)objerror(r,USER,"invalid mirror arguments");
            if(ns)m.proxy=reference(s,r,r->oargs.sarg[0]);
            else m.proxy=-2;
            m.params.n.spec=1.f;
        }else{
            if(n!=(m.type==MAT_TRANS?7:5))objerror(r,USER,"invalid normal material");
            m.params.n.spec=(float)a[3];m.params.n.rough=(float)a[4];
            if(m.type==MAT_TRANS){m.params.n.trans=(float)a[5];m.params.n.tspec=(float)a[6];}
        }
        m.params.n.ambincl=1;
        if(!a[0]&&!a[1]&&!a[2]&&!m.params.n.trans)m.params.n.ambincl=0;
        else if(ambincl>=0&&id>=0) {
            char **p=amblist;
            while(*p&&strcmp(*p,r->oname))p++;
            m.params.n.ambincl=(*p!=NULL)==ambincl;
        }
        break;
    case MAT_GLASS:case MAT_DIELECTRIC:case MAT_INTERFACE:
        if((m.type==MAT_GLASS&&n!=3&&n!=4)||(m.type==MAT_DIELECTRIC&&n!=5)||
            (m.type==MAT_INTERFACE&&n!=8))objerror(r,USER,"invalid glass or dielectric interface");
        m.params.r_index=n>3?(float)a[3]:1.52f;
        if(m.type==MAT_DIELECTRIC)m.params.r_index+=(float)(a[4]/500.);
        m.index2=m.type==MAT_INTERFACE?(float)a[7]:1.f;
        m.back=m.type==MAT_INTERFACE?nx_vec(a+4):(NxVec){1,1,1};
        if(m.params.r_index<=0.f||m.index2<=0.f||(m.type==MAT_GLASS&&m.params.r_index<1.f))
            objerror(r,USER,"invalid refractive index");
        break;
    case MAT_LIGHT:case MAT_SPOT:case MAT_GLOW:case MAT_ILLUM:
        if(n!=(m.type==MAT_SPOT?7:m.type==MAT_GLOW?4:3))objerror(r,USER,"invalid light");
        m.params.l.function=-1;
        m.params.l.maxrad=m.type==MAT_GLOW?(float)a[3]:(float)FHUGE;
        if(m.type==MAT_SPOT) {
            SPOT *spot=makespot(r);
            m.params.l.aim=nx_vec(spot->aim);
            m.params.l.siz=(float)spot->siz;m.params.l.flen=(float)spot->flen;
        }
        if(m.type==MAT_ILLUM&&ns)m.proxy=reference(s,r,r->oargs.sarg[0]);
        break;
    case MAT_CLIP:
        if(s->nclips==32)objerror(r,USER,"more than 32 antimatter materials");
        m.mask=1u<<s->nclips++;
        for(int i=0;i<ns;i++){
            int alt=reference(s,r,r->oargs.sarg[i]);
            if(!i)m.proxy=alt;
            if(alt>=0)s->mat[alt].mask|=m.mask;
        }
        break;
    default:objerror(r,USER,"unsupported GPU material");
    }
    FIT(mat,cm,s->nm+1);s->mat[s->nm]=m;
    if(id>=0)s->map[id]=(int)s->nm;
    return (int)s->nm++;
}

static unsigned vertex(Surface *q,RREAL *v,RREAL *n,double u,double w) {
    Scene *s=q->s;
    FIT(v,cv,s->nv+1);FIT(n,cn,s->nv+1);FIT(tc,ct,s->nv+1);
    FVECT p,t={0,0,0};
    multp3(p,v,q->xf->matrix);
    if(n){multv3(t,n,q->xf->matrix);normalize(t);}
    for(int j=0;j<3;j++)if(!isfinite(p[j])||fabs(p[j])>1.e15||!isfinite(t[j]))
        error(USER,"invalid or out-of-range vertex");
    s->v[s->nv]=nx_vec(p);s->n[s->nv]=nx_vec(t);
    s->tc[s->nv].u=(float)u;s->tc[s->nv].v=(float)w;
    return s->nv++;
}
static void triangle(Surface *q,unsigned a,unsigned b,unsigned c){
    Scene *s=q->s;
    if(q->xf->flip){unsigned t=b;b=c;c=t;}
    if(s->nf>=NX_CURVE_SURFACE)error(USER,"too many triangle faces");
    NxIndex idx={a,b,c};
    FIT(idx,ci,s->nf+1);FIT(faces,cf,s->nf+1);
    s->idx[s->nf]=idx;
    NxFace *f=&s->faces[s->nf++];
    f->material=q->mat;f->object=q->id;f->pattern=q->pattern;f->surface=(int)(s->nf-1);
    MaterialData *m=&s->mat[q->mat];
    if(islight(m->type)&&(m->type!=MAT_GLOW||m->params.l.maxrad>0)){
        FIT(area,ca,s->na+1);FIT(area_id,cids,s->na+1);
        s->area_id[s->na]=q->id;
        s->area[s->na++]=(NxArea){idx,0,(unsigned)f->surface};
    }
}
static int triangulate(const Vert2_list *polygon,int a,int b,int c){
    Surface *q=(Surface*)polygon->p;
    triangle(q,q->first+a,q->first+b,q->first+c);return 1;
}
static void face(Surface *q,OBJREC *rec){
    FACE *f=getface(rec);
    if(!f||f->nv<3||f->area==0){q->s->skipped++;return;}
    OBJREC *fn=NULL;
    for(OBJECT id=rec->omod;id!=OVOID;id=objptr(id)->omod)
        if(objptr(id)->otype==TEX_FUNC){fn=objptr(id);break;}
    for(int i=0;i<f->nv;i++){
        RREAL *v=VERTEX(f,i);FVECT normal;
        VCOPY(normal,f->norm);
        double u=0,w=0;
        if(fn && fn->oargs.nfargs>=7 && fn->oargs.nsargs>=3 &&
           (matches(fn->oargs.sarg[2],"tmesh.cal")||
            (fn->oargs.nsargs>=4 && matches(fn->oargs.sarg[3],"tmesh.cal")))){
            RREAL *a=fn->oargs.farg;int ax=(int)a[0];
            if(ax<0||ax>2)objerror(rec,USER,"bad tmesh axis");
            double x=v[(ax+1)%3],y=v[(ax+2)%3];
            if(fn->oargs.nfargs>=10){
                for(int j=0;j<3;j++)normal[j]=x*a[1+3*j]+y*a[2+3*j]+a[3+3*j];
                if(!normalize(normal))VCOPY(normal,f->norm);
            }else{
                u=x*a[1]+y*a[2]+a[3];w=x*a[4]+y*a[5]+a[6];
            }
        }
        vertex(q,v,normal,u,w);
    }
    if(f->nv==3){triangle(q,q->first,q->first+1,q->first+2);return;}
    Vert2_list *list=polyAlloc(f->nv);
    if(!list)error(SYSTEM,"triangulation allocation failed");
    list->p=q;
    int x=f->norm[f->ax]>0?1:2;
    for(int i=0;i<f->nv;i++){
        list->v[i].mX=VERTEX(f,i)[(f->ax+x)%3];
        list->v[i].mY=VERTEX(f,i)[(f->ax+3-x)%3];
    }
    int ok=polyTriangulate(list,triangulate);
    polyFree(list);
    if(!ok)objerror(rec,USER,"cannot triangulate for GPU");
}
/* Radiance's cone reader canonicalizes radii, negative orientations and
 * endpoint order. A placement consists of uniform scale, rotation, optional
 * reflection and translation. Outward normals do not flip under reflection. */
static void curve(Surface *q,OBJREC *rec){
    Scene *s=q->s;
    NxCurve a={0};
    FVECT pos,axis={0,0,1};
    double scale=sqrt(DOT(q->xf->matrix[0],q->xf->matrix[0]));
    if(!(scale>0.)||!isfinite(scale))objerror(rec,USER,"invalid curve scale");
    if(rec->otype==OBJ_SPHERE||rec->otype==OBJ_BUBBLE){
        if(rec->oargs.nfargs<4)objerror(rec,USER,"invalid sphere");
        RREAL *p=rec->oargs.farg;
        if(fabs(p[3])<=FTINY){s->skipped++;return;}
        multp3(pos,p,q->xf->matrix);
        a.kind=NX_BALL;
        a.r0=a.r1=(float)(fabs(p[3])*scale);
        a.sign=((rec->otype==OBJ_BUBBLE)^(p[3]<0))?-1.f:1.f;
    }else{
        CONE *co=getcone(rec,0);
        if(!co){s->skipped++;return;}
        multp3(pos,CO_P0(co),q->xf->matrix);
        multv3(axis,co->ad,q->xf->matrix);
        if(!normalize(axis))objerror(rec,USER,"invalid curve axis");
        a.kind=rec->otype==OBJ_RING?NX_ANNULUS:NX_FRUSTUM;
        a.r0=(float)(CO_R0(co)*scale);a.r1=(float)(CO_R1(co)*scale);
        a.height=a.kind==NX_FRUSTUM?(float)(co->al*scale):0.f;
        a.sign=rec->otype==OBJ_CUP||rec->otype==OBJ_TUBE?-1.f:1.f;
    }
    for(int j=0;j<3;++j)if(!isfinite(pos[j])||fabs(pos[j])>1.e15||!isfinite(axis[j]))
        objerror(rec,USER,"invalid curve placement");
    if(!(a.r0>=0.f&&a.r0<=a.r1&&a.r1>0.f&&a.r1<=1.e15f&&a.height<=1.e15f)||
            (a.kind==NX_FRUSTUM&&!(a.height>0.f))||(a.kind==NX_ANNULUS&&!(a.r1>a.r0)))
        objerror(rec,USER,"degenerate analytical shape at GPU precision");
    if(s->ncurves>=NX_CURVE_SURFACE-1)error(USER,"too many curved surfaces");
    a.p=nx_vec(pos);a.axis=nx_vec(axis);
    a.face=(NxFace){(unsigned)q->mat,q->id,q->pattern,NX_CURVE_SURFACE+(int)s->ncurves};
    MaterialData *m=&s->mat[q->mat];
    if(islight(m->type)&&(m->type!=MAT_GLOW||m->params.l.maxrad>0)){
        FIT(area,ca,s->na+1);FIT(area_id,cids,s->na+1);
        s->area_id[s->na]=q->id;
        NxIndex key={s->ncurves,~0u,0};
        s->area[s->na++]=(NxArea){key,0,(unsigned)a.face.surface};
        ++s->curve_lights;
    }
    FIT(curves,ccurves,s->ncurves+1);
    s->curves[s->ncurves++]=a;
}
static void distant(Scene *s,Placement *xf,OBJREC *r,int mat,int pat){
    if(!islight(s->mat[mat].type))objerror(r,USER,"source needs a light material");
    SRCREC src={0};ssetsrc(&src,r);
    FVECT dir;multv3(dir,src.sloc,xf->matrix);normalize(dir);
    DistantLight l={0};l.pos=nx_vec(dir);l.color=s->mat[mat].color;
    l.solid_angle=(float)src.ss2;l.casts_shadow=s->mat[mat].type!=MAT_GLOW;
    l.contrib_function=s->mat[mat].contrib_function;l.contrib_index=s->mat[mat].contrib_index;
    l.function=pat;l.object=objndx(r);
    FIT(lights,cl,s->nl+1);s->lights[s->nl++]=l;
}
#include "placement.h"
static void mesh(Scene *s,Placement* xf,MESH *mp,OBJREC *rec){
    for(int p=0;p<mp->npatches;p++){
        MESHPATCH *pp=&mp->patch[p];
        int counts[]={pp->ntris,pp->nj1tris,pp->nj2tris},flags[]={0,0x200,0x300};
        for(int k=0;k<3;k++)for(int j=0;j<counts[k];j++){
            OBJECT mo;MESHVERT tv[3]={0};
            int data=getmeshtri(tv,&mo,mp,(p<<10)|flags[k]|j,MT_ALL);
            if(!(data&MT_V))objerror(rec,USER,"invalid mesh triangle");
            OBJREC *m=mo>=0?findmaterial(objptr(mo)):NULL;
            int mat=xf->override;
            if(mat<0&&m)mat=placed_material(s,xf,material(s,m));
            if(mat<0)objerror(rec,USER,"mesh without material");
            int pat=xf->override>=0?xf->override_pattern:placed_pattern(s,xf,pattern(s,objptr(mo),0));
            Surface q={s,xf,mat,objndx(rec),pat,s->nv};
            for(int i=0;i<3;i++)vertex(&q,tv[i].v,(data&MT_N)?tv[i].n:NULL,
                    (data&MT_UV)?tv[i].uv[0]:0,(data&MT_UV)?tv[i].uv[1]:0);
            triangle(&q,q.first,q.first+1,q.first+2);
        }
    }
}

#include "relays.h"
static void objects(Scene *s,Placement *xf,OBJECT begin,OBJECT count,int depth){
    if(depth>32)error(USER,"octree instances form a cycle or exceed 32 levels");
    if(begin<0||count<0||begin>nobjects-count)error(USER,"invalid octree object range");
    for(OBJECT id=begin;id<begin+count;id++){
        OBJREC *r=objptr(id);
        if(ismodifier(r->otype))continue;
        OBJREC *m=findmaterial(r);
        int mat=xf->override>=0?xf->override:m?placed_material(s,xf,material(s,m)):-1;
        int pat=xf->override>=0?xf->override_pattern:placed_pattern(s,xf,pattern(s,r,0));
        if(r->otype==OBJ_INSTANCE||r->otype==OBJ_MESH){
            Placement next;
            if(r->otype==OBJ_INSTANCE){
                INSTANCE *ins=getinstance(r,IO_SCENE|IO_BOUNDS);
                resize_map(s);s->instances++;
                placement(&next,xf,ins->x.f.xfm,mat,pat);
                objects(s,&next,ins->obj->firstobj,ins->obj->nobjs,depth+1);
            }else{
                MESHINST *ins=getmeshinst(r,IO_SCENE|IO_BOUNDS|IO_TREE);
                resize_map(s);s->meshes++;
                placement(&next,xf,ins->x.f.xfm,mat,pat);
                mesh(s,&next,ins->msh,r);
            }
            end_placement(&next);
            continue;
        }
        if(mat<0){
            if(r->omod==OVOID){s->skipped++;continue;}
            objerror(r,USER,"surface has no supported modifier");
        }
        Surface q={s,xf,mat,id,pat,s->nv};
        unsigned start=s->nf,first_curve=s->ncurves;
        switch(r->otype){
        case OBJ_FACE:face(&q,r);break;
        case OBJ_SPHERE:case OBJ_BUBBLE:
        case OBJ_CYLINDER:case OBJ_CONE:case OBJ_RING:case OBJ_TUBE:case OBJ_CUP:curve(&q,r);break;
        case OBJ_SOURCE:distant(s,xf,r,mat,q.pattern);break;
        default:objerror(r,USER,"unsupported primitive for GPU");
        }
        if(s->nf>start&&directrelay>0&&s->mat[mat].type==MAT_MIRROR&&
            r->otype==OBJ_FACE)mirror_plane(s,start);
        if(s->ncurves>first_curve&&directrelay>0&&s->mat[mat].type==MAT_MIRROR&&r->otype==OBJ_RING){
            const NxCurve *c=s->curves+first_curve;
            mirror_normal(s,c->p,c->axis.x,c->axis.y,c->axis.z,c->face.surface,c->face.surface+1);
        }
    }
}
#include "photons.h"
static NxOptions settings(const NxRequest *r){
    NxOptions o={0};
    o.CIE_rgbf.x=(float)CIE_rf;o.CIE_rgbf.y=(float)CIE_gf;o.CIE_rgbf.z=(float)CIE_bf;
    o.ambval.x=ambval[0];o.ambval.y=ambval[1];o.ambval.z=ambval[2];
    o.specthresh=(float)specthresh;o.specjitter=(float)specjitter;
    o.dstrsrc=(float)dstrsrc;o.srcsizerat=(float)srcsizerat;
    o.minweight=(float)minweight;o.ambacc=(float)ambacc;
    o.maxdepth=maxdepth;o.ambdiv=ambdiv;o.ambounce=ambounce;
    o.ambvwt=ambvwt;o.ambres=ambres;
    setambres(ambres);
    o.minarad=(float)minarad;o.maxarad=(float)maxarad;
    o.ambssamp=ambssamp;o.scale=optix_amb_scale;o.grid=optix_amb_grid_size;
    o.seeds_per_thread=optix_amb_seeds_per_thread;
    o.clusters=cuda_kmeans_clusters;o.iterations=cuda_kmeans_iterations;
    o.position_weight=(float)cuda_kmeans_error;o.threshold=(float)cuda_kmeans_threshold;
    if(r->bins||r->castonly)o.ambacc=0;
    o.ambdiv_final=o.ambacc>1.e-6f&&optix_amb_fill!=-1?optix_amb_fill:ambdiv;
    if(!isfinite(o.ambacc)||o.ambacc<0||ambdiv<0||(ambounce<0&&!has_pmap_files())||ambssamp<0||
       ambssamp>10000000||optix_amb_fill < -1||optix_amb_fill>100000000||
       o.scale<0||o.grid<0||o.seeds_per_thread<1||o.clusters<=0||o.clusters>65536||
       o.iterations<0||!isfinite(o.threshold)||o.threshold<0||o.threshold>1||
       !isfinite(o.position_weight)||o.position_weight<0)
        error(USER,"invalid ambient sampling or clustering parameter");
    o.volume.extinction=(NxVec){cextinction[0],cextinction[1],cextinction[2]};
    o.volume.albedo=(NxVec){salbedo[0],salbedo[1],salbedo[2]};
    o.volume.g=(float)seccg;o.volume.spacing=(float)ssampdist;
    if(fabs(seccg)>1.||ssampdist<0)error(USER,"invalid medium parameters");
    for(int k=0;k<3;k++)if(cextinction[k]<0||salbedo[k]<0||salbedo[k]>1)
        error(USER,"invalid extinction or scattering albedo");
    o.backvis=backvis;o.directvis=directvis;o.do_irrad=do_irrad;
    o.immediate=r->immediate;o.castonly=r->castonly;
    o.seed=rand_samp?(unsigned)time(NULL):0;
    o.contrib=r->values;o.bins=r->bins;
    if(!isfinite(o.minweight)||o.minweight<0.f||!isfinite(o.specthresh)||o.specthresh<0.f||
        !isfinite(o.specjitter)||o.specjitter<0.f||o.specjitter>1000000||
        !isfinite(o.dstrsrc)||o.dstrsrc<0.f||!isfinite(o.srcsizerat)||o.srcsizerat<0.f||
        !isfinite(o.volume.g)||!isfinite(o.volume.spacing)||ambvwt<0||ambres<0)
        error(USER,"invalid GPU weighting, jitter or sampling value");
    if(maxdepth<=0 && minweight<=0)error(USER,"zero ray weight in Russian roulette");
    if(maxdepth==INT_MIN||ambdiv>100000000||ambounce>NX_MAX_TRACE)
        error(USER,"rendering settings exceed GPU limits");
    if(r->bins>2000000)error(USER,"coefficient row exceeds GPU memory policy");
    return o;
}
#include "ambient_io.h"
void nx_stop(void){
    if(active)nx_close();
    if(ambient_stream){fclose(ambient_stream);ambient_stream=NULL;}
    active=0;
}
void nx_setup(const NxRequest *r){
    if(nx_prepare_only||nx_dump_only)nx_lock_preparation();
    if(active)return;
    if(!use_optix)error(USER,"--prepare/--inspect needs GPU mode (-g+)");
    Scene scene={0},*s=&scene;
    s->r=r;
    NxOptions opt=settings(r);
    if(r->nmods){
        s->basis=calloc(r->nmods,sizeof(NxBin));
        if(!s->basis)error(SYSTEM,"out of memory for bins");
        for(unsigned i=0;i<r->nmods;i++){
            s->basis[i]=r->mods[i].bin;
            if(s->basis[i].kind==NX_FORMULA){
                setcontext("");set_eparams((char*)r->mods[i].parameters);
                s->basis[i].expr=compile_formula(s,(EPNODE*)r->mods[i].expression,NULL,0,0);
            }
        }
    }
    resize_map(s);
    Placement root={MAT4IDENT,0,-1};
    material(s,&Lamb);
    objects(s,&root,0,nsceneobjs,0);
    for(unsigned g=0;g<s->ngroups;g++){
        int found=0;
        for(unsigned j=0;j<s->na;j++)if(!strcmp(s->groups[g],objptr(s->area_id[j])->oname)){
            s->area[j].group|=1u<<g;found=1;
        }
        for(unsigned j=0;j<s->nl;j++)if(!strcmp(s->groups[g],objptr(s->lights[j].object)->oname)){
            s->lights[j].group|=1u<<g;found=1;
        }
        if(!found){fprintf(stderr,"Mist source: %s\n",s->groups[g]);error(WARNING,"unresolved mist source");}
    }
    build_relays(s);
    NxPhotonStore store=pack_maps(s,&opt);
    NxModel model={s->v,s->n,s->tc,s->idx,s->area,s->faces,s->mat,s->lights,s->pat,s->basis,
                   s->code,s->textures,s->data,s->bsdf,s->nv,s->nf,s->na,s->nm,s->nl,s->np,r->nmods,
                   s->ncode,s->nt,s->nvalues,s->nbsdf,store,s->relays,s->nrelay,s->planes,s->curves,s->ncurves,s->curve_lights};
    if(s->skipped)error(WARNING,"void or degenerate surfaces skipped");
    if(!nx_dump_only&&nx_upload(&model,&opt,optix_verbosity)){
        dispose(s);
        fprintf(stderr,"Accelerad Next: %s\n",nx_message());
        error(USER,"GPU preparation failed");
    }
    if(nx_prepare_only||optix_verbosity){
        NxStatus status=nx_status();
        if(nx_prepare_only && (!status.locked||status.rays||status.analysis))error(INTERNAL,"preparation guard failed");
        FILE *dest=nx_prepare_only?stdout:stderr;
        fprintf(dest,"{\"stage\":\"%s\",\"objects\":%d,\"triangles\":%u,\"vertices\":%u,"
            "\"materials\":%u,\"patterns\":%u,\"source_count\":%u,\"area_triangles\":%u,\"analytic\":%u,\"analytic_lights\":%u,"
            "\"instances\":%u,\"meshes\":%u,\"skipped\":%u,\"bins\":%u,\"instructions\":%u,\"textures\":%u,\"xml_bsdf\":%u,\"photons\":%u,\"mirror_paths\":%u,"
            "\"mode\":\"%s\",\"cache\":%s,\"ray_launches\":%llu,\"analysis_launches\":%llu,"
            "\"locked\":%u,\"triangle_gas\":%u,\"curve_gas\":%u,\"instance_as\":%u}\n",nx_dump_only?"inspect":"gpu-ready",
            (int)nsceneobjs,s->nf,s->nv,s->nm-1,s->np,s->nl,s->na-s->curve_lights,s->ncurves,s->curve_lights,s->instances,s->meshes,
            s->skipped,r->bins,s->ncode,s->nt,s->nbsdf,store.nphotons,s->nrelay,r->immediate?"irradiance":do_irrad?"surface-irradiance":"radiance",
            opt.ambacc>1.e-6f&&opt.ambdiv&&opt.ambounce?"true":"false",
            status.rays,status.analysis,status.locked,status.triangle_gas,status.curve_gas,status.instance_as);
        fflush(dest);
    }
    free((void*)store.photons);free((void*)store.primaries);
    dispose(s);active=!nx_dump_only;
    atexit(nx_stop);
    if(active&&!nx_prepare_only&&ambfile&&*ambfile){
        if(opt.ambacc>1.e-6f&&opt.ambdiv&&opt.ambounce)attach_ambient(ambfile);
        else error(WARNING,"ambient file disabled for this operation");
    }
}
void nx_prepare_trace(unsigned immediate){
    NxRequest request={0};
    request.immediate=immediate;
    nx_setup(&request);nx_stop();
}
void nx_process(const NxRay *rays,NxOutput *out,NxRGB *bins,unsigned n){
    if(nx_launch(rays,out,bins,n)){
        fprintf(stderr,"Accelerad Next: %s\n",nx_message());
        error(USER,"GPU calculation failed");
    }
    for(unsigned i=0;i<n;i++)nrays+=out[i].count;
}
void printRayTracingTime(const clock_t duration){
    if(optix_verbosity)fprintf(stderr,"Elapsed %.3f s\n",(double)duration/CLOCKS_PER_SEC);
}
