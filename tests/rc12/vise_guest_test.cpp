// SPDX-License-Identifier: GPL-3.0-or-later
// One process, one image. Exercise the production guest, callback list and
// SDK runtime lookup without loading a game, another module, or any ASI.
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>
#include <shvi/shvi.h>
#include <shvi/vise_guest.h>
#include "core/callbacks.h"
#include "core/overlay_d3d12.h"
#include "core/vise_events.h"

#define CHECK(expr) do{if(!(expr)){std::fprintf(stderr,"VISE guest check failed %d: %s\n",__LINE__,#expr);std::exit(1);}}while(0)

// Only the name-to-module lookup is redirected. The SDK checks the actual
// service table, and GetProcAddress resolves this executable's own exports.
static bool runtimeVisible=true;
static HMODULE fixtureImage(const wchar_t* name){
    CHECK(name&&std::wcscmp(name,L"ScriptHookVI.dll")==0);
    return runtimeVisible?GetModuleHandleW(nullptr):nullptr;
}
#define GetModuleHandleW fixtureImage
#include <shvi/vise_runtime.h>
#undef GetModuleHandleW

namespace shvi {
namespace log {
void Write(const char*,...){}
void WriteMessage(uint32_t,const char*,size_t) noexcept {}
bool ReadHistory(uint64_t after,bool (*fn)(void*,uint64_t,uint32_t,const char*,size_t),void* user,uint64_t* last) noexcept {
    if(after>=7)return true;
    if(!fn(user,7,3,"test",4))return false;
    *last=7;
    return true;
}
}
namespace overlay {
void EndHudCallback(const shvi_vise_draw_v1*){}
int RegisterPresent(PresentFn,void*){return SHVI_E_UNSUPPORTED;}
int UnregisterPresent(PresentFn,void*){return SHVI_E_UNSUPPORTED;}
int RegisterHud(shvi_vise_hud_fn,void*){return SHVI_E_UNSUPPORTED;}
int UnregisterHud(shvi_vise_hud_fn,void*){return SHVI_E_UNSUPPORTED;}
}
namespace input {
constexpr unsigned kBlockAll=1;
struct Input {bool Blocks(unsigned,ULONGLONG)const{return false;}};
static Input State(){return {};}
}
namespace profiles {
struct Profile {uint32_t id{},build{};const char* version{};};
static Profile* Match(uint32_t,size_t,unsigned){return nullptr;}
}
namespace db {
struct Database {
    uint64_t Id(uint64_t)const{return 0;}
    uint64_t Normalize(uint64_t)const{return 0;}
};
static const Database& Embedded(){static const Database data;return data;}
}
static unsigned unsupported{};
struct FiberScheduler {
    static void* Owner(){return nullptr;}
    static void Wait(uint32_t){++unsupported;}
    void RemoveOwner(void*){++unsupported;}
    void DropOwnerNow(void*){++unsupported;}
    int Add(void*,void(*)(void*),void*,int,const cost::Ticket&){++unsupported;return 0;}
};
struct Host {
    struct Guard {bool blocked{};bool Latched()const{return blocked;}} guard;
    struct Image {void* exe{};} host;
    GuestEvents events;
    CallbackList<> tickCallbacks;
    CallbackList<uint32_t,int> keys;
    FiberScheduler scheduler;
    std::atomic<uint32_t> keyEpoch{};
    uint32_t profileId{};
    bool adapter{};
};
static Host fixture;
static Host* g=&fixture;
static shvi_api g_api{};
static bool g_pluginsRun=true;
static bool runtimeAvailable=true;
static thread_local HMODULE initializingModule{};
static thread_local bool guestNoYield{};
struct Staging {int error{};uint64_t result[4]{};};
static thread_local Staging staging;
static unsigned resets{};
static void ResetDispatch(){staging={};++resets;}
static bool HasCapability(std::string_view name){return runtimeAvailable&&name==SHVI_VISE_RUNTIME_SERVICE;}
static bool WaitInScript(uint32_t){return false;}
static bool CanDispatch(){return false;}
static void* ApiGameImage(size_t*){return nullptr;}
static uint32_t ApiGameBuild(){return 0;}
static uint64_t EngineHash(std::string_view){return 0;}
static bool Conflict(uint64_t){return false;}
static int ApiNativeExists(uint64_t){return 0;}
static void ApiNativeInit(uint64_t){++unsupported;}
static void ApiNativePush64(uint64_t){++unsupported;}
static uint64_t* ApiNativeCall(){++unsupported;return staging.result;}
static HMODULE ModuleOf(const void* address){
    HMODULE owner{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        static_cast<LPCWSTR>(address),&owner);
    return owner;
}
#include "core/vise_guest.inc"
}

extern "C" __declspec(dllexport) const void* shvi_query_service(const char* name,uint32_t major){
    CHECK(name&&std::strcmp(name,SHVI_VISE_RUNTIME_SERVICE)==0&&major==1);
    static const shvi_vise_runtime_v1 service{sizeof(service),1,0,shvi::ViseGuest::Bind};
    return &service;
}

