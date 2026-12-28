/*
 * Scan-band renderer for the original rpict front end. A contiguous band
 * holds at most one extra row for adaptive sampling. Whole-view seeding
 * is independent of the image tile size and presentation order.
 */
#pragma once
typedef struct {
    unsigned capacity,n;
    NxRay *rays;
    NxOutput *results;
    unsigned *index;
    COLOR *colors;
    float *depths;
    int bottom;
} NxRaster;
static void nx_submit(NxRaster *b){
    if(!b->n)return;
    nx_process(b->rays,b->results,NULL,b->n);
    for(unsigned i=0;i<b->n;i++){
        unsigned k=b->index[i];NxOutput *v=b->results+i;
        setcolor(b->colors[k],v->color.x,v->color.y,v->color.z);
        float mirrored=(float)(v->mirror.x*CIE_rf+v->mirror.y*CIE_gf+v->mirror.z*CIE_bf);
        b->depths[k]=b->rays[i].valid?(mirrored>.5*bright(b->colors[k])?v->mirrored:v->distance):0.f;
    }
    b->n=0;
}
static void nx_enqueue(NxRaster* b,int x,int line){
    int y=b->bottom+line;
    RAY r={0};
    NxRay *q=b->rays+b->n;
    q->valid=primary_ray(&r,x,y);
    q->origin=nx_vec(r.rorg);q->dir=nx_vec(r.rdir);q->limit=(float)r.rmax;
    b->index[b->n++]=line*hres+x;
    if(b->n==b->capacity)nx_submit(b);
}
static void nx_begin(NxRaster *b,size_t width,size_t height, int refine){
    NxRequest request={0};
    nx_setup(&request);
    size_t cap=nx_limit(0);
    if(cap>width*height)cap=width*height;
    b->capacity=(unsigned)cap;
    b->rays=calloc(cap,sizeof(NxRay));b->results=calloc(cap,sizeof(NxOutput));
    b->index=calloc(cap,sizeof(unsigned));
    if(!b->rays||!b->results||!b->index)error(SYSTEM,"GPU image batch allocation");
    if(!refine && ambacc>1.e-6 && ambdiv>0 && ambounce>0){
        size_t step=optix_amb_scale>0?optix_amb_scale:1;
        size_t nx=(width+step-1)/step,ny=(height+step-1)/step;
        unsigned count=(unsigned)(nx*ny<cap?nx*ny:cap);
        if(optix_amb_grid_size>0){
            // The spherical seeder starts at the actual camera, independent
            // of projection, aperture, clipping and any invalid corner rays.
            b->rays[0].origin=nx_vec(ourview.vp);b->rays[0].dir=nx_vec(ourview.vdir);
            b->rays[0].valid=1;count=1;
        }else for(unsigned i=0;i<count;++i){
            size_t j=(size_t)i*nx*ny/count;
            FVECT pos={0},dir={0};
            double x=(j%nx+.5)/nx,y=(j/nx+.5)/ny;
            double lim=viewray(pos,dir,&ourview,x,y);
            b->rays[i].valid=lim>=-FTINY;b->rays[i].limit=(float)lim;
            b->rays[i].origin=nx_vec(pos);b->rays[i].dir=nx_vec(dir);
        }
        if(nx_seed(b->rays,count)){fprintf(stderr,"Accelerad Next: %s\n",nx_message());error(USER,"view seeding failed");}
    }
}
static void nx_end(NxRaster *b){
    free(b->rays);free(b->results);free(b->index);
}
static void nx_between(NxRaster *b,unsigned a,unsigned m,unsigned c){
    float za=b->depths[a],zc=b->depths[c];
    if(za==0.f || zc==0.f || 2.*fabs(za-zc)>maxdiff*(za+zc) ||
       bigdiff(b->colors[a],b->colors[c],maxdiff)){
        nx_enqueue(b,(int)(m%hres),(int)(m/hres));return;
    }
    float t=(float)(m-a)/(float)(c-a);
    for(int k=0;k<3;k++)b->colors[m][k]=(1.f-t)*b->colors[a][k]+t*b->colors[c][k];
    b->depths[m]=(1.f-t)*za+t*zc;
}
/* The GPU method refines each scan-band breadth-first to submit many
 * independent rays per launch. As with Radiance, -ps 1 is full sampling.
 * A discontinuity in depth forces refinement even if RGB happens to agree. */
