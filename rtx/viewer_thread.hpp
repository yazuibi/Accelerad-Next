#pragma once
#include "viewer_picture.hpp"
namespace nxview {
enum { READY=WM_APP+21, FAILED, FRAME, IDLE };
struct Task { NxViewRequest request{};int samples=1;bool preview=true; };
// At most one unconsumed frame. A view change discards obsolete requests,
// preserving the persistent OptiX session. The UI never writes a worker pipe.
class Session {
    HWND window;
    unsigned generation;
    Scene scene;
    unique_ptr<Worker> engine;
    std::mutex lock;
    std::condition_variable wake;
    std::thread thread;
    bool closing=false,pending=false;
    Task latest;
    unique_ptr<Picture> next;
    NxViewInfo loaded{};
    wstring error;
    bool publish(unique_ptr<Picture> frame){
        std::unique_lock<std::mutex> guard(lock);
        wake.wait(guard,[&]{return closing||pending||!next;});
        if(closing||pending)return false;
        next=std::move(frame);
        PostMessageW(window,FRAME,generation,0);
        return true;
    }
    void run() noexcept {
        try{
            engine->open(scene,false);
            {
                std::lock_guard<std::mutex> guard(lock);
                loaded=engine->info;
                PostMessageW(window,READY,generation,0);
            }
            for(;;){
                Task task;
                {
                    std::unique_lock<std::mutex> guard(lock);
                    wake.wait(guard,[&]{return closing||pending;});
                    if(closing)break;
                    task=latest;pending=false;
                }
                NxViewRequest request=task.request;
                if(task.samples==0)continue;
                if(task.preview&&std::max(request.width,request.height)>384){
                    auto quick=request;
                    double f=320./std::max(request.width,request.height);
                    quick.width=std::max(1,int(request.width*f+.5));
                    quick.height=std::max(1,int(request.height*f+.5));
                    auto picture=engine->frame(quick);picture->preview=true;
                    if(!publish(std::move(picture)))continue;
                }
                for(int j=0;j<task.samples;j++){
                    {std::lock_guard<std::mutex> guard(lock);if(closing||pending)break;}
                    request.refine=j!=0;
                    if(!publish(engine->frame(request)))break;
                }
                PostMessageW(window,IDLE,generation,request.serial);
            }
            engine->close();
        }catch(const std::exception& e){
            string log;
            try{log=engine->errors.tail();}catch(...){}
            std::lock_guard<std::mutex> guard(lock);
            if(!closing){
                error=widen(e.what())+L"\n"+widen(log);
                PostMessageW(window,FAILED,generation,0);
            }
        }
    }
public:
    Session(HWND w,unsigned n,const Scene& s):window(w),generation(n),scene(s),engine(make_unique<Worker>()){
        thread=std::thread([this]{run();});
    }
    ~Session(){
        bool busy;
        {std::lock_guard<std::mutex> guard(lock);closing=true;busy=pending||next!=nullptr;}
        wake.notify_all();
        // The worker is an owned private process without an ambient output file.
        // Interrupt an in-flight launch on close; normal idle close uses EOF.
        if(busy||WaitForSingleObject(thread.native_handle(),125)==WAIT_TIMEOUT)engine->cancel();
        thread.join();
    }
    NxViewInfo info(){std::lock_guard<std::mutex> guard(lock);return loaded;}
    wstring diagnostic(){std::lock_guard<std::mutex> guard(lock);return error;}
    unique_ptr<Picture> take(){
        std::lock_guard<std::mutex> guard(lock);
        auto p=std::move(next);wake.notify_all();return p;
    }
    void request(Task req){
        std::lock_guard<std::mutex> guard(lock);latest=req;pending=true;wake.notify_all();
    }
};
} // namespace nxview
