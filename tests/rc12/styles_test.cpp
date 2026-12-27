// SPDX-License-Identifier: GPL-3.0-or-later
// Real Windows text layout and CPU raster. No plugin, graphics device or game.
#include <windows.h>
#include <intrin.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <thread>
#include "reference/vicehook-0.35.0/SDK/inc/main.h"
#include "../../src/core/overlay_size.h"
#include "../../src/engine/draw.cpp"
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"styles:%d %s\n",__LINE__,#e);std::exit(1);}}while(false)
namespace shvi{
struct Host {
    bool viceHost{},overlayAvailable{true};
    std::wstring pluginDir;
    struct {bool allowed=true;bool Allowed()const{return allowed;}} guard;
    std::atomic<void*> retiring{};
};
static Host host;
static auto* g=&host;
static std::atomic<bool> g_pluginsRun{true};
static int one{},two{};
static thread_local void* ownerToken=&one;
static thread_local bool dispatch{};
static thread_local int canvasDepth{};
static void* canvasOwner(void*){return ownerToken;}
static HMODULE ModuleOf(const void*){return static_cast<HMODULE>(ownerToken);}
static bool KnownPlugin(HMODULE m){void* p=m;return (p==&one||p==&two) && p!=g->retiring.load();}
static bool CanDispatch(){return dispatch;}
namespace overlay{
struct Status {bool attached=true,disabled{};uint32_t width=1280,height=720,generation=1;};
static Status screen;
static thread_local void (*beforeStatus)(){};
DrawSize GetDrawSize() noexcept {
    if(auto fn=std::exchange(beforeStatus,nullptr))fn();
    return !screen.attached||screen.disabled||!screen.width||!screen.height ? DrawSize{} :
           DrawSize{screen.width,screen.height,screen.generation};
}
struct Image {void* owner;int w,h;std::vector<uint32_t> pixels;};
static std::map<uint32_t,Image> live;
static uint32_t uploads{},frees{};
static bool refuse{};
static uint32_t Pixels(void* owner,uint32_t id,const uint32_t* data,int w,int h){
    CHECK(!id&&owner&&w>0&&h>0&&w<=4096&&h<=4096&&data);
    if(refuse)return 0;
    id=++uploads;
    live.emplace(id,Image{owner,w,h,{data,data+size_t(w)*h}});return id;
}
static bool FreeImage(void* owner,uint32_t id){
    CHECK(live.at(id).owner==owner);live.erase(id);++frees;return true;
}
}
#define SHVIX
#include "../../src/core/vice_layers.inc"
#include "../../src/core/vice_styles.inc"
#undef SHVIX
using Style=vice_styles::Style;
#define FIELD(n) static_assert(offsetof(Style,n)==offsetof(VhTextStyle,n)&& \
    std::is_same_v<decltype(Style::n),decltype(VhTextStyle::n)>)
