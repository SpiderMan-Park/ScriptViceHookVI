// SPDX-License-Identifier: GPL-3.0-or-later
// Compile the actual client lifecycle against local doubles. The fixture
// starts after reader admission. No DLL, game or external host is loaded.
#include "../../compat/vice_client.h"
#include "core/vice_transport.h"
#include <shvi/vice.h>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#define CHECK(c) do { if(!(c)){std::fprintf(stderr,"client unload %d: %s\n",__LINE__,#c);std::exit(1);} }while(false)
namespace shvi {
using Name=std::string_view;
struct Trace {
    unsigned calls{},ticks{},resets{},detached{},withdrawn{},retired{},cards{},events{},layers{},styles{},stops{};
    bool busy{};
    std::vector<int> unloaded;
    std::set<uint64_t> queried;
} trace;
static bool callbackActive{},autoStartScheduled{},g_pluginsRun{};
static std::atomic<bool> g_startClaimed{};
static Name EngineHash(Name n){return n;}
namespace db {
struct Native {Name name;uint64_t id;bool deny{};};
struct Table {
    uint32_t peTimestamp{};
    Native natives[11]{
        {"GET_FRAME_COUNT",0x030EFF3E882056A7ull},
        {"ATTACH_ENTITY_TO_ENTITY",0x54F86920946442C7ull},
        {"BLIP_ADD_FOR_COORDS",0x09692FFDAAB262ACull},
        {"_0x98DF1D7AC33CD18C",0x98DF1D7AC33CD18Cull},
        {"_0x5841BD5608DDAE5F",0x5841BD5608DDAE5Full},
        {"_0x4F8D9BFB6F7973B3",0x4F8D9BFB6F7973B3ull},
        {"_0xAEF262DAD70A4BA1",0xAEF262DAD70A4BA1ull},
        {"DETACH_ENTITY",0x4071352C9B321629ull},
        {"REMOVE_PARTICLE_FX",0x863676D6BA6A670Aull},
        {"REMOVE_BLIP",0xB8555AB50D3C3625ull},
        {"SET_ENTITY_COORDS",0xF9F5FD94F97BC258ull}
    };
};
struct Catalog {
    Table table;
    bool Valid()const{return true;}
    uint64_t Id(Name n)const{
        for(auto& native:table.natives)if(native.name==n)return native.id;
        return 0;
    }
};
const Catalog& Embedded(){static const Catalog c;return c;}
}
// The owner/reader startup is not exercised. Refuse any unexpected attempt.
struct NativeTarget {};
struct Invoker {template<class T> Invoker(T,std::nullptr_t){}};
struct NativeIdIndex {NativeIdIndex()=default;explicit NativeIdIndex(const db::Table&){}};
namespace pe {
struct Module {
    struct {size_t size{};} image;
    static Module* FromLoaded(HMODULE){return nullptr;}
};
}
namespace profiles {constexpr struct {uint32_t build;size_t bytes;const char* id;} scarlett{1,0,"mock"};}
struct GameProfile {
    int AntiCheatModules(){return 0;}
    int OnlineCommandLineFlags(){return 0;}
    bool Matches(const auto&){return false;}
    bool OpenReaders(const pe::Module&){return false;}
    uint32_t Build(){return 0;}
};
using CallbackProfile=GameProfile;
static std::vector<std::unique_ptr<GameProfile>> CreateGta6Profiles(){return {};}
struct OnlineGuard {
    static constexpr unsigned kArmTicks=0;
    struct Result {bool ok;};
    static Result Check(int,int,const wchar_t*,auto){return {false};}
    bool Allowed(){return true;}
    bool Latched(){return false;}
    void Latch(const char*){std::abort();}
};
struct Plugin {int module;};
struct Core {
    struct {HMODULE exe{};std::wstring exeName,shviDir;} host;
    std::wstring pluginDir;
    std::unique_ptr<GameProfile> profile;
    std::string gameName,profileId;
    int antiCheat{},boundCount{};
    const vise_host_api_v1* viceHost{};
    int(*viceWorld)(int,shvi_entity_ref*,int){};
    bool freezeReload{},vicePlugins{},overlayAvailable{};
    std::unique_ptr<Invoker> invoker;
    NativeIdIndex nativeIds;
    struct {void LoadFile(const std::wstring&,size_t*){} bool Contains(Name){return false;}} denylist;
    struct {void SetBoundary(void(*)()){} } scheduler;
    Name waitHash;
    OnlineGuard guard;
    std::set<Name> bound;
    std::atomic<unsigned> accepted{},rejected{};
    std::vector<Plugin> plugins{{1},{2}};
    struct {void StopAll(){CHECK(!g_pluginsRun);++trace.stops;}} sounds;
};
static Core* g{};
static void ResetDispatch(){}
static bool ValidDir(const std::wstring&){return false;}
static bool SafeMode(const std::wstring&){return true;}
static void OverlayOffForLatch(){}
namespace log {void Init(const std::wstring&){}}
static void SHVI_LOG(const char*,...){}
static void OnTick(){++trace.ticks;}
static void LoadPlugins(){CHECK(g->vicePlugins && g->boundCount==5);}
static void RecordCount(){}
static bool UnloadPlugin(Plugin& p){
    CHECK(!g_pluginsRun && trace.detached && trace.stops && !trace.withdrawn);
    if(trace.busy)return false;
    trace.unloaded.push_back(std::exchange(p.module,0));return true;
}
static void WithdrawServices(){CHECK(trace.unloaded.size()==2);++trace.withdrawn;}
namespace image_route {void WarmRegisteredImages(){}}
namespace vice_directory {void admit(HMODULE,uint32_t,int(*)(const char*)){}void retire(){++trace.retired;}}
namespace vice_backend_input {
bool attach(HMODULE,HMODULE,client::Key){return true;}
void reset(){++trace.resets;}
void detach(){++trace.detached;}
void onKey(DWORD,WORD,BYTE,BOOL,BOOL,BOOL,BOOL){}
}
namespace input {struct Block {void Clear(){} }; Block State(){return {};}}
namespace vice_backend_draw {bool bind(auto){return true;}void reset(){}}
namespace vice_config {void shutdown(){}}
namespace vice_events {void reset(bool latch){CHECK(latch && trace.withdrawn);++trace.events;}}
namespace vice_layers {void reset(bool latch){CHECK(latch && trace.withdrawn);++trace.layers;}}
namespace vice_styles {void reset(bool latch) noexcept {
    CHECK(latch && trace.withdrawn && trace.layers==trace.styles+1);++trace.styles;
}}
namespace vice_cards {void reset(){CHECK(trace.withdrawn);++trace.cards;}}
namespace vice_control {void reset(){}}
namespace vice_hud {void reset(){}}
namespace vice_state {void reset(){}}
namespace vice_map {void reset(){}}
namespace resources {void Stop(){}}
namespace mount {void Stop(){}}
namespace draw {void FinishTick(bool publish){CHECK(!publish);}}
#include "core/vice_client.inc"
}

