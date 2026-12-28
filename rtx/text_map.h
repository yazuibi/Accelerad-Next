#pragma once
#include "font.h"
void nx_text_layout(OBJREC*,FVECT,FVECT,void (*)(void*,int,int,const GLYPH*),void*);
static void add_letter(void* ctx,int line,int position,const GLYPH* g){
    Scene* s=(Scene*)ctx;
    unsigned j=data_block(s,3+2*g->nverts);
    s->data[j++]=(float)line;s->data[j++]=(float)position;s->data[j++]=(float)g->nverts;
    for(int i=0;i<2*g->nverts;++i)s->data[j++]=(float)gvlist(g)[i];
}
static void compile_text(Scene* s,OBJREC* r,NxPattern* p){
    FVECT right,down;
    p->first=s->nvalues;
    nx_text_layout(r,right,down,add_letter,s);
    p->n=s->nvalues-p->first;p->kind=NX_TEXT;
    for(int i=0;i<3;++i){
        p->t[i]=(float)r->oargs.farg[i];
        p->m[i]=(float)right[i];p->m[3+i]=(float)down[i];
        p->a[i]=1.f;
        if(r->otype==PAT_BTEXT){
            p->a[i]=(float)r->oargs.farg[9];p->a[3+i]=(float)r->oargs.farg[10];
        }
        if(r->otype==PAT_CTEXT){
            p->a[i]=(float)r->oargs.farg[9+i];p->a[3+i]=(float)r->oargs.farg[12+i];
        }
    }
}
