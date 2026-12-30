#pragma once
// Open Seas. A chart, a port sheet and a compass bezel are the only inputs.
// All decoding and typography are prepared on the caller's rendering thread.
// draw() uses the elapsed animation clock, independent of the game simulation.
#ifndef NOMINMAX
#define NOMINMAX
#define SEA_INTRO_RESTORE_NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <utility>
#include <cstddef>

#ifdef min
#pragma push_macro("min")
#undef min
#define SEA_INTRO_RESTORE_MIN
#endif
#ifdef max
#pragma push_macro("max")
#undef max
#define SEA_INTRO_RESTORE_MAX
#endif

namespace sea_intro {
namespace ink {
using Pixel=uint32_t;
constexpr int W=1280,H=720;
constexpr float tau=6.28318530718f;
constexpr Pixel ivory=0xfff0bc,gold=0xf5c15d,ochre=0xc4822d,shadow=0x05101e,opal=0x62e6dc;
inline float unit(float x){return std::clamp(x,0.f,1.f);}
inline float ease(float a,float b,float t){const float p=unit((t-a)/(b-a));return p*p*(3.f-2.f*p);}
inline float quint(float t){t=unit(t);return t*t*t*(t*(6*t-15)+10);}
inline float lerp(float a,float b,float f){return a+(b-a)*f;}
inline int opacity(float f){return int(unit(f)*256.f+.5f);}
inline Pixel weighted(Pixel x,Pixel y,unsigned a,unsigned b) {
    constexpr Pixel m=0x00ff00ff;
    return (((x&m)*a+(y&m)*b)>>8&m) | ((((x>>8)&m)*a+((y>>8)&m)*b)&0xff00ff00);
}
inline Pixel mix(Pixel x,Pixel y,unsigned t){return weighted(x,y,256-t,t);}
inline Pixel tint(Pixel p,float strength){return mix(0,p,opacity(strength));}
struct Pt {
    float x=0,y=0;
    Pt operator+(Pt b)const{return {x+b.x,y+b.y};}
    Pt operator-(Pt b)const{return {x-b.x,y-b.y};}
    Pt operator*(float s)const{return {x*s,y*s};}
};
inline float dot(Pt a,Pt b){return a.x*b.x+a.y*b.y;}
inline float cross(Pt a,Pt b){return a.x*b.y-a.y*b.x;}
inline float len(Pt a){return std::sqrt(dot(a,a));}
inline Pt polar(float angle,float radius){return {std::sin(angle)*radius,-std::cos(angle)*radius};}
inline Pt bezier(Pt a,Pt b,Pt c,Pt d,float u){
    const float v=1-u;
    return a*(v*v*v)+b*(3*u*v*v)+c*(3*u*u*v)+d*(u*u*u);
}
struct Image {
    int w=0,h=0;
    std::vector<Pixel> pixels;
    void size(int x,int y){w=x;h=y;pixels.resize(size_t(w)*h);}
    Pixel* row(int y){return pixels.data()+size_t(y)*w;}
    const Pixel* row(int y)const{return pixels.data()+size_t(y)*w;}
    Pixel sample(float x,float y)const {
        int i=int(x),j=int(y),u=int((x-i)*256.f),v=int((y-j)*256.f);
        const auto* a=row(j)+i;
        return mix(mix(a[0],a[1],u),mix(a[w],a[w+1],u),v);
    }
    void crop(const Image& src,int x,int y,int width,int height) {
        size(width,height);
        for(int j=0;j<h;++j)std::memcpy(row(j),src.row(y+j)+x,w*sizeof(Pixel));
    }
};

// Load only system DLLs. No dependency on an import library for GDI+ or OLE.
struct Png {
    HMODULE plus=LoadLibraryExW(L"gdiplus.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE memory=LoadLibraryExW(L"shlwapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    struct Startup { UINT32 version=1;void* debug=nullptr;BOOL background=0;BOOL codecs=1; };
    struct Rect { int x,y,w,h; };
    struct Bits { UINT width,height;INT stride,format;void* data;UINT_PTR reserved; };
    template<typename T> static T proc(HMODULE dll,const char* name){
        if(!dll)return nullptr;
        auto raw=GetProcAddress(dll,name);
        T fn=nullptr;std::memcpy(&fn,&raw,sizeof(fn));return fn;
    }
    using Start=INT (WINAPI*)(ULONG_PTR*,const Startup*,void*);
    using End=void (WINAPI*)(ULONG_PTR);
    using Stream=IStream* (WINAPI*)(const BYTE*,UINT);
    using Load=INT (WINAPI*)(IStream*,void**);
    using Dim=INT (WINAPI*)(void*,UINT*);
    using Lock=INT (WINAPI*)(void*,const Rect*,UINT,INT,Bits*);
    using Unlock=INT (WINAPI*)(void*,Bits*);
    using Free=INT (WINAPI*)(void*);
    Start start=proc<Start>(plus,"GdiplusStartup");
    End stop=proc<End>(plus,"GdiplusShutdown");
    Stream stream=proc<Stream>(memory,"SHCreateMemStream");
    Load load=proc<Load>(plus,"GdipCreateBitmapFromStream");
    Dim width=proc<Dim>(plus,"GdipGetImageWidth");
    Dim height=proc<Dim>(plus,"GdipGetImageHeight");
    Lock lock=proc<Lock>(plus,"GdipBitmapLockBits");
    Unlock unlock=proc<Unlock>(plus,"GdipBitmapUnlockBits");
    Free release=proc<Free>(plus,"GdipDisposeImage");
    ULONG_PTR token=0;
    Png() {
        Startup s;
        if(start&&stop&&stream&&load&&width&&height&&lock&&unlock&&release) {
            if(start(&token,&s,nullptr)!=0)token=0;
        }
    }
    Png(const Png&)=delete;
    Png& operator=(const Png&)=delete;
    ~Png(){
        if(token)stop(token);
        if(plus)FreeLibrary(plus);
        if(memory)FreeLibrary(memory);
    }
    bool decode(const std::vector<uint8_t>& data,Image& out,int w,int h)const {
        static constexpr uint8_t magic[]={137,80,78,71,13,10,26,10};
        auto be32=[&](size_t k){return uint32_t(data[k])<<24|uint32_t(data[k+1])<<16|uint32_t(data[k+2])<<8|data[k+3];};
        if(!token||data.size()<33||data.size()>4*1024*1024||std::memcmp(data.data(),magic,8)||
           be32(16)!=uint32_t(w)||be32(20)!=uint32_t(h))return false;
        out.size(w,h);
        auto* s=stream(data.data(),UINT(data.size()));
        if(!s)return false;
        void* image=nullptr;
        bool ok=false;
        if(!load(s,&image)&&image) {
            UINT x=0,y=0;
            Rect area{0,0,w,h};Bits b{};
            // PixelFormat32bppPARGB. Transparent texels do not tint filtered edges.
            if(!width(image,&x)&&!height(image,&y)&&x==UINT(w)&&y==UINT(h)&&
               !lock(image,&area,1,0x000e200b,&b)){
                if(b.data&&b.width==x&&b.height==y&&std::abs(b.stride)>=w*4) {
                    for(int i=0;i<h;++i)
                        std::memcpy(out.row(i),static_cast<BYTE*>(b.data)+ptrdiff_t(i)*b.stride,w*4);
                    ok=true;
                }
                unlock(image,&b);
            }
            release(image);
        }
        s->Release();
        return ok;
    }
};

inline BITMAPINFO dib(int w,int h) {
    BITMAPINFO b{};auto& m=b.bmiHeader;
    m.biSize=sizeof(m);m.biWidth=w;m.biHeight=-h;
    m.biPlanes=1;m.biBitCount=32;m.biCompression=BI_RGB;
    return b;
}

struct Canvas:Image {
    void point(int x,int y,Pixel c,float a) {
        if(unsigned(x)<unsigned(w)&&unsigned(y)<unsigned(h)&&a>0) {
            auto& d=row(y)[x];d=mix(d,c,opacity(a));
        }
    }
    void disc(Pt center,float r,Pixel c,float alpha=1,float ring=0,bool halo=false) {
        if(r<=0||alpha<=0)return;
        const float k=1/(r*r);
        const float outer=r+.5f;
        const float inner=std::max(0.f,r-ring-.5f);
        const int strength=opacity(alpha);
        const int y0=std::max(0,int(center.y-outer)),y1=std::min(h-1,int(center.y+outer));
        for(int j=y0;j<=y1;++j) {
            auto* d=row(j);const float dy=j+.5f-center.y;
            float dx=std::sqrt(std::max(0.f,outer*outer-dy*dy));
            int x0=std::max(0,int(center.x-dx)),x1=std::min(w-1,int(center.x+dx));
            if(x1<x0)continue;
            if(halo){
                float sy=1-dy*dy*k;
                for(int i=x0;i<=x1;++i){
                    float off=i+.5f-center.x;
                    float a=sy-off*off*k;
                    if(a>.01f)d[i]=mix(d[i],c,unsigned(a*a*a*strength+.5f));
                }
                continue;
            }
            // Only anti-alias the rim pixels. In particular a 1px ring
            // never needs to touch the disk enclosed by it.
            float in=std::sqrt(std::max(0.f,inner*inner-dy*dy));
            int left=std::clamp(int(center.x-in+.5f),x0,x1+1);
            int right=std::clamp(int(center.x+in-.5f)+1,left,x1+1);
            if(in<1){left=right=x1+1;}
            auto rim=[&](int i){
                float off=i+.5f-center.x;
                float f=r-std::sqrt(off*off+dy*dy);
                float a=unit(f+.5f)*(ring>0?unit(ring-f+.5f):1.f);
                d[i]=mix(d[i],c,unsigned(a*strength+.5f));
            };
            for(int i=x0;i<left;++i)rim(i);
            if(ring<=0){
                if(strength==256)std::fill(d+left,d+right,c);
                else for(int i=left;i<right;++i)d[i]=mix(d[i],c,strength);
            }
            for(int i=right;i<=x1;++i)rim(i);
        }
    }
    void glow(Pt p,float r,Pixel c,float a){disc(p,r,c,a,0,true);}
    void line(Pt a,Pt b,float width,Pixel c,float alpha=1) {
        if(alpha<=0||width<=0)return;
        const Pt v=b-a;
        const float dd=std::max(.0001f,dot(v,v)),r=width*.5f+.5f;
        const int x0=std::max(0,int(std::min(a.x,b.x)-r)),x1=std::min(w-1,int(std::max(a.x,b.x)+r));
        const int y0=std::max(0,int(std::min(a.y,b.y)-r)),y1=std::min(h-1,int(std::max(a.y,b.y)+r));
        for(int j=y0;j<=y1;++j) {
            auto* d=row(j);
            int lo=x0,hi=x1;
            if(std::abs(v.y)>1.f){
                float u=a.x+v.x*unit((j+.5f-a.y-r)/v.y);
                float z=a.x+v.x*unit((j+.5f-a.y+r)/v.y);
                lo=std::max(x0,int(std::min(u,z)-r));
                hi=std::min(x1,int(std::max(u,z)+r));
            }
            for(int i=lo;i<=hi;++i) {
                Pt q=Pt{i+.5f,j+.5f}-a;
                q=q-v*unit(dot(q,v)/dd);
                float dist=dot(q,q);
                if(dist<r*r)d[i]=mix(d[i],c,opacity(alpha*unit(r-std::sqrt(dist))));
            }
        }
    }
    void tri(Pt a,Pt b,Pt c,Pixel color,float alpha=1){
        if(alpha<=0)return;
        float orient=cross(b-a,c-a);
        if(std::abs(orient)<.01f)return;
        if(orient<0)std::swap(b,c);
        Pt ab=(b-a)*(1/len(b-a)),bc=(c-b)*(1/len(c-b)),ca=(a-c)*(1/len(a-c));
        int x0=std::max(0,int(std::min({a.x,b.x,c.x})-1)),x1=std::min(w-1,int(std::max({a.x,b.x,c.x})+1));
        int y0=std::max(0,int(std::min({a.y,b.y,c.y})-1)),y1=std::min(h-1,int(std::max({a.y,b.y,c.y})+1));
        for(int y=y0;y<=y1;++y) {
            auto* d=row(y);
            for(int x=x0;x<=x1;++x) {
                Pt q{x+.5f,y+.5f};
                float f=std::min({cross(ab,q-a),cross(bc,q-b),cross(ca,q-c)})+.5f;
                if(f>0)d[x]=mix(d[x],color,opacity(alpha*unit(f)));
            }
        }
    }
    void sprite(const Image& s,Pt p,float width,float angle=0,float fade=1,bool shade=false){
        unsigned strength=opacity(fade);
        if(!strength||width<1)return;
        float c=std::cos(angle),sn=std::sin(angle),k=s.w/width;
        int radius=int(std::max(s.w,s.h)*(.5f/k)*(std::abs(c)+std::abs(sn))+2.f);
        int left=std::max(0,int(p.x)-radius),right=std::min(w,int(p.x)+radius+1);
        int top=std::max(0,int(p.y)-radius),bottom=std::min(h,int(p.y)+radius+1);
        for(int y=top;y<bottom;++y) {
            auto* d=row(y);
            float ry=(y+.5f-p.y)*k,rx=(left+.5f-p.x)*k;
            float u=s.w*.5f+rx*c+ry*sn-.5f,v=s.h*.5f-rx*sn+ry*c-.5f;
            for(int x=left;x<right;++x,u+=k*c,v-=k*sn) {
                if(u<0||u>=s.w-1||v<0||v>=s.h-1)continue;
                Pixel rgba=s.sample(u,v);
                unsigned a=((rgba>>24)*strength+127)/255;
                if(a)d[x]=weighted(d[x],rgba&0xffffff,256-a,shade?0:strength);
            }
        }
    }
    void sparkle(Pt p,float radius,float strength,Pixel c=ivory) {
        if(strength<.008f)return;
        float r=radius*(.37f+.63f*strength);
        glow(p,r*1.9f,c,.33f*strength);
        for(int i=0;i<4;++i){
            Pt tip=p+polar(i*tau/4+.13f,r*(i%2?.74f:1));
            Pt base=polar(i*tau/4+.13f+tau/4,.14f*r);
            tri(tip,p+base,p-base,c,strength);
        }
        disc(p,r*.14f,0xfffcf0,strength);
    }
};

// Render a high-resolution title mask once, then add a cast shadow, brass
// bevel and a travelling glint at the actual destination resolution.
inline bool letters(Image& mask){
    constexpr int sw=2560,sh=384;
    auto b=dib(sw,sh);void* pixels=nullptr;
    auto dc=CreateCompatibleDC(nullptr);
    if(!dc)return false;
    auto bm=CreateDIBSection(dc,&b,DIB_RGB_COLORS,&pixels,nullptr,0);
    if(!bm||!pixels){if(bm)DeleteObject(bm);DeleteDC(dc);return false;}
    auto old=SelectObject(dc,bm);
    std::memset(pixels,0,sw*sh*4);
    SetBkMode(dc,1); // TRANSPARENT is undefined by some game headers.
    SetTextColor(dc,RGB(255,255,255));
    SetTextAlign(dc,TA_BASELINE|TA_LEFT);
    auto font=[](int height){
        return CreateFontW(-height,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                           OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,
                           FF_ROMAN|VARIABLE_PITCH,L"Georgia");
    };
    HFONT large=font(296),smallType=font(250);
    const wchar_t* text=L"OPEN SEAS";
    if(large&&smallType){
        auto prev=SelectObject(dc,large);
        int x=36;
        for(int i=0;text[i];++i){
            if(text[i]==' '){x+=81;continue;}
            SelectObject(dc,i==0||i==5?large:smallType);
            SIZE extent{};
            GetTextExtentPoint32W(dc,text+i,1,&extent);
            TextOutW(dc,x,298,text+i,1);
            x+=extent.cx+10;
        }
        SelectObject(dc,prev);
    }
    GdiFlush();
    auto* ink=static_cast<Pixel*>(pixels);
    int left=sw,right=0,top=sh,bottom=0;
    for(int y=0;y<sh;++y)for(int x=0;x<sw;++x)if(ink[y*sw+x]&255){
        left=std::min(left,x);right=std::max(right,x);
        top=std::min(top,y);bottom=std::max(bottom,y);
    }
    bool ok=right>left&&bottom>top&&right<sw-1;
    if(ok){
        constexpr int width=535,margin=10;
        const int height=std::clamp(int(width*float(bottom-top+1)/(right-left+1)*1.12f),64,85);
        mask.size(width+2*margin,height+2*margin);
        std::fill(mask.pixels.begin(),mask.pixels.end(),0);
        for(int y=0;y<height;++y)for(int x=0;x<width;++x){
            unsigned total=0;
            for(int j=0;j<4;++j)for(int i=0;i<4;++i){
                int sx=left+int((x*4+i+.5f)*(right-left+1)/(4*width));
                int sy=top+int((y*4+j+.5f)*(bottom-top+1)/(4*height));
                total+=ink[sy*sw+sx]&255;
            }
            mask.row(y+margin)[x+margin]=(total+8)/16;
        }
    }
    SelectObject(dc,old);DeleteObject(bm);DeleteDC(dc);
    if(large)DeleteObject(large);
    if(smallType)DeleteObject(smallType);
    return ok;
}

// Larger than the display window so the engraved grid can move behind the
// orthogonal foreground planes without exposing the source chart's HUD frame.
inline void paper(Image& result,const Image& source) {
    result.size(W+144,H+92);
    uint32_t rng=173;
    for(int y=0;y<result.h;++y){
        float v=(y+.5f)/result.h;
        float gradient=1-.34f*std::abs(v*2-1);
        for(int x=0;x<result.w;++x){
            float u=(x+.5f)/result.w;
            Pixel texel=source.sample(16+594*u,74+333*v)&0xffffff;
            const float edge=unit(1.46f-1.24f*((u-.5f)*(u-.5f)*3.1f+(v-.5f)*(v-.5f)*2.65f));
            const float coast=unit(1.f-((u-.754f)*(u-.754f)*5.3f+(v-.33f)*(v-.33f)*4.7f));
            auto c=mix(0x051523,texel,opacity(.38f+.52f*gradient));
            c=mix(c,0x236779,opacity(coast*.34f));
            c=mix(0x020b17,c,opacity(.36f+.64f*edge));
            rng=rng*1664525u+1013904223u;
            c=mix(c,0x90b9aa,(rng>>29));
            result.row(y)[x]=c;
        }
    }
}

struct Passage {
    static constexpr int count=251;
    Pt points[count]{};
    float fraction[count]{};
    Passage(){
        constexpr Pt key[10]={{817,546},{889,580},{1082,571},{1085,497},
                              {1088,414},{835,467},{844,377},
                              {850,313},{970,337},{1039,276}};
        float length=0;
        for(int i=0;i<count;++i){
            float t=3.f*i/(count-1);
            int k=std::min(2,int(t));
            const Pt* p=key+3*k;
            points[i]=bezier(p[0],p[1],p[2],p[3],t-k);
            if(i)length+=len(points[i]-points[i-1]);
            fraction[i]=length;
        }
        for(auto& f:fraction)f/=length;
    }
    Pt at(float t)const {
        auto i=std::lower_bound(fraction+1,fraction+count,unit(t))-fraction;
        i=std::min<ptrdiff_t>(count-1,i);
        return points[i-1]+(points[i]-points[i-1])*unit((t-fraction[i-1])/(fraction[i]-fraction[i-1]));
    }
};
} // namespace ink

struct FrameArt {
    bool init(const std::vector<uint8_t>& chart,const std::vector<uint8_t>& ports,const std::vector<uint8_t>& mini) {
        ready=false;
        try {
            ink::Png png;ink::Image sheet,source;
            if(!png.decode(chart,source,924,480)||!png.decode(ports,sheet,600,400)||
               !png.decode(mini,bezel,448,448))return false;
            origin.crop(sheet,0,0,200,200);
            venice.crop(sheet,200,0,200,200);
            ink::paper(background,source);
            if(!ink::letters(title))return false;
            frame.size(ink::W,ink::H);
            ready=true;
        }catch(...){return false;}
        return true;
    }

