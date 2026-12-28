#include "nx_model.h"
// Accelerad Next. Native Windows port of the interactive workflow in
// AcceleradRT / qtrvu, using the shared GPU rpict worker rather than Qt.
#include "viewer_thread.hpp"
#include <commdlg.h>
#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>
#include <cstdio>
#include <functional>
#include <limits>
#include <iomanip>
#include <algorithm>
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
extern "C" { char *progname=(char*)"AcceleradRT"; }

namespace nxview {
using std::to_wstring;
enum Commands {
    OPEN=101, OPEN_VIEW, SAVE_VIEW, SAVE_HDR, EXIT_APP, RENDER, STOP, RESET, PREVIOUS,
    RADIANCE, IRRADIANCE, BACKFACE, QUICK, AUTO_RENDER, EXPOSURE_UP, EXPOSURE_DOWN,
    AUTO_EXPOSURE, SOFT, RGB, GRAY, FALSECOLOR, PERSPECTIVE, HEMI, ANGULAR,
    PANORAMA, PARALLEL, STEREO, PLANISPHERIC, HELP, ABOUT,
    SMALL=161, MEDIUM, LARGE, ULTRA, PASSES1, PASSES4, PASSES16, PASSES64,
    GAMMA18, GAMMA22, GAMMA26, SPEED1, SPEED2, SPEED3, LOOKAT,
    EXAMPLE_BASE=500, RIF_BASE=1000
};
static const wchar_t* filterScene=L"场景与 HDR\0*.rad;*.mat;*.rif;*.oct;*.octf;*.hdr;*.pic\0场景\0*.rad;*.mat;*.rif;*.oct;*.octf\0Radiance RGBE\0*.hdr;*.pic\0所有文件\0*.*\0";
static const wchar_t* filterView=L"视图文件\0*.vf;*.vw;*.view;*.hdr;*.pic\0所有文件\0*.*\0";
static const wchar_t* filterHDR=L"Radiance RGBE\0*.hdr\0";
static const wchar_t* keyHelp=
    L"打开 .rad、.rif、.oct 或 .hdr 文件，或从文件菜单选择示例场景。\n"
    L"从相机菜单选择 RIF 预设视图。默认手动刷新，按 F5 出图。\n"
    L"按住左键拖动转动视线，右键拖动平移，滚轮缩放。双击可将画面中的点移到视野中心。\n"
    L"W / S 前后移动，A / D 左右移动，Q / E 下移和上移。按住 Shift 加快移动。\n"
    L"F5 开始或重新出图，Esc 停止后续采样。Home 回到初始视角，Backspace 返回上一视角。\n"
    L"加减键调整曝光，0 自动曝光。F 切换伪彩色，G 切换灰度。鼠标移到图像可查看像素值。\n\n"
    L"导出的 HDR 保留当前线性结果。屏幕曝光、伽马和伪彩色仅影响预览。"
    L"打开 RIF 时只读取受支持的场景声明和视图。";
static fs::path choose(HWND owner,const wchar_t* filter,const wchar_t* ext,bool save){
    vector<wchar_t> path(32768);OPENFILENAMEW d={sizeof(d)};
    d.hwndOwner=owner;d.lpstrFile=path.data();d.nMaxFile=DWORD(path.size());d.lpstrFilter=filter;
    d.lpstrDefExt=ext;d.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|
        (save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    if(save?GetSaveFileNameW(&d):GetOpenFileNameW(&d))return path.data();
    return {};
}
static void addMenu(HMENU dst,const wchar_t* label,UINT_PTR id,UINT flags=0){
    AppendMenuW(dst,flags|MF_STRING,id,label);
}
static HMENU submenu(HMENU parent,const wchar_t* label){
    HMENU out=CreatePopupMenu();addMenu(parent,label,UINT_PTR(out),MF_POPUP);return out;
}
static void sep(HMENU menu){AppendMenuW(menu,MF_SEPARATOR,0,nullptr);}
struct App {
    HWND window=nullptr;
    HFONT font=nullptr;
    vector<HWND> controls;
    vector<fs::path> exampleFiles;
    int preset=-1,priorPreset=-1;
    void examples(HMENU parent){
        const auto folder=executable().parent_path().parent_path()/L"examples";
        std::error_code ec;
        for(fs::directory_iterator it(folder,ec),end;!ec && it!=end;it.increment(ec)){
            if(it->path().extension()==L".rif" && it->is_regular_file(ec))
                exampleFiles.push_back(it->path());
        }
        if(exampleFiles.empty())return;
        std::sort(exampleFiles.begin(),exampleFiles.end());
        if(exampleFiles.size()>RIF_BASE-EXAMPLE_BASE)
            exampleFiles.resize(RIF_BASE-EXAMPLE_BASE);
        auto list=submenu(parent,L"示例场景");
        for(size_t i=0;i<exampleFiles.size();++i)
            addMenu(list,exampleFiles[i].stem().c_str(),EXAMPLE_BASE+i);
    }
    void title(){
        wstring text=L"AcceleradRT  ·  "+name;
        if(preset>=0 && size_t(preset)<scene.views.size())
            text+=L"  ·  "+scene.views[preset].first;
        SetWindowTextW(window,(text+L"   —   Accelerad Next").c_str());
        for(size_t i=0;i<scene.views.size();++i)
            CheckMenuItem(rifMenu,RIF_BASE+UINT(i),MF_BYCOMMAND|(int(i)==preset?MF_CHECKED:MF_UNCHECKED));
    }
    HMENU menu=nullptr,rifMenu=nullptr;
    unsigned generation=0,serial=0;
    int width=960,height=720,samples=1,mode=0;
    double stops=0.,gamma=2.2,scale=1.,speed=.025;
    bool soft=true,irrad=false,back=true,quick=true,autoRender=false;
    bool hidden=false,loaded=false,running=false,haveOld=false;
    bool drag=false,pan=false,hasDefault=false;
    POINT start{};RECT screen{};
    VIEW view=stdview,initialView=stdview,old=stdview,dragView=stdview;
    Scene scene;
    unique_ptr<Session> session;
    unique_ptr<Picture> picture;
    vector<unsigned> bitmap;
    wstring state=L"打开场景或查看已有的 HDR 文件",name,readout;
    int bar=50,footer=58;
    void setup(){
        menu=CreateMenu();
        auto file=submenu(menu,L"文件(&F)");
        addMenu(file,L"打开场景或图像…\tCtrl+O",OPEN);
        examples(file);
        addMenu(file,L"读取视图…\tCtrl+L",OPEN_VIEW);
        addMenu(file,L"保存当前视图…",SAVE_VIEW);addMenu(file,L"保存线性 HDR…\tCtrl+S",SAVE_HDR);
        sep(file);addMenu(file,L"退出",EXIT_APP);
        auto cam=submenu(menu,L"相机(&V)");
        addMenu(cam,L"初始视角\tHome",RESET);addMenu(cam,L"上一视角\tBackspace",PREVIOUS);
        addMenu(cam,L"视线对准场景中心",LOOKAT);
        rifMenu=submenu(cam,L"RIF 预设视图");sep(cam);
        addMenu(cam,L"透视  -vtv",PERSPECTIVE);addMenu(cam,L"半球鱼眼  -vth",HEMI);
        addMenu(cam,L"等距鱼眼  -vta",ANGULAR);addMenu(cam,L"圆柱全景  -vtc",PANORAMA);
        addMenu(cam,L"平行  -vtl",PARALLEL);addMenu(cam,L"立体全景  -vto",STEREO);
        addMenu(cam,L"立体投影鱼眼  -vts",PLANISPHERIC);
        auto movement=submenu(cam,L"步幅");
        addMenu(movement,L"精细",SPEED1);addMenu(movement,L"正常",SPEED2);addMenu(movement,L"快速",SPEED3);
        auto render=submenu(menu,L"渲染(&R)");
        addMenu(render,L"开始\tF5",RENDER);addMenu(render,L"停止后续采样\tEsc",STOP);
        sep(render);addMenu(render,L"辐亮度图  -i−",RADIANCE);addMenu(render,L"辐照度图  -i+",IRRADIANCE);
        addMenu(render,L"显示背面  -bv+",BACKFACE);
        addMenu(render,L"先生成低分辨率预览",QUICK);addMenu(render,L"调整后自动刷新",AUTO_RENDER);
        auto res=submenu(render,L"输出尺寸上限");
        addMenu(res,L"640 × 480",SMALL);addMenu(res,L"960 × 720",MEDIUM);
        addMenu(res,L"1920 × 1440",LARGE);addMenu(res,L"3840 × 2880",ULTRA);
        auto spp=submenu(render,L"渐进采样次数");
        addMenu(spp,L"1",PASSES1);addMenu(spp,L"4",PASSES4);addMenu(spp,L"16",PASSES16);addMenu(spp,L"64",PASSES64);
        auto display=submenu(menu,L"显示(&D)");
        addMenu(display,L"彩色",RGB);addMenu(display,L"灰度\tG",GRAY);addMenu(display,L"对数伪彩色\tF",FALSECOLOR);
        addMenu(display,L"压缩高光",SOFT);sep(display);
        addMenu(display,L"增加半档\t+",EXPOSURE_UP);addMenu(display,L"降低半档\t−",EXPOSURE_DOWN);
        addMenu(display,L"自动曝光\t0",AUTO_EXPOSURE);
        auto g=submenu(display,L"伽马");
        addMenu(g,L"1.8",GAMMA18);addMenu(g,L"2.2",GAMMA22);addMenu(g,L"2.6",GAMMA26);
        auto help=submenu(menu,L"帮助(&H)");
        addMenu(help,L"操作说明\tF1",HELP);addMenu(help,L"关于此移植版",ABOUT);
        SetMenu(window,menu);
        font=CreateFontW(-16,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
        int x=12;
        auto button=[&](int id,const wchar_t* title,int w){
            HWND b=CreateWindowExW(0,L"BUTTON",title,WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,x,8,w,32,window,
                (HMENU)INT_PTR(id),GetModuleHandleW(nullptr),nullptr);
            if(!b)throw runtime_error("Cannot create a viewer control.");
            SendMessageW(b,WM_SETFONT,WPARAM(font),FALSE);controls.push_back(b);x+=w+6;
        };
        button(OPEN,L"打开文件",92);button(RENDER,L"开始  F5",92);button(STOP,L"停止",68);
        button(RESET,L"初始视角",92);button(EXPOSURE_DOWN,L"− EV",66);button(EXPOSURE_UP,L"+ EV",66);
        button(AUTO_EXPOSURE,L"自动曝光",90);button(FALSECOLOR,L"伪彩色",76);button(SAVE_HDR,L"保存 HDR",112);
        DragAcceptFiles(window,TRUE);setview(&view);sync();
    }
    void sync(){
        auto check=[&](int id,bool b){CheckMenuItem(menu,id,MF_BYCOMMAND|(b?MF_CHECKED:MF_UNCHECKED));};
        auto enable=[&](int id,bool b){
            EnableMenuItem(menu,id,MF_BYCOMMAND|(b?MF_ENABLED:MF_GRAYED));
            if(HWND ctrl=GetDlgItem(window,id))EnableWindow(ctrl,b);
        };
        enable(RENDER,loaded);enable(STOP,running);enable(SAVE_HDR,picture!=nullptr);
        enable(RESET,hasDefault);enable(PREVIOUS,haveOld);enable(LOOKAT,loaded);
        enable(AUTO_EXPOSURE,picture!=nullptr);enable(SAVE_VIEW,hasDefault);
        enable(OPEN_VIEW,loaded);check(SOFT,soft);check(AUTO_RENDER,autoRender);check(QUICK,quick);
        check(BACKFACE,back);check(IRRADIANCE,irrad);check(RADIANCE,!irrad);
        for(int i=0;i<3;i++){
            check(RGB+i,mode==i);check(GAMMA18+i,std::abs(gamma-(1.8+.4*i))<.01);
            check(SPEED1+i,speed==(i==0?.005:i==1?.025:.1));
        }
        for(int i=0;i<4;i++){
            check(SMALL+i,width==(i==0?640:i==1?960:i==2?1920:3840)&&height*4==width*3);
            check(PASSES1+i,samples==1<<(2*i));
        }
        const int projections[]={VT_PER,VT_HEM,VT_ANG,VT_CYL,VT_PAR,VT_ODS,VT_PLS};
        for(int i=0;i<7;i++)check(PERSPECTIVE+i,projections[i]==view.type);
        InvalidateRect(window,nullptr,FALSE);
    }
    void pictureChanged(){
        bitmap=picture?tone(*picture,mode,stops,gamma,soft):vector<unsigned>{};
        sync();
    }
    void open(const fs::path& path,const vector<wstring>& args={}){
        auto ext=lower(path.extension().wstring());
        bool image=ext==L".hdr"||ext==L".pic";
        Scene s;unique_ptr<Picture> im;
        if(image)im=readHDR(path);else s=describe(path,args);
        KillTimer(window,1);++generation;++serial;session.reset();
        readout.clear();running=loaded=hasDefault=haveOld=false;picture=std::move(im);bitmap.clear();
        name=path.filename().wstring();scene=std::move(s);
        preset=priorPreset=-1;
        while(GetMenuItemCount(rifMenu)>0)DeleteMenu(rifMenu,0,MF_BYPOSITION);
        HMENU group=rifMenu;
        for(unsigned i=0;i<scene.views.size();++i){
            if(scene.views.size()>16 && !(i%12)){
                auto last=std::min<size_t>(i+11,scene.views.size()-1);
                wstring label=scene.views[i].first+L" – "+scene.views[last].first;
                group=submenu(rifMenu,label.c_str());
            }
            addMenu(group,scene.views[i].first.c_str(),RIF_BASE+i);
        }
        title();
        if(image){
            state=L"RGBE 图像";view=initialView=picture->view;hasDefault=true;
            stops=autoExposure(*picture);pictureChanged();return;
        }
        state=L"准备场景和 GPU 管线，首次加载可能需要一些时间…";
        session=make_unique<Session>(window,generation,scene);sync();
    }
    void receive(UINT message,unsigned which,unsigned value){
        if(!session||which!=generation)return;
        if(message==READY){
            auto info=session->info();
            view=initialView=initial(scene,info);scale=std::max(info.size,.01);stops=scene.exposure;
            irrad=(info.flags&1)!=0;back=(info.flags&2)!=0;
            width=std::clamp(info.width,1,NX_VIEW_MAX);height=std::clamp(info.height,1,NX_VIEW_MAX);
            if(width*height>NX_VIEW_PIXELS){width=1920;height=1440;}
            hasDefault=loaded=true;
            if(!scene.explicitView&&!scene.views.empty()){
                VIEW check=info.view;
                if(parseView(check,scene.views.front().second))preset=0;
            }
            title();
            state=L"GPU 就绪   ·   按 F5 开始   ·   -ab "+to_wstring(info.bounces)+L"   -ad "+to_wstring(info.divisions);
        }else if(message==FAILED){
            auto report=session->diagnostic();
            state=L"未能完成 GPU 操作";loaded=running=false;session.reset();
            MessageBoxW(window,report.c_str(),L"AcceleradRT",MB_ICONERROR|MB_OK);
        }else if(message==FRAME){
            auto p=session->take();
            if(!p||p->serial!=serial)return;
            if(!p->preview&&picture&&!picture->preview&&picture->serial==p->serial)combine(*p,*picture);
            picture=std::move(p);
            state=picture->preview?L"低分辨率预览":L"采样 "+to_wstring(picture->samples)+L" / "+to_wstring(samples);
            readout.clear();pictureChanged();return;
        }else if(message==IDLE&&value==serial){
            running=false;state=L"完成    ·    "+to_wstring(samples)+L" 次采样";
        }
        sync();
    }

    void render(){
        KillTimer(window,1);
        if(!loaded||!session||hidden)return;
        VIEW v=view;
        if(auto error=setview(&v))throw runtime_error(error);
        Task t;t.request={NX_VIEW_V2,++serial,width,height,int(irrad),int(back),0,v};
        t.samples=samples;t.preview=quick;session->request(t);running=true;
        state=L"正在生成图像…";sync();
    }
    void stop(){
        KillTimer(window,1);
        if(!loaded||!session)return;
        Task t;t.samples=0;t.request.serial=++serial;
        session->request(t);running=false;
        state=L"已停止后续采样，正在执行的批次将在后台结束";sync();
    }
    void changed(){
        if(!loaded)return;
        if(running)stop();
        state=autoRender?L"视图更新中…":L"视图已修改，按 F5 刷新";
        if(autoRender)SetTimer(window,1,200,nullptr);sync();
    }
    void apply(VIEW next,int selected=-1){
        if(!loaded)return;
        if(auto error=setview(&next))throw runtime_error(error);
        priorPreset=preset;preset=selected;old=view;haveOld=true;view=next;title();changed();
    }
    void move(int forward,int right,int up){
        auto v=view;double d=speed*scale*(GetKeyState(VK_SHIFT)<0?4.:1.);
        FVECT h;VCOPY(h,v.hvec);normalize(h);
        for(int i=0;i<3;++i)v.vp[i]+=d*(forward*v.vdir[i]+right*h[i]+up*v.vup[i]);
        apply(v);
    }
    void dragTo(POINT pt){
        if(!loaded||!drag)return;
        double dx=pt.x-start.x,dy=pt.y-start.y;
        VIEW v=dragView;FVECT x,y;VCOPY(x,v.hvec);VCOPY(y,v.vvec);normalize(x);normalize(y);
        if(pan){for(int i=0;i<3;i++)v.vp[i]+=scale*.0015*(-x[i]*dx+y[i]*dy);}
        else{
            FVECT dir;
            spinvector(dir,v.vdir,x,-dy*.004);
            spinvector(v.vdir,dir,v.vup,-dx*.004);
            if(std::abs(DOT(v.vdir,v.vup))>.99999)return;
        }
        if(setview(&v))return;
        preset=-1;view=v;title();changed();
    }
    void zoom(int scroll){
        if(!loaded)return;
        auto v=view;
        double f=std::pow(1.1,-scroll/120.);
        double maxV=179.,maxH=179.;
        if(v.type==VT_PAR)maxV=maxH=scale*10;
        if(v.type==VT_CYL)maxH=360.;
        if(v.type==VT_HEM)maxV=maxH=180.;
        if(v.type==VT_ANG)maxV=maxH=360.;
        if(v.type==VT_ODS||v.type==VT_PLS)return;
        double gain=std::min({f,maxH/v.horiz,maxV/v.vert});
        if(v.horiz*gain<.01||v.vert*gain<.01)return;
        v.horiz*=gain;v.vert*=gain;apply(v);
    }
    void location(POINT p,bool select){
        if(!picture||screen.right<=screen.left||screen.bottom<=screen.top||!PtInRect(&screen,p))return;
        auto& im=*picture;
        double x=double(p.x-screen.left+.5)/(screen.right-screen.left);
        double y=1.-double(p.y-screen.top+.5)/(screen.bottom-screen.top);
        int i=int(x*im.w),j=int(y*im.h);size_t k=j*im.w+i;
        if(select&&loaded){
            FVECT org,dir;VIEW v=im.view;
            if(viewray(org,dir,&v,x,y)<-FTINY)return;
            double distance=im.distance.empty()?0:im.distance[k];
            if(distance>FTINY&&distance<1.e9){
                VSUM(dir,org,dir,distance);VSUB(dir,dir,v.vp);
            }
            if(normalize(dir)>FTINY&&std::abs(DOT(dir,v.vup))<.99999){
                VCOPY(v.vdir,dir);apply(v);
            }
            return;
        }
        std::wostringstream out;out<<std::setprecision(5)<<L"x "<<i<<L"   y "<<j<<L"    ·    "
            <<photometric(im.pixels[k])<<(im.irrad?L" lx":L" cd/m²");
        if(!im.distance.empty()&&im.distance[k]>0&&im.distance[k]<1.e9)out<<L"    ·    距离 "<<im.distance[k];
        readout=out.str();
        RECT rect;GetClientRect(window,&rect);rect.top=rect.bottom-footer;InvalidateRect(window,&rect,FALSE);
    }
    void command(int id){
        fs::path path;
        if(id>=EXAMPLE_BASE && size_t(id-EXAMPLE_BASE)<exampleFiles.size()){open(exampleFiles[id-EXAMPLE_BASE]);return;}
        if(id>=RIF_BASE && size_t(id-RIF_BASE)<scene.views.size()){
            auto v=initialView;if(!parseView(v,scene.views[id-RIF_BASE].second))throw runtime_error("Invalid RIF view.");
            apply(v,id-RIF_BASE);return;
        }
        switch(id){
            case OPEN:path=choose(window,filterScene,nullptr,false);if(!path.empty())open(path);break;
            case SAVE_VIEW:if(hasDefault){path=choose(window,L"Radiance View\0*.vf\0",L"vf",true);
                if(!path.empty())saveView(path,view);}break;
            case OPEN_VIEW:if(loaded){path=choose(window,filterView,nullptr,false);
                if(!path.empty())apply(readView(path,view));}break;
            case SAVE_HDR:if(picture){path=choose(window,filterHDR,L"hdr",true);
                if(!path.empty()){writeHDR(path,*picture);state=L"已保存  "+path.filename().wstring();sync();}}break;
            case EXIT_APP:DestroyWindow(window);return;
            case RENDER:render();break;
            case STOP:stop();break;
            case RESET:if(hasDefault)apply(initialView,scene.explicitView||scene.views.empty()?-1:0);break;
            case PREVIOUS:if(haveOld)apply(old,priorPreset);break;
            case LOOKAT:if(loaded&&session){
                auto info=session->info();auto v=view;
                for(int k=0;k<3;k++)v.vdir[k]=info.origin[k]+.5*info.size-v.vp[k];
                v.vdist=1.;apply(v);}break;
            case QUICK:quick=!quick;sync();break;
            case AUTO_RENDER:autoRender=!autoRender;KillTimer(window,1);sync();break;
            case RADIANCE:case IRRADIANCE:irrad=id==IRRADIANCE;changed();break;
            case BACKFACE:back=!back;changed();break;
            case EXPOSURE_UP:case EXPOSURE_DOWN:
                stops=std::clamp(stops+(id==EXPOSURE_UP?.5:-.5),-35.,35.);pictureChanged();break;
            case AUTO_EXPOSURE:if(picture){stops=autoExposure(*picture);if(mode==2)mode=0;pictureChanged();}break;
            case SOFT:soft=!soft;pictureChanged();break;
            case RGB:case GRAY:case FALSECOLOR:
                mode=mode==id-RGB?0:id-RGB;pictureChanged();break;
            case PERSPECTIVE:case HEMI:case ANGULAR:case PANORAMA:case PARALLEL:case STEREO:case PLANISPHERIC:{
                auto v=view;v.hoff=v.voff=0;
                const int types[]={VT_PER,VT_HEM,VT_ANG,VT_CYL,VT_PAR,VT_ODS,VT_PLS};
                v.type=types[id-PERSPECTIVE];
                v.horiz=v.vert=180.;
                if(v.type==VT_PER){v.horiz=80.;v.vert=60.;}
                if(v.type==VT_CYL){v.horiz=360.;v.vert=100.;}
                if(v.type==VT_PAR){v.horiz=scale*1.3;v.vert=scale;}
                if(v.type==VT_ODS){v.horiz=360.;v.vert=180.;}
                apply(v);break;}
            case SMALL:case MEDIUM:case LARGE:case ULTRA:
                width=id==SMALL?640:id==MEDIUM?960:id==LARGE?1920:3840;
                height=width*3/4;changed();break;
            case PASSES1:case PASSES4:case PASSES16:case PASSES64:
                samples=1<<(2*(id-PASSES1));changed();break;
            case GAMMA18:case GAMMA22:case GAMMA26:
                gamma=1.8+.4*(id-GAMMA18);pictureChanged();break;
            case SPEED1:case SPEED2:case SPEED3:speed=id==SPEED1?.005:id==SPEED2?.025:.1;sync();break;
            case HELP:MessageBoxW(window,keyHelp,L"操作说明",MB_OK|MB_ICONINFORMATION);break;
            case ABOUT:MessageBoxW(window,L"Accelerad Next  ·  非官方研究预览版\n"
                L"AcceleradRT / Windows x64  ·  CUDA Driver + OptiX 9.1\n\n"
                L"基于 Accelerad 和 Radiance 源码。精度和适用范围需按具体项目验证。\n"
                L"Hilbert Curve implementation copyright 1998, Rice University\n"
                L"授权与鸣谢见安装目录的 License.txt 和 notices。",L"AcceleradRT",MB_OK);break;
        }
        if(IsWindow(window))SetFocus(window);
    }
    bool key(int code){
        if(GetKeyState(VK_CONTROL)<0){
            if(code=='O')command(OPEN);
            else if(code=='L')command(OPEN_VIEW);
            else if(code=='S')command(SAVE_HDR);
            else return false;
            return true;
        }
        switch(code){
            case VK_F1:command(HELP);break;
            case VK_F5:command(RENDER);break;
            case VK_ESCAPE:command(STOP);break;
            case VK_HOME:command(RESET);break;
            case VK_BACK:command(PREVIOUS);break;
            case VK_ADD:case VK_OEM_PLUS:command(EXPOSURE_UP);break;
            case VK_SUBTRACT:case VK_OEM_MINUS:command(EXPOSURE_DOWN);break;
            case '0':command(AUTO_EXPOSURE);break;
            case 'G':command(GRAY);break;
            case 'F':command(FALSECOLOR);break;
            case 'A':case VK_LEFT:move(0,-1,0);break;
            case 'D':case VK_RIGHT:move(0,1,0);break;
            case 'W':case VK_UP:move(1,0,0);break;
            case 'S':case VK_DOWN:move(-1,0,0);break;
            case 'Q':move(0,0,-1);break;
            case 'E':move(0,0,1);break;
            default:return false;
        }
        return true;
    }

    void draw(){
        PAINTSTRUCT ps{};HDC dc=BeginPaint(window,&ps);
        RECT bounds;GetClientRect(window,&bounds);int w=bounds.right,h=bounds.bottom;
        SetBkMode(dc,TRANSPARENT);auto saved=SelectObject(dc,font);
        auto fill=[&](RECT box,COLORREF color){
            SetDCBrushColor(dc,color);FillRect(dc,&box,HBRUSH(GetStockObject(DC_BRUSH)));
        };
        auto label=[&](RECT box,const wstring& s,COLORREF color,UINT opt=DT_LEFT){
            SetTextColor(dc,color);DrawTextW(dc,s.c_str(),int(s.size()),&box,opt|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        };
        RECT upper{0,0,w,bar},center{0,bar,w,h-footer},lower{0,h-footer,w,h};
        fill(upper,RGB(246,248,250));fill(lower,RGB(246,248,250));
        fill(center,RGB(22,26,32));screen={};
        if(picture&&!bitmap.empty()&&w>0&&h>bar+footer+60){
            const auto& p=*picture;
            int colorbar=mode==2?52:0;
            double z=std::min(double(w)/p.w,double(h-bar-footer-colorbar)/p.h);
            int dx=int(p.w*z),dy=int(p.h*z),x=(w-dx)/2,y=bar+(h-bar-footer-colorbar-dy)/2;
            screen={x,y,x+dx,y+dy};
            BITMAPINFO bi{};bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth=p.w;bi.bmiHeader.biHeight=p.h;
            bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;bi.bmiHeader.biCompression=BI_RGB;
            SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
            StretchDIBits(dc,x,y,dx,dy,0,0,p.w,p.h,bitmap.data(),&bi,DIB_RGB_COLORS,SRCCOPY);
            if(mode==2){
                int sw=std::min(w-160,650),left=(w-sw)/2,top=h-footer-42;
                for(int i=0;i<sw;i++){
                    unsigned c=palette(double(i)/sw);
                    fill({left+i,top,left+i+1,top+10},RGB(c>>16,(c>>8)&255,c&255));
                }
                for(int i=0;i<6;i++){
                    std::wostringstream t;t<<std::setprecision(3)<<std::pow(10.,i-1)*std::exp2(-stops);
                    int xx=left+i*sw/5;
                    label({xx-45,top+11,xx+45,top+35},t.str(),RGB(235,238,241),DT_CENTER);
                }
                label({left+sw+14,top-7,w,top+19},p.irrad?L"lx":L"cd/m²",RGB(235,238,241));
            }
        }else{
            int mid=(bar+h-footer)/2;
            label({16,mid-43,w-16,mid-9},loaded?name:L"AcceleradRT  ·  Accelerad Next",RGB(245,248,251),DT_CENTER);
            label({16,mid-8,w-16,mid+23},state,RGB(193,207,223),DT_CENTER);
            label({16,mid+28,w-16,mid+58},L"支持  .oct   .rad   .rif   .hdr      /      可拖入文件      /      F1 操作说明",RGB(160,175,190),DT_CENTER);
        }
        std::wostringstream detail;
        if(picture)detail<<picture->w<<L" × "<<picture->h<<L"    ·    "<<(picture->irrad?L"照度":L"亮度")<<L"    ·    ";
        detail<<L"EV "<<std::fixed<<std::setprecision(1)<<stops<<L"    ·    "<<(mode==2?L"对数伪彩色":mode==1?L"灰度":L"RGB");
        label({12,h-footer+3,w-12,h-footer+29},state,RGB(25,42,59));
        label({12,h-30,w/2,h-3},detail.str(),RGB(67,82,97));
        label({w/2,h-30,w-12,h-3},readout,RGB(25,65,94),DT_RIGHT);
        SelectObject(dc,saved);EndPaint(window,&ps);
    }
    LRESULT msg(UINT m,WPARAM wp,LPARAM lp){
        POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        switch(m){
            case WM_CREATE:setup();return 0;
            case WM_GETMINMAXINFO:((MINMAXINFO*)lp)->ptMinTrackSize={855,505};return 0;
            case WM_ERASEBKGND:return 1;
            case WM_PAINT:draw();return 0;
            case WM_SIZE:InvalidateRect(window,nullptr,FALSE);return 0;
            case WM_COMMAND:command(LOWORD(wp));return 0;
            case WM_KEYDOWN:if(key(int(wp)))return 0;break;
            case WM_DROPFILES:{
                HDROP drop=reinterpret_cast<HDROP>(wp);
                wchar_t file[32768]={};DragQueryFileW(drop,0,file,32768);DragFinish(drop);
                if(*file)open(file);return 0;}
            case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:
                if(loaded&&PtInRect(&screen,pt)){
                    start=pt;drag=true;pan=m==WM_RBUTTONDOWN;priorPreset=preset;old=dragView=view;haveOld=true;SetCapture(window);
                }return 0;
            case WM_LBUTTONUP:case WM_RBUTTONUP:if(drag){drag=false;ReleaseCapture();}return 0;
            case WM_CAPTURECHANGED:drag=false;return 0;
            case WM_LBUTTONDBLCLK:location(pt,true);return 0;
            case WM_MOUSEMOVE:if(drag)dragTo(pt);else location(pt,false);return 0;
            case WM_MOUSEWHEEL:zoom(GET_WHEEL_DELTA_WPARAM(wp));return 0;
            case WM_TIMER:if(wp==1)render();return 0;
            case READY:case FAILED:case FRAME:case IDLE:receive(m,unsigned(wp),unsigned(lp));return 0;
            case WM_DESTROY:
                KillTimer(window,1);session.reset();if(font)DeleteObject(font);PostQuitMessage(0);return 0;
        }
        return DefWindowProcW(window,m,wp,lp);
    }
    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM wp,LPARAM lp){
        auto a=reinterpret_cast<App*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(m==WM_NCCREATE){
            a=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            a->window=w;SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(a));
        }
        if(!a)return DefWindowProcW(w,m,wp,lp);
        try{return a->msg(m,wp,lp);}
        catch(const std::exception& ex){
            if(!a->hidden)MessageBoxW(w,widen(ex.what()).c_str(),L"AcceleradRT",MB_ICONWARNING);
            return m==WM_CREATE?-1:0;
        }
    }
};
static void report(const string& v,DWORD stream=STD_OUTPUT_HANDLE){
    HANDLE out=GetStdHandle(stream);DWORD n=0;
    if(out&&out!=INVALID_HANDLE_VALUE)WriteFile(out,v.data(),DWORD(v.size()),&n,nullptr);
}
static int launchApp(HINSTANCE instance,int show,bool& quiet){
    int count=0;
    auto av=CommandLineToArgvW(GetCommandLineW(),&count);
    if(!av)throw runtime_error("Cannot read startup arguments.");
    vector<wstring> args(av+1,av+count);LocalFree(av);
    auto pop=[&](wstring key){
        auto it=std::find(args.begin(),args.end(),key);
        if(it==args.end())return false;
        args.erase(it);return true;
    };
    quiet=pop(L"--check-interface");
    const wchar_t* diagnostics[]={L"--devices",L"--gpu-check",L"--prepare",L"--inspect",L"--check",L"--check-all"};
    for(auto cmd:diagnostics)if(std::find(args.begin(),args.end(),cmd)!=args.end()){
        quiet=true;
        args.insert(args.begin(),L"accelerad_rpict");
        auto p=launch(tool(L"accelerad_rpict").wstring(),args,GetStdHandle(STD_INPUT_HANDLE),
            GetStdHandle(STD_OUTPUT_HANDLE),GetStdHandle(STD_ERROR_HANDLE));
        return p.finish();
    }
    if(pop(L"--version")||pop(L"-version")){report("Accelerad Next / AcceleradRT " NX_VERSION "\n");return 0;}
    if(pop(L"-help")||pop(L"--help")){
        report("AcceleradRT [rpict view and rendering options] [scene.oct | file.rad | project.rif | picture.hdr]\n"
            "AcceleradRT --check-interface [scene.oct | file.rad | project.rif]\n");return 0;
    }
    fs::path path;
    if(!args.empty()){path=args.back();args.pop_back();}
    INITCOMMONCONTROLSEX ic{sizeof(ic),ICC_STANDARD_CLASSES};InitCommonControlsEx(&ic);
    App app;app.hidden=quiet;
    WNDCLASSW wc{};wc.lpfnWndProc=&App::proc;wc.hInstance=instance;wc.style=CS_DBLCLKS;
    wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));wc.lpszClassName=L"AcceleradNextView";
    if(!RegisterClassW(&wc))throw runtime_error("Could not initialize window class.");
    HWND w=CreateWindowExW(0,wc.lpszClassName,L"AcceleradRT  ·  Accelerad Next",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        CW_USEDEFAULT,CW_USEDEFAULT,1120,805,nullptr,nullptr,instance,&app);
    if(!w)throw runtime_error("Could not create the viewer.");
    if(quiet){
        if(!GetDlgItem(w,RENDER)||!GetDlgItem(w,SAVE_HDR)||!GetMenu(w)||GetMenuItemCount(GetMenu(w))<5||
            IsWindowVisible(w)||!fs::is_regular_file(tool(L"oconv"))||!fs::is_regular_file(tool(L"accelerad_rpict")))
            throw runtime_error("Viewer startup check failed.");
        size_t nviews=0; NxViewInfo status={};
        if(!path.empty()){
            auto s=describe(path,args);Worker worker;
            for(auto& entry:s.views){
                VIEW v=stdview;
                if(!parseView(v,entry.second))throw runtime_error("Invalid RIF view in interface check.");
                ++nviews;
            }
            try{worker.open(s,true);status=worker.info;auto v=initial(s,worker.info);if(setview(&v))throw runtime_error("Bad initial view.");}
            catch(...){report(worker.errors.tail(),STD_ERROR_HANDLE);throw;}
        }
        DestroyWindow(w);
        report(string("{\"interface\":\"ready\",\"viewer_session\":")+(path.empty()?"false":"true")+
            ",\"menus\":5,\"buttons\":9,\"example_projects\":"+std::to_string(app.exampleFiles.size())+
            ",\"views\":"+std::to_string(nviews)+",\"ray_launches\":"+std::to_string(status.ray_calls)+
            ",\"analysis_launches\":"+std::to_string(status.analysis_calls)+",\"locked\":"+std::to_string(status.locked)+"}\n");return 0;
    }
    ShowWindow(w,show);UpdateWindow(w);
    if(!path.empty())app.open(path,args);
    MSG msg{};int status;
    while((status=GetMessageW(&msg,nullptr,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    return status<0?1:int(msg.wParam);
}
} // namespace nxview
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,wchar_t*,int show){
    bool quiet=false;
    try{return nxview::launchApp(instance,show,quiet);}
    catch(const std::exception& e){
        if(quiet)nxview::report(std::string(e.what())+"\n",STD_ERROR_HANDLE);
        else MessageBoxW(nullptr,nxview::widen(e.what()).c_str(),L"AcceleradRT",MB_ICONERROR);
        return 2;
    }
}
