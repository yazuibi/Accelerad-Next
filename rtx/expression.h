// Lower original Radiance CAL syntax trees to bounded, forward-only GPU code.
// The compiler expands function parameters lexically. if/select remain lazy.
#pragma once
typedef struct NxArgs {
    struct NxArgs* outer;
    EPNODE* first;
    int input,count;
} NxArgs;
typedef struct {
    Scene* s;
    unsigned first;
    int depth,peak,nvars;
    VARDEF *vars[NX_SAVED];
    int start[NX_SAVED],needed[NX_SAVED];
} NxCompiler;
static unsigned emit_op(NxCompiler* c,int op,int arg,double value,int change){
    Scene* s=c->s;
    if(s->ncode>=16000000||s->ncode-c->first>=65535)
        error(USER,"CAL expansion exceeds GPU instruction limit");
    c->depth+=change;
    if(c->depth>c->peak)c->peak=c->depth;
    if(c->depth>NX_STACK||c->depth<0)error(USER,"CAL expression exceeds GPU stack limit");
    FIT(code,ccode,s->ncode+1);
    NxInstruction o={op,arg,value};s->code[s->ncode]=o;return s->ncode++;
}
static void formula_error(const char* name){
    snprintf(errmsg,160,"unsupported or undefined GPU CAL symbol '%.100s'",name?name:"?");
    error(USER,errmsg);
}
static void lower(NxCompiler*,EPNODE*,NxArgs*,unsigned);
static void call_formula(NxCompiler* c,VARDEF* v,const char *name,NxArgs* args,unsigned depth){
    EPNODE* def=v?v->def:NULL;
    if(def&&def->v.kid->type==FUNC){
        lower(c,def->v.kid->sibling,args,depth+1);
        return;
    }
    if(v&&v->lib)name=v->lib->fname;
    if(!name)formula_error("anonymous function");
    int n=args->count,base=c->depth;
    EPNODE* first=args->first;
    if(first&&n==3&&!strcmp(name,"if")){
        lower(c,first,args->outer,depth+1);
        unsigned test=emit_op(c,OP_IF,0,0,-1);
        lower(c,first->sibling,args->outer,depth+1);
        unsigned jump=emit_op(c,OP_JUMP,0,0,0);
        c->s->code[test].arg=c->s->ncode;c->depth=base;
        lower(c,first->sibling->sibling,args->outer,depth+1);
        c->s->code[jump].arg=c->s->ncode;
        return;
    }
    if(first&&n>=1&&!strcmp(name,"select")){
        lower(c,first,args->outer,depth+1);
        unsigned test=emit_op(c,OP_SELECT,n-1,0,-1);
        for(int i=1;i<n;++i)emit_op(c,OP_JUMP,0,0,0);
        unsigned prev=0,j=1;
        for(EPNODE* e=first->sibling;e;e=e->sibling,j++){
            c->s->code[test+j].arg=c->s->ncode;c->depth=base;
            lower(c,e,args->outer,depth+1);
            prev=emit_op(c,OP_JUMP,prev,0,0);
        }
        unsigned end=c->s->ncode;
        while(prev){
            unsigned old=(unsigned)c->s->code[prev].arg;
            c->s->code[prev].arg=end;prev=old;
        }
        c->s->code[test].value=end;c->depth=base+1;
        return;
    }
    static const struct {const char* name;int op,n;} functions[]={
        {"arg",OP_ARG,1},{"acos",OP_ACOS,1},{"asin",OP_ASIN,1},{"atan",OP_ATAN,1},
        {"atan2",OP_ATAN2,2},{"ceil",OP_CEIL,1},{"cos",OP_COS,1},{"exp",OP_EXP,1},
        {"floor",OP_FLOOR,1},{"log",OP_LOG,1},{"log10",OP_LOG10,1},{"max",OP_MAX,-1},
        {"min",OP_MIN,-1},{"rand",OP_RAND,1},{"sin",OP_SIN,1},{"sqrt",OP_SQRT,1},
        {"tan",OP_TAN,1},{"erf",OP_ERF,1},{"erfc",OP_ERFC,1},{"noise3x",OP_NOISE_X,3},
        {"noise3y",OP_NOISE_Y,3},{"noise3z",OP_NOISE_Z,3},{"noise3",OP_NOISE,3},
        {"fnoise3",OP_FNOISE,3},{NULL,0,0}
    };
    int f=0;while(functions[f].name&&strcmp(functions[f].name,name))f++;
    if(!functions[f].op||n<1||(functions[f].n>0&&n!=functions[f].n))formula_error(name);
    int i=0;EPNODE* child=first;
    for(;i<n;i++){
        if(child){lower(c,child,args->outer,depth+1);child=child->sibling;}
        else emit_op(c,OP_INPUT,args->input+i,0,1);
        if(i&&functions[f].n<0)emit_op(c,functions[f].op,2,0,-1);
    }
    if(functions[f].n>0)emit_op(c,functions[f].op,n,0,1-n);
}
static void lower(NxCompiler* c,EPNODE* e,NxArgs* args,unsigned depth){
    if(depth>160)error(USER,"recursive or deeply nested CAL expression on GPU");
    if(!e)error(USER,"missing GPU CAL expression");
    EPNODE* left;
    int op=0;
    switch(e->type){
    case NUM:emit_op(c,OP_NUM,0,e->v.num,1);return;
    case CHAN:
        if(e->v.chan<1||e->v.chan>27)error(USER,"unsupported GPU CAL input channel");
        emit_op(c,OP_CHAN,e->v.chan,0,1);return;
    case VAR:{
        VARDEF *v=e->v.ln;
        if(v){
            const char* local[]={"NxP","NyP","NzP","RdotP","CrP","CgP","CbP","DxA","DyA","DzA",NULL};
            for(int i=0;local[i];i++){
                size_t k=strlen(local[i]);
                if(!strncmp(v->name,local[i],k)&&(!v->name[k]||v->name[k]==CNTXMARK)){
                    emit_op(c,OP_CHAN,28+i,0,1);return;
                }
            }
        }
        if(!v||!v->def||v->def->v.kid->type!=SYM)formula_error(v?v->name:NULL);
        EPNODE* body=v->def->v.kid->sibling;
        if(body->type==NUM||body->type==CHAN){lower(c,body,NULL,depth+1);return;}
        int j=0;
        while(j<c->nvars&&c->vars[j]!=v)++j;
        if(j==NX_SAVED)error(USER,"CAL expression exceeds GPU local variable limit");
        if(j<c->nvars){
            if(!c->needed[j])error(USER,"recursive GPU CAL variable definition");
            int peak=c->depth+c->needed[j];
            if(peak>NX_STACK)error(USER,"nested CAL stack limit");
            if(c->peak<peak)c->peak=peak;
            emit_op(c,OP_FETCH,j,c->start[j],1);return;
        }
        c->vars[c->nvars++]=v;
        c->start[j]=c->s->ncode+2;
        emit_op(c,OP_FETCH,j,c->start[j],0);
        unsigned skip=emit_op(c,OP_JUMP,0,0,0);
        int peak=c->peak,base=c->depth;
        c->peak=base;
        lower(c,body,NULL,depth+1);
        c->needed[j]=c->peak-base;
        if(peak>c->peak)c->peak=peak;
        emit_op(c,OP_KEEP,j,0,0);
        c->s->code[skip].arg=c->s->ncode;
        return;
    }
    case ARG:{
        int j=e->v.chan-1;
        if(!args||j<0||j>=args->count)error(USER,"missing GPU CAL argument");
        if(args->first){
            EPNODE* a=args->first;
            while(j--&&a)a=a->sibling;
            lower(c,a,args->outer,depth+1);
        }else emit_op(c,OP_INPUT,args->input+j,0,1);
        return;
    }
    case FUNC:{
        left=e->v.kid;
        NxArgs* scope=args;
        while(left&&left->type==ARG){
            if(!scope||!scope->first)formula_error("function argument");
            int i=left->v.chan;left=scope->first;
            while(--i&&left)left=left->sibling;
            scope=scope->outer;
        }
        if(!left||left->type!=VAR||!left->v.ln)formula_error("call target");
        NxArgs frame={args,e->v.kid->sibling,0,nekids(e)-1};
        call_formula(c,left->v.ln,left->v.ln->name,&frame,depth);return;
    }
    case UMINUS:lower(c,e->v.kid,args,depth+1);emit_op(c,OP_NEG,0,0,0);return;
    case '+':op=OP_ADD;break;
    case '-':op=OP_SUB;break;
    case '*':op=OP_MUL;break;
    case '/':op=OP_DIV;break;
    case '^':op=OP_POW;break;
    default:error(USER,"unsupported CAL node in GPU expression");
    }
    left=e->v.kid;lower(c,left,args,depth+1);lower(c,left->sibling,args,depth+1);
    emit_op(c,op,2,0,-1);
}
static int compile_formula(Scene* s,EPNODE* e,char* function,int input,int n){
    NxCompiler c={s,s->ncode,0};
    NxArgs args={NULL,NULL,input,n};
    if(function){
        int required=fundefined(function);
        if(required>0 && n>required && liblookup(function))args.count=required;
        call_formula(&c,varlookup(function),function,&args,0);
    }
    else lower(&c,e,NULL,0);
    if(c.depth!=1)error(INTERNAL,"unbalanced GPU CAL expression");
    emit_op(&c,OP_STOP,0,0,-1);
    return (int)c.first;
}
static unsigned data_block(Scene* s,unsigned size){
    unsigned first=s->nvalues;
    if(size>268435456u-first)error(USER,"GPU texture storage exceeds 1 GiB");
    s->nvalues+=size;FIT(data,cvalues,s->nvalues);return first;
}
static void texture(Scene* s,DATARRAY* d){
    NxTexture t={0};
    if(d->nd<1||d->nd>5)error(USER,"invalid GPU texture dimensions");
    t.nd=d->nd;unsigned cells=1;
    for(unsigned i=0;i<t.nd;i++){
        const unsigned len=d->dim[i].ne;
        if(!len||len>268435456u/cells)error(USER,"invalid GPU texture dimensions");
        cells*=len;
        NxAxis* a=&t.axis[i];a->origin=d->dim[i].org;a->size=d->dim[i].siz;
        a->n=len;a->offset=UINT_MAX;
        if(d->dim[i].p){
            a->offset=data_block(s,len);
            memcpy(s->data+a->offset,d->dim[i].p,len*sizeof(float));
        }
    }
    t.first=data_block(s,cells);
    if(d->type==DATATY)memcpy(s->data+t.first,d->arr.d,cells*sizeof(float));
    else for(unsigned i=0;i<cells;i++)s->data[t.first+i]=(float)colrval(d->arr.c[i],d->type);
    FIT(textures,ctex,s->nt+1);s->textures[s->nt++]=t;
}
static void formula_args(Scene* s,OBJREC* r,NxPattern* p){
    p->nargs=r->oargs.nfargs;
    if(!p->nargs)return;
    p->first=data_block(s,p->nargs);
    for(int i=0;i<p->nargs;++i)s->data[p->first+i]=(float)r->oargs.farg[i];
}
#include "text_map.h"
static void compile_pattern(Scene* s,OBJREC* r,NxPattern* p){
    int type=r->otype,n=r->oargs.nsargs;
    char** names=r->oargs.sarg;
    int channels=type==PAT_BDATA||type==PAT_BFUNC?1:3;
    p->n=channels;
    formula_args(s,r,p);
    if(type==PAT_BTEXT||type==PAT_CTEXT){compile_text(s,r,p);return;}
    if(type==PAT_BFUNC||type==PAT_CFUNC||type==TEX_FUNC){
        p->kind=type==TEX_FUNC?NX_TEXTURE:NX_EXPRESSION;
        MFUNC* f=getfunc(r,channels,(1u<<channels)-1,type==TEX_FUNC);
        for(int i=0;i<channels;i++)p->expr[i]=compile_formula(s,f->ep[i],NULL,0,0);
    }else if(type==PAT_BDATA||type==PAT_CDATA||type==PAT_CPICT||type==TEX_DATA){
        int picture=type==PAT_CPICT;
        int file=picture?4:channels*2;
        if(n<=file)objerror(r,USER,"missing data arguments");
        DATARRAY* d=picture?getpict(names[3]):getdata(names[channels]);
        MFUNC* f=getfunc(r,file,((1u<<d->nd)-1)<<(file+1),type==TEX_DATA);
        p->kind=picture?NX_IMAGE:type==TEX_DATA?NX_TEXTURE_DATA:NX_DATA;
        p->tex=s->nt;
        for(int j=0;j<d->nd;j++)p->coord[j]=compile_formula(s,f->ep[picture?1-j:j],NULL,0,0);
        for(int i=0;i<channels;i++){
            DATARRAY* a=picture?d+i:getdata(names[channels+i]);
            if(a->nd!=d->nd)objerror(r,USER,"inconsistent GPU color data dimensions");
            texture(s,a);
            int all=type==TEX_DATA||fundefined(names[i])>=3;
            p->expr[i]=compile_formula(s,NULL,names[i],all?0:i,all?3:1);
        }
    }else objerror(r,USER,"unsupported GPU pattern");
    setcontext("");
}
static int push_function(Scene* s,OBJREC* r,NxPattern* p,MFUNC* f){
    formula_args(s,r,p);
    p->scale=(float)fabs(f->bxp->sca);
    if(!(p->scale>0))objerror(r,USER,"invalid formula transform");
    for(int j=0;j<3;++j){
        p->t[j]=(float)f->bxp->xfm[3][j];
        for(int i=0;i<3;++i)p->m[j*3+i]=(float)(f->bxp->xfm[i][j]/p->scale);
    }
    setcontext("");FIT(pat,cp,s->np+1);s->pat[s->np]=*p;
    return (int)s->np++;
}
static int compile_mixture(Scene* s,OBJREC* r){
    NxPattern p={0};p.tex=-1;p.n=1;p.parent=-1;
    MFUNC* f;
    if(r->otype==MIX_TEXT){
        compile_text(s,r,&p);FIT(pat,cp,s->np+1);s->pat[s->np]=p;return (int)s->np++;
    }
    if(r->otype==MIX_FUNC){
        f=getfunc(r,3,4,0);
        p.kind=NX_EXPRESSION;p.expr[0]=compile_formula(s,f->ep[0],NULL,0,0);
    }else{
        if(r->oargs.nsargs<6)objerror(r,USER,"not enough mixture arguments");
        int image=r->otype==MIX_PICT;
        char** a=r->oargs.sarg;
        DATARRAY* d=image?getpict(a[3]):getdata(a[3]);
        f=getfunc(r,4,((1u<<d->nd)-1)<<5,0);
        p.kind=image?NX_IMAGE:NX_DATA;p.tex=s->nt;p.inputs=image?3:1;
        for(int i=0;i<d->nd;i++)p.coord[i]=compile_formula(s,f->ep[image?1-i:i],NULL,0,0);
        for(int i=0;i<p.inputs;i++)texture(s,d+i);
        p.expr[0]=compile_formula(s,NULL,a[2],0,p.inputs);
    }
    return push_function(s,r,&p,f);
}
static int compile_material(Scene* s,OBJREC* r){
    NxPattern p={0};p.parent=-1;p.tex=-1;p.kind=NX_EXPRESSION;
    char** a=r->oargs.sarg;
    MFUNC* f;
    int type=r->otype,n=r->oargs.nsargs;
    if(type==MAT_DIRECT1||type==MAT_DIRECT2||type==MAT_PLASTIC2||type==MAT_METAL2||
       type==MAT_TRANS2||type==MAT_BRTDF||type==MAT_BSDF||type==MAT_ABSDF||type==MAT_ASHIKHMIN){
        p.n=type==MAT_DIRECT1?4:type==MAT_DIRECT2?8:type==MAT_BRTDF?6:type==MAT_BSDF?4:3;
        if(type==MAT_BSDF)f=getfunc(r,5,0x1d,1);
        else if(type==MAT_ABSDF)f=getfunc(r,4,0xe,1);
        else f=getfunc(r,type==MAT_BRTDF?9:p.n,(1u<<p.n)-1,1);
        for(int i=0;i<p.n;i++)p.expr[i]=compile_formula(s,f->ep[i],NULL,0,0);
        if(type==MAT_BRTDF)for(int i=6;i<9;++i)
            p.expr[i]=strcmp(a[i],"0")?compile_formula(s,NULL,a[i],0,4):-1;
    }else{
        int data=type==MAT_PDATA||type==MAT_MDATA||type==MAT_TDATA;
        f=getfunc(r,data?2:1,0,0);
        if(data){
            DATARRAY* d=getdata(a[1]);
            if(n<d->nd+3)objerror(r,USER,"missing BRDF lookup functions");
            p.tex=s->nt;texture(s,d);
            for(int j=0;j<d->nd;j++)p.coord[j]=compile_formula(s,NULL,a[3+j],0,4);
        }
        p.expr[0]=compile_formula(s,NULL,a[0],0,data?5:4);
    }
    return push_function(s,r,&p,f);
}
