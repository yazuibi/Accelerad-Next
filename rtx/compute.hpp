// CUDA companion module and bounded accelerator storage.
// Included inside the implementation namespace in runtime.cpp.
struct Companion {
    CUmodule module=nullptr;
    CUfunction assign_fixed=nullptr,means_fixed=nullptr,project=nullptr,neighbours=nullptr,apportion=nullptr,reduce=nullptr;
    ptr constants=0;
    void open(){
        auto& cu=api();
        cu.check(cu.ModuleLoadData(&module,load_module("ambient.ptx").c_str()));
        size_t bytes=0;
        cu.check(cu.ModuleGetGlobal(&constants,&bytes,module,"params"));
        if(bytes!=sizeof(NxParams))throw runtime_error("Mismatched CUDA ambient module");
#define FUNCTION(name) cu.check(cu.ModuleGetFunction(&name,module,"nx_" #name))
        FUNCTION(assign_fixed); FUNCTION(means_fixed); FUNCTION(project);
        FUNCTION(neighbours); FUNCTION(apportion); FUNCTION(reduce);
#undef FUNCTION
    }
    void destroy(){if(module)api().ModuleUnload(module);module=nullptr;}
    void set(const NxParams& p){
        api().check(api().MemcpyHtoD(constants,&p,sizeof(p)));
    }
    template<class... Types>
    void call(CUfunction f,unsigned n, Types... args){
        require_compute();
        if(!n)return;
        void *arguments[]={&args...};
        ++analysisCalls;
        api().check(api().LaunchKernel(f,(n+127)/128,1,1,128,1,1,0,nullptr,arguments,nullptr));
    }
};
