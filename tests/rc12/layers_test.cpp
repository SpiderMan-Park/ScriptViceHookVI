// SPDX-License-Identifier: GPL-3.0-or-later
// Link with Hook/src/engine/draw.cpp after applying LayerIntegration.patch.
// The game, D3D, owner lookup and script scheduler are not present in this test.
#include "../../src/engine/draw.h"
#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <thread>

#define CHECK(condition) do{ if(!(condition)){std::fprintf(stderr,"Failed line %d: %s\n",__LINE__,#condition); std::abort();} }while(0)
namespace shvi {
struct State {
    bool viceHost{},overlayAvailable{true};
    struct Guard {
        std::atomic<bool> open{true};
        bool Allowed() const {return open.load();}
    } guard;
    std::atomic<void*> retiring{};
};
static State core;
static auto* g=&core;
static std::atomic<bool> g_pluginsRun{true};
static int a{},otherOwner{};
static thread_local void* provider=&a;
static thread_local bool script{};
static bool CanDispatch(){return script&&g->guard.Allowed();}
static void* canvasOwner(void*){return provider;}
#define SHVIX extern "C"
#if !defined(_MSC_VER)
#define _ReturnAddress() nullptr
#else
extern "C" void* _ReturnAddress();
#pragma intrinsic(_ReturnAddress)
#endif
#include "../../src/core/vice_layers.inc"
#undef SHVIX

using Kind=draw::Item::Kind;
static std::shared_ptr<const draw::Frame> tick(){
    if(!vice_layers::publish())draw::FinishTick(true);
    return draw::List().Front();
}
static void rect(unsigned id){draw::Rect(.125f,.125f,.5f,.5f,id);}
static void run(){
    script=true;
    auto& list=draw::List();
    CHECK(!vice_layers::paint()||CanDispatch());
    CHECK(layerBegin(-1)==-1&&layerBegin(99)==-1);
    draw::Item clip;clip.kind=Kind::ClipPush;
    for(int i=0;i<3;++i)list.AddShape(clip);
    const auto panel=layerBegin(0);
    CHECK(panel>0&&list.ClipDepth()==0&&layerBegin(0)==-1);
    rect(7);
    draw::Text("persist",.25f,.25f,1.f,1,0xffffffffu,1);
    list.AddImage(111,.25f,.5f,.5f,.5f,8);
    draw::Item line;
    line.kind=Kind::Line;
    line.x=.125f;line.y=.25f;line.w=.5f;line.h=.75f;
    list.AddShape(line);
    draw::Item poly;
    poly.kind=Kind::Polygon;
    poly.points={.5f,.5f,.125f,.125f,.25f,.5f};
    list.AddShape(poly);
    draw::DrawList separate;
    separate.AddRect(0,0,1,1,3);
    CHECK(separate.Pending()==1&&list.Pending()==3);
    vice_layers::finish(); // ResetDispatch, including a script wait
    CHECK(list.ClipDepth()==3);
    list.Clear();
    CHECK(tick()->empty());
    layerDraw(panel,0,0);
    const auto plain=tick();
    CHECK(plain->size()==5&&plain->at(1).text=="persist"&&plain->at(2).texture==111);
    layerDraw(panel,0,0);
    CHECK(tick().get()==plain.get());
    layerDraw(panel,.25f,-.125f);
    const auto shifted=tick();
    CHECK(shifted->at(3).x==.375f&&shifted->at(3).w==.75f&&shifted->at(3).h==.625f);
    CHECK(shifted->at(4).points[0]==.75f&&shifted->at(4).points[1]==.375f);
    CHECK(shifted->at(1).x==.5f&&plain->at(1).x==.25f);
    CHECK(layerBegin(panel)==panel);
    rect(21);
    layerEnd();
    layerDraw(panel,0,0);
    const auto updated=tick();
    CHECK(updated->size()==1&&updated->front().rgba==21&&plain->size()==5);
    CHECK(layerBegin(panel)==panel);
    rect(21);
    layerEnd();
    layerDraw(panel,0,0);
    CHECK(tick().get()==updated.get()); // identical re-recording preserves the immutable object

    auto parent=layerBegin(0);
    list.AddShape(clip);
    layerDraw(panel,.125f,.25f);
    layerEnd();
    CHECK(list.ClipDepth()==0);
    rect(1);
    layerDraw(parent,.25f,.25f);
    rect(2);
    CHECK(layerBegin(panel)==panel);
    rect(22);layerEnd();
    auto mixed=tick();
    CHECK(mixed->size()==5&&mixed->front().rgba==1&&mixed->back().rgba==2);
    CHECK(mixed->at(1).kind==Kind::ClipPush&&mixed->at(1).x==.25f);
    CHECK(mixed->at(2).x==.5f&&mixed->at(2).y==.625f&&mixed->at(2).rgba==22);
    CHECK(mixed->at(3).kind==Kind::ClipPop);
    layerDraw(panel,0,0);
    layerFree(panel);
    layerDraw(panel,0,0);
    layerDraw(parent,0,0);
    CHECK(tick()->size()==2);
    layerDraw(parent,NAN,0);
    layerDraw(parent,0,1e7f);
    CHECK(tick()->empty());

    auto self=layerBegin(0);
    rect(9);layerDraw(self,0,0);layerEnd();
    layerDraw(self,0,0);CHECK(tick()->size()==4);
    provider=&otherOwner;
    CHECK(layerBegin(self)==-1);
    layerFree(self);layerDraw(self,0,0);CHECK(tick()->empty());
    provider=&a;layerDraw(self,0,0);CHECK(tick()->size()==4);
    auto live=layerBegin(0);
    std::thread worker([&]{
        CHECK(!CanDispatch()&&!vice_layers::paint());
        int id=layerBegin(0);
        CHECK(id>0&&vice_layers::paint());
        rect(4);layerEnd();layerDraw(id,0,0);
        CHECK(!vice_layers::paint());
    });
    rect(3);
    worker.join();
    layerEnd();layerDraw(live,0,0);
    const auto pair=tick();
    CHECK(pair->size()==2&&pair->front().rgba==4&&pair->back().rgba==3);
    rect(31);
    std::thread ordered([&]{layerDraw(live,0,0);});
    ordered.join();
    rect(32);
    const auto sequence=tick();
    CHECK(sequence->size()==3&&sequence->at(0).rgba==31&&sequence->at(1).rgba==3&&sequence->at(2).rgba==32);
    std::atomic<bool> started{},resume{};
    std::thread outstanding([&]{
        int old=layerBegin(0);
        CHECK(old>0);rect(5);
        started.store(true);
        while(!resume.load())std::this_thread::yield();
        rect(6);layerEnd();layerDraw(old,0,0);
    });
    while(!started.load())std::this_thread::yield();
    layerDraw(live,0,0);vice_layers::removeOwner(&a);
    resume.store(true);
    outstanding.join();
    CHECK(tick()->empty()&&vice_layers::drafts.empty());
    CHECK(pair->front().rgba==4); // an older Present still owns its snapshot

    int full=layerBegin(0);
    for(int i=0;i<65540;++i)rect(12);
    layerEnd();layerDraw(full,0,0);
    CHECK(tick()->size()==65536);
    layerFree(full);
    for(int i=0;i<1024;++i){CHECK(layerBegin(0)>0);layerEnd();}
    CHECK(layerBegin(0)==-1);
    vice_layers::removeOwner(&a);
    g->retiring.store(&a);CHECK(layerBegin(0)==-1);g->retiring.store(nullptr);
    g->viceHost=true;CHECK(layerBegin(0)==-1);g->viceHost=false;
    g->overlayAvailable=false;CHECK(layerBegin(0)==-1);g->overlayAvailable=true;
    int paused=layerBegin(0);rect(42);layerEnd();layerDraw(paused,0,0);
    g_pluginsRun.store(false);vice_layers::reset(false);
    layerDraw(paused,0,0);g_pluginsRun.store(true);
    CHECK(tick()->empty());
    layerDraw(paused,0,0);CHECK(tick()->size()==1);
    g->guard.open.store(false);
    vice_layers::reset(true);
    CHECK(layerBegin(0)==-1&&vice_layers::layers.empty());
    layerDraw(paused,0,0);CHECK(tick()->empty());
}
}
int main(){shvi::run();std::puts("layers: passed");}
