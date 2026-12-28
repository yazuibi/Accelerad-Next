// Product-local diagnostics. No calls to trace(), launch() or Companion::call.
// This file is included inside runtime.cpp's private namespace.
static string json_string(const string& s){
    string out="\"";const char* hex="0123456789abcdef";
    for(unsigned char c:s){
        if(c=='"'||c=='\\'){out+='\\';out+=c;}
        else if(c<32||c>=127){
            out+="\\u00";out+=hex[c/16];out+=hex[c%16];
        }else out+=c;
    }
    return out+'"';
}
static void probe_geometry(Session& session){
    // Upload a portable vertex buffer and analytic primitive and construct all
    // three acceleration structures. Do not attach a camera or any rays.
    NxVec pos[3]={{0,0,0},{1,0,0},{0,1,0}};
    NxVec n[3]={{0,0,1},{0,0,1},{0,0,1}};
    NxIndex tri={0,1,2};
    NxUV uv[3]={};
    NxFace face={0,0,-1,0};
    MaterialData material={};
    material.type=12;material.proxy=-1;material.pattern=-1;material.contrib_index=-1;
    material.color={.5f,.5f,.5f};
    NxCurve c={};
    c.kind=NX_BALL;c.sign=1.f;c.p={0,0,1};c.axis={0,0,1};c.r0=c.r1=.25f;
    c.face={0,1,-1,NX_CURVE_SURFACE};
    NxModel m={};m.vertices=pos;m.normals=n;m.uv=uv;m.indices=&tri;
    m.nv=3;m.faces=&face;m.nf=1;m.materials=&material;m.nm=1;
    m.curves=&c;m.ncurves=1;
    session.upload(m,NxOptions{});
    if(!session.gas.data||!session.curve_gas.data||!session.root_ias.data||!session.params.gas)
        throw runtime_error("Incomplete OptiX acceleration setup");
}
static void print_card(Session& s,int ordinal){
    unsigned core=0,limit=0,depth=0;
    ox(optixDeviceContextGetProperty(s.ctx,OPTIX_DEVICE_PROPERTY_RTCORE_VERSION,&core,sizeof(core)));
    ox(optixDeviceContextGetProperty(s.ctx,OPTIX_DEVICE_PROPERTY_LIMIT_MAX_TRACE_DEPTH,&limit,sizeof(limit)));
    ox(optixDeviceContextGetProperty(s.ctx,OPTIX_DEVICE_PROPERTY_LIMIT_MAX_TRAVERSABLE_GRAPH_DEPTH,&depth,sizeof(depth)));
    size_t avail=0,total=0;
    api().check(api().MemGetInfo(&avail,&total));
    NxStatus st=nx_status();
    if(!st.locked||st.rays||st.analysis)throw runtime_error("Unexpected launch status");
    printf("{\"version\":\"%s\",\"selected\":",NX_VERSION);
    s.dev.print(stdout,ordinal);
    printf(",\"pipeline\":\"ready\",\"ambient\":\"ready\",\"locked\":%u,\"ray_launches\":%llu,"
        "\"analysis_launches\":%llu,\"parameters\":%zu,\"hit_groups\":2,"
        "\"rtcore_version\":%u,\"max_trace_depth\":%u,\"max_graph_depth\":%u,"
        "\"available_mib\":%llu,\"triangle_gas\":%d,\"curve_gas\":%d,\"instance_as\":%d,"
        "\"triangles\":1,\"analytic\":1,\"stage\":\"ready\",\"ok\":true}",
        st.locked,st.rays,st.analysis,sizeof(NxParams),core,limit,depth,
        (unsigned long long)(avail>>20),int(s.gas.data!=0),int(s.curve_gas.data!=0),int(s.root_ias.data!=0));
}
static int check_cards(){
    nx_lock_preparation();
    int count=0;
    string system_error;
    try{api().check(api().DeviceGetCount(&count));}
    catch(const std::exception& ex){system_error=ex.what();}
    if(count==0&&system_error.empty())system_error="No visible CUDA devices";
    printf("{\"version\":\"%s\",\"mode\":\"prepare-only\",\"devices\":[",NX_VERSION);
    int successes=0;
    for(int i=0;i<count;++i){
        if(i)putchar(',');
        fprintf(stderr,"Checking CUDA device %d of %d ...\n",i+1,count);
        const char* step="CUDA device";
        std::unique_ptr<Session> card;
        try{
            card=std::make_unique<Session>(std::getenv("ACCELERAD_LOG")?4:0,i);
            card->open(&step);
            step="geometry upload and OptiX acceleration structures";
            probe_geometry(*card);
            step="device properties";
            print_card(*card,i);++successes;
        }catch(const std::exception& ex){
            printf("{\"ok\":false,\"device\":%d,\"stage\":%s,\"error\":%s",
                i,json_string(step).c_str(),json_string(ex.what()).c_str());
            if(card){fputs(",\"selected\":",stdout);card->dev.print(stdout,i);}
            putchar('}');
        }
        fflush(stdout);
    }
    NxStatus st=nx_status();
    bool ok=successes>0&&successes==count&&st.locked&&!st.rays&&!st.analysis;
    printf("],\"visible\":%d,\"ready\":%d,\"locked\":%u,\"ray_launches\":%llu,\"analysis_launches\":%llu,"
        "\"system_error\":%s,\"ok\":%s}\n",count,successes,st.locked,st.rays,st.analysis,
        json_string(system_error).c_str(),ok?"true":"false");
    return ok?0:1;
}