int main(){
    using namespace shvi;
    vise_host_api_v1 host{},other{};
    host.invoke_native=[](void*,uint64_t,vise_native_ctx_v1*)->vise_status_t{
        ++trace.calls;return VISE_ERR_UNAVAILABLE;
    };
    client::binding.host=&host;
    client::binding.started=true;
    client::binding.exists=[](uint64_t id)->BOOL{trace.queried.insert(id);return TRUE;};
    client::binding.feature=[](const char*){return 1;};
    client::external=true;
    g=new Core();
    g->viceHost=&host;
    g_pluginsRun=true;
    CHECK(client::startChildren());
    for(const auto& n:db::Embedded().table.natives){
        const bool allow=n.name=="GET_FRAME_COUNT" || n.name=="_0xAEF262DAD70A4BA1" ||
            n.name=="DETACH_ENTITY" || n.name=="REMOVE_PARTICLE_FX" || n.name=="REMOVE_BLIP";
        CHECK(g->bound.contains(n.name)==allow && trace.queried.contains(n.id)==allow);
    }
    client::link.turn(&host);
    client::link.beforeReload(&other);
    CHECK(!client::link.detach(&other) && trace.ticks==1 && !trace.resets && g_pluginsRun);
    client::link.beforeReload(&host);
    client::link.beforeReload(&host);
    client::link.turn(&host);
    CHECK(trace.resets==1 && !g_pluginsRun && trace.ticks==1);
    trace.busy=true;
    CHECK(!client::link.detach(&host) && g && client::external && !trace.withdrawn && !trace.retired);
    CHECK(!trace.layers && !trace.styles && !trace.events && !trace.cards && !trace.calls);
    trace.busy=false;
    CHECK(client::link.detach(&host) && !g && !client::external && !client::binding.host);
    CHECK(trace.unloaded==std::vector<int>({2,1}));
    CHECK(trace.withdrawn==1 && trace.retired==1 && trace.layers==1 && trace.styles==1 && trace.events==1 && trace.cards==1);
    CHECK(!client::link.detach(&host) && !trace.calls);
    // Failed initialization also calls detach, without ever starting readers.
    client::binding.host=&host;client::external=true;
    CHECK(client::link.detach(&host) && !g && !client::external && trace.retired==2 && !trace.calls);
    CHECK(trace.withdrawn==1 && trace.layers==1 && trace.styles==1 && trace.events==1 && trace.cards==1);
    std::puts("PASS client unload: lease admission, owner, drain failure, reverse unload, retirement, no native calls.");
}