    void draw(HDC target,int width,int height,double seconds){
        if(!target||width<=0||height<=0)return;
        if(!ready){PatBlt(target,0,0,width,height,BLACKNESS);return;}
        float t=std::isfinite(seconds)?float(std::clamp(seconds,0.,86400.)):0.f;
        scene(t);
        int w=width,h=height;
        if(double(width)*9>double(height)*16)w=int(double(height)*16/9);
        else h=int(double(width)*9/16);
        w=std::max(1,w);h=std::max(1,h);
        int x=(width-w)/2,y=(height-h)/2;
        if(width>w) {
            PatBlt(target,0,0,x,height,BLACKNESS);
            PatBlt(target,x+w,0,width-x-w,height,BLACKNESS);
        }
        if(height>h) {
            PatBlt(target,0,0,width,y,BLACKNESS);
            PatBlt(target,0,y+h,width,height-y-h,BLACKNESS);
        }
        auto b=ink::dib(frame.w,frame.h);
        if(w==frame.w&&h==frame.h){
            SetDIBitsToDevice(target,x,y,w,h,0,0,0,h,frame.pixels.data(),&b,DIB_RGB_COLORS);
            return;
        }
        int prev=SetStretchBltMode(target,HALFTONE);
        POINT oldOrigin{};SetBrushOrgEx(target,0,0,&oldOrigin);
        StretchDIBits(target,x,y,w,h,0,0,frame.w,frame.h,frame.pixels.data(),&b,DIB_RGB_COLORS,SRCCOPY);
        SetBrushOrgEx(target,oldOrigin.x,oldOrigin.y,nullptr);
        if(prev)SetStretchBltMode(target,prev);
    }

private:
    bool ready=false;
    ink::Canvas frame;
    ink::Image background,bezel,origin,venice,title;
    ink::Passage path;

