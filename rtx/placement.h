/*
 * Keep the transforms baked into each instance's private pattern descriptors.
 * Large meshes, CAL code, glyphs, texture and BSDF arrays are shared across
 * instances. The maps are per placement and released after its last triangle.
 */
#pragma once
static int *indices_for(BoundIndices *map,unsigned i){
    if(map->cap<=i){
        unsigned old=map->cap;
        map->v=reserve(map->v,&map->cap,sizeof(int),i+1);
        for(unsigned j=old;j<map->cap;j++)map->v[j]=-1;
    }
    return map->v;
}
static int placed_pattern(Scene *s,Placement *xf,int k){
    if(k<0||!xf->local)return k;
    int id=indices_for(&xf->patterns,k)[k];
    if(id>=0)return id;
    NxPattern p=s->pat[k],b=p;
    p.parent=placed_pattern(s,xf,b.parent);
    if(p.kind==NX_PATTERN_MIX){
        for(int i=0;i<3;i++)p.expr[i]=placed_pattern(s,xf,b.expr[i]);
    }else if(p.kind==NX_TEXT){
        FVECT pt={b.t[0],b.t[1],b.t[2]},v;
        multp3(v,pt,xf->matrix);
        for(int j=0;j<3;j++)p.t[j]=(float)v[j];
        for(int j=0;j<2;j++)for(int i=0;i<3;i++){
            double a=0;
            for(int l=0;l<3;l++)a+=b.m[3*j+l]*xf->inverse[i][l];
            p.m[3*j+i]=(float)a;
        }
    }else{
        p.scale=(float)(b.scale*xf->invscale);
        for(int j=0;j<3;j++){
            double t=b.t[j];
            for(int l=0;l<3;l++)t+=b.scale*b.m[3*j+l]*xf->inverse[3][l];
            p.t[j]=(float)t;
            for(int i=0;i<3;i++){
                double a=0;
                for(int l=0;l<3;l++)a+=b.m[3*j+l]*xf->inverse[i][l];
                p.m[3*j+i]=(float)(a/xf->invscale);
            }
        }
    }
    FIT(pat,cp,s->np+1);s->pat[s->np]=p;
    return xf->patterns.v[k]=(int)s->np++;
}
static int placed_material(Scene *s,Placement *xf,int k){
    if(k<0||!xf->local)return k;
    int id=indices_for(&xf->materials,k)[k];
    if(id>=0)return id;
    MaterialData b=s->mat[k];
    if(b.fn<0&&b.proxy<0&&b.type!=MAT_SPOT&&b.type!=MAT_GLOW)return k;
    b.fn=placed_pattern(s,xf,b.fn);
    b.child0=placed_pattern(s,xf,b.child0);
    b.child1=placed_pattern(s,xf,b.child1);
    b.proxy=placed_material(s,xf,b.proxy);
    if(ismixture(b.type))b.alt=placed_material(s,xf,b.alt);
    if(b.type==MAT_SPOT){
        NxVec a=b.params.l.aim;
        FVECT pt={a.x,a.y,a.z},v;
        if(b.params.l.flen<0){
            multp3(v,pt,xf->matrix);
            b.params.l.siz/=(float)(xf->invscale*xf->invscale);
        }else{
            multv3(v,pt,xf->matrix);normalize(v);
        }
        b.params.l.aim=nx_vec(v);
        b.params.l.flen/=(float)xf->invscale;
    }else if(b.type==MAT_GLOW)b.params.l.maxrad/=(float)xf->invscale;
    FIT(mat,cm,s->nm+1);s->mat[s->nm]=b;
    return xf->materials.v[k]=(int)s->nm++;
}
static void placement(Placement *out,Placement *parent,MAT4 m,int over,int pattern){
    memset(out,0,sizeof(*out));
    multmat4(out->matrix,m,parent->matrix);
    FVECT n;VCROSS(n,out->matrix[0],out->matrix[1]);
    out->flip=DOT(n,out->matrix[2])<0;
    out->override=over;out->override_pattern=pattern;
    if(!invmat4(out->inverse,out->matrix))error(USER,"singular instance transform");
    out->invscale=sqrt(DOT(out->inverse[0],out->inverse[0]));
    if(!(out->invscale>0.)||!isfinite(out->invscale))error(USER,"invalid instance scale");
    out->local=1;
}
static void end_placement(Placement *x){free(x->patterns.v);free(x->materials.v);}
