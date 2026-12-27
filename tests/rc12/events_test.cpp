// SPDX-License-Identifier: GPL-3.0-or-later
// Compile as a Windows C++20 console program. Synthetic callbacks, identity
// and native responses only. No game, DLL or external asset is loaded.
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"failed %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)

namespace shvi {
static int firstModule,secondModule;
static HMODULE first=reinterpret_cast<HMODULE>(&firstModule),second=reinterpret_cast<HMODULE>(&secondModule);
static thread_local HMODULE mockedModule=first;
static HMODULE ModuleOf(const void*){return mockedModule;}
static bool KnownPlugin(HMODULE m){return m==first||m==second;}
struct Core {
    struct Guard {bool open=true;bool Allowed()const{return open;}} guard;
    bool viceHost{},portable{},adapter{};
    std::atomic<HMODULE> retiring{};
};
static Core state;
static Core* g=&state;
static thread_local bool releasing{},loadingBatch{},t_inTickCallback=true;
static std::mutex serviceMutex;
static bool servicesVisible=true;
static std::atomic<bool> g_pluginsRun=true;
static int resets{},logs{};
static void ResetDispatch(){++resets;}
namespace cost {
using Ticket=void*;
static Ticket bind(void* mod){return mod;}
struct Slice { explicit Slice(Ticket t){CHECK(t);}void finish(){} };
}
struct shvi_entity_ref{uint64_t lo{},hi{};};
struct Staging{uint64_t result[2]{};};
static Staging staging;
struct World {
    uint64_t ped=1;
    int dead{},car{},level{};
    unsigned calls{},deathCalls{},carCalls{},wantedCalls{};
    bool known=true,replace{},crossFrame{};
};
static World sim;
namespace motion_fx { static bool worldReady=true; }
namespace motion_sample {
struct Clock { uint64_t epoch=1; uint32_t frame=100; };
static Clock clockState,entering;
static bool clockRead=true;
static void* identityOf(shvi_entity_ref r){return r.lo?&sim:nullptr;}
}
namespace vice_world {
static bool ready(){return motion_fx::worldReady&&motion_sample::clockState.epoch!=0;}
static bool empty(shvi_entity_ref e){return !e.lo&&!e.hi;}
static bool same(shvi_entity_ref x,shvi_entity_ref y){return x.lo==y.lo&&x.hi==y.hi;}
}
namespace vice_state {
struct Sample {
    struct Turn{uint64_t epoch=motion_sample::clockState.epoch;} turn;
    unsigned pedReads{};
    bool live()const{return vice_world::ready();}
    bool player(shvi_entity_ref& p){++sim.calls;p.lo=sim.ped+(sim.replace&&pedReads++>0);return sim.known&&p.lo!=0;}
    int flag(std::string_view key,std::initializer_list<uint64_t>){
        ++sim.calls;
        if(key=="DOES_ENTITY_EXIST"||key=="IS_ENTITY_A_VEHICLE")return 1;
        CHECK(key=="IS_PED_DEAD_OR_DYING");++sim.deathCalls;return sim.dead;
    }
    bool read(std::string_view key,std::initializer_list<uint64_t>,uint64_t& out){
        ++sim.calls;
        if(key=="GET_FRAME_COUNT"){out=motion_sample::entering.frame+sim.crossFrame;return true;}
        if(key=="GET_VEHICLE_PED_IS_USING"){
            ++sim.carCalls;staging.result[1]=0;
            if(sim.car<0)return false;
            out=uint64_t(sim.car);return true;
        }
        CHECK(key=="GET_PLAYER_WANTED_LEVEL");++sim.wantedCalls;
        if(sim.level<0)return false;
        out=uint64_t(sim.level);return true;
    }
};
}
#define SHVIX extern "C"
#define SHVI_LOG(...) ((void)++logs)
#include "../../src/core/vice_events.inc"
#undef SHVIX
#undef SHVI_LOG

static const DWORD scriptTid=GetCurrentThreadId();
static std::vector<std::string> received;
static void keep(const char* name,const char* body,void* ctx){
    CHECK(t_inTickCallback&&GetCurrentThreadId()==scriptTid);
    received.emplace_back(std::string(name)+"="+body+(ctx?"!":""));
}
static int laterId{};
static void firstHandler(const char*,const char*,void*){
    CHECK(shviViceEventUnsubscribe(laterId));
    CHECK(shviViceEventEmit("second","deferred"));
    vice_events::removeOwner(second);
}
static void cppFailure(const char*,const char*,void*){throw 1;}
static void sehFailure(const char*,const char*,void*){RaiseException(0xe0000101,0,0,nullptr);}
static void advance(){++motion_sample::entering.frame;vice_events::tick();}
static void run(){
    using namespace vice_events;
    CHECK(!shviViceEventSubscribe(first,nullptr,keep,nullptr));
    CHECK(!shviViceEventSubscribe(first,"x",nullptr,nullptr));
    CHECK(!shviViceEventSubscribe(second,"x",keep,nullptr));
    CHECK(!shviViceEventEmit(nullptr,nullptr));
    CHECK(!shviViceEventEmit("*","")&&!shviViceEventEmit("bad name","")&&!shviViceEventEmit("",""));
    const std::string name(128,'a'),large(32768,'x');
    CHECK(!shviViceEventEmit((name+"1").c_str(),nullptr));
    CHECK(!shviViceEventEmit("x",(large+"1").c_str()));
    CHECK(!shviViceEventEmit("x","\xC0\x80")&&!shviViceEventEmit("x","\xE5\xAD"));
    CHECK(shviViceEventEmit("no-listener",nullptr)&&queue.empty());
    advance();CHECK(!sim.calls);

    for(int i=0;i<4096;++i)CHECK(shviViceEventSubscribe(first,"capacity",keep,nullptr)>0);
    CHECK(!shviViceEventSubscribe(first,"capacity",keep,nullptr));
    CHECK(shviViceEventEmit("capacity","stale"));
    removeOwner(first);advance();
    CHECK(queue.empty()&&slots.empty()&&received.empty()&&!sim.calls);

    loadingBatch=true;
    int staged=shviViceEventSubscribe(first,"test",keep,nullptr);
    CHECK(staged>0);loadingBatch=false;
    SetLastError(126);
    CHECK(!finishAttach(nullptr)&&GetLastError()==126&&!shviViceEventUnsubscribe(staged));
    loadingBatch=true;
    int active=shviViceEventSubscribe(first,"test",keep,nullptr);
    loadingBatch=false;
    CHECK(active>staged&&finishAttach(first));
    CHECK(shviViceEventEmit("test","")&&shviViceEventEmit("test",nullptr));
    CHECK(received.empty());advance();
    CHECK(received.size()==2&&received[0]=="test="&&received[1]=="test=null"&&!sim.calls);
    received.clear();CHECK(shviViceEventUnsubscribe(active)&&!shviViceEventUnsubscribe(active));
    int longId=shviViceEventSubscribe(first,name.c_str(),keep,nullptr);
    CHECK(longId&&shviViceEventEmit(name.c_str(),large.c_str()));
    advance();
    CHECK(received.size()==1&&received.front()==name+"="+large);
    received.clear();removeOwner(first);
    CHECK(shviViceEventSubscribe(first,"A.b:_-9",keep,&state));
    std::thread emitter([]{
        for(int n=0;n<1024;++n)CHECK(shviViceEventEmit("A.b:_-9",std::to_string(n).c_str()));
        CHECK(!shviViceEventEmit("A.b:_-9","overflow"));
    });
    emitter.join();
    CHECK(received.empty());advance();
    CHECK(received.size()==1024&&received.front()=="A.b:_-9=0!"&&received.back()=="A.b:_-9=1023!"&&!sim.calls);
    received.clear();removeOwner(first);

    CHECK(shviViceEventSubscribe(first,"x",firstHandler,nullptr));
    laterId=shviViceEventSubscribe(first,"x",keep,nullptr);
    mockedModule=second;
    CHECK(shviViceEventSubscribe(second,"x",keep,nullptr));
    mockedModule=first;
    CHECK(shviViceEventSubscribe(first,"second",keep,nullptr));
    CHECK(shviViceEventEmit("x","ready"));advance();
    CHECK(received.empty());advance();CHECK(received.size()==1&&received.front()=="second=deferred");
    received.clear();removeOwner(first);
    int bad1=shviViceEventSubscribe(first,"bad",cppFailure,nullptr);
    int bad2=shviViceEventSubscribe(first,"bad",sehFailure,nullptr);
    CHECK(bad1&&bad2&&shviViceEventSubscribe(first,"bad",keep,nullptr));
    CHECK(shviViceEventEmit("bad","1")&&shviViceEventEmit("bad","2"));advance();
    CHECK(!shviViceEventUnsubscribe(bad1)&&!shviViceEventUnsubscribe(bad2)&&logs==2&&received.size()==2);
    received.clear();removeOwner(first);
    CHECK(shviViceEventSubscribe(first,"wanted_changed",keep,nullptr));
    advance();CHECK(sim.wantedCalls==1&&!sim.carCalls&&!sim.deathCalls);
    unsigned before=sim.calls;tick();CHECK(sim.calls==before);
    removeOwner(first);

    CHECK(shviViceEventSubscribe(first,"*",keep,nullptr));
    advance();CHECK(received.empty());
    CHECK(shviViceEventEmit("utf8","\xE8\xBD\xA6"));advance();
    CHECK(received.size()==1&&received.front()=="utf8=\xE8\xBD\xA6");received.clear();
    sim.dead=1;sim.level=2;sim.car=7;advance();
    CHECK(received.size()==3&&received[0]=="player_died={}"&&received[1]=="entered_vehicle={}"&&
          received[2]=="wanted_changed={\"level\":2,\"was\":0}");
    received.clear();sim.car=8;advance();CHECK(received.empty());
    sim.dead=0;sim.car=0;advance();
    CHECK(received.size()==2&&received[0]=="player_spawned={}"&&received[1]=="left_vehicle={}");
    received.clear();sim.ped=2;advance();CHECK(received.size()==1&&received[0]=="player_spawned={}");
    received.clear();sim.dead=-1;sim.car=-1;sim.level=-1;advance();
    sim.dead=1;sim.car=9;sim.level=3;advance();CHECK(received.empty());
    sim.replace=true;sim.level=4;advance();sim.replace=false;advance();CHECK(received.empty());
    sim.crossFrame=true;sim.dead=0;advance();sim.crossFrame=false;advance();CHECK(received.empty());
    CHECK(shviViceEventEmit("old","stale"));
    ++motion_sample::clockState.epoch;++motion_sample::entering.epoch;
    sim.dead=1;sim.level=0;sim.car=0;advance();CHECK(received.empty());
    motion_fx::worldReady=false;before=sim.calls;advance();CHECK(sim.calls==before);
    motion_fx::worldReady=true;sim.ped=3;advance();CHECK(received.empty());
    reset(false);CHECK(!shviViceEventEmit("paused",nullptr));advance();
    g->viceHost=true;CHECK(!shviViceEventSubscribe(first,"bad",keep,nullptr));g->viceHost=false;
    g->guard.open=false;CHECK(!shviViceEventEmit("blocked",nullptr));reset(true);
    CHECK(slots.empty()&&queue.empty()&&resets>1024);
}
}
int main(){shvi::run();std::puts("events: passed");}