namespace {
using namespace shvi;
struct Client {
    const vise_host_api_v1* host{};
    vise_handle_t token{};
    unsigned ticks{},exits{},innerCalls{};
};
static Client client;
static void VISE_CALL callback(void* user,double dt){
    CHECK(user==&client&&client.host);
    CHECK(ViseGuest::activeGuest==client.host->ctx&&ViseGuest::opening==nullptr);
    CHECK(dt>=0&&(!client.ticks?dt==0:true));
    CHECK(!shvi_vise_runtime(client.host,SHVI_THIS_MODULE));
    vise_handle_t late{3,9};
    CHECK(client.host->register_tick(client.host->ctx,callback,&client,&late)==VISE_ERR_INVALID_ARG);
    CHECK(!late.id&&!late.generation);
    ++client.ticks;
}
static vise_status_t VISE_CALL nested(const vise_host_api_v1*,vise_plugin_info_v1*){
    ++client.innerCalls;return VISE_ERR_INTERNAL;
}
static vise_status_t VISE_CALL denied(const vise_host_api_v1* host,vise_plugin_info_v1*){
    CHECK(!shvi_vise_runtime(host,SHVI_THIS_MODULE));
    return VISE_ERR_NOT_SUPPORTED;
}
static vise_status_t VISE_CALL accepted(const vise_host_api_v1* host,vise_plugin_info_v1* info){
    if(client.host)return VISE_ERR_ALREADY_REGISTERED;
    CHECK(host&&info&&info->size==sizeof(*info)&&vise_host_compatible(host));
    auto* guest=static_cast<ViseGuest*>(host->ctx);
    CHECK(guest&&ViseGuest::opening==guest&&guest->accepting);
    CHECK(!guest->usesRuntime);
    int32_t supported=1;
    const auto* ext=shvi_vise_guest_v110(host);
    CHECK(ext && host->size==240 && host->abi_minor==10);
    CHECK(host->query_capability(guest,{"pause_menu",10},&supported)==VISE_OK && !supported);
    CHECK(host->query_capability(guest,{"hooks",5},&supported)==VISE_OK && !supported);
    CHECK(host->query_capability(guest,{"log_read",8},&supported)==VISE_OK && supported==1);
    vise_handle_t missing{1,1};
    CHECK(ext->register_pause_entry(guest,nullptr,&missing)==VISE_ERR_NOT_SUPPORTED && !missing.id);
    missing={1,1};
    CHECK(ext->register_hook(guest,nullptr,&missing)==VISE_ERR_NOT_SUPPORTED && !missing.id);
    uint64_t last{};
    unsigned rows{};
    auto read=[](void* u,uint64_t seq,vise_log_level_t level,vise_str_view_t text){
        ++*static_cast<unsigned*>(u);
        CHECK(seq==7 && level==VISE_LOG_WARN && text.len==4 && !std::memcmp(text.data,"test",4));
    };
    CHECK(ext->read_log(guest,5,nullptr,&rows,&last)==VISE_ERR_INVALID_ARG && last==5);
    CHECK(ext->read_log(guest,5,read,&rows,&last)==VISE_OK && last==7 && rows==1);
    CHECK(ext->read_log(guest,last,read,&rows,&last)==VISE_OK && last==7 && rows==1);
    int32_t enabled{};
    const vise_str_view_t service{SHVI_VISE_RUNTIME_SERVICE,sizeof(SHVI_VISE_RUNTIME_SERVICE)-1};
    CHECK(host->query_capability(guest,service,&enabled)==VISE_OK&&enabled==1);
    const auto copy=*host;
    int stack{};
    CHECK(!shvi_vise_runtime(&copy,SHVI_THIS_MODULE));
    CHECK(!shvi_vise_runtime(nullptr,SHVI_THIS_MODULE));
    CHECK(!shvi_vise_runtime(host,nullptr)&&!shvi_vise_runtime(host,&stack));
    runtimeVisible=false;CHECK(!shvi_vise_runtime(host,SHVI_THIS_MODULE));runtimeVisible=true;
    runtimeAvailable=false;CHECK(!shvi_vise_runtime(host,SHVI_THIS_MODULE));runtimeAvailable=true;
    g->guard.blocked=true;CHECK(!shvi_vise_runtime(host,SHVI_THIS_MODULE));g->guard.blocked=false;
    std::thread other([&]{
        CHECK(!shvi_vise_runtime(host,SHVI_THIS_MODULE));
        vise_handle_t wrong{};
        CHECK(host->register_tick(guest,callback,&client,&wrong)==VISE_ERR_INVALID_ARG);
    });
    other.join();
    ViseGuest inner(guest->owner);
    CHECK(inner.Start(nested)==SHVI_E_NOT_READY&&!inner.events.open);
    CHECK(guest->Start(nested)==SHVI_E_NOT_READY&&guest->events.open);
    CHECK(!client.innerCalls&&ViseGuest::opening==guest&&guest->accepting);
    CHECK(!guest->usesRuntime);
    CHECK(shvi_vise_runtime(host,SHVI_THIS_MODULE)==&g_api);
    CHECK(shvi_vise_runtime(host,guest->owner)==&g_api);
    CHECK(shvi_vise_runtime(host,&client)==&g_api&&guest->usesRuntime);
    CHECK(host->register_tick(guest,callback,&client,&client.token)==VISE_OK);
    CHECK(client.token.id&&client.token.generation==guest->generation);
    // VISE allows distinct registration handles. Removing one must not
    // silently unregister the first even for the same function and user.
    vise_handle_t extra{};
    CHECK(host->register_tick(guest,callback,&client,&extra)==VISE_OK&&extra.id!=client.token.id);
    CHECK(host->unregister_tick(guest,extra)==VISE_OK);
    CHECK(host->unregister_tick(guest,extra)==VISE_ERR_NOT_FOUND);
    client.host=host;
    *info={sizeof(*info),VISE_ABI_MAJOR,VISE_ABI_MINOR,{"guest",5},{"1",1},{"test",4}};
    return VISE_OK;
}
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host){
    if(!host||host!=client.host)return;
    CHECK(!shvi_vise_runtime(host,SHVI_THIS_MODULE));
    CHECK(!shvi::ViseGuest::activeGuest&&!shvi::ViseGuest::opening);
    CHECK(!shvi::g->tickCallbacks.Size());
    CHECK(host->unregister_tick(host->ctx,client.token)==VISE_OK);
    client.host=nullptr;
    ++client.exits;
}

