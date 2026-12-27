// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real queues, ABI and layer flattening without a game, GPU or DLL.
#include <windows.h>
#include <intrin.h>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <thread>
#include "reference/vicehook-0.35.0/SDK/inc/main.h"
#include "../../src/engine/draw.cpp"
#include "../../src/core/canvas_polygon.h"

#define CHECK(expr) do { if(!(expr)){std::fprintf(stderr,"masks:%d %s\n",__LINE__,#expr);std::exit(1);} } while(false)
namespace shvi {
struct TestHost {
    bool viceHost{},overlayAvailable{true};
    struct Guard { bool Allowed() const {return true;} } guard;
    std::atomic<void*> retiring{};
};
static TestHost host;
static auto* g=&host;
static std::atomic<bool> g_pluginsRun{true};
static int firstOwner,secondOwner;
static thread_local void* provider=&firstOwner;
static thread_local bool script{};
static bool CanDispatch(){return script;}
static void* canvasOwner(void*){return provider;}
namespace image_route { static bool TextureExists(uint32_t id){return id==42;} }
#define SHVIX
#include "../../src/core/vice_layers.inc"
#include "../../src/core/vice_shapes.inc"
#include "../../src/core/vice_masks.inc"
#undef SHVIX
static_assert(std::is_same_v<decltype(&shviViceBeginMask),decltype(&::beginMask)>);
static_assert(std::is_same_v<decltype(&shviViceEndMask),decltype(&::endMask)>);

using K=draw::Item::Kind;
static auto tick(){
    if(!vice_layers::publish())draw::FinishTick(true);
    return draw::List().Front();
}
static void sequence(const draw::Frame& items,std::initializer_list<K> expected){
    CHECK(items.size()==expected.size());
    size_t index=0;
    for(auto kind:expected)CHECK(items[index++].kind==kind);
}
static void rect(unsigned c){shviViceDrawRect(0,0,1,1,c);}
static void shine(){shviViceDrawImageAdd(42,0,0,1,1,UINT32_MAX);}
static void clip(){shviViceClipBegin(0,0,1,1);}
static void unclip(){shviViceClipEnd();}
static void start(){uint8_t byte=125;shviViceBeginMask(&byte,1,1);}
static void stop(){shviViceEndMask();}
static void basic(){
    auto& list=draw::List();
    uint8_t grid[]{1,2,3,4,5,6};
    stop();unclip();shviViceBeginMask(grid,3,2);grid[5]=0;
    rect(7);shine();shviViceBeginMask(nullptr,1,1);shine();stop();shine();stop();shine();
    auto frame=tick();
    sequence(*frame,{K::MaskPush,K::Rect,K::MaskPush,K::MaskPop,K::MaskPop,K::ImageAdd});
    CHECK(frame->at(0).w==3&&frame->at(0).h==2&&frame->at(0).mask->size()==6&&
          frame->at(0).mask->at(5)==6&&!frame->at(2).mask);
    for(int n:{INT_MIN,-1,0,513,INT_MAX}){
        shviViceBeginMask(grid,n,1);shine();stop();
        shviViceBeginMask(grid,1,n);shine();stop();
        const auto invalid=tick();
        sequence(*invalid,{K::MaskPush,K::ImageAdd,K::MaskPop,K::MaskPush,K::ImageAdd,K::MaskPop});
        CHECK(!invalid->at(0).mask&&!invalid->at(3).mask);
    }
    clip();start();start();unclip();shine();stop();
    sequence(*tick(),{K::ClipPush,K::MaskPush,K::MaskPush,K::MaskPop,K::MaskPop,K::ClipPop,K::ImageAdd});
    start();clip();clip();stop();shine();unclip();
    sequence(*tick(),{K::MaskPush,K::ClipPush,K::ClipPush,K::ClipPop,K::ClipPop,K::MaskPop,K::ImageAdd});
    start();unclip();shine();clip();rect(8);
    sequence(*tick(),{K::MaskPush,K::ClipPush,K::Rect,K::ClipPop,K::MaskPop});
    CHECK(!list.ScopeDepth()&&!list.ClipSuppressed());
    start();list.Clear();stop();shine();
    sequence(*tick(),{K::ImageAdd});
}

static void limits(){
    auto& list=draw::List();
    for(unsigned i=0;i<16;++i)start();
    shviViceBeginMask(nullptr,1,1);rect(8);stop(); // invalid marker consumes no mask slot
    start();rect(1);clip();rect(2);stop(); // a refused mask closes its inner clip
    CHECK(list.ScopeDepth()==16&&!list.ClipSuppressed());
    rect(9);for(unsigned i=0;i<16;++i)stop();
    shine();
    auto frame=tick();
    CHECK(frame->size()==37&&frame->at(17).rgba==8&&frame->at(19).rgba==9&&frame->back().kind==K::ImageAdd);
    for(unsigned i=0;i<8191;++i)rect(8);
    start();clip();rect(9);unclip();CHECK(list.ClipSuppressed());
    stop();CHECK(!list.ClipSuppressed());rect(10);
    frame=tick();CHECK(frame->size()==8192&&frame->back().rgba==10);
    clip();for(unsigned i=0;i<10000;++i)start();
    unclip();shine();
    frame=tick();CHECK(frame->size()==35&&frame->back().kind==K::ImageAdd);
    CHECK(!list.ScopeDepth()&&!list.ClipSuppressed());

    std::vector<uint8_t> grid(512*512,255);
    for(unsigned i=0;i<16;++i){
        shviViceBeginMask(grid.data(),512,512);
        list.CloseClips(); // a new callback doesn't reset the per-frame charge
    }
    start();rect(1);stop();rect(2);frame=tick();
    CHECK(frame->size()==33&&frame->back().rgba==2);
    start();rect(3);stop();sequence(*tick(),{K::MaskPush,K::Rect,K::MaskPop});
    // Simulate retained older Present frames without allocating 64 MiB.
    const auto prior=vice_masks::retained.exchange(vice_masks::maxRetained);
    start();rect(4);stop();vice_masks::retained.store(prior);
    shine();sequence(*tick(),{K::ImageAdd});
}

static void layers(){
    auto panel=layerBegin(0);CHECK(panel>0);
    shine();rect(7);layerEnd();
    auto root=layerBegin(0);CHECK(root>0);
    uint8_t byte=10;
    auto record=[&](){
        shviViceBeginMask(&byte,1,1);clip();layerDraw(panel,0,0);layerEnd();
        layerDraw(root,.125f,.25f);return tick();
    };
    const auto moved=record();
    sequence(*moved,{K::MaskPush,K::ClipPush,K::Rect,K::ClipPop,K::MaskPop});
    CHECK(moved->front().x==0&&moved->front().y==0&&moved->front().w==1);
    CHECK(moved->at(1).x==.125f&&moved->at(2).y==.25f);
    for(int i=0;i<16;++i)start();
    layerDraw(root,0,0);rect(4);
    for(int i=0;i<16;++i)stop();
    auto frame=tick();CHECK(frame->size()==33&&frame->at(16).rgba==4);
    const int cached=layerBegin(0);CHECK(cached>0);
    auto replay=[&](){
        shviViceBeginMask(&byte,1,1);rect(4);layerEnd();layerDraw(cached,0,0);return tick();
    };
    const auto old=replay();
    CHECK(layerBegin(cached)==cached&&replay().get()==old.get());
    byte=12;CHECK(layerBegin(cached)==cached);
    const auto fresh=replay();
    CHECK(fresh.get()!=old.get()&&old->front().mask->at(0)==10&&fresh->front().mask->at(0)==12);
    const int heavy=layerBegin(0);CHECK(heavy>0);
    std::vector<uint8_t> data(512*512,127);
    shviViceBeginMask(data.data(),512,512);rect(5);stop();rect(6);layerEnd();
    for(int i=0;i<17;++i)layerDraw(heavy,0,0);
    frame=tick();CHECK(frame->size()==65&&frame->back().rgba==6);
    CHECK(frame->at(0).mask==frame->at(60).mask);
    const int full=layerBegin(0);CHECK(full>0);
    start();clip();for(int i=0;i<65536;++i)rect(1);
    layerEnd();layerDraw(full,0,0);frame=tick();
    CHECK(frame->size()==65536&&frame->at(65534).kind==K::ClipPop&&frame->back().kind==K::MaskPop);
    layerFree(heavy);layerFree(full);layerFree(panel);layerFree(cached);layerFree(root);
}
static void workers(){
    start();rect(1);
    std::thread other([]{shine();start();rect(2);});
    other.join();rect(3);stop();rect(4);
    auto frame=tick();
    sequence(*frame,{K::MaskPush,K::Rect,K::Rect,K::MaskPop,K::ImageAdd,K::MaskPush,K::Rect,K::MaskPop,K::Rect});
    CHECK(frame->at(2).rgba==3&&frame->at(6).rgba==2&&frame->back().rgba==4);
    std::atomic<int> stage{};
    std::thread writer([&]{
        start();stage.store(1);
        while(stage.load()!=2)std::this_thread::yield();
        rect(9);shine();stop();
    });
    while(stage.load()!=1)std::this_thread::yield();
    shine();stage.store(2);writer.join();
    sequence(*tick(),{K::MaskPush,K::Rect,K::MaskPop,K::ImageAdd});
    std::thread worker([]{
        const auto id=layerBegin(0);CHECK(id>0);
        start();rect(12);layerEnd();
        clip();layerDraw(id,0,0);unclip();
        provider=&secondOwner;start();rect(13);
    });
    worker.join();
    vice_layers::removeOwner(&secondOwner);
    sequence(*tick(),{K::ClipPush,K::MaskPush,K::Rect,K::MaskPop,K::ClipPop});
    std::thread saturated([]{start();for(int i=0;i<9000;++i)rect(7);stop();});
    saturated.join();frame=tick();
    CHECK(frame->size()==8192&&frame->front().kind==K::MaskPush&&frame->back().kind==K::MaskPop);
}
static void run(){
    script=true;
    CHECK(vice_layers::paint());
    basic();limits();layers();workers();
    vice_layers::reset(true);draw::List().Clear();
    CHECK(vice_masks::retained.load()==0);
}
}
int main(){shvi::run();std::puts("PASS copied masks, cross-closes, budget, layer replay, workers and release");}
