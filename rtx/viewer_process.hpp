// Interactive AcceleradRT host. Runs only the co-installed compiler and GPU
// renderer. Commands and file names are never sent to a shell.
#pragma once
#include "process.hpp"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <filesystem>
#include <array>
#include <atomic>
#include <cmath>
#include <fstream>
#include <sstream>
#include <cwchar>
#include <cstdint>
#include <utility>
#include "viewer_api.h"
#include "color.h"

namespace nxview {
namespace fs=std::filesystem;
using namespace nxproc;
using std::string;
using std::unique_ptr;
using std::make_unique;
static wstring widen(const string& s,UINT cp=CP_UTF8) {
    if(s.empty())return {};
    int n=MultiByteToWideChar(cp,MB_ERR_INVALID_CHARS,s.c_str(),int(s.size()),nullptr,0);
    if(n<1)return cp==CP_UTF8?widen(s,CP_ACP):L"无法显示诊断信息";
    wstring ret(n,0);MultiByteToWideChar(cp,0,s.c_str(),int(s.size()),ret.data(),n);
    return ret;
}
static fs::path executable(){
    wstring path(32768,0);
    DWORD n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    if(!n||n>=path.size())throw runtime_error("Cannot locate AcceleradRT.");
    path.resize(n);return path;
}
static fs::path tool(const wchar_t* stem) {
    auto p=executable().parent_path()/(wstring(stem)+L".exe");
    if(!fs::is_regular_file(p))throw runtime_error("Missing program. Keep the complete bin directory together.");
    return p;
}
static wstring lower(wstring v) {
    std::transform(v.begin(),v.end(),v.begin(),[](wchar_t c){return wchar_t(towlower(c));});return v;
}
static wstring trim(wstring v){
    auto a=v.find_first_not_of(L" \t\n\r");
    return a==wstring::npos?L"":v.substr(a,v.find_last_not_of(L" \t\r\n")-a+1);
}
struct Scene {
    fs::path path,cwd;
    vector<wstring> args,sources;
    vector<std::pair<wstring,string>> views;
    unsigned width=960,height=720;
    bool explicitView=false;
    double exposure=0;
};
static void readRif(Scene& s){
    // Read data declarations only. Ignore render, filter, rpict and arbitrary commands.
    std::ifstream f(s.path);
    if(!f)throw runtime_error("Cannot open the RIF.");
    string line;
    fs::path octree;
    while(std::getline(f,line)){
        while(!line.empty()&&line.back()=='\\'){
            line.pop_back();string more;
            if(!std::getline(f,more))break;
            line+=" "+more;
        }
        auto pos=line.find('=');
        if(pos==string::npos)continue;
        auto key=lower(trim(widen(line.substr(0,pos))));
        auto value=trim(widen(line.substr(pos+1)));
        if(value.empty())continue;
        if(key==L"scene"||key==L"mat"||key==L"material"||key==L"materials"||key==L"illum"){
            wstring word;wchar_t q=0;
            auto flush=[&]{
                if(word.empty())return;
                if(word[0]==L'!' && word.rfind(L"!xform ",0)!=0)
                    throw runtime_error("Embedded RIF commands are not supported. Supply a frozen octree.");
                if(word[0]==L'-'||word[0]==L'@')throw runtime_error("Expected a file name in RIF.");
                s.sources.push_back(word);word.clear();
            };
            for(wchar_t c:value){
                if(q){if(c==q)q=0;else word+=c;}
                else if(c=='\''||c=='"')q=c;
                else if(c=='#')break;
                else if(iswspace(c))flush();
                else word+=c;
            }
            if(q)throw runtime_error("Unterminated quote in RIF.");
            flush();
        }else if(key==L"octree")octree=s.cwd/value;
        else if(key==L"view"){
            auto start=line.find("-v",pos+1);
            if(start==string::npos)continue;
            auto name=trim(widen(line.substr(pos+1,start-pos-1)));
            if(s.views.size()>=60000)throw runtime_error("Too many RIF views.");
            s.views.emplace_back(name.empty()?L"View "+std::to_wstring(s.views.size()+1):name,line.substr(start));
        }else if(key==L"exp"||key==L"exposure"){
            double x=wcstod(value.c_str(),nullptr);
            if(std::isfinite(x)&&std::abs(x)<=32&&(value[0]==L'+'||value[0]==L'-'))s.exposure=x;
        }else if(key==L"res"||key==L"resolution"){
            std::wistringstream ss(value);int w=0,h=0;
            ss>>w>>h;
            if(w>0&&w<=4096&&h>=0&&h<=4096){s.width=w;s.height=h?h:w;}
        }
    }
    if(s.sources.empty()){
        if(octree.empty()||!fs::is_regular_file(octree))throw runtime_error("The RIF has no supported scene or octree.");
        s.path=fs::absolute(octree);
    }
}
static Scene describe(fs::path file,vector<wstring> args={}){
    Scene s;s.path=fs::absolute(file);s.cwd=s.path.parent_path();
    auto ext=lower(s.path.extension().wstring());
    if(!fs::is_regular_file(s.path))throw runtime_error("Cannot open scene file.");
    if(ext==L".rif")readRif(s);
    else if(ext==L".rad"||ext==L".mat")s.sources.push_back(s.path.wstring());
    else if(ext!=L".oct"&&ext!=L".octf")throw runtime_error("Choose a .rad, .rif, .oct or .octf scene.");
    // Modest default for navigation. Explicit rpict flags on the command line win.
    s.args={L"-g+",L"-ab",L"1",L"-ad",L"32",L"-aa",L"0",L"-as",L"0",L"-x",
        std::to_wstring(s.width),L"-y",std::to_wstring(s.height)};
    for(size_t i=0;i<args.size();++i){
        auto& v=args[i];
        if(v==L"-vf" && i+1<args.size())args[i+1]=fs::absolute(args[i+1]).wstring();
        if(v.rfind(L"-v",0)==0)s.explicitView=true;
        if(v==L"-o"||v==L"-z"||v==L"-e"||v==L"-af"||v==L"-S"||v==L"-r"||
           v==L"-ro"||v==L"-g-"||v==L"--view-server"||v==L"--check-session"||
           (!v.empty()&&v[0]=='@'))
            throw runtime_error("This output or stream option is unavailable in AcceleradRT.");
        s.args.push_back(v);
    }
    return s;
}
// A temp file is created by the OS; only files owned by this instance are removed.
struct TempFile {
    wchar_t name[MAX_PATH]={};
    HANDLE handle=nullptr;
    TempFile(){
        wchar_t dir[MAX_PATH]={};DWORD n=GetTempPathW(MAX_PATH,dir);
        if(!n||n>=MAX_PATH||!GetTempFileNameW(dir,L"anx",0,name))throw runtime_error("Cannot create a temporary file.");
        handle=CreateFileW(name,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_TEMPORARY,nullptr);
        if(handle==INVALID_HANDLE_VALUE){DeleteFileW(name);throw runtime_error("Cannot open the temporary file.");}
    }
    TempFile(const TempFile&)=delete;
    void close(){if(handle){CloseHandle(handle);handle=nullptr;}}
    ~TempFile(){close();DeleteFileW(name);}
    string tail(){
        // Do not disturb the renderer's file position.
        std::ifstream f(fs::path(name),std::ios::binary|std::ios::ate);
        if(!f)return {};
        auto n=std::max<std::streamoff>(0,std::min<std::streamoff>(f.tellg(),3500));
        string log(size_t(n),0);f.seekg(-n,std::ios::end);f.read(log.data(),n);return log;
    }
};
using Pixel=std::array<float,3>;
static_assert(sizeof(Pixel)==sizeof(COLOR));
struct Picture {
    VIEW view{};
    int w=0,h=0,samples=0;
    unsigned serial=0;
    bool irrad=false,preview=false;
    vector<Pixel> pixels;
    vector<float> distance;
};
static void transfer(HANDLE f,void* ptr,size_t len,bool write=false) {
    auto p=static_cast<unsigned char*>(ptr);
    while(len){
        DWORD n=0,take=DWORD(std::min<size_t>(1<<20,len));
        BOOL ok=write?WriteFile(f,p,take,&n,nullptr):ReadFile(f,p,take,&n,nullptr);
        if(!ok||!n)throw runtime_error("The GPU worker closed the session.");
        p+=n;len-=n;
    }
}
struct Worker {
    TempFile errors;
    unique_ptr<TempFile> oct;
    Handle input,output;
    unique_ptr<Process> worker;
    NxViewInfo info{};
    std::mutex guard;
    bool cancelled=false;
    ~Worker(){close();}
    void close(){
        if(input.value)CloseHandle(input.release());
        if(worker&&WaitForSingleObject(worker->handle.value,2500)==WAIT_TIMEOUT)cancel();
    }
    void cancel(){
        std::lock_guard<std::mutex> lock(guard);cancelled=true;
        if(worker&&WaitForSingleObject(worker->handle.value,0)==WAIT_TIMEOUT)
            TerminateProcess(worker->handle.value,2);
    }
    void start(const vector<wstring>& av,HANDLE in,HANDLE out,const Scene& s){
        std::lock_guard<std::mutex> lock(guard);
        if(cancelled)throw runtime_error("Scene closed.");
        worker=make_unique<Process>(launch(tool(av.front().c_str()).wstring(),av,in,out,errors.handle,s.cwd.c_str()));
    }
    void open(const Scene& s,bool check){
        auto path=s.path;
        if(!s.sources.empty()){
            oct=make_unique<TempFile>();
            vector<wstring> av={L"oconv",L"-f"};av.insert(av.end(),s.sources.begin(),s.sources.end());
            start(av,nullptr,oct->handle,s);
            if(worker->finish())throw runtime_error("Scene compilation failed.");
            oct->close();path=oct->name;
        }
        vector<wstring> av={L"accelerad_rpict",check?L"--check-session":L"--view-server"};
        av.insert(av.end(),s.args.begin(),s.args.end());av.push_back(path.wstring());
        {
            Handle tx,rx;
            if(!CreatePipe(&rx.value,&input.value,nullptr,0)||!CreatePipe(&output.value,&tx.value,nullptr,0))
                throw runtime_error("Cannot create GPU worker streams.");
            start(av,rx.value,tx.value,s);
        }
        transfer(output.value,&info,sizeof(info));
        if(info.version!=NX_VIEW_V2||setview(&info.view))throw runtime_error("Incompatible rpict worker.");
        if(bool(info.locked)!=check||info.ray_calls||info.analysis_calls)
            throw runtime_error("Unexpected compute state during viewer startup");
        if(check&&worker->finish())throw runtime_error("GPU session check failed.");
        oct.reset();
    }
    unique_ptr<Picture> frame(NxViewRequest req){
        transfer(input.value,&req,sizeof(req),true);
        NxFrame header{};transfer(output.value,&header,sizeof(header));
        if(header.version!=NX_VIEW_V2||header.serial!=req.serial||header.width<=0||header.height<=0||
           header.width>req.width||header.height>req.height||header.width*header.height>NX_VIEW_PIXELS)
           throw runtime_error("Invalid GPU frame.");
        auto p=make_unique<Picture>();
        p->view=req.view;p->serial=req.serial;p->w=header.width;p->h=header.height;p->samples=1;
        p->irrad=req.irradiance!=0;
        auto count=size_t(p->w)*p->h;p->pixels.resize(count);p->distance.resize(count);
        transfer(output.value,p->pixels.data(),count*sizeof(Pixel));
        transfer(output.value,p->distance.data(),count*sizeof(float));return p;
    }
};
} // namespace nxview