FIELD(size);FIELD(font);FIELD(textSize);FIELD(rgba);FIELD(rgbaBottom);FIELD(outline);FIELD(outlineRgba);
FIELD(shadowX);FIELD(shadowY);FIELD(shadowBlur);FIELD(shadowRgba);FIELD(tracking);FIELD(noKerning);
FIELD(align);FIELD(fit);FIELD(lineSpacing);
static_assert(sizeof(Style)==sizeof(VhTextStyle)&&alignof(Style)==alignof(VhTextStyle));
static_assert(std::is_same_v<decltype(&drawTextStyled),decltype(&::drawTextStyled)>);
static_assert(std::is_same_v<decltype(&shviViceCreateFont),decltype(&::createFont)>);
static_assert(std::is_same_v<decltype(&shviViceDrawText),decltype(&::drawText)>);
static_assert(std::is_same_v<decltype(&shviViceDrawTextFont),decltype(&::drawTextFont)>);
static_assert(std::is_same_v<decltype(&shviViceGetTextWidth),decltype(&::getTextWidth)>);
static_assert(std::is_same_v<decltype(&shviViceGetTextWidthFont),decltype(&::getTextWidthFont)>);
static_assert(std::is_same_v<decltype(&shviViceGetTextHeight),decltype(&::getTextHeight)>);
#undef FIELD
static size_t pendingWorker(){
    std::lock_guard lock(vice_layers::mu);
    size_t n=0;
    for(const auto& w:vice_layers::workers)if(w)n+=w->list.Pending();
    return n;
}
static std::shared_ptr<const draw::Frame> tick(){
    vice_styles::flush();
    if(!vice_layers::publish(vice_layers::viewKey(overlay::GetDrawSize())))draw::FinishTick(true);
    return draw::List().Front();
}
static void run(){
    dispatch=true;
    CHECK(ViceStylesFeature("drawTextStyled")==1 && ViceStylesFeature("textStyleCreate")==1);
    CHECK(ViceStylesFeature("createFont")==1 && ViceStylesFeature("beginMask")==-1);
    CHECK(vice_layers::paint());
    Style s{};
    s.size=sizeof(s);s.textSize=.05f;s.rgba=0xff0000ff;
    CHECK(textStyleCreate(nullptr)==-1);
    auto shortStyle=s;
    shortStyle.size=7;
    CHECK(textStyleCreate(&shortStyle)==-1);
    shortStyle.size=sizeof(s);
    shortStyle.textSize=std::numeric_limits<float>::infinity();
    CHECK(textStyleCreate(&shortStyle)==-1);
    g->viceHost=true;
    CHECK(!ViceStylesFeature("drawTextStyled") && textStyleCreate(&s)==-1);
    g->viceHost=false;
    host.overlayAvailable=false;
    CHECK(!ViceStylesFeature("textStyleCreate"));
    host.overlayAvailable=true;
    const int id=textStyleCreate(&s);
    CHECK(id==0&&id==textStyleCreate(&s));
    shortStyle=s;shortStyle.size=8;
    const int partial=textStyleCreate(&shortStyle);
    CHECK(partial==1);
    shortStyle.size=11;shortStyle.textSize=-10;
    CHECK(textStyleCreate(&shortStyle)==partial);
    shortStyle=s;shortStyle.size=16;shortStyle.outline=1;
    CHECK(textStyleCreate(&shortStyle)==id);
    shortStyle=s;shortStyle.size=128;
    CHECK(textStyleCreate(&shortStyle)==id);
    drawTextStyled("unset",0,0,0,0,partial);
    drawTextStyled("unknown",0,0,0,0,88);
    drawTextStyled(nullptr,0,0,0,0,id);
    drawTextStyled("\xc0",0,0,0,0,id);
    overlay::screen.attached=false;
    drawTextStyled("test",0,0,0,0,id);
    overlay::screen.attached=true;
    CHECK(tick()->empty() && overlay::live.empty());
    drawTextStyled("Abg",.5f,.2f,0,0,id);
    auto frame=tick();
    CHECK(frame->size()==1);
    auto& image=overlay::live.at(frame->front().texture);
    std::printf("DirectWrite image=%dx%d\n",image.w,image.h);
    const int originalHeight=image.h;
    CHECK(std::any_of(image.pixels.begin(),image.pixels.end(),[](uint32_t v){return v==0xffff0000;}));
    const auto first=frame->front();
    for(int i=0;i<5;++i){
        drawTextStyled("Abg",.25f,.2f,0,0,id);
        frame=tick();
        CHECK(frame->size()==1 && frame->front().texture==first.texture && overlay::uploads==1);
        CHECK(std::abs(first.x-frame->front().x-.25f)<.0001f);
    }
    const size_t saved=vice_styles::used;
    vice_styles::coldTime=std::chrono::milliseconds(4);
    drawTextStyled("Abg",0,0,0,0,id);
    drawTextStyled("not-cached",0,0,0,0,id);
    CHECK(tick()->size()==1 && overlay::uploads==1);
    overlay::refuse=true;
    drawTextStyled("refused",.25f,.2f,0,0,id);
    CHECK(tick()->empty() && saved==vice_styles::used && overlay::live.size()==1);
    overlay::refuse=false;
    std::thread worker([&]{
        CHECK(!CanDispatch());
        drawTextStyled("Abg",0,0,0,0,id);
        drawTextStyled("other",.75f,.2f,0,0,id);
    });
    worker.join();
    CHECK(!draw::List().Pending() && pendingWorker()==2);
    CHECK(tick()->size()==2 && overlay::uploads==2);
    ownerToken=&two;
    drawTextStyled("Abg",0,0,0,0,id);
    CHECK(tick()->empty());
    const int other=textStyleCreate(&s);
    CHECK(other>=0 && other!=id);
    drawTextStyled("Abg",0,0,0,0,other);
    CHECK(tick()->size()==1 && overlay::live.size()==3);
    host.retiring=&two;
    CHECK(textStyleCreate(&s)==-1);
    drawTextStyled("Abg",0,0,0,0,other);
    CHECK(tick()->empty());
    vice_styles::removeOwner(&two);
    CHECK(overlay::live.size()==2 && overlay::frees==1);
    host.retiring=nullptr;
    CHECK(textStyleCreate(&s)>other);
    drawTextStyled("Abg",0,0,0,0,other);
    CHECK(tick()->empty());
    ownerToken=&one;
    const int panel=layerBegin(0);
    CHECK(panel>0);
    drawTextStyled("Abg",.5f,.2f,0,0,id);
    layerEnd();
    CHECK(tick()->empty());
    for(int i=0;i<5;++i)tick();
    CHECK(vice_styles::pinned(vice_styles::cache.front()));
    layerDraw(panel,.1f,.2f);
    frame=tick();
    CHECK(frame->size()==1 && frame->front().texture==first.texture);
    CHECK(std::abs(frame->front().x-first.x-.1f)<.0001f && std::abs(frame->front().y-first.y-.2f)<.0001f);
    for(int i=0;i<130;++i)tick();
    CHECK(overlay::live.size()==1 && overlay::live.contains(first.texture));
    layerFree(panel);
    CHECK(!vice_styles::pinned(vice_styles::cache.front()));
    overlay::screen.width=1920;overlay::screen.height=1080;
    drawTextStyled("Abg",.5f,.2f,0,0,id);
    frame=tick();
    CHECK(frame->size()==1 && frame->front().texture!=first.texture);
    CHECK(overlay::live.at(frame->front().texture).h>originalHeight);
    CHECK(!overlay::live.contains(first.texture));
    std::thread cancel([&]{drawTextStyled("Abg",.5f,.2f,0,0,id);});
    cancel.join();
    CHECK(pendingWorker()!=0);
    vice_layers::reset(false);
    vice_styles::reset(false);
    CHECK(tick()->empty() && textStyleCreate(&s)==id);
    std::thread retired([&]{drawTextStyled("Abg",.5f,.2f,0,0,id);});
    retired.join();
    CHECK(pendingWorker()!=0);
    vice_layers::removeOwner(&one);
    vice_styles::removeOwner(&one);
    CHECK(tick()->empty() && overlay::live.empty() && !vice_styles::used);
    const int restored=textStyleCreate(&s);CHECK(restored>other);
    for(int i=0;i<256;++i){
        auto tmp=s;
        tmp.rgba=0x004100ffu+0x100u*i;
        const int made=textStyleCreate(&tmp);
        CHECK(made>=0 || vice_styles::styles.size()==256);
    }
    CHECK(vice_styles::styles.size()==256 && textStyleCreate(&s)==restored);
    s.font=1;CHECK(textStyleCreate(&s)==-1);
    vice_styles::reset(true);
    vice_layers::removeOwner(&one);
    vice_layers::reset(true);
    CHECK(overlay::live.empty());
    CHECK(!vice_styles::used && overlay::frees==overlay::uploads);
}
static void plainText(){
    using namespace overlay;
    screen={};dispatch=true;ownerToken=&one;
    CHECK(ViceStylesFeature("drawText")==1&&ViceStylesFeature("getTextWidthFont")==1);
    screen.attached=false;
    CHECK(!shviViceGetTextWidth("x",.02f) && !shviViceGetTextHeight("x",.02f,0));
    shviViceDrawText("x",0,0,.02f,UINT32_MAX,0);
    CHECK(tick()->empty());
    screen.attached=true;
    screen.disabled=true;
    CHECK(!shviViceGetTextWidth("x",.02f));
    screen.disabled=false;
    screen.width=0;
    CHECK(!shviViceGetTextWidth("x",.02f));
    screen.width=1280;
    for(auto text:{"","\xc0","\xe4\xb8","\x80"}){
        CHECK(!shviViceGetTextWidth(text,.02f));
        shviViceDrawText(text,.1f,.5f,.02f,UINT32_MAX,0);
    }
    std::string split(4095,'a');split+="\xe4\xb8\xad";
    CHECK(!shviViceGetTextWidth(split.c_str(),.02f));
    CHECK(!shviViceGetTextWidth(nullptr,.02f));
    CHECK(!shviViceGetTextWidth("x",std::numeric_limits<float>::quiet_NaN()));
    CHECK(!shviViceGetTextWidth("x",0));
    shviViceDrawText("zero",0,0,.02f,0xffffff00u,0);
    CHECK(tick()->empty());
    const char* text="中?文？";
    constexpr float size=.031f;
    const auto width=shviViceGetTextWidth(text,size);
    CHECK(width>0 && shviViceGetTextHeight(text,size,0)>0);
    CHECK(width<shviViceGetTextWidth("中?文？   ",size));
    CHECK(width==shviViceGetTextWidthFont(text,size,-1));
    CHECK(width==shviViceGetTextWidthFont(text,size,5143));
    CHECK(shviViceGetTextHeight("中\n文",size,0)>shviViceGetTextHeight(text,size,0));
    CHECK(shviViceGetTextWidth("A",.000001f)==shviViceGetTextWidth("A",6.f/screen.height));
    shviViceDrawText("A",0,0,.000001f,UINT32_MAX,0);
    CHECK(tick()->size()==1&&vice_styles::cache.back().key.pixels==6);
    shviViceDrawText(text,.5f,.2f,size,0x124578aau,0);
    const auto normal=tick();
    CHECK(normal->size()==1 && normal->front().rgba==0x124578aau);
    const auto& key=vice_styles::cache.back().key;
    CHECK(key.style==-1&&key.font==0&&key.pixels==22&&key.text==text);
    const auto oldUploads=uploads;
    std::thread worker([&]{
        CHECK(!CanDispatch());
        CHECK(shviViceGetTextWidth(text,size)==width);
        shviViceDrawTextFont(text,.7f,.2f,size,0x1122ffffu,0,0);
    });
    worker.join();
    CHECK(pendingWorker()==1&&!draw::List().Pending());
    auto tinted=tick();
    CHECK(tinted->size()==1 && tinted->front().rgba==0x1122ffffu);
    CHECK(tinted->front().texture==normal->front().texture && uploads==oldUploads);
    std::thread resized([&]{shviViceDrawText(text,.4f,.2f,size,UINT32_MAX,0);});
    resized.join();
    ++screen.generation; // even a same-size replacement invalidates a queued draw
    CHECK(tick()->empty());
    shviViceDrawText(text,.5f,.2f,size,UINT32_MAX,1);
    const auto center=tick();
    CHECK(center->size()==1);
    CHECK(std::abs(normal->front().x-center->front().x-width*.5f)<1.1f/screen.width);
    screen.width=2560;
    CHECK(shviViceGetTextWidth(text,size)==width*.5f);
    screen.width=1280;
    ownerToken=&two;
    shviViceDrawText(text,.5f,.2f,size,UINT32_MAX,0);
    auto second=tick();
    CHECK(second->size()==1&&second->front().texture!=normal->front().texture);
    CHECK(live.at(second->front().texture).owner==&two);
    ownerToken=nullptr;
    CHECK(!shviViceGetTextWidth(text,size));
    shviViceDrawText(text,.5f,.2f,size,UINT32_MAX,0);
    CHECK(tick()->empty());
    // Simulate retirement between module resolution and the first lock.
    // Even a reloaded plugin with the same module address gets no old jobs.
    std::thread retired([&]{
        ownerToken=&two;
        beforeStatus=[](){vice_styles::removeOwner(&two);};
        shviViceDrawText(text,0,0,size,UINT32_MAX,0);
    });
    retired.join();
    CHECK(pendingWorker()==0 && tick()->empty());
    ownerToken=&one;
    vice_styles::removeOwner(&one);
    CHECK(live.empty() && vice_styles::metrics.empty());
    std::printf("Plain text: CJK + question marks %.2f px, trailing spaces, minimum 6px, worker reuse, reset OK\n",
                width*screen.width);
}
static void privateFonts(){
    using namespace overlay;
    ownerToken=&one;dispatch=true;screen={};
    wchar_t win[MAX_PATH]{};
    const auto n=GetWindowsDirectoryW(win,MAX_PATH);
    CHECK(n && n<MAX_PATH);
    host.pluginDir=std::wstring(win,n)+L"\\Fonts";
    std::string path(1024,'\0');
    const auto local=host.pluginDir+L"\\segoeui.ttf";
    const int count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,local.c_str(),int(local.size()),
                                        path.data(),int(path.size()),nullptr,nullptr);
    CHECK(count>0);path.resize(size_t(count));
    CHECK(ViceStylesFeature("createFont")==1);
    CHECK(shviViceCreateFont(nullptr,0,0)==-1);
    for(const char* bad:{"","noSuchFamilyForThisTest!","\xe4\xb8","..\\sample.ttf","C:sample.otf",
                         "C:\\Outside\\sample.ttc","\\\\server\\share\\font.ttf","\\\\?\\x.ttf","CON.ttf",
                         "a:b.ttf","file.ttf:stream.ttf","font?.ttf","a\\..\\font.ttf","absent.ttf"})
        CHECK(shviViceCreateFont(bad,400,FALSE)==-1);
    CHECK(shviViceCreateFont("Arial",1000,FALSE)==-1);
    CHECK(shviViceCreateFont("Arial",-1,FALSE)==-1);
    const int a=shviViceCreateFont("Consolas",400,FALSE);
    const int b=shviViceCreateFont("segoeui.ttf",0,FALSE);
    CHECK(a>=64&&b>a&&shviViceCreateFont("consolas",400,FALSE)==a);
    CHECK(shviViceCreateFont(path.c_str(),0,FALSE)==b);
    const int italic=shviViceCreateFont("segoeui.ttf",700,TRUE);
    CHECK(italic>b&&vice_styles::faces.size()==3);
    CHECK(vice_styles::faces[1].face.family==vice_styles::faces[2].face.family);
    auto stale=std::weak_ptr<vice_styles::fonts::Family>(vice_styles::faces[1].face.family);
    const char* word="iiiiWWA ?";
    const float normal=shviViceGetTextWidth(word,.04f);
    const float custom=shviViceGetTextWidthFont(word,.04f,a);
    CHECK(custom>0&&normal>0&&normal!=custom);
    CHECK(shviViceGetTextWidthFont(word,.04f,b)>0);
    CHECK(shviViceGetTextWidthFont(word,.04f,italic)>0);
    CHECK(shviViceGetTextHeight(word,.04f,italic)>0);
    shviViceDrawTextFont(word,.1f,.1f,.04f,UINT32_MAX,0,b);
    const auto f=tick();CHECK(f->size()==1);
    shviViceDrawTextFont(word,.1f,.1f,.04f,UINT32_MAX,0,italic);
    const auto alt=tick();CHECK(alt->size()==1);
    CHECK(live.at(f->front().texture).pixels!=live.at(alt->front().texture).pixels);
    Style s{};s.size=sizeof(s);s.font=a;s.textSize=.04f;s.rgba=UINT32_MAX;
    const int style=textStyleCreate(&s);CHECK(style>=0);
    drawTextStyled(word,.1f,.2f,0,0,style);
    CHECK(tick()->size()==1);
    CHECK(vice_styles::cache.back().key.font==a);
    ownerToken=&two;
    CHECK(shviViceGetTextWidthFont(word,.04f,a)==normal);
    const int separate=shviViceCreateFont("Consolas",400,FALSE);CHECK(separate>italic);
    CHECK(shviViceGetTextWidthFont(word,.04f,separate)==custom);
    ownerToken=&one;
    for(int i=1;i<=60;++i)CHECK(shviViceCreateFont("Consolas",i,FALSE)>0);
    CHECK(vice_styles::faces.size()==64 && shviViceCreateFont("Consolas",800,FALSE)==-1);
    CHECK(shviViceCreateFont("Consolas",400,FALSE)==a);
    vice_styles::removeOwner(&one);
    CHECK(stale.expired() && vice_styles::faces.size()==1);
    CHECK(shviViceGetTextWidthFont(word,.04f,a)==normal);
    CHECK(shviViceCreateFont("Consolas",400,FALSE)>separate);
    vice_styles::reset(true);
    CHECK(vice_styles::faces.empty() && vice_styles::metrics.empty() && live.empty());
    host.pluginDir.clear();
    std::printf("System + private DirectWrite fonts: %.2f / %.2f px, 64 faces, lifetime OK\n",
                normal*screen.width,custom*screen.width);
}
static void metrics(){
    Style s{};
    s.size=sizeof(s);s.textSize=.05f;s.rgba=0xff0000ff;
    auto paint=[&](const char* t,float width=0,float height=0){
        vice_styles::Sprite pic;
        CHECK(vice_styles::raster(s,t,width,height,720,pic));
        return pic;
    };
    auto normal=paint("AVAV");
    s.tracking=.3f;s.noKerning=1;
    CHECK(paint("AVAV").w>normal.w);
    s.tracking=0;s.noKerning=0;
    auto a=paint("A\nB");
    s.lineSpacing=1.5f;
    CHECK(paint("A\nB").h>a.h);
    s.lineSpacing=0;
    auto left=paint("Text",320);
    s.align=1;auto middle=paint("Text",320);
    s.align=2;auto right=paint("Text",320);
    CHECK(left.dx<middle.dx && middle.dx<right.dx);
    CHECK(paint("Text").dx<left.dx);
    s.align=0;
    const char* phrase="Fast moving text";
    const auto oneLine=paint(phrase,120);
    s.fit=VH_TEXT_WRAP;
    const auto wrapped=paint(phrase,120);
    CHECK(wrapped.h>oneLine.h && wrapped.w<oneLine.w);
    s.fit=VH_TEXT_SHRINK;
    const auto fitted=paint(phrase,120,52);
    CHECK(fitted.h<wrapped.h && fitted.h<=57);
    s.fit=VH_TEXT_ONE_LINE;
    for(int i=0;i<=5;++i){s.font=i;CHECK(paint("ABC").w>0);}
    s.font=0;
    s.rgbaBottom=0x0000ffff;
    auto plain=paint("B");
    bool red=false,blue=false;
    for(auto v:plain.bgra)if(v>>24){
        red|=((v>>16)&255)>(v&255);
        blue|=((v>>16)&255)<(v&255);
    }
    CHECK(red&&blue);
    s.outline=.005f;s.outlineRgba=0x00ff00ff;
    s.shadowRgba=0xffffffc0;s.shadowX=.013f;s.shadowY=.019f;s.shadowBlur=.008f;
    auto styled=paint("B");
    CHECK(styled.w>plain.w && styled.h>plain.h);
    CHECK(std::any_of(styled.bgra.begin(),styled.bgra.end(),[](uint32_t v){return v==0xff00ff00;}));
    CHECK(std::any_of(styled.bgra.begin(),styled.bgra.end(),[](uint32_t v){
        return (v&0xffffff)==0xffffff && (v>>24)>0 && (v>>24)<192;
    }));
    s.outline=s.shadowBlur=1.f;
    auto capped=paint("B");
    s.outline=16.f/720;s.shadowBlur=32.f/720;
    CHECK(paint("B").bgra==capped.bgra);
    std::printf("Wrapped=%dx%d shrink=%dx%d gradient, stroke, blur and tracking checked\n",
                wrapped.w,wrapped.h,fitted.w,fitted.h);
}
}
int main(){
    shvi::run();shvi::metrics();shvi::plainText();shvi::privateFonts();
    std::puts("PASS ViceHook styles, basic text and private fonts");return 0;
}