    void compass(ink::Pt center,float r,float t){
        using namespace ink;
        float arrive=ease(.03f,2.1f,t);
        float drift=std::sin(t*.72f);
        float bearing=1.14f+2.55f*std::exp(-.90f*t)*std::cos(2.94f*t)+.019f*drift;
        float chartTurn=.32f*(1-arrive)+.01f*drift;
        frame.glow(center,r*1.6f,0x33a0a9,.22f);
        frame.disc(center+Pt{1,15},r*1.006f,shadow,.31f);
        frame.disc(center+Pt{2,9},r*.981f,shadow,.74f);
        frame.disc(center,r*1.166f,0x71b3ae,.24f,1);
        frame.disc(center,r*1.122f,0xb5c6a9,.45f,1);
        for(int i=0;i<120;++i){
            float a=i*tau/120+chartTurn;
            bool major=i%5==0;
            frame.line(center+polar(a,r*1.032f),center+polar(a,r*(major?1.105f:1.067f)),
                       major?1.55f:.8f,major?gold:0x9be1cf,major?.52f:.32f);
        }
        frame.sprite(bezel,center,r*2.f,chartTurn);
        frame.disc(center,r*.721f,0x7d9e8f,.55f,1.3f);
        frame.disc(center,r*.64f,0x73bcad,.3f,1.f);
        for(int i=0;i<72;++i){
            float a=i*tau/72-chartTurn*.62f;
            frame.line(center+polar(a,r*(i%3?.678f:.634f)),center+polar(a,r*.704f),
                       i%3?1.f:1.75f,i%3?0x84b9aa:gold,i%3?.42f:.77f);
        }
        for(int i=0;i<16;++i){
            float a=i*tau/16-chartTurn*.62f;
            bool longPoint=i%4==0;
            float radius=i%2?.385f:longPoint?.62f:.50f;
            Pt l=center+polar(a-.53f,r*.235f);
            Pt q=center+polar(a+.53f,r*.235f);
            Pt end=center+polar(a,r*radius);
            frame.tri(center,l,end,i%2?0x286a71:0x4c9a9b);
            frame.tri(center,end,q,i%2?0x133d49:0x174954);
            if(i%2==0){
                frame.line(l,end,1.2f,0x99d9c8,.72f);
                frame.line(q,end,1.f,0x9ac4b2,.47f);
            }
        }
        frame.disc(center,r*.27f,0xb99353,.93f,1.7f);
        frame.disc(center,r*.25f,0x153844);
        frame.disc(center,r*.20f,0x9bb7a7,.5f,1.f);
        for(int i=0;i<2;++i){
            float a=bearing+i*tau/2;
            Pt end=center+polar(a,r*.779f);
            Pt l=center+polar(a-tau/4,r*.114f);
            Pt q=center+polar(a+tau/4,r*.114f);
            Pt sh{3.5f,6.f};
            frame.tri(l+sh,q+sh,end+sh,shadow,.77f);
            frame.tri(l,q,end,0x5d331c);
            frame.tri(center,l,end,i?0xf9e4aa:0xff7c42);
            frame.tri(center,end,q,i?0xb27535:0xb02f1d);
            frame.line(l,end,2.f,0xffdb7a);
            frame.line(q,end,1.6f,0xcd8934);
            frame.line(center,end,1.35f,i?0xfff0cf:0xffc674);
        }
        float scale=r/190.f;
        frame.disc(center+Pt{1,3},25*scale,shadow,.85f);
        for(auto layer:{std::pair<float,Pixel>{24.f,0x664017},{22.f,0xf2bc59},{19.f,0x9b6224},
                        {17.f,0xffdf8a},{14.f,0x102733},{12.f,0x0b585e},{9.f,0x17888b}})
            frame.disc(center,layer.first*scale,layer.second);
        frame.glow(center+Pt{-3,-5},11*scale,0x9affef,.84f);
        frame.disc(center+Pt{-3,-5},2.4f,0xe9fff4);
        frame.sparkle(center+polar(bearing,r*.77f),15,.32f+.6f*std::pow(std::max(0.f,std::sin(3*t)),4.f));
        frame.sparkle(center+polar(5.47f+chartTurn,r*.951f),19,std::pow(std::max(0.f,std::cos(3*t-1)),10.f));
    }

