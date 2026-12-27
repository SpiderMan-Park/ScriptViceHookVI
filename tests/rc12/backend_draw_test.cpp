// Standalone mock. Compile as C++20 with Hook/src/engine/draw.cpp.
// No game, DLL, D3D, image files, overlays or hooks are opened here.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "../../src/engine/draw.h"
namespace shvi {
namespace overlay {inline constexpr float kTextScale=.06f;}
#include "../../src/core/vice_backend_draw.inc"
}
namespace bridge=shvi::vice_backend_draw;
namespace draw=shvi::draw;
using C=std::uint32_t;
static std::string order,path;
static std::vector<int> releases,warm;
static std::vector<C> pixels;
static float region[4]{},alpha{},fontSize{};
static int raw=-1,indexSeen=-1,clipDepth=0,faceSeen=-1;
static C lightTint{};
static void drawRect(float,float,float,float,C){order+='r';}
static void drawTextFont(const char*,float,float,float s,C,int,int f){order+='t';fontSize=s;faceSeen=f;}
static float getTextWidthFont(const char*,float s,int f){return s*float(f+1);}
static float getTextHeight(const char*,float s,int f){return s*float(f+2);}
static void drawLine(float,float,float,float,float,C){order+='l';}
static void drawPoly(const float*,int,C){order+='p';}
static void drawGradient(float,float,float,float,C,C,int across,float,float){order+=across?'h':'v';}
static void clipBegin(float,float,float,float){order+='[';++clipDepth;}
static void clipEnd(){order+=']';--clipDepth;}
static int createTexture(const char* file){path=file;return path=="no"?-1:0;}
static int createTextureFromPixels(const C* p,int,int){pixels.push_back(*p);return int(pixels.size());}
static int setTexturePixels(int id,const C* p,int,int){pixels.at(size_t(id-1))=*p;return 1;}
static int getImageInfo(int id,int* w,int* h,int* n,int* ms){
    if(id!=0)return 0;
    *w=1774;*h=887;*n=4;*ms=320;return 1;
}
static void preloadTextures(const int* ids,int n){warm.assign(ids,ids+n);}
static void releaseTexture(int id){releases.push_back(id);}
static void drawImage(int id,float,float,float,float,float opacity){order+='i';raw=id;alpha=opacity;}
static void drawImageFrame(int id,int frame,float,float,float,float,float){order+='f';raw=id;indexSeen=frame;}
static void drawImagePart(int id,float x,float y,float w,float h,float,float,float,float,float){
    order+='a';raw=id;region[0]=x;region[1]=y;region[2]=w;region[3]=h;
}
static void drawImageAdd(int id,float,float,float,float,C tint){order+='+';raw=id;lightTint=tint;}
static FARPROC resolve(const char* name){
    FARPROC address{};
#define LOOKUP(entry) if(!std::strcmp(name,#entry)){auto fn=&entry;std::memcpy(&address,&fn,sizeof fn);return address;}
    LOOKUP(drawRect)LOOKUP(drawTextFont)LOOKUP(getTextWidthFont)LOOKUP(getTextHeight)
    LOOKUP(drawLine)LOOKUP(drawPoly)LOOKUP(drawGradient)LOOKUP(clipBegin)LOOKUP(clipEnd)
    LOOKUP(createTexture)LOOKUP(createTextureFromPixels)LOOKUP(setTexturePixels)
    LOOKUP(getImageInfo)LOOKUP(preloadTextures)LOOKUP(releaseTexture)
    LOOKUP(drawImage)LOOKUP(drawImageFrame)LOOKUP(drawImagePart)LOOKUP(drawImageAdd)
#undef LOOKUP
    return nullptr;
}
#define CHECK(x) do{if(!(x)){std::printf("FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(false)
int main(){
    CHECK(!bridge::bind([](const char* s){return !std::strcmp(s,"drawLine")?nullptr:resolve(s);}));
    CHECK(!bridge::active()&&bridge::bind(&resolve)&&!bridge::bind(&resolve));
    int a{},b{};
    const auto id=bridge::TextureAdd(L"轮盘.png",&a);
    CHECK(id>0&&path=="轮盘.png"&&bridge::TextureAdd(L"轮盘.png",&a)==id);
    const auto other=bridge::TextureAdd(L"轮盘.png",&b);
    CHECK(id!=other&&bridge::TextureExists(other)&&!bridge::TextureAdd(L"no",&a));
    CHECK(!bridge::FreeImage(&b,id));
    bridge::WarmRegisteredImages();
    CHECK(warm.size()==1&&warm[0]==0);
    int w{},h{},n{},ms{};
    CHECK(bridge::ImageSize(id,w,h,&n,&ms)&&w==1774&&h==887&&n==4&&ms==320);
    CHECK(bridge::measure("a",.25f,1)==.75f&&bridge::height("b",.25f,2)==.75f);
    CHECK(!bridge::supportsTint(id,0x441122ff)&&bridge::supportsTint(id,0xffffffff));
    const int items[]={int(id),int(other)};
    bridge::Preload(&a,items,2);
    CHECK(warm.size()==1&&warm[0]==0);
    warm.clear();
    using Kind=draw::Item::Kind;
    auto& list=draw::List();
    list.AddRect(0,0,1,1,0xffffffff);
    list.AddText("a",0,0,.5f,0xffffffff,1,2);
    list.AddImage(id,0,0,.001f,.001f,0xffffff00);
    list.AddImage(id,0,0,1,0,0xffffff80);
    draw::Item i;
    i.texture=id;i.rgba=0xffffffff;i.w=1;i.h=1;
    i.kind=Kind::Line;list.AddShape(i);
    i.kind=Kind::Polygon;i.points={0,0,1,0,1,1};list.AddShape(i);
    i.kind=Kind::Gradient;i.tr=i.rgba;i.bl=i.br=0x111111ff;list.AddShape(i);
    i.kind=Kind::ClipPush;list.AddShape(i);
    i.kind=Kind::ImageAdd;list.AddShape(i);
    i.kind=Kind::Image;i.u0=123.f/1774;i.v0=75.f/887;i.u1=323.f/1774;i.v1=275.f/887;list.AddShape(i);
    i.kind=Kind::ClipPop;list.AddShape(i);list.AddShape(i);
    i.kind=Kind::Image;i.u0=i.v0=0;i.u1=i.v1=1;i.imageFrame=6;list.AddShape(i);
    i.kind=Kind::ImageAdd;i.imageFrame=-1;i.rgba=0x55aaff80;list.AddShape(i);
    i.kind=Kind::MotionBlur;list.AddShape(i);
    i.kind=Kind::ClipPush;list.AddShape(i);
    draw::FinishTick(true);
    bridge::submit();
    CHECK(order=="rtilpv[a]f+[]"&&clipDepth==0);
    CHECK(faceSeen==1&&std::abs(fontSize-.03f)<.0001f&&std::abs(alpha-128.f/255)<.0001f);
    CHECK(warm.size()==1&&warm[0]==0&&raw==0&&indexSeen==6&&lightTint==0x55aaff80);
    CHECK(std::abs(region[0]-123)<.001f&&std::abs(region[1]-75)<.001f);
    CHECK(std::abs(region[2]-200)<.001f&&std::abs(region[3]-200)<.001f);
    CHECK(bridge::lastReport().unsupported==1&&bridge::lastReport().missing==0);
    bridge::TextureFreeOwner(&a);
    CHECK(releases.empty()&&!bridge::TextureExists(id)&&bridge::FreeImage(&b,other));
    CHECK(releases.size()==1&&releases[0]==0);
    C p=0x80ff8040;
    auto mem=bridge::Pixels(&a,0,&p,1,1);
    CHECK(mem&&pixels.at(0)==0x80804020&&!bridge::Pixels(&b,mem,&p,1,1));
    list.AddImage(mem,0,0,1,1,0xff8000ff);
    draw::FinishTick(true);
    bridge::submit();
    CHECK(pixels.size()==2&&pixels[1]==0x80802000&&raw==2);
    p=0xffffffff;
    CHECK(bridge::Pixels(&a,mem,&p,1,1)==mem);
    bridge::submit();
    CHECK(pixels.size()==2&&pixels[1]==0xffff8000);
    bridge::reset();
    CHECK(!bridge::active()&&releases.size()==3&&!bridge::TextureExists(mem));
    const auto saved=order;
    bridge::submit();
    CHECK(order==saved);
    CHECK(bridge::bind(&resolve)&&bridge::TextureAdd(L"new",&a)>mem);
    bridge::submit();
    CHECK(bridge::lastReport().missing==0&&order==saved);
    list.AddRect(0,0,1,1,0xffffffff);
    draw::FinishTick(true);
    bridge::submit();
    CHECK(order==saved+"r");
    draw::FinishTick(false);
    bridge::submit();
    CHECK(order==saved+"r");
    bridge::reset();
    std::puts("PASS backend_draw: bind, ownership, file id zero, UV crop, alpha, fonts, clips, animation, additive, pixels, cold reset");
    return 0;
}
