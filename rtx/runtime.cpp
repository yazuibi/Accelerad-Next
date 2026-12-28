// Windows x64 driver, session, native OptiX 9.1 SBT and pipeline.
// No runtime import of CUDA toolkit, OptiX 6, Accelerad or Radiance binaries.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cuda.h>
#include <optix.h>
#include <optix_function_table_definition.h>
#include <optix_stubs.h>
#include "nx_api.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cfloat>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <mutex>
using std::runtime_error;
using std::string;
using ptr=CUdeviceptr;

#include <filesystem>
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <cstdio>
#include <cstdint>
#include <utility>
namespace fs=std::filesystem;
extern "C" { int nx_prepare_only=0; int nx_dump_only=0; }
namespace {
thread_local string last_error;
/* Both driver submission sites count attempts immediately before submission.
 * A diagnostic lock survives destruction and recreation of a GPU session. */
NxU64 rayCalls=0,analysisCalls=0;
bool preparationLocked=false;
void require_compute(){
    if(preparationLocked||nx_prepare_only||nx_dump_only)
        throw runtime_error("Computational launches disabled during preparation");
}
struct Cuda {
    HMODULE h=LoadLibraryExW(L"nvcuda.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    template<class T> T load(const char* name) {
        T f=h ? reinterpret_cast<T>(GetProcAddress(h,name)):nullptr;
        if (!f) throw runtime_error(string("CUDA driver entry unavailable: ")+name);
        return f;
    }
#define DRIVER(sym,entry) decltype(&cu##sym) sym=load<decltype(&cu##sym)>("cu" #entry)
    DRIVER(Init,Init);
    DRIVER(DeviceGet,DeviceGet);
    DRIVER(DeviceGetName,DeviceGetName);
    DRIVER(DeviceGetAttribute,DeviceGetAttribute);
    DRIVER(DriverGetVersion,DriverGetVersion);
    DRIVER(DevicePrimaryCtxRetain,DevicePrimaryCtxRetain);
    DRIVER(DevicePrimaryCtxRelease,DevicePrimaryCtxRelease_v2);
    DRIVER(CtxPushCurrent,CtxPushCurrent_v2);
    DRIVER(CtxPopCurrent,CtxPopCurrent_v2);
    DRIVER(MemAlloc,MemAlloc_v2);
    DRIVER(MemFree,MemFree_v2);
    DRIVER(MemGetInfo,MemGetInfo_v2);
    DRIVER(MemcpyHtoD,MemcpyHtoD_v2);
    DRIVER(MemcpyDtoH,MemcpyDtoH_v2);
    DRIVER(MemsetD8,MemsetD8_v2);
    DRIVER(ModuleLoadData,ModuleLoadData);
    DRIVER(ModuleGetFunction,ModuleGetFunction);
    DRIVER(ModuleGetGlobal,ModuleGetGlobal_v2);
    DRIVER(ModuleUnload,ModuleUnload);
    DRIVER(LaunchKernel,LaunchKernel);
    DRIVER(DeviceGetCount,DeviceGetCount);
    DRIVER(DeviceTotalMem,DeviceTotalMem_v2);
    DRIVER(StreamSynchronize,StreamSynchronize);
    DRIVER(GetErrorString,GetErrorString);
    Cuda(){ check(Init(0)); }
    void check(CUresult code) {
        if(code==CUDA_SUCCESS)return;
        const char* message=nullptr;
        GetErrorString(code,&message);
        throw runtime_error("CUDA "+std::to_string(code)+": "+(message?message:"unknown error"));
    }
};
Cuda& api(){static Cuda instance;return instance;}
void ox(OptixResult rc, const char* log="") {
    if(rc!=OPTIX_SUCCESS) throw runtime_error(string(optixGetErrorName(rc))+" "+optixGetErrorString(rc)+" "+log);
}
struct Current {
    Current(CUcontext ctx){api().check(api().CtxPushCurrent(ctx));}
    ~Current(){CUcontext tmp=nullptr;api().CtxPopCurrent(&tmp);}
};
struct Memory {
    Memory()=default;
    Memory(const Memory&)=delete;
    ~Memory(){clear();}
    ptr data=0;
    size_t cap=0;
    void clear(){if(data) api().MemFree(data); data=0; cap=0;}
    void set(size_t bytes,const void* src=nullptr){
        if(bytes>cap){clear();api().check(api().MemAlloc(&data,bytes));cap=bytes;}
        if(src && bytes)api().check(api().MemcpyHtoD(data,src,bytes));
    }
    void zero(size_t size){set(size);if(size)api().check(api().MemsetD8(data,0,size));}
    void read(void *dst,size_t size)const{
        if(size>cap)throw runtime_error("Undersized GPU staging buffer");
        if(size)api().check(api().MemcpyDtoH(dst,data,size));
    }
    template<class T> T* as() const{return (T*)data;}
};
struct alignas(OPTIX_SBT_RECORD_ALIGNMENT) Record {char header[OPTIX_SBT_RECORD_HEADER_SIZE];};
int number(const char* s,int max,const char* label);
struct Program {
    OptixModule module=nullptr;
    OptixPipeline pipe=nullptr;
    static constexpr int count=4+NX_NCALLS;
    OptixProgramGroup pg[count]={};
    OptixShaderBindingTable sbt={};
    Memory sbtmem;
    // The driver limit on trace depth is not a usable default for this
    // recursive shader. A 31-level stack can fail at the first launch even
    // on hardware that accepts the pipeline. Bound both host and device.
    unsigned depth=NX_DEFAULT_TRACE;
    void create(OptixDeviceContext ctx,const char* ptx){
        if(const char* value=std::getenv("ACCELERAD_TRACE_DEPTH")){
            depth=number(value,NX_MAX_TRACE,"ACCELERAD_TRACE_DEPTH");
            if(!depth)throw runtime_error("Trace depth must be in [1,31]");
        }
        OptixPipelineCompileOptions pc={};
        pc.traversableGraphFlags=OPTIX_TRAVERSABLE_GRAPH_FLAG_ALLOW_SINGLE_GAS|
            OPTIX_TRAVERSABLE_GRAPH_FLAG_ALLOW_SINGLE_LEVEL_INSTANCING;
        pc.numPayloadValues=3; pc.numAttributeValues=3;
        pc.pipelineLaunchParamsVariableName="params";
        pc.pipelineLaunchParamsSizeInBytes=sizeof(NxParams);
        pc.usesPrimitiveTypeFlags=OPTIX_PRIMITIVE_TYPE_FLAGS_TRIANGLE|OPTIX_PRIMITIVE_TYPE_FLAGS_CUSTOM;
        OptixModuleCompileOptions mc={};
        mc.optLevel=OPTIX_COMPILE_OPTIMIZATION_LEVEL_1;
        mc.debugLevel=OPTIX_COMPILE_DEBUG_LEVEL_NONE;
        char log[16384]={};size_t len=sizeof(log)-1;
        ox(optixModuleCreate(ctx,&mc,&pc,ptx,strlen(ptx),log,&len,&module),log);
        OptixProgramGroupDesc desc[count]={};
        desc[0].kind=OPTIX_PROGRAM_GROUP_KIND_RAYGEN;
        desc[0].raygen.module=module;desc[0].raygen.entryFunctionName="__raygen__main";
        desc[1].kind=OPTIX_PROGRAM_GROUP_KIND_MISS;
        desc[1].miss.module=module;desc[1].miss.entryFunctionName="__miss__environment";
        desc[2].kind=OPTIX_PROGRAM_GROUP_KIND_HITGROUP;
        desc[2].hitgroup.moduleCH=module;
        desc[2].hitgroup.entryFunctionNameCH="__closesthit__surface";
        desc[2].hitgroup.moduleAH=module;
        desc[2].hitgroup.entryFunctionNameAH="__anyhit__visibility";
        desc[3]=desc[2];
        desc[3].hitgroup.moduleIS=module;
        desc[3].hitgroup.entryFunctionNameIS="__intersection__curve";
        const char* entries[]={
            "__direct_callable__cal","__direct_callable__window",
            "__direct_callable__modifier","__direct_callable__accumulate","__direct_callable__custom",
            "__direct_callable__photon",
            "__continuation_callable__ambient","__continuation_callable__direct",
            "__continuation_callable__normal","__continuation_callable__brdf","__continuation_callable__window"
        };
        static_assert(sizeof(entries)/sizeof(*entries)==NX_NCALLS);
        for(int i=0;i<NX_NCALLS;i++){
            auto& d=desc[4+i];d.kind=OPTIX_PROGRAM_GROUP_KIND_CALLABLES;
            if(i<NX_AMBIENT){
                d.callables.moduleDC=module;d.callables.entryFunctionNameDC=entries[i];
            }else{
                d.callables.moduleCC=module;d.callables.entryFunctionNameCC=entries[i];
            }
        }
        OptixProgramGroupOptions go={};len=sizeof(log)-1;
        ox(optixProgramGroupCreate(ctx,desc,count,&go,log,&len,pg),log);
        OptixPipelineLinkOptions link={};link.maxTraceDepth=depth;
        link.maxContinuationCallableDepth=2;link.maxDirectCallableDepthFromState=3;
        link.maxTraversableGraphDepth=2;
        len=sizeof(log)-1;
        ox(optixPipelineCreate(ctx,&pc,&link,pg,count,log,&len,&pipe),log);
        ox(optixPipelineSetStackSizeFromCallDepths(pipe,depth,2,3,0,2));
        Record rec[count]={};
        for(int k=0;k<count;k++)ox(optixSbtRecordPackHeader(pg[k],rec+k));
        sbtmem.set(sizeof(rec),rec);
        sbt.raygenRecord=sbtmem.data;
        sbt.missRecordBase=sbtmem.data+sizeof(Record);
        sbt.missRecordStrideInBytes=sizeof(Record);sbt.missRecordCount=1;
        sbt.hitgroupRecordBase=sbtmem.data+2*sizeof(Record);
        sbt.hitgroupRecordStrideInBytes=sizeof(Record);sbt.hitgroupRecordCount=2;
        sbt.callablesRecordBase=sbtmem.data+4*sizeof(Record);
        sbt.callablesRecordCount=NX_NCALLS;
        sbt.callablesRecordStrideInBytes=sizeof(Record);
    }
    void destroy(){
        if(pipe)optixPipelineDestroy(pipe);
        for(auto g:pg)if(g)optixProgramGroupDestroy(g);
        if(module)optixModuleDestroy(module);
        sbtmem.clear();
    }
};

int device_index=-1;
bool validation=false;
int number(const char* s,int max,const char* label) {
    if(!s||!*s)throw runtime_error(string("missing ")+label);
    char* end=nullptr;
    long x=std::strtol(s,&end,10);
    if(!end||*end||x<0||x>max)throw runtime_error(string("invalid ")+label);
    return int(x);
}
int gpu_index(){
    if(device_index<0){
        const char* str=std::getenv("ACCELERAD_DEVICE");
        device_index=str?number(str,65535,"ACCELERAD_DEVICE"):0;
    }
    return device_index;
}
static string json_string(const string& s);
struct Device {
    CUdevice gpu;
    int major=0,minor=0,version=0;
    size_t total=0;
    char name[256]={};
    explicit Device(int i){
        auto &cu=api();
        cu.check(cu.DeviceGet(&gpu,i));
        cu.check(cu.DeviceGetName(name,255,gpu));
        cu.check(cu.DeviceGetAttribute(&major,CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR,gpu));
        cu.check(cu.DeviceGetAttribute(&minor,CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR,gpu));
        cu.check(cu.DeviceTotalMem(&total,gpu));
        cu.check(cu.DriverGetVersion(&version));
    }
    void print(FILE* f,int i) const {
        fprintf(f,"{\"device\":%d,\"name\":%s,\"sm\":\"%d.%d\",\"memory_mib\":%llu,"
                "\"cuda_driver\":%d,\"optix_sdk\":%d}",i,json_string(name).c_str(),major,minor,
                (unsigned long long)(total>>20),version,OPTIX_VERSION);
    }
};
fs::path adjacent(const char* name){
    std::wstring path(32768,L'\0');
    DWORD n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    if(!n||n>=path.size())throw runtime_error("Cannot resolve executable directory");
    path.resize(n);
    return fs::path(path).parent_path()/name;
}
string load_module(const char* name){
    std::ifstream input(adjacent(name),std::ios::binary|std::ios::ate);
    if(!input)throw runtime_error(string("Missing ")+name+" next to the executable");
    auto size=input.tellg();
    if(size<128||size>128*1024*1024)throw runtime_error("Invalid PTX file size");
    input.seekg(0);
    string data(size_t(size),'\0');
    if(!input.read(data.data(),size))throw runtime_error("Cannot read engine PTX");
    return data;
}
void log_callback(unsigned level,const char* tag,const char* message,void*){
    fprintf(stderr,"[OptiX %u %s] %s\n",level,tag,message);
}
#include "compute.hpp"
#include "records.hpp"
struct Session {
    Device dev;
    CUcontext cu_ctx=nullptr;
    OptixDeviceContext ctx=nullptr;
    CUcontext prev=nullptr;
    Program program;
    Companion kernels;
    NxParams params{};
    Memory curve_gas,root_ias,curves;
    Memory launch,gas,vertices,normals,uv,indices,area,faces,materials,lights,patterns,basis;
    Memory input,result,coeff,code,textures,data,bsdf,relays,events,used,photons,primaries,nearest;
    std::vector<NxEvent> records;
    int verbose;
    NxU64 submitted=0, completed=0, batches=0, startRays=rayCalls, startKernels=analysisCalls;
    explicit Session(int level,int ordinal=gpu_index()):dev(ordinal),verbose(level),index(ordinal){}
    int index;
    void open(const char** phase=nullptr){
        auto mark=[&](const char* text){if(phase)*phase=text;};
        mark("GPU architecture");
        if(dev.major*10+dev.minor<75)throw runtime_error("GPU below minimum SM 7.5");
        auto& cu=api();
        mark("CUDA context");
        cu.check(cu.DevicePrimaryCtxRetain(&cu_ctx,dev.gpu));
        cu.check(cu.CtxPushCurrent(cu_ctx));
        pushed=true;
        mark("OptiX driver");
        static std::once_flag init;
        std::call_once(init,[](){
            auto rc=optixInit();
            if(rc!=OPTIX_SUCCESS)throw runtime_error("OptiX 9.1 initialization failed ("+
               std::to_string(rc)+"). Check the NVIDIA driver and its OptiX component.");
        });
        OptixDeviceContextOptions cfg={};
        cfg.logCallbackFunction=log_callback;
        cfg.logCallbackLevel=unsigned(std::clamp(verbose,1,4));
        cfg.validationMode=validation?OPTIX_DEVICE_CONTEXT_VALIDATION_MODE_ALL:OPTIX_DEVICE_CONTEXT_VALIDATION_MODE_OFF;
        // Prefer a bounded product-local cache on a writable portable install.
        // A user override always wins, including an explicitly disabled cache.
        bool local=false;
        if(!std::getenv("OPTIX_CACHE_PATH") && !std::getenv("OPTIX_CACHE_MAXSIZE")){
            std::error_code ec;
            auto location=adjacent("engine.ptx").parent_path().parent_path()/"cache";
            fs::create_directories(location,ec);
            if(!ec) {
                local=_wputenv_s(L"OPTIX_CACHE_PATH",location.c_str())==0;
                if(local)_putenv_s("OPTIX_CACHE_MAXSIZE","67108864");
            }
        }
        mark("OptiX context");
        ox(optixDeviceContextCreate(cu_ctx,&cfg,&ctx));
        if(local){
            int enabled=0;ox(optixDeviceContextGetCacheEnabled(ctx,&enabled));
            if(!enabled){
                auto path=adjacent("engine.ptx").parent_path().parent_path()/"cache";
                optixDeviceContextSetCacheLocation(ctx,path.u8string().c_str());
                optixDeviceContextSetCacheEnabled(ctx,1);
                ox(optixDeviceContextGetCacheEnabled(ctx,&enabled));
            }
            if(enabled)ox(optixDeviceContextSetCacheDatabaseSizes(ctx,32ull<<20,64ull<<20));
            else if(verbose)fputs("OptiX program cache unavailable. This process may need to recompile.\n",stderr);
        }
        if(verbose>1) {
            int enabled=0;char location[2048]={};
            ox(optixDeviceContextGetCacheEnabled(ctx,&enabled));
            ox(optixDeviceContextGetCacheLocation(ctx,location,sizeof(location)));
            fprintf(stderr,"OptiX cache %d (%s)\n",enabled,location);
        }
        mark("engine.ptx");
        auto source=load_module("engine.ptx");
        if(source.find("params["+std::to_string(sizeof(NxParams))+"]")==string::npos ||
           source.find("__intersection__curve")==string::npos)
            throw runtime_error("Incompatible engine.ptx. Restore the complete Accelerad Next package.");
        mark("OptiX pipeline");
        program.create(ctx,source.c_str());
        mark("ambient.ptx");
        kernels.open();
        if(verbose){
            dev.print(stderr,index);
            fputc('\n',stderr);
        }
    }
    bool pushed=false;
    ~Session(){
        if(verbose && (submitted || rayCalls!=startRays || analysisCalls!=startKernels)){
            fprintf(stderr,"{\"stage\":\"gpu-summary\",\"device\":%d,\"trace_depth\":%u,"
                "\"ray_launches\":%llu,\"analysis_launches\":%llu,\"batches\":%llu,"
                "\"submitted\":%llu,\"completed\":%llu}\n",
                index,program.depth,rayCalls-startRays,analysisCalls-startKernels,batches,submitted,completed);
        }
        if(pushed){
            cache.clear();
            kernels.destroy();
            program.destroy();
            for(auto m:{&launch,&gas,&curve_gas,&root_ias,&curves,&vertices,&normals,&uv,&indices,&area,&faces,&materials,&lights,
                        &patterns,&basis,&input,&result,&coeff,&code,&textures,&data,&bsdf,&relays,&events,&used,&photons,&primaries,&nearest})m->clear();
            if(ctx)optixDeviceContextDestroy(ctx);
            api().CtxPopCurrent(&prev);
        }
        if(cu_ctx)api().DevicePrimaryCtxRelease(dev.gpu);
    }
    void sync(){api().check(api().StreamSynchronize(nullptr));}
    void upload(const NxModel& model,const NxOptions& opts) {
        params={};params.scene=model;params.opt=opts;params.opt.hops=program.depth;
        auto &m=params.scene;
#define UP(x,n) x.set(size_t(m.n)*sizeof(*m.x),model.x);m.x=reinterpret_cast<decltype(m.x)>(x.data)
        UP(curves,ncurves); UP(vertices,nv); UP(normals,nv); UP(uv,nv); UP(indices,nf); UP(area,na);
        UP(faces,nf); UP(materials,nm); UP(lights,nl); UP(patterns,np); UP(basis,nb);
        UP(code,ncode); UP(textures,nt); UP(data,nvalues); UP(bsdf,nbsdf); UP(relays,nrelay);
#undef UP
        photons.set(size_t(m.pm.nphotons)*sizeof(NxPhoton),m.pm.photons);
        primaries.set(size_t(m.pm.nprimary)*sizeof(NxPrimary),m.pm.primaries);
        m.pm.photons=photons.as<NxPhoton>();
        m.pm.primaries=primaries.as<NxPrimary>();
        if(!m.nf&&!m.ncurves)return;
        unsigned flags=OPTIX_GEOMETRY_FLAG_NONE;
        auto build=[&](OptixBuildInput& in,Memory& memory){
            OptixAccelBuildOptions cfg={};cfg.operation=OPTIX_BUILD_OPERATION_BUILD;
            cfg.buildFlags=OPTIX_BUILD_FLAG_PREFER_FAST_TRACE;
            OptixAccelBufferSizes sizes={};
            ox(optixAccelComputeMemoryUsage(ctx,&cfg,&in,1,&sizes));
            memory.set(sizes.outputSizeInBytes);
            Memory tmp;tmp.set(sizes.tempSizeInBytes);
            OptixTraversableHandle handle=0;
            ox(optixAccelBuild(ctx,nullptr,&cfg,&in,1,tmp.data,tmp.cap,memory.data,memory.cap,&handle,nullptr,0));
            sync();
            if(!handle)throw runtime_error("OptiX returned an empty acceleration structure");
            return handle;
        };
        OptixInstance inst[2]={};
        unsigned count=0;
        auto add=[&](OptixTraversableHandle h,unsigned slot){
            OptixInstance& entry=inst[count++];
            entry.transform[0]=entry.transform[5]=entry.transform[10]=1.f;
            entry.instanceId=slot;entry.sbtOffset=slot;entry.visibilityMask=255;
            entry.traversableHandle=h;
        };
        if(m.nf){
            OptixBuildInput in={};in.type=OPTIX_BUILD_INPUT_TYPE_TRIANGLES;
            auto &tri=in.triangleArray;
            tri.vertexBuffers=&vertices.data;tri.numVertices=m.nv;
            tri.vertexFormat=OPTIX_VERTEX_FORMAT_FLOAT3;tri.vertexStrideInBytes=sizeof(NxVec);
            tri.indexBuffer=indices.data;tri.numIndexTriplets=m.nf;
            tri.indexFormat=OPTIX_INDICES_FORMAT_UNSIGNED_INT3;tri.indexStrideInBytes=sizeof(NxIndex);
            tri.flags=&flags;tri.numSbtRecords=1;
            add(build(in,gas),0);
        }
        // Keep the single-GAS fast path for pure polygon scenes. With custom
        // primitives, the per-instance SBT offset selects the intersection group.
        if(!m.ncurves){params.gas=inst[0].traversableHandle;return;}
        {
            std::vector<OptixAabb> boxes(m.ncurves);
            for(unsigned i=0;i<m.ncurves;i++){
                const auto& c=model.curves[i];
                float a[]={c.p.x,c.p.y,c.p.z},n[]={c.axis.x,c.axis.y,c.axis.z},lo[3],hi[3];
                for(int j=0;j<3;j++){
                    double u=a[j],v=u+double(c.height)*n[j];
                    double r=c.kind==NX_BALL?1.:sqrt(std::max(0.,1.-double(n[j])*n[j]));
                    double r0=(c.kind==NX_ANNULUS?c.r1:c.r0)*r,r1=c.r1*r;
                    // Nonzero axial thickness for planar rings. Include both
                    // float-coordinate rounding and the normalized-axis error.
                    double pad=std::max(1.e-7,16.*FLT_EPSILON*(std::max(fabs(u),fabs(v))+c.r1+c.height));
                    lo[j]=float(std::min(u-r0,v-r1)-pad);
                    hi[j]=float(std::max(u+r0,v+r1)+pad);
                    if(!(hi[j]>lo[j]))throw runtime_error("Invalid analytical bounds");
                }
                boxes[i]={lo[0],lo[1],lo[2],hi[0],hi[1],hi[2]};
            }
            Memory aabbs;aabbs.set(sizeof(OptixAabb)*boxes.size(),boxes.data());
            OptixBuildInput in={};in.type=OPTIX_BUILD_INPUT_TYPE_CUSTOM_PRIMITIVES;
            auto& t=in.customPrimitiveArray;
            t.aabbBuffers=&aabbs.data;t.numPrimitives=m.ncurves;t.flags=&flags;t.numSbtRecords=1;
            add(build(in,curve_gas),1);
        }
        Memory instances;instances.set(sizeof(OptixInstance)*count,inst);
        OptixBuildInput in={};in.type=OPTIX_BUILD_INPUT_TYPE_INSTANCES;
        in.instanceArray.instances=instances.data;in.instanceArray.numInstances=count;
        params.gas=build(in,root_ias);
    }
#include "prepass.hpp"
    void run(const NxRay *rays,NxOutput *out,NxRGB* bins,unsigned n){
        require_compute();
        if(!n||n>nx_limit(params.opt.bins)||!rays||!out)throw runtime_error("Invalid ray batch");
        size_t bytes=size_t(n)*params.opt.bins*sizeof(NxRGB);
        if(bool(bytes)!=bool(bins))throw runtime_error("Inconsistent coefficient storage");
        auto& cu=api();
        submitted+=n;
        if(!seeded)prepare_ambient(rays,n,false);
        if(params.log.events){
            if(n!=1)throw runtime_error("Event trace requires a single primary");
            used.zero(sizeof(unsigned));
        }
        input.set(sizeof(*rays)*n,rays);result.set(sizeof(*out)*n);
        if(bytes){coeff.set(bytes);cu.check(cu.MemsetD8(coeff.data,0,bytes));}
        params.rays=input.as<NxRay>();params.result=result.as<NxOutput>();
        params.coeff=bytes?coeff.as<NxRGB>():nullptr;params.count=n;
        trace(params);
        sync();
        cu.check(cu.MemcpyDtoH(out,result.data,sizeof(*out)*n));
        for(unsigned i=0;i<n;i++)if(out[i].error)
            throw runtime_error("GPU program error "+std::to_string(out[i].error)+" at ray "+
                std::to_string(params.offset+i)+(out[i].error==7?" (trace depth limit reached, adjust --trace-depth or simplify the optical path)":""));
        if(params.log.events){
            unsigned count=0;used.read(&count,sizeof(count));
            if(count>params.log.capacity)throw runtime_error("rtrace event limit reached; reduce -ad or -ab, or set ACCELERAD_EVENTS");
            records.resize(count);events.read(records.data(),size_t(count)*sizeof(NxEvent));
        }
        if(bytes)cu.check(cu.MemcpyDtoH(bins,coeff.data,bytes));
        params.offset+=n;
        ++batches;completed+=n;
    }
};
#include "diagnostics.hpp"
Session* active=nullptr;
template<class F> int checked(F f) {
    try{last_error.clear();f();return 0;}
    catch(const std::exception& e){last_error=e.what();return 1;}
    catch(...){last_error="Unknown error in the modern GPU backend";return 1;}
}
} // namespace
extern "C" void nx_lock_preparation(){preparationLocked=true;}
extern "C" NxStatus nx_status(){
    NxStatus r={rayCalls,analysisCalls,unsigned(preparationLocked),0,0,0};
    if(active){
        r.triangle_gas=active->gas.data!=0;
        r.curve_gas=active->curve_gas.data!=0;
        r.instance_as=active->root_ias.data!=0;
    }
    return r;
}
extern "C" const char* nx_message(){return last_error.c_str();}
extern "C" void nx_close(){delete active;active=nullptr;}
extern "C" unsigned nx_limit(unsigned bins){
    size_t bytes=sizeof(NxRay)+sizeof(NxOutput)+sizeof(NxRGB)*size_t(bins);
    if(active)bytes+=sizeof(NxNear)*active->params.scene.pm.stride;
    return unsigned(std::clamp((64ull<<20)/bytes,1ull,65536ull));
}
extern "C" int nx_upload(const NxModel* m,const NxOptions* o,int verbose){
    return checked([&](){
        nx_close();
        if(nx_prepare_only||nx_dump_only)nx_lock_preparation();
        auto session=std::make_unique<Session>(verbose);
        session->open();session->upload(*m,*o);
        active=session.release();
    });
}
extern "C" int nx_seed(const NxRay* rays,unsigned count){
    return checked([&](){
        if(!active)throw runtime_error("Cannot seed before scene initialization");
        active->prepare_ambient(rays,count,true);
    });
}
extern "C" int nx_file(NxAmbientIO io){
    return checked([&](){
        if(!active)throw runtime_error("Cannot attach a file before scene initialization");
        active->io=io;
        active->import_cache();
    });
}
extern "C" int nx_launch(const NxRay* rays,NxOutput* out,NxRGB* coeff,unsigned count){
    return checked([&](){
        if(!active)throw runtime_error("No GPU scene");
        active->run(rays,out,coeff,count);
    });
}
extern "C" int nx_diagnostics(int op){
    int rc=checked([&](){
        if(op==1){
            int n=0;api().check(api().DeviceGetCount(&n));fputc('[',stdout);
            for(int i=0;i<n;i++){if(i)fputc(',',stdout);Device(i).print(stdout,i);}
            puts("]");return;
        }
        nx_lock_preparation();
        Session session(std::getenv("ACCELERAD_LOG")?4:0);session.open();
        probe_geometry(session);
        print_card(session,gpu_index());putchar('\n');
    });
    if(rc)fprintf(stderr,"Accelerad Next: %s\n",nx_message());
    return rc;
}
extern "C" int nx_arguments(int* argc,char **argv){
    int n=1,op=0;
    if(getenv("ACCELERAD_VALIDATE"))validation=strcmp(getenv("ACCELERAD_VALIDATE"),"0")!=0;
    int rc=checked([&](){
        for(int i=1;i<*argc;i++){
            auto v=string(argv[i]);
            if(v=="--help")op=3;
            else if(v=="--version")op=4;
            else if(v=="--devices")op=1;
            else if(v=="--check-all")op=5;
            else if(v=="--gpu-check"||v=="--check")op=2;
            else if(v=="--prepare")nx_prepare_only=1;
            else if(v=="--inspect"){nx_dump_only=1;nx_prepare_only=1;}
            else if(v=="--validate-api"){
                validation=true;
                if(_putenv_s("ACCELERAD_VALIDATE","1"))throw runtime_error("Cannot pass validation flag to worker");
            }
            else if(v=="--trace-depth"){
                if(++i>=*argc||!number(argv[i],NX_MAX_TRACE,"--trace-depth"))
                    throw runtime_error("Expected a trace depth in [1,31]");
                if(_putenv_s("ACCELERAD_TRACE_DEPTH",argv[i]))throw runtime_error("Cannot set trace depth");
            }
            else if(v=="--device"){
                if(++i>=*argc)throw runtime_error("Expected a GPU ordinal after --device");
                device_index=number(argv[i],65535,"device index");
                if(_putenv_s("ACCELERAD_DEVICE",argv[i]))throw runtime_error("Could not set device for child process");
            }
            else argv[n++]=argv[i];
        }
        *argc=n;argv[n]=nullptr;
    });
    if(rc){fprintf(stderr,"Accelerad Next: %s\n",nx_message());return 2;}
    if(op==5)return check_cards();
    if(op>=3){
        printf("Accelerad Next %s (unofficial, Windows x64, OptiX %d)\n",NX_VERSION,OPTIX_VERSION);
        if(op==3){
            string name=argv[0];name.erase(0,name.find_last_of("/\\")+1);
            if(name.find("rtrace")!=string::npos)puts("accelerad_rtrace [options] scene.oct < rays.txt");
            if(name.find("rpict")!=string::npos)puts("accelerad_rpict [options] scene.oct > frame.hdr");
            if(name.find("rcontrib")!=string::npos)puts("accelerad_rcontrib [options] -m modifier scene.oct < rays.txt");
            if(name.find("rfluxmtx")!=string::npos)puts("accelerad_rfluxmtx [options] sender.rad|- receiver.rad scene.rad");
            puts("  --devices       list CUDA devices\n"
                 "  --device N      select CUDA device by ordinal\n"
                 "  --trace-depth N  OptiX nesting limit 1..31, default 12 (independent of -ab)\n"
                 "  --gpu-check     link both GPU modules and build sample geometry (no rays)\n"
                 "  --check-all     check each visible GPU independently and report JSON\n"
                 "  --validate-api  request OptiX API validation\n"
                 "Renderer options (do not launch rays during inspect or prepare)\n"
                 "  --inspect       translate a scene on the host and report JSON\n"
                 "  --prepare       also upload the scene and build GPU acceleration\n"
                 "  -g+ / -g-       GPU by default / explicitly use host renderer\n"
                 "  -defaults       show inherited options on rtrace, rpict and rcontrib\n"
                 "See README.md for supported options and limits.");
        }
        return 0;
    }
    return op?nx_diagnostics(op):-1;
}

extern "C" int nx_set_view_flags(int irradiance,int backfaces){
    return checked([&](){
        if(!active||nx_prepare_only)throw runtime_error("No interactive GPU context");
        active->params.opt.do_irrad=!!irradiance;
        active->params.opt.backvis=!!backfaces;
    });
}

extern "C" int nx_record_events(int follow){
    return checked([&](){
        if(!active)throw runtime_error("No active trace session");
        if(active->params.log.events)return;
        const char *value=getenv("ACCELERAD_EVENTS");
        unsigned n=value?number(value,2097152,"event limit"):131072;
        if(!n)throw runtime_error("Empty event buffer");
        active->events.set(size_t(n)*sizeof(NxEvent));
        active->used.zero(sizeof(unsigned));
        active->params.log={active->events.as<NxEvent>(),active->used.as<unsigned>(),n,unsigned(!!follow)};
    });
}
extern "C" int nx_read_events(NxEvent** events,unsigned *count){
    if(!active||!events||!count)return 1;
    *events=active->records.data();*count=unsigned(active->records.size());return 0;
}
extern "C" int nx_offset(NxU64 first){
    if(!active)return 1;
    active->params.offset=first;return 0;
}