    void inscription(float t){
        using namespace ink;
        float alpha=ease(.82f,1.87f,t);
        if(alpha<=0)return;
        int x0=341-title.w/2,y0=563-title.h/2+int(21*(1-alpha));
        float sweep=lerp(-160.f,720.f,ease(1.48f,3.54f,t));
        auto cover=[&](int x,int y){return title.row(y)[x]*(1.f/255.f);};
        for(int y=3;y<title.h-3;++y)for(int x=3;x<title.w-3;++x) {
            float mask=cover(x,y);
            if(mask<=0)continue;
            for(int j=0;j<8;++j)
                frame.point(x0+x,y0+y+2+j,j<5?0x844421:0x06131c,alpha*mask*(j<5?1.f:.44f));
        }
        for(int y=3;y<title.h-3;++y)for(int x=3;x<title.w-3;++x) {
            float m=cover(x,y);
            if(m<=0)continue;
            float a=float(y)/title.h;
            Pixel c=a<.49f?mix(0xfff1b1,0xffda73,opacity(a*2)):
                           mix(0xda8e31,0xffce68,opacity((a-.49f)*1.94f));
            float bevel=(cover(x+1,y+2)-cover(x-1,y-2))*.9f;
            c=bevel>0?mix(c,0xfff6d4,opacity(bevel)):mix(c,0x97501a,opacity(-bevel));
            float spark=unit(1-std::abs(x+y*.36f-sweep)/68);
            c=mix(c,0xfffbdf,opacity(.76f*spark*spark));
            frame.point(x0+x,y0+y,c,m*alpha);
        }
        float flourish=ease(1.27f,2.6f,t);
        for(float side:{-1.f,1.f}){
            frame.line({341.f+side*22.f,632.f},{341.f+side*(22.f+172.f*flourish),632.f},1.6f,gold,.78f*flourish);
            frame.line({341.f+side*34.f,637.f},{341.f+side*(34.f+75.f*flourish),637.f},.8f,ivory,.40f*flourish);
            frame.disc({341.f+side*(22.f+172.f*flourish),632.f},2.3f,gold,flourish);
        }
        frame.sparkle({341,632},14,flourish,gold);
    }

