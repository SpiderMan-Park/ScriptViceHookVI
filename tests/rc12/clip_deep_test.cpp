// SPDX-License-Identifier: GPL-3.0-or-later
// Real canvas ABI, draw list and layer recorder with inert host/texture services.
#include <windows.h>
#include <intrin.h>
#include <shvi/canvas.h>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <thread>
#include "../../src/engine/draw.cpp"
#include "../../src/core/canvas_polygon.h"

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "clip_deep:%d %s\n",__LINE__,#x); \
    std::exit(1); } } while(false)
namespace shvi {
struct Host {
    bool viceHost{},overlayAvailable{true};
    struct Guard { bool Allowed()const{return true;} bool Latched()const{return false;} } guard;
    std::atomic<void*> retiring{};
};
static Host host;
static auto* g=&host;
static std::atomic<bool> g_pluginsRun{true};
static thread_local bool producer{};
static bool CanDispatch(){return producer;}
struct FiberScheduler { static void* Owner(){return g;} };
static void* ModuleOf(void*){return g;}
static bool KnownPlugin(HMODULE module){return module==reinterpret_cast<HMODULE>(g);}
static float measureLabel(const char*,float,int){return 0;}
namespace overlay {
constexpr float kTextScale=1;
struct Status {bool attached{},disabled{};unsigned width{},height{};};
static Status GetStatus(){return {};}
}
namespace canvas_math {static float height(std::string_view,float){return 0;}}
namespace vice_backend_draw {
static bool active(){return false;}
static float height(const char*,float,int){return 0;}
}
namespace image_route {
static unsigned Pixels(void*,unsigned,const uint32_t*,int,int){return 0;}
static bool TextureExists(unsigned){return true;}
static bool ImageSize(unsigned,int&,int&,int*,int*){return false;}
static void FreeImage(void*,unsigned){}
static void Preload(void*,const int*,int){}
}
#define SHVIX extern "C"
#include "../../src/core/vice_layers.inc"
#include "../../src/core/canvas.inc"
#undef SHVIX

using K=draw::Item::Kind;
static void begin(){canvasApi.clip_begin(0,0,1,1);}
static void end(){canvasApi.clip_end();}
static void rect(unsigned color){draw::Rect(0,0,1,1,color);}
static auto publish(){
    if(!vice_layers::publish())draw::FinishTick(true);
    return draw::List().Front();
}
static int make(){
    const int id=layerBegin(0);
    CHECK(id>0);
    rect(77);
    layerEnd();
    return id;
}
static void deep(int panel){
    for(int i=0;i<64;++i)begin();
    begin();begin();
    rect(4);layerDraw(panel,0,0);
    end();rect(5);layerDraw(panel,0,0);end();
    rect(6);
    for(int i=0;i<64;++i)end();
    end();rect(7);
}
static bool correct(const draw::Frame& frame){
    int depth=0,seen=0;
    for(const auto& item:frame){
        if(item.kind==K::ClipPush){if(++depth>64)return false;}
        else if(item.kind==K::ClipPop){if(--depth<0)return false;}
        else if(item.kind==K::Rect){
            if(item.rgba==6&&depth==64&&seen==0)++seen;
            else if(item.rgba==7&&!depth&&seen==1)++seen;
            else return false;
        }
    }
    return !depth&&seen==2;
}
static void run(){
    producer=true;
    const auto panel=make();
    deep(panel);
    const bool ordinary=correct(*publish());
    const int id=layerBegin(0);
    deep(panel);
    layerEnd();
    layerDraw(id,0,0);
    const bool recorded=correct(*publish());
    for(int i=0;i<8192;++i)drawLine(0,0,1,1,.01f,255);
    begin();layerDraw(panel,0,0);end();
    const auto large=publish();
    std::printf("clip_deep: ordinary=%d recorded=%d refusedLayerItems=%zu\n",
                ordinary,recorded,large->size()-8192);
    CHECK(ordinary&&recorded&&large->size()==8192);

    // A layer recorded inside a refused ordinary clip has a fresh scope.
    // Its placement back in that refused scope is still invisible. On an
    // independent worker a valid placement is ordered only by the cursor.
    for(int i=0;i<8192;++i)drawLine(0,0,1,1,.01f,255);
    begin();
    const auto nested=make();
    layerDraw(nested,0,0);
    std::thread worker([&]{
        const int recordedId=layerBegin(0);
        CHECK(recordedId>0);
        deep(panel);
        layerEnd();
        layerDraw(recordedId,0,0);
    });
    worker.join();
    end();
    const auto mixed=publish();
    CHECK(mixed->size()==8192+130);
    CHECK(correct({mixed->begin()+8192,mixed->end()}));
    layerDraw(nested,0,0);
    CHECK(publish()->size()==1);

    // Leaving a callback with thousands of unmatched begins must synthesize
    // only the accepted closes. Publishing, clearing and yielding all recover.
    auto& list=draw::List();
    for(int i=0;i<5000;++i)begin();
    list.CloseClips();rect(2);
    auto frame=publish();
    CHECK(frame->size()==129&&frame->back().rgba==2);
    for(int i=0;i<65;++i)begin();
    frame=publish();
    CHECK(frame->size()==128&&frame->back().kind==K::ClipPop);
    CHECK(!list.ClipDepth()&&!list.ClipSuppressed());
    for(int i=0;i<65;++i)begin();
    list.Clear();end();rect(3);
    CHECK(publish()->size()==1);
    const int unclosed=layerBegin(0);
    for(int i=0;i<65;++i)begin();
    layerDraw(panel,0,0);
    layerEnd();
    layerDraw(unclosed,0,0);
    frame=publish();
    CHECK(frame->size()==128&&frame->back().kind==K::ClipPop);
    vice_layers::removeOwner(g);
    vice_layers::reset(true);
}
}
int main(){shvi::run();std::puts("PASS clip_deep");}