static void nx_band(NxRaster* b,int rows,int stride,int shared){
    int top=rows-1;
    if(stride<=1||maxdiff<=0.){
        for(int j=top-shared;j>=0;--j)for(int x=0;x<hres;x++)nx_enqueue(b,x,j);
        nx_submit(b);return;
    }
    int first=0;
    for(int j=0;j<=top-shared;j+=stride){
        for(int x=0;x<hres;x+=stride)nx_enqueue(b,x,j);
        if((hres-1)%stride)nx_enqueue(b,hres-1,j);
    }
    if(top%stride&&!shared){
        for(int x=0;x<hres;x+=stride)nx_enqueue(b,x,top);
        if((hres-1)%stride)nx_enqueue(b,hres-1,top);
    }
    nx_submit(b);
    // Intervals can be shorter on the right or final scanline. Refining
    // level by level avoids reading endpoints being filled by this launch.
    for(int step=stride;step>1;step/=2){
        int half=step/2;
        for(int j=first;j<=top-shared;j++){
            if(j%stride&&j!=top)continue;
            unsigned row=j*hres;
            for(int x=0;x+half<hres-1;x+=step)
                nx_between(b,row+x,row+x+half,row+(x+step<hres?x+step:hres-1));
        }
        nx_submit(b);
    }
    for(int step=stride;step>1;step/=2){
        int half=step/2;
        for(int j=0;j+half<top;j+=step){
            unsigned start=j*hres,mid=(j+half)*hres,end=(j+step<top?j+step:top)*hres;
            for(int x=0;x<hres;x++)nx_between(b,start+x,mid+x,end+x);
        }
        nx_submit(b);
    }
}
static void nx_scan_image(char* zfile,char* recover){
    int stride=1;
    if(nx_explicit_ps)while(stride*2<=psample)stride*=2;
    if(nx_explicit_ps && stride!=psample)fprintf(stderr,"Accelerad Next: using power-of-two maximum sample spacing %d\n",stride);
    if(hres>65535||vres>65535||hres<=0||vres<=0)error(USER,"image size exceeds RGBE scan-band limits");
    int band=(512*1024)/hres;
    if(band<stride)band=stride;
    band-=band%stride;
    if(band>vres)band=vres;
    FILE *depth=NULL;
    int done=0;
    fprtresolu(hres,vres,stdout);
    if(recover)done=salvage(recover);
    if(zfile){
        if(done){
            depth=fopen(zfile,"rb+");
            __int64 expected=(__int64)done*hres*sizeof(float);
            if(!depth||_fseeki64(depth,0,SEEK_END)||_ftelli64(depth)<expected||
               _fseeki64(depth,expected,SEEK_SET))error(USER,"recovery needs matching depth rows");
        }else depth=fopen(zfile,"wb");
        if(!depth)error(SYSTEM,"cannot create depth file");
    }
    if(done<vres){
        NxRaster b={0};nx_begin(&b,hres,vres,0);
        size_t capacity=(size_t)(band+1)*hres;
        b.colors=calloc(capacity,sizeof(COLOR));b.depths=calloc(capacity,sizeof(float));
        if(!b.colors||!b.depths)error(SYSTEM,"cannot allocate image scan band");
        int carry=0;
        while(done<vres){
            int count=vres-done;if(count>band)count=band;
            int rows=count+carry;
            b.bottom=vres-done-count;
            if(carry){
                memcpy(b.colors+(rows-1)*hres,b.colors,hres*sizeof(COLOR));
                memcpy(b.depths+(rows-1)*hres,b.depths,hres*sizeof(float));
            }
            nx_band(&b,rows,stride,carry);
            for(int j=count;j--;){
                if(depth&&fwrite(b.depths+j*hres,sizeof(float),hres,depth)!=(size_t)hres)
                    error(SYSTEM,"cannot write depth buffer");
                if(fwritescan(b.colors+j*hres,hres,stdout)<0)error(SYSTEM,"cannot write HDR scanline");
            }
            if(fflush(stdout)|| (depth&&fflush(depth)))error(SYSTEM,"image write failed");
            done+=count;carry=stride>1;
            pctdone=100.*done/vres;
            if(ralrm&&time(NULL)-tlastrept>=ralrm)report(0);
        }
        free(b.colors);free(b.depths);nx_end(&b);
    }
    if(depth){
        if(_chsize_s(_fileno(depth),(__int64)hres*vres*sizeof(float))||fclose(depth))
            error(SYSTEM,"cannot finalize depth buffer");
    }
    pctdone=100.;if(ralrm)report(0);
}
static int nx_refining;
void endOptix(void){nx_stop();}
void renderOptix(const VIEW* view,size_t width,size_t height,double jitter,double shutter,double aperture,
                 COLOR* colors,float* depths,void (*progress)(double)){
    NxRaster b={0};nx_begin(&b,width,height,nx_refining);
    b.colors=colors;b.depths=depths;
    for(int j=0;j<vres;j++){
        for(int x=0;x<hres;x++)nx_enqueue(&b,x,j);
        if(progress)progress(100.*(j+1)/vres);
    }
    nx_submit(&b);nx_end(&b);
}
