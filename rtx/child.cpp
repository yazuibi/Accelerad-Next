#include "process.hpp"
#include "child.h"
namespace {
using namespace nxproc;
struct Chain {
    vector<Process> jobs;
    int wait(){
        int result=0;
        for(auto &job:jobs){int rc=job.finish();if(rc&&!result)result=rc;}
        return result;
    }
};
std::map<FILE*,Chain> children;
const wchar_t* generators[]={
    L"genbox",L"genblinds",L"genprism",L"genrev",L"genworm",L"gensurf",L"genmarble",L"genclock",
    L"xform",L"gensky",L"gendaylit",L"gendaymtx",L"oconv",L"cnt",L"ev",L"rcalc",L"rlam",
    L"getbbox",L"vwrays",L"getinfo",L"pvalue",L"pcomb",L"psign"
};
wstring wide(const char* s) {
    int n=MultiByteToWideChar(CP_ACP,MB_ERR_INVALID_CHARS,s,-1,nullptr,0);
    if(n<1)throw runtime_error("invalid path encoding");
    wstring out(n,L'\0');
    if(!MultiByteToWideChar(CP_ACP,MB_ERR_INVALID_CHARS,s,-1,out.data(),n))
        throw runtime_error("cannot convert argument to Unicode");
    out.resize(n-1);return out;
}
wstring program(wstring name,bool internal) {
    std::transform(name.begin(),name.end(),name.begin(),[](wchar_t c){return wchar_t(towlower(c));});
    if(name.size()>=4&&name.substr(name.size()-4)==L".exe")name.resize(name.size()-4);
    bool ok=internal&&(name==L"accelerad_rcontrib"||name==L"oconv");
    if(!internal) for(auto n:generators)if(name==n)ok=true;
    if(!ok)throw runtime_error("unsupported embedded command. Use the bundled scene generators or pre-expand the scene");
    wstring path(32768,L'\0');DWORD n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    if(!n||n>=path.size())throw runtime_error("cannot locate executable directory");
    path.resize(n);
    path=path.substr(0,path.rfind(L'\\')+1)+name+L".exe";
    if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES)throw runtime_error("missing bundled helper");
    return path;
}
vector<wstring> args(char* const av[]){
    vector<wstring> list;
    for(;*av;av++)list.push_back(wide(*av));
    return list;
}
Process spawn(vector<wstring> argv,HANDLE in,HANDLE out,bool internal){
    if(argv.empty())throw runtime_error("missing executable");
    return launch(program(argv[0],internal),argv,in,out,GetStdHandle(STD_ERROR_HANDLE));
}
vector<vector<wstring>> parse(const char* cmd){
    vector<vector<wstring>> list(1);wstring word;wchar_t quote=0;bool open=false;
    std::wstring line=wide(cmd);
    for(size_t i=0;i<line.size();++i){
        wchar_t c=line[i];
        if(c==L'\\'&&quote!=L'\''&&i+1<line.size()&&(line[i+1]==L'\n'||line[i+1]==L'\r')){
            if(line[++i]==L'\r'&&i+1<line.size()&&line[i+1]==L'\n')++i;
            continue;
        }
        if(quote){if(c==quote)quote=0;else word+=c;continue;}
        if(c=='\''||c=='"'){quote=c;open=true;continue;}
        if(std::iswspace(c)||c=='|'){
            if(open){list.back().push_back(word);word.clear();open=false;}
            if(c=='|'){
                if(list.size()>=16||list.back().empty())throw runtime_error("invalid generator pipeline");
                list.emplace_back();
            }
        }else{word+=c;open=true;}
    }
    if(quote)throw runtime_error("unclosed generator quote");
    if(open)list.back().push_back(word);
    if(list.back().empty())throw runtime_error("empty generator name");
    return list;
}
FILE* as_file(Handle& h,bool feed,const char *mode){
    int fd=_open_osfhandle((intptr_t)h.value,(feed?_O_WRONLY:_O_RDONLY)|_O_BINARY);
    if(fd<0)throw runtime_error("pipe descriptor allocation failed");
    h.release();FILE* f=_fdopen(fd,mode);
    if(!f){_close(fd);throw runtime_error("pipe stream allocation failed");}
    return f;
}
void issue(const std::exception& e){fprintf(stderr,"Accelerad Next: %s\n",e.what());errno=EINVAL;}
}
extern "C" int nx_child(char* const argv[],FILE* output){
    try{
        auto proc=spawn(args(argv),GetStdHandle(STD_INPUT_HANDLE),
              output?(HANDLE)_get_osfhandle(_fileno(output)):GetStdHandle(STD_OUTPUT_HANDLE),true);
        return proc.finish();
    }catch(const std::exception& e){issue(e);return 1;}
}
extern "C" FILE* nx_feed(char *const argv[]){
    try{
        Handle r,w;
        if(!CreatePipe(&r.value,&w.value,nullptr,0))throw runtime_error("cannot create rcontrib pipe");
        Chain chain;
        chain.jobs.push_back(spawn(args(argv),r.value,GetStdHandle(STD_OUTPUT_HANDLE),true));
        FILE* f=as_file(w,true,"wb");
        children.emplace(f,std::move(chain));return f;
    }catch(const std::exception& e){issue(e);return nullptr;}
}
extern "C" FILE* nx_popen(const char *cmd,const char *mode){
    try{
        if(!cmd||!mode||*mode!='r')throw runtime_error("shell output commands are disabled, use a file");
        auto list=parse(cmd);
        Chain chain;std::unique_ptr<Handle> old;
        for(auto& part:list){
            auto r=std::make_unique<Handle>();Handle w;
            if(!CreatePipe(&r->value,&w.value,nullptr,0))throw runtime_error("cannot create generator pipe");
            chain.jobs.push_back(spawn(part,old?old->value:nullptr,w.value,false));
            old=std::move(r);
        }
        FILE* f=as_file(*old,false,mode);
        children.emplace(f,std::move(chain));return f;
    }catch(const std::exception& e){issue(e);return nullptr;}
}
extern "C" int nx_pclose(FILE *f){
    auto it=children.find(f);
    if(it==children.end())return -1;
    int io=fclose(f),status=it->second.wait();children.erase(it);
    return status?status:io;
}