int main(){
    using namespace shvi;
    const auto image=GetModuleHandleW(nullptr);
    CHECK(image&&ModuleOf(SHVI_THIS_MODULE)==image&&SHVI_THIS_MODULE!=image);
    CHECK(ModuleOf(&client)==image&&GetProcAddress(image,"vise_plugin_shutdown"));
    auto pretend=reinterpret_cast<HMODULE>(&client);
    ViseGuest guest(image);
    CHECK(!shvi_vise_runtime(&guest.api,SHVI_THIS_MODULE));
    CHECK(guest.Start(nullptr)==SHVI_E_NOT_READY&&!guest.events.open);
    initializingModule=pretend;
    ViseGuest foreign(pretend);
    CHECK(foreign.Start(denied)==SHVI_E_FAILED&&!foreign.usesRuntime);
    ViseGuest wrongInit(image);
    CHECK(wrongInit.Start(denied)==SHVI_E_FAILED&&!wrongInit.usesRuntime);
    CHECK(!ViseGuest::opening&&!g->tickCallbacks.Size());
    initializingModule=image;
    CHECK(guest.Start(accepted)==SHVI_OK&&guest.initialized&&guest.usesRuntime);
    CHECK(g->tickCallbacks.Size()==1&&client.host==&guest.api&&!ViseGuest::opening);
    // A rejected second init must not retire the already-running client.
    CHECK(guest.Start(accepted)==SHVI_E_NOT_READY&&guest.events.open);
    CHECK(guest.initialized&&client.host==&guest.api&&g->tickCallbacks.Size()==1&&!client.exits);
    initializingModule=nullptr;
    CHECK(!shvi_vise_runtime(&guest.api,SHVI_THIS_MODULE));
    g_pluginsRun=false;g->tickCallbacks.Run();g_pluginsRun=true;
    g->guard.blocked=true;g->tickCallbacks.Run();g->guard.blocked=false;
    CHECK(!client.ticks);
    g->tickCallbacks.Run();g->tickCallbacks.Run();
    CHECK(client.ticks==2&&resets==2&&!ViseGuest::activeGuest);
    auto stale=client.token;
    ++stale.generation;
    CHECK(guest.api.unregister_tick(guest.api.ctx,stale)==VISE_ERR_NOT_FOUND);
    vise_plugin_shutdown(&wrongInit.api);
    CHECK(!client.exits&&client.host==&guest.api);
    guest.Stop();guest.Stop();
    CHECK(client.exits==1&&!client.host&&!guest.initialized&&!g->tickCallbacks.Size());
    g->tickCallbacks.Run();CHECK(client.ticks==2);
    CHECK(!shvi_vise_runtime(&guest.api,SHVI_THIS_MODULE));

    ViseGuest next(image);
    stale=client.token;
    initializingModule=image;
    CHECK(next.Start(accepted)==SHVI_OK);
    initializingModule=nullptr;
    CHECK(next.api.unregister_tick(next.api.ctx,stale)==VISE_ERR_NOT_FOUND);
    CHECK(client.token.generation!=stale.generation);
    g->tickCallbacks.Run();CHECK(client.ticks==3);
    next.Stop();
    CHECK(client.exits==2&&!g->tickCallbacks.Size()&&!g->tickCallbacks.FaultCount()&&!unsupported);
    std::puts("VISE guest: SHVI anchor, host identity, init thread, repeat start, ticks and shutdown passed.");
}
