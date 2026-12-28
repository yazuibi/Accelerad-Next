// Member functions of Session. Cache precomputation is explicit, and is
// never entered by --prepare, --inspect, -aa 0, cast-only or coefficient runs.
    RecordTree cache;
    NxAmbientIO io={};
    bool seeded=false,loaded=false;
    bool caching() const{
        auto& o=params.opt;
        return o.ambacc>1.e-6f && o.ambdiv>0 && o.ambounce>0 && !o.bins && !o.castonly;
    }
    void import_cache(){
        if(!caching()||loaded)return;
        if(io.next){
            NxRecord r={};
            int ret;
            while((ret=io.next(io.data,&r))>0)cache.append(r,params.opt);
            if(ret<0)throw runtime_error("Damaged or incomplete ambient file");
            if(!cache.values.empty())cache.update(params);
        }
        loaded=true;
    }
    void trace(NxParams& p){
        require_compute();
        if(p.scene.pm.stride && p.mode!=NX_LOCATIONS){
            nearest.set(size_t(p.count)*p.scene.pm.stride*sizeof(NxNear));
            p.nearest=nearest.as<NxNear>();
        }
        launch.set(sizeof(p),&p);
        ++rayCalls;
        auto rc=optixLaunch(program.pipe,nullptr,launch.data,sizeof(p),&program.sbt,p.count,1,1);
        if(rc!=OPTIX_SUCCESS){
            string reason="optixLaunch failed for "+std::to_string(p.count)+" rays at trace depth "+
                std::to_string(program.depth)+". Try a lower --trace-depth if the stack exceeds available resources.";
            ox(rc,reason.c_str());
        }
    }
    void check_cache_status(Memory& status){
        unsigned code=0;status.read(&code,sizeof(code));
        if(code)throw runtime_error("Error "+std::to_string(code)+" during irradiance precomputation");
    }
    std::vector<NxSeed> seeds(unsigned level,const std::vector<NxSeed>& parents,unsigned count){
        const auto& o=params.opt;
        NxParams p=params;p.mode=NX_LOCATIONS;
        Memory dest,source,status;
        auto& a=p.amb;
        a.nparent=unsigned(parents.size());a.level=level;a.ninput=count;
        size_t raw=level?size_t(a.nparent)*o.seeds_per_thread:
            o.grid>0&&!o.immediate?std::max(size_t(1),size_t(o.grid)*o.grid/2):count;
        // Bound seed selection independently of the output resolution.
        unsigned capacity=std::clamp(unsigned(o.clusters)*16u,65536u,1048576u);
        p.count=unsigned(std::min<size_t>(capacity,raw));
        if(!p.count)return {};
        if(level){
            source.set(parents.size()*sizeof(NxSeed),parents.data());
            a.parents=source.as<NxSeed>();
        }
        status.zero(sizeof(unsigned));a.status=status.as<unsigned>();
        dest.set(p.count*sizeof(NxSeed));a.seeds=dest.as<NxSeed>();
        trace(p);
        std::vector<NxSeed> rawSeeds(p.count);
        dest.read(rawSeeds.data(),dest.cap);
        check_cache_status(status);
        Clusterer clusterer{kernels};
        return clusterer.cluster(rawSeeds,o);
    }
    void gather(unsigned level,const std::vector<NxSeed>& parents){
        const auto& o=params.opt;
        float weight=std::ldexp(1.f,-int(level));
        unsigned side=std::max(6u,unsigned(std::sqrt(o.ambdiv*weight)+.5f));
        unsigned divisions=side*side;
        unsigned extras=unsigned(o.ambssamp*weight+.5f);
        size_t perRecord=sizeof(NxRecord)+sizeof(NxSeed)+size_t(side)*48+
            size_t(divisions)*(sizeof(NxSample)+(extras?sizeof(unsigned):0)+params.scene.pm.stride*sizeof(NxNear));
        size_t free=0,total=0;
        api().check(api().MemGetInfo(&free,&total));
        auto budget=std::min<size_t>(96u<<20,free/3);
        if(perRecord>budget)throw runtime_error("Insufficient scratch memory for one hemisphere. Reduce -ad.");
        // Limit the time in a single launch for Windows display adapters.
        unsigned chunk=std::min(unsigned(budget/perRecord),std::max(1u,1048576u/divisions));
        chunk=std::min(chunk,unsigned(parents.size()));
        if(!chunk)return;
        Memory src,status,samples,extra,rows,gradients,output;
        samples.set(size_t(chunk)*divisions*sizeof(NxSample));
        if(extras)extra.set(size_t(chunk)*divisions*sizeof(unsigned));
        rows.set(size_t(chunk)*side*9*sizeof(float));gradients.set(size_t(chunk)*side*sizeof(NxVec));
        output.set(sizeof(NxRecord)*chunk);
        std::vector<NxRecord> records(chunk);
        size_t first=cache.values.size();
        for(unsigned start=0;start<parents.size();start+=chunk){
            unsigned n=std::min(chunk,unsigned(parents.size())-start);
            status.zero(sizeof(unsigned));
            src.set(sizeof(NxSeed)*n,parents.data()+start);
            NxParams p=params;
            auto& a=p.amb;
            a.side=side;a.level=level;a.start=start;
            a.samples=samples.as<NxSample>();a.extra=extra.as<unsigned>();
            a.status=status.as<unsigned>();a.parents=src.as<NxSeed>();
            p.count=n*divisions;p.mode=NX_HEMISPHERE;
            kernels.set(p);trace(p);
            if(extras){
                kernels.call(kernels.neighbours,p.count,n);
                kernels.call(kernels.apportion,n,n,extras);
                p.mode=NX_SUPER;trace(p);
            }
            kernels.call(kernels.reduce,n,output.data,rows.data,gradients.data,n);
            output.read(records.data(),sizeof(NxRecord)*n);check_cache_status(status);
            for(unsigned j=0;j<n;++j)cache.append(records[j],o);
        }
        unsigned added=unsigned(cache.values.size()-first);
        if(added&&io.save&&io.save(io.data,cache.values.data()+first,added))
            throw runtime_error("Cannot append ambient records");
        if(added)cache.update(params);
        if(verbose)fprintf(stderr,"Ambient level %u: %u records, %u divisions and up to %u extra samples\n",
                            level,added,divisions,extras);
    }
    void prepare_ambient(const NxRay* rays,unsigned count,bool view){
        if(!caching()||!count)return;
        import_cache();
        if(!view&&seeded)return;
        if(nx_prepare_only||nx_dump_only)throw runtime_error("Seeding forbidden in preparation mode");
        if(!rays||count>1048576)throw runtime_error("Invalid ambient batch");
        input.set(size_t(count)*sizeof(NxRay),rays);params.rays=input.as<NxRay>();
        std::vector<std::vector<NxSeed>> levels;
        const std::vector<NxSeed> empty;
        for(unsigned l=0;l<unsigned(params.opt.ambounce);++l){
            if(std::ldexp(1.f,-int(l+1))<params.opt.minweight)break;
            auto batch=seeds(l,l?levels.back():empty,count);
            if(batch.empty())break;
            levels.emplace_back(std::move(batch));
        }
        for(unsigned i=unsigned(levels.size());i--;)
            gather(i,levels[i]);
        if(!levels.empty())seeded=true;
    }
