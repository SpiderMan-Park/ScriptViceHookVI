// SPDX-License-Identifier: GPL-3.0-or-later
// A normal VISE plugin. There are no DLL attach actions, script detours,
// scanning, process opening, or rendering hooks here. The owner of the game
// callback is the installed ViceHook host. It drives a private SHVI service.
#include "vice_client.h"
#include <atomic>
#include <string>
#include <iterator>
namespace {
using namespace shvi::client;
struct Instance {
    const vise_host_api_v1* host{};
    const Link* link{};
    HMODULE child{};
    vise_handle_t token{};
    void* tickUser{};
    bool registered{},attached{};
};
Instance live{};
// Only the serialized init path issues a cookie. The host copies this opaque
// value into its dispatch list; it is never dereferenced or recycled.
std::uintptr_t nextTickUser{1};
std::atomic<const Link*> calls{};
std::atomic<unsigned> inCall{};
struct Lease {
    const Link* link;
    Lease() {
        inCall.fetch_add(1);
        link=calls.load();
    }
    ~Lease(){inCall.fetch_sub(1);}
};
void key(DWORD vk,WORD count,BYTE scan,BOOL extended,BOOL alt,BOOL before,BOOL up) {
    Lease lock;
    if(lock.link)lock.link->onKey(vk,count,scan,extended,alt,before,up);
}
void VISE_CALL tick(void* user,double) {
    Lease lock;
    if(lock.link && user==live.tickUser)lock.link->turn(live.host);
}
void prepareReload(){
    Lease lock;
    if(lock.link)lock.link->beforeReload(live.host);
}
bool validPath(const std::wstring& path,bool folder) {
    const auto a=GetFileAttributesW(path.c_str());
    return a!=INVALID_FILE_ATTRIBUTES && !(a&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE)) &&
        ((a&FILE_ATTRIBUTE_DIRECTORY)!=0)==folder;
}
void finish(const vise_host_api_v1* h) noexcept{
    if(!h||h!=live.host)return;
    calls.store(nullptr);
    if(live.registered){
        const auto rc=h->unregister_tick(h->ctx,live.token);
        // ViceHook also removes faulted ticks itself. Any other failure
        // leaves ownership unresolved: stay closed until shutdown is retried.
        if(rc!=VISE_OK&&rc!=VISE_ERR_NOT_FOUND){
            if(!inCall.load())live.link->beforeReload(h);
            return;
        }
        live.registered=false;
    }
    // There is no wait in a reload callback. A late handler makes the child
    // inert and resident rather than permitting its code to be freed under it.
    if(inCall.load()!=0)return;
    const bool released=!live.attached||live.link->detach(h);
    const auto child=live.child;
    live={};
    if(child&&released)FreeLibrary(child);
}
vise_status_t connect(const vise_host_api_v1* h,vise_plugin_info_v1* out) {
    if(!out||!accepts(h))return VISE_ERR_ABI_MISMATCH;
    if(live.host||GetModuleHandleW(L"ScriptHookVI.dll"))return VISE_ERR_ALREADY_REGISTERED;
    if(!nextTickUser)return VISE_ERR_UNAVAILABLE;
    const auto self=moduleAt(reinterpret_cast<const void*>(&connect));
    const auto host=GetModuleHandleW(L"ViceHook.dll");
    if(!host||!self||host==self||moduleAt(reinterpret_cast<const void*>(h->invoke_native))!=host)
        return VISE_ERR_NOT_SUPPORTED;
    const auto version=symbol<uint32_t(*)()>(host,"getHookVersion");
    const auto before=symbol<void(*)(HMODULE,void(*)())>(host,"unloadHandlerRegister");
    if(!version||!before||version()<0x002300u)return VISE_ERR_ABI_MISMATCH;
    wchar_t src[32768]{};
    // The ASI may run from a shadow copy. The verified host is always in the actual mods folder.
    const DWORD n=GetModuleFileNameW(host,src,static_cast<DWORD>(std::size(src)));
    if(!n||n>=std::size(src))return VISE_ERR_UNAVAILABLE;
    const std::wstring file(src,n);
    const auto split=file.find_last_of(L"\\/");
    if(split==std::wstring::npos)return VISE_ERR_UNAVAILABLE;
    const auto folder=file.substr(0,split)+L"\\ScriptHookVI";
    const auto dll=folder+L"\\ScriptHookVI.dll";
    if(!validPath(folder,true)||!validPath(dll,false))return VISE_ERR_UNAVAILABLE;
    live.host=h;
    live.child=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!live.child)return VISE_ERR_UNAVAILABLE;
    const auto get=symbol<GetLink>(live.child,"shvi_vice_client");
    const auto* l=get?get(protocol):nullptr;
    if(!l||l->size!=sizeof(Link)||l->revision!=protocol||!l->attach||!l->turn||
       !l->detach||!l->onKey||!l->beforeReload)return VISE_ERR_ABI_MISMATCH;
    live.link=l;
    const auto status=l->attach(h,host,self,key);
    if(status!=VISE_OK)return status;
    live.attached=true;
    live.tickUser=reinterpret_cast<void*>(nextTickUser++);
    const auto rc=h->register_tick(h->ctx,tick,live.tickUser,&live.token);
    if(rc!=VISE_OK)return rc;
    live.registered=true;
    before(self,prepareReload);
    calls.store(l);
    *out={sizeof(*out),VISE_ABI_MAJOR,VISE_ABI_MINOR,
        {"ScriptViceHookVI R12",20},{"2.0.0-rc.12",11},{"SHVI",4}};
    return VISE_OK;
}
}
VISE_PLUGIN_ENTRY(const vise_host_api_v1* host,vise_plugin_info_v1* info) {
    if(live.host)return VISE_ERR_ALREADY_REGISTERED;
    vise_status_t rc=VISE_ERR_INTERNAL;
    try{rc=connect(host,info);}catch(...){}
    if(rc!=VISE_OK)finish(host);
    return rc;
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {finish(host);}
