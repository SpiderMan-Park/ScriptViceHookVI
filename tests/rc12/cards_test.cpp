// SPDX-License-Identifier: GPL-3.0-or-later
// Verify.ps1 builds individual tests as one translation unit. Real draw queue,
// HUD validation and layer recording; no plugin, game, graphics device or clock waits.
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <type_traits>
#include "../../src/engine/draw.cpp"
#include "../../src/core/joaat.h"
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"%d: %s\n",__LINE__,#x);std::exit(1);} } while(0)

namespace shvi {
struct Core{
    bool overlayAvailable=true,viceHost{},portable{},adapter{};
    struct Guard {bool allowed=true;bool Allowed()const{return allowed;}} guard;
    std::atomic<HMODULE> retiring{};
};
static Core state;
static Core* g=&state;
static std::atomic<bool> g_pluginsRun{true};
static std::mutex serviceMutex;
static int moduleA{},moduleB{},logs{},reads{},canvasDepth{};
static void* mockOwner=&moduleA;
static bool script=true,nativeBound=true,canRead=true;
static DWORD mockFocus=1;
static ULONGLONG nowMs=100;
static void* canvasOwner(void*){return mockOwner;}
static bool CanDispatch(){return script&&g->guard.Allowed();}
static DWORD getFocusEpoch(){return mockFocus;}
static int motionFxFlag(uint64_t n){return int(n);}
static int ProbeCapability(const char*){return 1;}
static uint32_t ApiGameBuild(){return 1794606036u;}
static uint32_t EngineHash(const char* s){return Joaat(s);}
static int ApiNativeExists(uint32_t){return nativeBound;}
static constexpr int SHVI_E_UNSUPPORTED=-1,SHVI_OK=0;
static int ApiHudHelpShow(const char*,int,uint64_t*){std::abort();}
static int ApiHudHelpClear(uint64_t){std::abort();}
struct Staging{int value=77;};
static Staging staging;
namespace vice {static int text(const char*,char*,int){std::abort();}}
namespace vice_control {static bool muted(void*){return false;}}
namespace vice_backend_draw {static bool active(){return false;}}
namespace overlay {
constexpr float kTextScale=.06f;
struct Status{bool attached=true,disabled=false;};
static Status status;
static Status GetStatus(){return status;}
}
namespace motion_sample {struct Clock{uint64_t epoch=2;};static Clock clockState;}
namespace motion_fx {static bool worldReady=true;static bool ready(){return CanDispatch()&&!g->portable&&!g->adapter;}}
namespace vice_world {
static bool published(){return !g->portable&&!g->adapter&&g->guard.Allowed();}
static bool bound(const char* key){return nativeBound&&std::strcmp(key,"_0x333B03B7D4BE2E66")==0;}
}
namespace toolkit {
static bool call(const char* key,std::initializer_list<uint64_t> args,uint64_t& result){
    CHECK(std::strcmp(key,"_0x333B03B7D4BE2E66")==0);
    CHECK(args.size()==2&&*args.begin()==12&&*(args.begin()+1)==42);
    ++reads;staging.value=3;result=6;return nativeBound&&canRead;
}
}
#define GetTickCount64() nowMs
#define SHVIX extern "C"
#define SHVI_LOG(...) (++logs)
#include "../../src/core/vice_layers.inc"
#include "../../src/core/vice_hud.inc"
#include "../../src/core/vice_cards.inc"
#undef SHVI_LOG
#undef SHVIX
#undef GetTickCount64

static_assert(std::is_same_v<decltype(&hudTextCard),int(*)(const char*,const char*,uint64_t,float,int)>);
static_assert(std::is_same_v<decltype(&hudTextCardStatus),int(*)(int)>);
static_assert(std::is_same_v<decltype(&hudTextCardOpened),BOOL(*)(int)>);
static_assert(std::is_same_v<decltype(&hudTextCardClear),void(*)(int)>);
static auto tick(){
    vice_hud::drawFrame();
    vice_cards::tick();
    if(!vice_layers::publish())draw::FinishTick(true);
    return draw::List().Front();
}
static int send(const char* text="hello"){return hudTextCard("发件人",text,0,1.f,0);}
static void run(){
    CHECK(vice_layers::paint());
    CHECK(!send()&&logs==1);
    CHECK(ViceHudFeature("hudTextCard")==-1&&ViceCardsFeature("other")==-1);
    CHECK(!vice_cards::enabled.load());
    vice_cards::setOverlay(true);
    CHECK(vice_cards::enabled.load()&&ViceCardsFeature("shviHudTextCardOverlay")==-1);
    CHECK(!ViceCardsFeature("hudTextCard")&&!ViceCardsFeature("hudTextCardOpened")&&!ViceCardsFeature("hudTextCardClear"));
    CHECK(ViceCardsFeature("hudTextCardStatus")==1);
    CHECK(!hudTextCard(nullptr,"t",0,1,0)&&!send("")&&!send("x\n")&&!send("\xc0\x80"));
    CHECK(!hudTextCard("a","b",0,0,0)&&!hudTextCard("a","b",0,61,0)&&!hudTextCard("a","b",0,NAN,0));
    CHECK(!hudTextCard("a","b",1,1,0)&&!hudTextCard("a","b",0,1,1)&&!hudTextCard("a","b",0,1,-1));
    CHECK(!send(std::string(256,'x').c_str())&&tick()->empty());
    script=false;CHECK(!send()&&hudTextCardStatus(42)==-1);script=true;
    g->guard.allowed=false;CHECK(!send()&&!ViceCardsFeature("hudTextCardStatus"));g->guard.allowed=true;
    g->viceHost=true;CHECK(!send());g->viceHost=false;
    overlay::status.disabled=true;CHECK(!send());overlay::status.disabled=false;
    mockFocus=0;CHECK(!send());mockFocus=1;
    g->retiring.store(static_cast<HMODULE>(mockOwner));CHECK(!send());g->retiring.store(nullptr);

    const int other=layerBegin(0);CHECK(other>0);
    draw::Rect(.2f,.2f,.3f,.1f,1);
    std::string body;
    for(int i=0;i<85;++i)body+="风";
    const int id=hudTextCard("标题",body.c_str(),0,60,0);
    CHECK(id>0);body.clear();
    layerEnd();layerDraw(other,0,0);
    auto firstFrame=tick();
    CHECK(firstFrame->size()==6&&firstFrame->front().rgba==1);
    auto shown=firstFrame->back().text;
    CHECK(shown.find('\n')!=std::string::npos);
    std::erase(shown,'\n');
    CHECK(shown.size()==255&&vice_hud::valid(shown.c_str()));
    CHECK(!hudTextCardOpened(id)&&hudTextCardStatus(id)==-1&&!reads);
    mockOwner=&moduleB;hudTextCardClear(id);CHECK(tick()->size()==5);
    const int newer=send("正文");
    CHECK(newer>id&&tick()->back().text=="正文");
    vice_cards::removeOwner(mockOwner);
    CHECK(tick()->back().text==firstFrame->back().text);
    mockOwner=&moduleA;hudTextCardClear(id);
    CHECK(tick()->empty()&&hudTextCardStatus(id)==-1&&!reads);
    layerFree(other);
    CHECK(send());nowMs+=999;CHECK(!tick()->empty());
    ++nowMs;CHECK(tick()->empty());
    CHECK(send());++motion_sample::clockState.epoch;CHECK(tick()->empty());
    CHECK(send());mockFocus=0;CHECK(tick()->empty());mockFocus=1;CHECK(!tick()->empty());
    vice_cards::reset();CHECK(tick()->empty());
    for(int i=0;i<16;++i)CHECK(send());
    CHECK(!send());vice_cards::setOverlay(false);
    CHECK(!send()&&tick()->empty()&&!reads);
    CHECK(hudTextCardStatus(42)==6&&reads==1&&staging.value==77);
    canRead=false;CHECK(hudTextCardStatus(42)==-1&&staging.value==77);
    nativeBound=false;CHECK(ViceCardsFeature("hudTextCardStatus")==0);
    CHECK(!hudTextCardOpened(42));hudTextCardClear(42);
    vice_hud::removeOwner(mockOwner);vice_hud::reset();
    vice_layers::removeOwner(mockOwner);vice_layers::reset(true);
}
}
int main(){shvi::run();std::puts("PASS text-card overlay, isolation, expiry and native status separation");}
