// Read and append the upstream Radiance_ambval format using ambio.c.
// No automatic replacement, no simultaneous writers, no change during inspection.
#pragma once
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
static FILE* ambient_stream;
static int ambient_read(void* handle,NxRecord* r){
    FILE* fp=(FILE*)handle;
    int c=fgetc(fp);
    if(c==EOF)return ferror(fp)?-1:0;
    if(ungetc(c,fp)==EOF)return -1;
    AMBVAL a={0};
    if(!readambval(&a,fp))return -1;
    memset(r,0,sizeof(*r));
    memcpy(&r->pos,a.pos,sizeof(r->pos));memcpy(&r->val,a.val,sizeof(r->val));
    memcpy(&r->rad,a.rad,sizeof(r->rad));memcpy(&r->gpos,a.gpos,sizeof(r->gpos));
    memcpy(&r->gdir,a.gdir,sizeof(r->gdir));
    r->ndir=a.ndir;r->udir=a.udir;r->corral=a.corral;
    r->lvl=a.lvl;r->weight=a.weight;r->valid=1;
    return 1;
}
static int ambient_write(void* handle,const NxRecord* batch,unsigned n){
    FILE* fp=(FILE*)handle;
    if(_fseeki64(fp,0,SEEK_END))return -1;
    for(unsigned i=0;i<n;++i){
        const NxRecord* r=batch+i;
        AMBVAL a={0};
        memcpy(a.pos,&r->pos,sizeof(r->pos));memcpy(a.val,&r->val,sizeof(r->val));
        memcpy(a.rad,&r->rad,sizeof(r->rad));memcpy(a.gpos,&r->gpos,sizeof(r->gpos));
        memcpy(a.gdir,&r->gdir,sizeof(r->gdir));
        a.ndir=r->ndir;a.udir=r->udir;a.corral=r->corral;
        a.lvl=(short)r->lvl;a.weight=r->weight;
        if(!ambvalOK(&a)||writambval(&a,fp))return -1;
    }
    return fflush(fp);
}
static void attach_ambient(const char* path){
    int writable=1;
    FILE* fp=_fsopen(path,"r+b",_SH_DENYWR);
    if(!fp&&errno==ENOENT){
        int fd=-1;
        if(_sopen_s(&fd,path,_O_CREAT|_O_EXCL|_O_BINARY|_O_RDWR,_SH_DENYWR,_S_IREAD|_S_IWRITE))
            error(SYSTEM,"cannot create ambient file");
        fp=_fdopen(fd,"w+b");
        if(!fp){_close(fd);error(SYSTEM,"cannot use ambient file");}
        newheader("RADIANCE",fp);
        fprintf(fp,"Accelerad Next -ab %d -ad %d -aa %g -ar %d -as %d\n",ambounce,ambdiv,ambacc,ambres,ambssamp);
        fputformat(AMBFMT,fp);fputc('\n',fp);putambmagic(fp);
        if(fflush(fp)||ferror(fp))error(SYSTEM,"cannot initialize ambient file");
    }else{
        if(!fp){
            fp=_fsopen(path,"rb",_SH_DENYWR);writable=0;
            if(!fp)error(SYSTEM,"cannot open ambient file or another writer is active");
            error(WARNING,"reading ambient records without appending");
        }
        if(checkheader(fp,AMBFMT,NULL)<0||!hasambmagic(fp))
            error(USER,"ambient file header is invalid");
    }
    ambient_stream=fp;
    NxAmbientIO io={fp,ambient_read,writable?ambient_write:NULL};
    if(nx_file(io)){fprintf(stderr,"Accelerad Next: %s\n",nx_message());error(USER,"ambient file rejected");}
}