    void sailing(ink::Pt offset,float t){
        using namespace ink;
        float progress=quint((t-1.42f)/4.09f);
        float cast=ease(.45f,1.52f,t);
        float port=ease(2.94f,4.76f,t);
        float arrived=ease(4.95f,5.48f,t);
        float settle=ease(5.71f,6.8f,t);
        Pt start=Pt{749,536}+offset;
        Pt stop=Pt{1036,193}+offset;
        // A circular sounding ripples under each miniature. The islands and
        // their shadows rise from the same world location as the chart line.
        auto ripple=[&](Pt center,float strength,float phase,float size){
            for(int j=0;j<3;++j) {
                float p=std::fmod(phase+j/3.f,1.f);
                float r=size*(.81f+p*.49f);
                float a=std::sin(p*tau*.5f)*strength;
                Pt previous{};
                for(int k=0;k<=64;++k){
                    float angle=k*tau/64;
                    Pt q=center+Pt{r*std::cos(angle),.34f*r*std::sin(angle)};
                    if(k)frame.line(previous,q,1.45f,0x68e4d8,.47f*a);
                    previous=q;
                }
            }
        };
        ripple(start+Pt{0,47},cast,t*.26f,107);
        ripple(stop+Pt{0,69},port,t*.21f,141);
        frame.glow(stop+Pt{0,32},245,0x5ab1a9,.21f*port);
        frame.glow(start,156,0x4ab4aa,.17f*cast);
        const Pt head=path.at(progress)+offset;
        if(progress>.001f){
            for(int pass=0;pass<3;++pass) {
                for(int j=0;j<36;++j) {
                    const float u=j/36.f;
                    if(u>=progress)break;
                    const float end=std::min(progress,u+.0162f);
                    float strength=.93f-.18f*settle;
                    if(pass==1)strength*=.82f;
                    if(pass==2)strength*=.85f;
                    Pt delta=offset+Pt{0,pass==0?2.f:0.f};
                    Pixel c=pass==0?shadow:pass==1?0xe5963b:0xffe6a3;
                    float thickness=pass==0?6.6f:pass==1?5.f:2.9f;
                    frame.line(path.at(u)+delta,path.at(end)+delta,thickness,c,strength);
                }
            }
            for(float q:{.336f,.655f}) {
                float a=ease(q,q+.05f,progress);
                Pt p=path.at(q)+offset;
                frame.disc(p,7.f,shadow,a);
                frame.disc(p,5.8f,gold,a);
                frame.disc(p,3.8f,0x15656e,a);
                frame.sparkle(p,11,unit(1-std::abs(progress-q)/.075f));
            }
        }
        // Separate layers for cast shadow and ink. The miniature has no
        // idle camera drift independent of the destination once moored.
        Pt from=start+Pt{0,28*(1-cast)};
        float fw=190*(.8f+.2f*cast);
        frame.sprite(origin,from+Pt{4,9},fw,0,.68f*cast,true);
        frame.sprite(origin,from,fw,0,.97f*cast);
        Pt island=stop+Pt{0,(1-port)*32};
        float sw=266*(.81f+.19f*port);
        float distant=.15f*ease(.5f,1.85f,t)*(1-port);
        frame.sprite(venice,island+Pt{4,13},sw,0,.61f*port+distant,true);
        frame.sprite(venice,island,sw,0,port+distant);
        float pulse=std::sin(arrived*tau*.5f);
        frame.glow(stop+Pt{7,-49},184,0xffcb70,pulse*.31f);
        frame.sparkle(stop+Pt{19,-101},20,port*(.16f+.84f*std::pow(std::max(.0f,std::sin(2.6f*t+.76f)),6.f)));
        for(int i=0;i<5;++i){
            Pt site=i<2?from+Pt{29.f*i-33.f,59.f}:island+Pt{44.f*(i-3),83.f};
            frame.sparkle(site,9,(i<2?cast:port)*std::pow(std::max(0.f,std::cos(3.47f*t+1.93f*i)),12.f),0xf1ffed);
        }

        // A tiny paper-gold sloop advances in arc-length space. The mast
        // rocks on its own pivot while the wake follows the previous course.
        float boat=ease(1.48f,1.92f,t)*(1-ease(5.14f,5.78f,t));
        if(boat>0) {
            for(int j=1;j<=6;++j) {
                Pt wake=path.at(progress-j*.006f)+offset;
                frame.glow(wake,15.f-j,0xf5c15d,boat*.09f);
            }
            frame.glow(head,45,gold,.46f*boat);
            Pt hull=head+Pt{0,1.4f*std::sin(5*t)};
            const float heel=std::sin(t*3.7f)*.085f-.08f;
            auto local=[&](float x,float y){return hull+Pt{x*std::cos(heel)-y*std::sin(heel),x*std::sin(heel)+y*std::cos(heel)};};
            frame.line(local(-4,-38),local(-4,2),3.7f,shadow,boat);
            frame.line(local(-4,-38),local(-4,2),1.7f,ivory,boat);
            frame.tri(local(-3,-38),local(12,-36),local(-3,-32),0xef8245,boat);
            frame.tri(local(-1,-33),local(-1,-6),local(21,-6),0x703419,boat);
            frame.tri(local(0,-32),local(0,-8),local(19,-8),ivory,boat);
            frame.tri(local(-7,-27),local(-7,-8),local(-21,-8),gold,boat);
            frame.tri(local(-25,-5),local(25,-5),local(-13,6),0x592c27,boat);
            frame.tri(local(-13,6),local(25,-5),local(14,6),0x733923,boat);
            frame.line(local(-21,-3),local(21,-3),3.5f,gold,boat);
            frame.line(local(-12,3),local(12,3),2.f,ivory,boat);
            frame.sparkle(head+Pt{17,-6},12,boat*.92f);
        }
        frame.sparkle(stop+Pt{-1,83},37,arrived*(1-settle));
    }

