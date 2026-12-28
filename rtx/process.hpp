// Windows subprocesses for the Radiance-based command line tools.
// Resolve utility names relative to the executable, with no cmd.exe or PATH
// lookup. Never pass an input file name through a command interpreter.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <string>
#include <vector>
#include <map>
#include <cstring>
#include <cerrno>
#include <algorithm>
#include <stdexcept>
#include <memory>
#include <cwctype>
#pragma once

namespace nxproc {
using std::wstring;
using std::vector;
using std::runtime_error;
struct Handle {
    HANDLE value;
    Handle(HANDLE h=nullptr):value(h){}
    Handle(const Handle&)=delete;
    Handle(Handle&& h)noexcept:value(h.release()){}
    ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    HANDLE release(){HANDLE h=value;value=nullptr;return h;}
};
struct Process {
    Handle handle;
    int finish(){
        DWORD code=1;
        if(WaitForSingleObject(handle.value,INFINITE)!=WAIT_OBJECT_0||
           !GetExitCodeProcess(handle.value,&code))return 1;
        return int(code);
    }
};
inline wstring quoted(const wstring& s){
    wstring r=L"\"";size_t slashes=0;
    for(auto c:s){
        if(c==L'\\'){++slashes;continue;}
        if(c==L'"')r.append(slashes+1,L'\\');
        r.append(slashes,L'\\');slashes=0;r+=c;
    }
    r.append(slashes*2,L'\\');r+=L'"';return r;
}
inline Handle inheritable(HANDLE source,bool reading){
    HANDLE ret=nullptr;
    if(!source||source==INVALID_HANDLE_VALUE){
        SECURITY_ATTRIBUTES a={sizeof(a),nullptr,TRUE};
        ret=CreateFileW(L"NUL",reading?GENERIC_READ:GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                        &a,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(ret!=INVALID_HANDLE_VALUE)return Handle(ret);
    }else if(DuplicateHandle(GetCurrentProcess(),source,GetCurrentProcess(),&ret,0,TRUE,DUPLICATE_SAME_ACCESS))
        return Handle(ret);
    throw runtime_error("cannot duplicate subprocess stream");
}
inline Process launch(wstring path,const vector<wstring>& argv,HANDLE in,HANDLE out,HANDLE err,const wchar_t* cwd=nullptr){
    if(argv.empty())throw runtime_error("missing executable");
    wstring cmd=quoted(path);
    for(size_t i=1;i<argv.size();i++){cmd+=L' ';cmd+=quoted(argv[i]);}
    if(cmd.size()>32766)throw runtime_error("command line too long");
    Handle hin=inheritable(in,true),hout=inheritable(out,false),herr=inheritable(err,false);
    HANDLE whitelist[]={hin.value,hout.value,herr.value};
    SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,1,0,&size);
    vector<unsigned char> data(size);
    STARTUPINFOEXW si={};si.StartupInfo.cb=sizeof(si);
    si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput=hin.value;si.StartupInfo.hStdOutput=hout.value;
    si.StartupInfo.hStdError=herr.value;si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)data.data();
    if(!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size))throw runtime_error("subprocess startup failed");
    PROCESS_INFORMATION pi={};
    BOOL ok=UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                   whitelist,sizeof(whitelist),nullptr,nullptr) &&
        CreateProcessW(path.c_str(),cmd.data(),nullptr,nullptr,TRUE,
          EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,nullptr,cwd,&si.StartupInfo,&pi);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if(!ok)throw runtime_error("could not start bundled process");
    CloseHandle(pi.hThread);return Process{Handle(pi.hProcess)};
}
} // namespace nxproc
