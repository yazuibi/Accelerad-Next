/* Image-source paths for planar mirrors, corresponding to m_mirror.c and
 * virtuals.c. Build in emitter-to-receiver order, consume in reverse.
 * The final hit program tests actual finite surfaces, not infinite planes. */
#define NX_MAX_RELAYS 65536u
static void add_relay(Scene *s,NxRelay r){
    if(s->nrelay>=NX_MAX_RELAYS)error(USER,"mirror image limit exceeded, reduce -dr");
    FIT(relays,crelay,s->nrelay+1);s->relays[s->nrelay++]=r;
}
static void mirror_normal(Scene *s,NxVec a,double x,double y,double z,unsigned start,unsigned end){
    double len=sqrt(x*x+y*y+z*z);x/=len;y/=len;z/=len;
    double d=2.*(a.x*x+a.y*y+a.z*z);
    NxRelay m={{(float)(1-2*x*x),(float)(-2*x*y),(float)(-2*x*z)},
               {(float)(-2*y*x),(float)(1-2*y*y),(float)(-2*y*z)},
               {(float)(-2*z*x),(float)(-2*z*y),(float)(1-2*z*z)},
               {(float)(x*d),(float)(y*d),(float)(z*d)},start,end,0};
    add_relay(s,m);
}
static void mirror_plane(Scene *s,unsigned start){
    NxIndex tri=s->idx[start];
    NxVec a=s->v[tri.x],b=s->v[tri.y],c=s->v[tri.z];
    FVECT u={b.x-a.x,b.y-a.y,b.z-a.z},v={c.x-a.x,c.y-a.y,c.z-a.z},n;
    fcross(n,u,v);if(!normalize(n))error(USER,"degenerate mirror plane");
    mirror_normal(s,a,n[0],n[1],n[2],start,s->nf);
}
static NxVec relay_mul(const NxRelay *m,NxVec v){
    NxVec a={m->x.x*v.x+m->y.x*v.y+m->z.x*v.z,
             m->x.y*v.x+m->y.y*v.y+m->z.y*v.z,
             m->x.z*v.x+m->y.z*v.y+m->z.z*v.z};
    return a;
}
static void build_relays(Scene *s){
    if(directrelay<0||directrelay>16)error(USER,"GPU -dr must be in 0..16");
    unsigned first=0,last=s->planes=s->nrelay;
    for(int depth=2;depth<=directrelay&&first<last;depth++){
        for(unsigned i=first;i<last;i++){
            const NxRelay p=s->relays[i];
            for(unsigned j=0;j<s->planes;j++){
                const NxRelay m=s->relays[j];
                if(p.first==m.first)continue;
                NxRelay a={relay_mul(&m,p.x),relay_mul(&m,p.y),relay_mul(&m,p.z),
                           relay_mul(&m,p.t),m.first,m.last,i+1};
                a.t.x+=m.t.x;a.t.y+=m.t.y;a.t.z+=m.t.z;
                add_relay(s,a);
            }
        }
        first=last;last=s->nrelay;
    }
}
