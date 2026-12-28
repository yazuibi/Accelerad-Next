// Point queries traverse a flattened binary tree without a per-thread stack.
// The device still applies Accelerad's full oriented elliptical support test.
struct RecordTree {
    std::vector<NxRecord> values;
    std::vector<NxNode> tree;
    Memory records,nodes;
    unsigned navsum=0;
    double avsum=0;
    static constexpr size_t max_records=4000000;
    void clear(){records.clear();nodes.clear();}
    void append(const NxRecord& r,const NxOptions& o){
        if(!r.valid)return;
        if(values.size()>=max_records)throw runtime_error("Irradiance cache exceeds 4M records");
        float b=r.val.x*o.CIE_rgbf.x+r.val.y*o.CIE_rgbf.y+r.val.z*o.CIE_rgbf.z;
        if(b>1.e-6f){avsum+=std::log(b);++navsum;}
        values.push_back(r);
    }
    static float coordinate(NxVec p,unsigned axis){return axis==0?p.x:axis==1?p.y:p.z;}
    void build(unsigned first,unsigned end,float accuracy){
        unsigned at=unsigned(tree.size());
        tree.emplace_back();
        NxNode n={};
        n.hi=NxVec{-FLT_MAX,-FLT_MAX,-FLT_MAX};n.lo=NxVec{FLT_MAX,FLT_MAX,FLT_MAX};
        for(unsigned i=first;i<end;i++){
            const auto& r=values[i];
            float radius=r.rad.y*accuracy*1.001f+1.e-5f;
            auto p=r.pos;
            n.lo={std::min(n.lo.x,p.x-radius),std::min(n.lo.y,p.y-radius),std::min(n.lo.z,p.z-radius)};
            n.hi={std::max(n.hi.x,p.x+radius),std::max(n.hi.y,p.y+radius),std::max(n.hi.z,p.z+radius)};
        }
        if(end-first>8){
            float x=n.hi.x-n.lo.x,y=n.hi.y-n.lo.y,z=n.hi.z-n.lo.z;
            unsigned axis=x>y?(x>z?0:2):(y>z?1:2);
            unsigned m=(first+end)/2;
            std::nth_element(values.begin()+first,values.begin()+m,values.begin()+end,
               [axis](const NxRecord& a,const NxRecord& b){return coordinate(a.pos,axis)<coordinate(b.pos,axis);});
            build(first,m,accuracy);build(m,end,accuracy);
        }else{n.first=first;n.end=end;}
        n.skip=unsigned(tree.size());tree[at]=n;
    }
    void update(NxParams& p){
        tree.clear();
        if(!values.empty())build(0,unsigned(values.size()),p.opt.ambacc);
        nodes.set(sizeof(NxNode)*tree.size(),tree.data());
        records.set(sizeof(NxRecord)*values.size(),values.data());
        p.navsum=navsum;p.avsum=float(avsum);
        p.amb.nodes=unsigned(tree.size());
        p.amb.tree=nodes.as<NxNode>();p.amb.records=records.as<NxRecord>();
    }
};
struct Clusterer {
    Companion& cuda;
    std::vector<NxSeed> cluster(std::vector<NxSeed>& points,const NxOptions& o) {
        points.erase(std::remove_if(points.begin(),points.end(),[](NxSeed p){
            return p.dir.x*p.dir.x+p.dir.y*p.dir.y+p.dir.z*p.dir.z<.5f;
        }),points.end());
        unsigned n=unsigned(points.size()),k=std::min(n,unsigned(o.clusters));
        if(n<=k)return std::move(points);
        std::vector<NxSeed> c(k);
        for(unsigned j=0;j<k;++j)c[j]=points[size_t(j)*n/k];
        if(!o.iterations)return c;
        Memory pts,means,sizes,member,changes,sums,nearest;
        pts.set(sizeof(NxSeed)*n,points.data());means.set(sizeof(NxSeed)*k,c.data());
        member.set(sizeof(unsigned)*n);
        api().check(api().MemsetD8(member.data,0xff,member.cap));
        float alpha=o.position_weight/(o.ambacc*o.maxarad);
        for(int it=0;it<o.iterations;it++){
            changes.zero(sizeof(unsigned));sizes.zero(sizeof(unsigned)*k);sums.zero(sizeof(NxSeed)*k);
            cuda.call(cuda.assign,n,pts.data,means.data,n,k,alpha,member.data,sums.data,sizes.data,changes.data);
            cuda.call(cuda.means,k,means.data,sums.data,sizes.data,k);
            unsigned count=0;changes.read(&count,sizeof(count));
            if(float(count)<=n*o.threshold)break;
        }
        std::vector<NxU64> packed(k);
        nearest.set(k*sizeof(NxU64));api().check(api().MemsetD8(nearest.data,0xff,nearest.cap));
        cuda.call(cuda.project,n,pts.data,means.data,n,alpha,member.data,nearest.data);
        nearest.read(packed.data(),nearest.cap);
        c.clear();
        for(auto key:packed)if(unsigned(key)<n)c.push_back(points[unsigned(key)]);
        return c;
    }
};
