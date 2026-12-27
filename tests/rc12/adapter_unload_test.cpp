// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real callback adapter with an in-process host and no DLLs.
#include <windows.h>
#include <vise.h>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include "core/game_profile.h"
#include "core/profiles.h"
#include "core/online_guard.cpp"

#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"adapter %d: %s\n",__LINE__,#x);std::exit(1);} }while(false)
namespace shvi {
void log::Write(const char*,...){}
namespace build { constexpr char version[]="fixture"; }
namespace db {
struct Catalog { int table{}; std::string toName; bool Valid()const{return true;} };
Catalog Embedded(){return {};}
}
int NativeIdIndex(int){return 0;}
std::wstring ModsShviDir(){return L"fixture";}
bool SafeMode(const std::wstring&){return false;}
std::atomic<bool> autoStartScheduled{},g_startClaimed{},g_pluginsRun{};
bool t_inTickCallback{};
int staging{},withdrawn{},stopped{},ticks{},failedModule{};
std::vector<int> unloads;
void (*duringTick)(){};
struct Module {int module;};
struct Core {
    std::unique_ptr<GameProfile> profile;
    std::string gameName;
    std::vector<std::wstring_view> antiCheat;
    std::wstring pluginDir;
    struct {std::wstring shviDir;} host;
    OnlineGuard guard;
    bool portable{},adapterNatives{};
    int boundCount{},nativeIds{},frameNo{};
    DWORD scriptTid{};
    const vise_host_api_v1* adapter{};
    vise_handle_t tick{};
    std::vector<Module> plugins{{1},{2},{3}};
    struct {void Drain(void(*)()){}} messages,menus;
    struct {void SetBoundary(void(*)()){} void KillAll(){} void Tick(){}} scheduler;
    struct {void RunAfter(void(*)()){++ticks;if(duringTick)duringTick();}} tickCallbacks;
};
Core* g{};
bool UnloadPlugin(Module& m){
    CHECK(!g_pluginsRun && !t_inTickCallback);
    unloads.push_back(m.module);
    if(m.module==failedModule)return false;
    m.module=0;
    return true;
}
void WithdrawServices(){++withdrawn;}
namespace vice_config {void shutdown(){++stopped;}}
namespace vice_control {void reset(){++stopped;}}
namespace vice_state {void reset(){++stopped;}}
namespace vice_hud {void reset(){++stopped;}}
namespace resources {void Stop(){++stopped;}}
namespace mount {void Stop(){++stopped;}}
namespace draw {void FinishTick(bool){}}
void ResetDispatch(){}
void DrainGuestEvents(){}
void ClosePluginFrame(){}
void LoadPlugins(){}
void RecordCount(){}
#include "../../src/core/adapter.inc"

struct Call {
    vise_tick_fn fn{};
    void* user{};
    void run()const{fn(user,0);}
};
struct Host {
    vise_host_api_v1 api{};
    Call call;
    int removes{};
    bool refuse{};
    Host(){
        api.size=sizeof(api);api.ctx=this;
        api.abi_major=VISE_ABI_MAJOR;api.abi_minor=VISE_ABI_MINOR;
        api.register_tick=[](void* ctx,vise_tick_fn fn,void* user,vise_handle_t* out){
            auto& h=*static_cast<Host*>(ctx);
            h.call={fn,user};*out={1,1};
            return h.refuse?VISE_ERR_INTERNAL:VISE_OK;
        };
        api.unregister_tick=[](void* ctx,vise_handle_t){
            ++static_cast<Host*>(ctx)->removes;return VISE_ERR_UNAVAILABLE;
        };
        api.query_capability=[](void*,vise_str_view_t,int32_t* out){*out=1;return VISE_OK;};
        api.invoke_native=[](void*,uint64_t,vise_native_ctx_v1*)->vise_status_t{std::abort();};
    }
    vise_status_t start(){vise_plugin_info_v1 info{};return vise_plugin_init(&api,&info);}
};
void exercise(){
    Host a,b;
    CHECK(a.start()==VISE_OK);
    auto old=a.call;
    old.run();
    vise_plugin_shutdown(&b.api);
    CHECK(g && ticks==1 && !a.removes);
    vise_plugin_shutdown(&a.api);
    CHECK(!g && a.removes==1 && withdrawn==1 && stopped==6);
    CHECK(unloads==std::vector<int>({3,2,1}));
    b.refuse=true;
    CHECK(b.start()==VISE_ERR_INTERNAL && !g);
    auto rejected=b.call;
    b.refuse=false;
    CHECK(b.start()==VISE_OK);
    old.run();rejected.run();
    CHECK(!g->frameNo && ticks==1);
    b.call.run();
    CHECK(ticks==2 && g->frameNo==1);
    vise_plugin_shutdown(&b.api);
    CHECK(!g && b.removes==1);

    portableAdapter=a.api;
    vise_plugin_info_v1 info{};
    CHECK(StartCallbackHost(&portableAdapter,&info,1)==VISE_OK);
    b.call.run();
    CHECK(!g->frameNo);
    HostStep(nullptr,0);
    CHECK(g->frameNo==1);
    vise_plugin_shutdown(&portableAdapter);
    CHECK(!g && withdrawn==3);

    // Reuse the same table and handle. Stop inside a tick with a busy
    // consumer. Its provider must survive and no shutdown may be replayed.
    CHECK(a.start()==VISE_OK);
    old.run();
    CHECK(!g->frameNo);
    unloads.clear();failedModule=2;
    duringTick=[](){vise_plugin_shutdown(g->adapter);CHECK(g && pendingStop);};
    a.call.run();
    CHECK(g && !callbackActive && !g_pluginsRun && !pendingStop);
    CHECK(!g->adapterNatives && g->guard.Latched());
    CHECK(unloads==std::vector<int>({3,2}) && withdrawn==3 && stopped==18);
    a.call.run();vise_plugin_shutdown(&a.api);
    CHECK(g->frameNo==1 && a.removes==3 && unloads.size()==2 && b.start()!=VISE_OK);
    delete std::exchange(g,nullptr); // fixture owns the retained doubles
}
}
int main(){shvi::exercise();std::puts("PASS adapter: stale ticks, host switch, deferred stop, retained providers");}
