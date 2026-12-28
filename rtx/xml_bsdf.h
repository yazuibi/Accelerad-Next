// Convert the original WINDOW XML loader's evaluated structures into GPU
// arrays. No angular resampling or conversion of a tree to a Klems matrix.
#pragma once
#include "bsdf.h"
#include "bsdf_m.h"
#include "bsdf_t.h"
static unsigned pack_axis(Scene* s,const ANGLE_BASIS* b){
    unsigned count=0;
    while(count<MAXLATS && b->lat[count].nphis>0)++count;
    if(!count)error(USER,"empty BSDF angle basis");
    unsigned base=data_block(s,1+2*count);
    s->data[base]=(float)count;
    for(unsigned j=0;j<count;++j){
        s->data[base+1+2*j]=(float)cos(PI/180.*b->lat[j+1].tmin);
        s->data[base+2+2*j]=(float)b->lat[j].nphis;
    }
    return base;
}
static unsigned pack_grid(Scene* s,const SDNode* node,int depth){
    if(!node||depth>48||node->ndim<3||node->ndim>4)
        error(USER,"invalid XML tensor tree node");
    int p=node->log2GR;
    unsigned dim=node->ndim;
    if(p>=0&&p*(int)dim>26)error(USER,"XML tensor leaf too large");
    unsigned n=1u<<(p<0?dim:dim*p);
    unsigned base=data_block(s,n+1);
    s->data[base]=(float)p;
    if(p>=0)memcpy(s->data+base+1,node->u.v,n*sizeof(float));
    else for(unsigned j=0;j<n;++j){
        unsigned offset=pack_grid(s,node->u.t[j],depth+1);
        memcpy(s->data+base+1+j,&offset,sizeof(offset));
    }
    return base;
}
static NxVec xml_rgb(SDValue v){
    NxVec color={0};
    if(v.cieY>0.){
        COLOR rgb;ccy2rgb(&v.spec,v.cieY,rgb);
        color=(NxVec){rgb[0],rgb[1],rgb[2]};
    }
    return color;
}
static void pack_lobe(Scene* s,NxDistribution* l,SDSpectralDF* d){
    if(!d||!d->ncomp)return;
    if(d->ncomp!=1)error(USER,"multiple spectral components per XML BSDF lobe");
    l->min_proj=(float)d->minProjSA;
    if(d->comp[0].func==&SDhandleMtx){
        const SDMat* b=d->comp[0].dist;
        if(b->ninc<1||b->nout<1||(double)b->ninc*b->nout>60000000.)
            error(USER,"invalid XML matrix dimensions");
        l->kind=2;l->ninc=b->ninc;l->nout=b->nout;
        l->iv=pack_axis(s,b->ib_priv);l->ov=pack_axis(s,b->ob_priv);
        unsigned size=l->ninc*l->nout;
        l->channels=b->chroma?3:1;
        l->root[0]=data_block(s,size*l->channels);
        l->cdf=data_block(s,size);
        for(unsigned in=0;in<l->ninc;in++){
            double sum=0;
            for(unsigned out=0;out<l->nout;out++){
                double y=mBSDF_value(b,out,in);
                sum+=y*mBSDF_outohm(b,out);
                unsigned at=in*l->nout+out;
                s->data[l->cdf+at]=(float)sum;
                if(!b->chroma)s->data[l->root[0]+at]=(float)y;
                else{
                    C_COLOR color;COLOR rgb;
                    c_decodeChroma(&color,mBSDF_chroma(b,out,in));
                    ccy2rgb(&color,y,rgb);
                    memcpy(s->data+l->root[0]+3*at,rgb,sizeof(rgb));
                }
            }
        }
    }else if(d->comp[0].func==&SDhandleTre){
        const SDTre* tree=d->comp[0].dist;
        if(!tree->stc[0])error(USER,"missing Y in XML tensor data");
        l->kind=tree->stc[0]->ndim;
        l->channels=tree->stc[1]&&tree->stc[2]?3:1;
        for(unsigned i=0;i<l->channels;i++){
            if(tree->stc[i]->ndim!=l->kind)error(USER,"inconsistent tensor dimension");
            l->root[i]=pack_grid(s,tree->stc[i],0);
        }
    }else error(USER,"unknown XML scattering representation");
}
static int pack_bsdf(Scene* s,char* path){
    for(unsigned i=0;i<s->nbsdf;i++)if(!strcmp(path,s->bname[i]))return (int)i;
    SDData* sd=loadBSDF(path);
    if(!sd)error(USER,"failed to load WINDOW XML");
    NxBSDF b={0};
    b.reflection[0]=xml_rgb(sd->rLambFront);b.reflection[1]=xml_rgb(sd->rLambBack);
    b.transmission=xml_rgb(sd->tLamb);
    for(int j=0;j<9;j++)b.xyz[j]=(float)xyz2rgbmat[j/3][j%3];
    pack_lobe(s,&b.lobe[0],sd->rf);pack_lobe(s,&b.lobe[1],sd->rb);
    pack_lobe(s,&b.lobe[2],sd->tf);pack_lobe(s,&b.lobe[3],sd->tb);
    SDfreeCache(sd);
    FIT(bsdf,cbsdf,s->nbsdf+1);FIT(bname,cbname,s->nbsdf+1);
    s->bname[s->nbsdf]=path;s->bsdf[s->nbsdf]=b;
    return (int)s->nbsdf++;
}
