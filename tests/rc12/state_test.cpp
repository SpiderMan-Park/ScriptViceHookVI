// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone gameState test. The real read path and publication logic run
// against a bounded mock of the authorized script turn and native interface.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <mutex>
#include <string_view>
#include <thread>

#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"state check failed at %d: %s\n",__LINE__,#x);std::abort();} }while(false)
namespace shvi {
using U=uint64_t;
struct shvi_entity_ref { U lo{},hi{}; };
constexpr int SHVI_E_FAILED=-2;
struct Stage { U result[2]{4,7}; int error{}; };
thread_local Stage staging;
static std::mutex serviceMutex;
static std::atomic<bool> g_pluginsRun{true};
static bool available=true,permitted=true;
static U nowMs=1000;
static U GetTickCount64(){return nowMs;}
static int motionFxFlag(U v){return uint8_t(v)<=1?int(uint8_t(v)):-1;}
namespace vice_control {static std::atomic<unsigned> stacked{};}
namespace motion_fx {static thread_local bool inGameTick{};}
namespace motion_sample {
struct Stamp { U epoch=5; uint32_t frame=100; } entering;
static bool clockRead=true,reading=false;
static int identity;
static void* identityOf(shvi_entity_ref ref){return ref.lo==66 && ref.hi==77?&identity:nullptr;}
}
namespace vice_world {
static bool published(){return available;}
static bool ready(){return available && permitted && !motion_sample::reading && motion_fx::inGameTick;}
static bool empty(shvi_entity_ref ref){return !(ref.lo||ref.hi);}
static bool same(shvi_entity_ref x,shvi_entity_ref y){return x.lo==y.lo && x.hi==y.hi;}
struct Turn {
    Stage original=staging;
    U epoch=motion_sample::entering.epoch;
    Turn(){CHECK(ready());motion_sample::reading=true;}
    ~Turn(){staging=original;motion_sample::reading=false;}
    bool live()const{return permitted && available && motion_fx::inGameTick && epoch==motion_sample::entering.epoch;}
};
static std::string_view missing;
static bool bound(std::string_view s){return s!=missing;}
}
namespace toolkit {
static int count=0,peds=0;
static bool changedPed=false,badFrame=false,fail=false;
static int in=0,out=0;
static bool call(std::string_view name,std::initializer_list<U> args,U& raw){
    CHECK(motion_fx::inGameTick && motion_sample::reading && permitted && available);
    ++count;
    staging.error=0;
    staging.result[1]=0;
    if(name=="GET_FRAME_COUNT")raw=motion_sample::entering.frame+(badFrame?1u:0u);
    else if(name=="GET_IS_LOADING_SCREEN_ACTIVE")raw=0;
    else if(name=="IS_SCREEN_FADED_OUT")raw=0xabcdef01;
    else if(name=="IS_SCREEN_FADING_IN")raw=U(in);
    else if(name=="IS_SCREEN_FADING_OUT")raw=U(out);
    else if(name=="IS_PLAYER_SWITCH_IN_PROGRESS")raw=0;
    else if(name=="_IS_CUTSCENE_PLAYING"){
        if(fail){staging.error=SHVI_E_FAILED;return false;}
        raw=1;
    }
    else if(name=="PLAYER_PED_ID"){raw=66;staging.result[1]=(++peds%2==0 && changedPed)?78:77;}
    else if(name=="DOES_ENTITY_EXIST" || name=="IS_PED_DEAD_OR_DYING"){
        const bool dying=name=="IS_PED_DEAD_OR_DYING";
        CHECK(args.size()==(dying?3u:2u) && args.begin()[0]==66 && args.begin()[1]==77);
        CHECK(!dying || args.begin()[2]==1);
        raw=1;
    }else CHECK(false);
    return true;
}
}
#define SHVIX extern "C"
#include "../../src/core/vice_state.inc"
#undef SHVIX
}

int main(){
    using namespace shvi;
    using namespace vice_state;
    uint32_t known{};
    constexpr uint32_t all=1u|2u|4u|64u|128u|256u|2048u|0x80000000u;
    constexpr uint32_t base=2u|128u|256u;
    motion_fx::inGameTick=true;
    tick();
    CHECK(!toolkit::count);
    CHECK(gameState(&known)==base && known==all);
    CHECK(!motion_sample::reading && staging.result[1]==7);
    const auto first=toolkit::count;
    CHECK(first>0);
    tick();
    CHECK(gameState(nullptr)==base && toolkit::count==first);
    vice_control::stacked=1;
    CHECK(gameState(nullptr)==(base|menu));
    vice_control::stacked=0;
    nowMs+=249;
    CHECK(gameState(nullptr)==base);
    ++nowMs;
    tick();
    CHECK(gameState(&known)==notReady && known==(notReady|menu) && toolkit::count==first);
    auto frame=[](){++motion_sample::entering.frame;tick();};
    vice_world::missing="IS_SCREEN_FADING_IN";
    frame();
    CHECK(gameState(&known)==base && known==(all&~fading));
    toolkit::out=1;
    frame();
    CHECK(gameState(&known)==(base|fading) && known==all);
    vice_world::missing={};
    toolkit::in=9;toolkit::out=0;
    frame();
    CHECK(gameState(&known)==base && known==(all&~fading));
    toolkit::in=0;
    toolkit::changedPed=true;
    frame();
    CHECK(gameState(&known)==((base&~dead)|notReady) && known==(all&~dead));
    toolkit::changedPed=false;
    toolkit::badFrame=true;
    frame();
    CHECK(gameState(&known)==notReady && known==(notReady|menu));
    toolkit::badFrame=false;
    toolkit::fail=true;
    const int beforeFailure=toolkit::peds;
    frame();
    CHECK(gameState(&known)==notReady && known==(notReady|menu) && toolkit::peds==beforeFailure);
    toolkit::fail=false;
    ++motion_sample::entering.epoch;
    tick();
    CHECK(gameState(&known)==base && known==all);
    available=false;
    CHECK(gameState(&known)==notReady && known==notReady);
    reset();
    available=true;
    const auto beforeWorker=toolkit::count;
    std::thread worker([&](){CHECK(gameState(&known)==notReady && known==(notReady|menu));});
    worker.join();
    CHECK(toolkit::count==beforeWorker);
    motion_sample::clockRead=false;
    tick();
    const auto afterTurn=toolkit::count;
    std::thread reader([&](){CHECK(gameState(&known)==base && known==all);});
    reader.join();
    CHECK(toolkit::count==afterTurn && afterTurn>beforeWorker);
    permitted=false;
    frame();
    CHECK(gameState(&known)==notReady && known==(notReady|menu) && toolkit::count==afterTurn);
    permitted=true;
    frame();
    CHECK(gameState(&known)==base && known==all);
    g_pluginsRun=false;
    CHECK(gameState(&known)==notReady && known==notReady);
    reset();
    std::puts("gameState read, known mask, lifetime and worker checks passed.");
    return 0;
}
