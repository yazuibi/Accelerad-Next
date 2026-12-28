/*
 * In-core Radiance photon-map adapter. Original kd-tree and photon file
 * definitions by Roland Schregle et al. See src/rt/pmapdata.h and License.txt.
 */
#pragma once
#include "pmap.h"
#include "pmapray.h"

static int has_pmap_files(void){
    for(int k=0;k<NUM_PMAP_TYPES;k++)if(pmapParams[k].fileName)return 1;
    return 0;
}
static void pack_primaries(Scene *s,NxPhotonStore *out,const PhotonMap *map) {
    if(!map->numPrimary||!map->primaries)error(USER,"contribution map lacks photon primaries");
    /* Recreate source indices in the same order as marksources(), without
       starting the CPU visibility pretest or creating virtual sources. */
    OBJECT *lights=calloc(nsceneobjs?nsceneobjs:1,sizeof(OBJECT));int n=0;
    if(!lights)error(SYSTEM,"out of memory for photon source list");
    for(OBJECT id=0;id<nsceneobjs;id++){
        OBJREC *o=objptr(id);
        if(!issurface(o->otype)||o->omod==OVOID)continue;
        OBJREC *m=findmaterial(objptr(o->omod));
        if(!m||!islight(m->otype)||m->oargs.nfargs<3)continue;
        if(m->oargs.farg[0]<=FTINY&&m->oargs.farg[1]<=FTINY&&m->oargs.farg[2]<=FTINY)continue;
        if(m->otype==MAT_GLOW&&o->otype!=OBJ_SOURCE&&m->oargs.farg[3]<=FTINY)continue;
        lights[n++]=id;
    }
    NxPrimary *primary=calloc(map->numPrimary,sizeof(*primary));
    if(!primary)error(SYSTEM,"out of memory staging photon primaries");
    for(unsigned i=0;i<map->numPrimary;i++){
        const PhotonPrimary *p=map->primaries+i;
        if(p->srcIdx<0||p->srcIdx>=n)error(USER,"photon source indices do not match the scene");
        OBJREC *lamp=objptr(lights[p->srcIdx]);
        OBJREC *m=findmaterial(lamp);
        NxPrimary *q=&primary[i];q->color=nx_vec(m->oargs.farg);
        q->pattern=pattern(s,lamp,0);
        bins(s,m,&q->start,&q->bin);
        if(q->bin>=0&&!map->hasPrimaryDir&&s->basis[q->bin].kind!=NX_CONSTANT)
            error(USER,"directional contribution bins require a photon map with primary directions");
        if(map->hasPrimaryDir){FVECT d;decodedir(d,p->dir);q->direction=nx_vec(d);}
        if(map->hasPrimaryPos)q->pos=(NxVec){p->pos[0],p->pos[1],p->pos[2]};
    }
    free(lights);
    out->primaries=primary;out->nprimary=map->numPrimary;
    out->has_direction=map->hasPrimaryDir;
}
static NxPhotonStore pack_maps(Scene *s,NxOptions* opt){
    NxPhotonStore out={0};
    if(!has_pmap_files())return out;
    ray_init_pmap();
    unsigned total=0;
    for(int i=0;i<NUM_PMAP_TYPES;i++){
        const PhotonMap *m=photonMaps[i];
        if(!m)continue;
        if(opt->bins && i!=NX_CONTRIB_MAP)error(USER,"only contribution photon maps are supported for matrix output");
        if(!m->store.nodes || !m->numPhotons || m->numPhotons>0x3fffffffU-total)
            error(USER,"empty or oversized in-core photon map");
        total+=m->numPhotons;
    }
    if(!total)error(USER,"photon data unavailable");
    NxPhoton *data=calloc(total,sizeof(*data));
    if(!data)error(SYSTEM,"out of memory staging photons");
    out.photons=data;
    for(int k=0;k<NUM_PMAP_TYPES;k++){
        const PhotonMap *m=photonMaps[k];
        if(!m)continue;
        if(!m->minGather||m->minGather>m->maxGather||m->maxGather>NX_GATHER_LIMIT)
            error(USER,"photon bandwidth must be 1 to 512");
        if(k==NX_CONTRIB_MAP)pack_primaries(s,&out,m);
        NxPhotonMap* desc=&out.maps[k];
        desc->count=m->numPhotons;desc->offset=out.nphotons;
        desc->gather=m->maxGather;desc->minimum=m->minGather;
        unsigned capacity=desc->gather+1;
        if(capacity>out.stride)out.stride=capacity;
        desc->radius2=maxDistFix>0?maxDistFix*maxDistFix:
            k==NX_PRECOMP?1.e30f:100.f*capacity*(float)m->CoGdist/m->numPhotons;
        if(!isfinite(desc->radius2)||desc->radius2<0)error(USER,"invalid photon search radius");
        for(unsigned i=0;i<m->numPhotons;i++){
            const Photon *raw=m->store.nodes+i;
            NxPhoton *node=&data[out.nphotons++];
            node->axis=raw->discr;node->caustic=raw->caustic;
            node->pos=(NxVec){raw->pos[0],raw->pos[1],raw->pos[2]};
            node->normal=(NxVec){raw->norm[0]/127.f,raw->norm[1]/127.f,raw->norm[2]/127.f};
            node->primary=raw->primary;
            if((node->axis>2 && i<m->numPhotons/2) ||
               (k==NX_CONTRIB_MAP&&node->primary>=m->numPrimary))
                error(USER,"invalid photon tree or primary index");
            COLOR flux;getPhotonFlux(raw,flux);
            node->flux=(NxVec){flux[0],flux[1],flux[2]};
        }
    }
    if(opt->ambounce<0 && !globalPmap&&!preCompPmap&&!contribPmap)
        error(USER,"-ab < 0 requires a global, precomputed or contribution photon map");
    if(globalPmap||preCompPmap||contribPmap){
        // An explicit primary gather is followed by a photon lookup.
        // Do not additionally build an unrelated multi-bounce ambient cache.
        opt->ambacc=0;opt->ambdiv_final=opt->ambdiv;
    }
    return out;
}
