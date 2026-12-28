#pragma once
#include "viewer_process.hpp"
namespace nxview {
struct File {
    FILE* fp=nullptr;
    File(const fs::path& path,const wchar_t* mode):fp(_wfopen(path.c_str(),mode)){
        if(!fp)throw runtime_error("Cannot open file.");
    }
    File(const File&)=delete;
    ~File(){if(fp)fclose(fp);}
    void finish(){
        FILE *p=fp;fp=nullptr;
        if(fclose(p))throw runtime_error("File write failed.");
    }
};
inline bool parseView(VIEW& view,string s){
    VIEW tmp=view;
    if(!sscanview(&tmp,s.data())||setview(&tmp))return false;
    view=tmp;return true;
}
static VIEW readView(const fs::path& path,VIEW view){
    File file(path,L"rb");
    char line[4096];
    while(fgets(line,sizeof(line),file.fp)&&line[0]!='\r'&&line[0]!='\n')
        if((isview(line)||strstr(line,"-v"))&&parseView(view,line))return view;
    throw runtime_error("No valid VIEW found.");
}
static void writeView(FILE* f,VIEW v){
    fputs("VIEW=",f);fprintview(&v,f);
    if(v.type==VT_ODS)fprintf(f," -vi %.9g",v.ipd);
    fputc('\n',f);
}
static void saveView(const fs::path& path,const VIEW& view){
    File file(path,L"wb");writeView(file.fp,view);file.finish();
}
static void writeHDR(const fs::path& path,Picture& p){
    File file(path,L"wb");
    fprintf(file.fp,"#?RADIANCE\nSOFTWARE= Accelerad Next / AcceleradRT\n");
    writeView(file.fp,p.view);
    fprintf(file.fp,"NX_QUANTITY=%s\nFORMAT=%s\n\n",p.irrad?"irradiance":"radiance",COLRFMT);
    fprtresolu(p.w,p.h,file.fp);
    for(int j=p.h;j--;){
        auto ptr=reinterpret_cast<COLOR*>(p.pixels.data()+p.w*j);
        if(fwritescan(ptr,p.w,file.fp)<0)throw runtime_error("Could not save the RGBE scanline.");
    }
    file.finish();
}
static unique_ptr<Picture> readHDR(const fs::path& path){
    File file(path,L"rb");FILE *f=file.fp;
    auto p=make_unique<Picture>();
    p->view=stdview;setview(&p->view);
    char line[4096];double exposure=1.;bool format=false;
    while(fgets(line,sizeof(line),f)&&line[0]!='\r'&&line[0]!='\n'){
        if(!strncmp(line,"VIEW=",5))parseView(p->view,line);
        if(!strncmp(line,"FORMAT=",7))format=!strncmp(line+7,COLRFMT,strlen(COLRFMT));
        if(isexpos(line))exposure*=exposval(line);
        if(strstr(line,"NX_QUANTITY=irradiance"))p->irrad=true;
    }
    RESOLU dim{};
    if(!format||!fgetsresolu(&dim,f)||dim.xr<=0||dim.yr<=0||dim.xr>32768||dim.yr>32768||
        size_t(dim.xr)*dim.yr>67108864||!std::isfinite(exposure)||exposure<=0)
        throw runtime_error("Expected a valid Radiance RGBE file (up to 64 Mi pixels).");
    p->w=dim.xr;p->h=dim.yr;
    p->pixels.resize(size_t(p->w)*p->h);
    vector<Pixel> row(scanlen(&dim));
    for(int j=0;j<numscans(&dim);++j){
        if(freadscan(reinterpret_cast<COLOR*>(row.data()),int(row.size()),f)<0)
            throw runtime_error("Truncated HDR scanline.");
        for(int i=0;i<int(row.size());i++){
            int x=dim.rt&YMAJOR?i:j,y=dim.rt&YMAJOR?j:i;
            if(dim.rt&XDECR)x=p->w-1-x;
            if(dim.rt&YDECR)y=p->h-1-y;
            for(int c=0;c<3;++c)p->pixels[x+p->w*y][c]=float(row[i][c]/exposure);
        }
    }
    return p;
}
inline double photometric(const Pixel& v){return luminance(v);}
static double autoExposure(const Picture& image){
    double total=0;size_t valid=0;
    for(auto& p:image.pixels){
        double v=bright(p);
        if(v>1.e-8&&std::isfinite(v)){total+=std::log2(v);++valid;}
    }
    return valid?std::clamp(std::log2(.18)-total/valid,-35.,35.):0;
}
inline unsigned palette(double t){
    const double colors[][3]={{9,14,38},{45,64,138},{10,151,175},{132,206,134},{252,212,74},{227,71,35},{255,250,244}};
    t=std::clamp(t,0.,1.)*6.;
    int k=std::min(int(t),5);
    unsigned v=0;
    for(int i=0;i<3;i++)v=(v<<8)|unsigned(colors[k][i]+(colors[k+1][i]-colors[k][i])*(t-k)+.5);
    return v;
}
static vector<unsigned> tone(const Picture& im,int mode,double stops,double gamma,bool soft){
    vector<unsigned> pixels(im.pixels.size());
    double gain=std::exp2(stops);
    for(size_t i=0;i<im.pixels.size();++i){
        const auto& p=im.pixels[i];
        double y=bright(p);
        unsigned rgb=0;
        if(!std::isfinite(y)){pixels[i]=0xff00ff;continue;}
        if(mode==2){
            // Five log decades, labeled in physical units in the UI.
            rgb=y>0?palette(1+std::log10(std::max(1.e-30,y*WHTEFFICACY*gain/10000.))/5.):0;
        }else{
            double g=gain;
            if(soft)g/=1.+std::max(0.,gain*y);
            for(int c=0;c<3;c++){
                double a=mode==1?y:p[c];
                double b=std::pow(std::clamp(g*a,0.,1.),1./gamma);
                rgb=(rgb<<8)|unsigned(255.*b+.5);
            }
        }
        pixels[i]=rgb;
    }
    return pixels;
}
static void combine(Picture& current,const Picture& previous){
    if(current.w!=previous.w||current.h!=previous.h||current.serial!=previous.serial)
        throw runtime_error("Inconsistent frame sizes.");
    double weight=1./(previous.samples+1);
    for(size_t i=0;i<current.pixels.size();i++)for(int c=0;c<3;c++){
        double a=previous.pixels[i][c],b=current.pixels[i][c];
        current.pixels[i][c]=float(a+(b-a)*weight);
    }
    current.samples+=previous.samples;
}
// Set a clear initial view when no -v* option is supplied.
static VIEW initial(const Scene& s,const NxViewInfo& info){
    VIEW v=info.view;
    if(s.explicitView)return v;
    if(!s.views.empty()&&parseView(v,s.views.front().second))return v;
    double scale=info.size;
    if(scale>0&&std::isfinite(scale)){
        v.vp[0]=info.origin[0]+.5*scale;v.vp[1]=info.origin[1]-1.1*scale;v.vp[2]=info.origin[2]+1.23*scale;
        v.vdir[0]=0;v.vdir[1]=1.6;v.vdir[2]=-.73;v.vdist=scale;
        v.horiz=62.;v.vert=50.;setview(&v);
    }
    return v;
}
} // namespace nxview