    void scene(float t){
        using namespace ink;
        float pull=1-std::pow(1-unit(t/2.42f),3.f);
        float end=ease(5.62f,6.8f,t);
        float pan=quint(t/6.62f);
        int x0=int(21+91*pan+11*std::sin(t*.19f)),y0=int(68-40*pan+6*std::cos(t*.18f));
        for(int y=0;y<H;++y)
            std::memcpy(frame.row(y),background.row(y+y0)+x0,W*sizeof(Pixel));
        Pt offset{48.f*(1-pull)+15.f*(1-pan)+2.4f*std::sin(t*.25f),-20*(1-pan)+2.f*std::cos(t*.34f)};
        // Hairline rhumb lines and pinpricks of light are behind the voyage.
        Pt star=Pt{1051,224}+offset;
        for(int i=0;i<24;++i) {
            float a=tau*i/24;
            frame.line(star+polar(a,153),star+polar(a,540),.82f,0x84b9b1,.12f);
        }
        for(float r:{167.f,181.f,276.f})
            frame.disc(star,r,0x92bda9,.15f,1);
        for(unsigned i=1;i<76;++i) {
            Pt p{float((137*i+13*i*i)%1344)-32.f,float((293*i+17*i*i)%769)-24.f};
            p=p+offset*.53f;
            float a=std::pow(std::max(0.f,std::sin(t*(.72f+.093f*(i%9))+i*1.72f)),6.f);
            frame.disc(p,i%4?.95f:1.55f,i%3?0x71dece:ivory,.13f+.54f*a);
            if(i%11==0)frame.sparkle(p,7.f,.66f*a);
        }
        sailing(offset,t);
        Pt center{341.f+128.f*(1-pull)+2.f*std::sin(t*.23f),283.f+56.f*(1-pull)+1.4f*std::cos(t*.47f)};
        compass(center,194.f+105.f*(1-pull),t);
        inscription(t);
        unsigned light=opacity(ease(0,.82f,t)*(1-.105f*end));
        if(light<256)for(auto& p:frame.pixels)p=mix(0,p,light);
    }
};
} // namespace sea_intro
#ifdef SEA_INTRO_RESTORE_NOMINMAX
#undef NOMINMAX
#undef SEA_INTRO_RESTORE_NOMINMAX
#endif
#ifdef SEA_INTRO_RESTORE_MAX
#pragma pop_macro("max")
#undef SEA_INTRO_RESTORE_MAX
#endif
#ifdef SEA_INTRO_RESTORE_MIN
#pragma pop_macro("min")
#undef SEA_INTRO_RESTORE_MIN
#endif
