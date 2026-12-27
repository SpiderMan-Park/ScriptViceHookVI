// SPDX-License-Identifier: GPL-3.0-or-later
// Published alongside the existing service table. Never resolve a user-supplied
// DLL path or symbol. The ordinary public SDK remains the calling convention.
namespace vice_directory {
struct Contract { const char* name; const char* since; };
static constexpr Contract contract[]{
#define SHVI_VH_CONTRACT(name,since) {#name,since},
#include "vice_contract.inc"
#undef SHVI_VH_CONTRACT
};
static_assert(std::size(contract)==351);
static_assert([]{
    for(size_t i=0;i<std::size(contract);++i){
        const auto name=std::string_view(contract[i].name);
        if(name.empty() || name.size()>=64 || std::string_view(contract[i].since).size()>=16)return false;
        if(i && name<=std::string_view(contract[i-1].name))return false;
    }
    return true;
}());
using Probe=int(*)(const char*);
struct Provider {
    uint32_t version{},count{};
    std::array<bool,std::size(contract)> present{};
    Probe feature{};
};
static Provider index;
static constexpr uint32_t localCount=0
#define SHVI_VH_ENTRY(label, target) +1
#include "vice_exports.inc"
#undef SHVI_VH_ENTRY
;
static void admit(HMODULE runtime,uint32_t version,Probe feature){
    Provider p{};
    p.version=version;p.feature=feature;
    for(size_t i=0;i<std::size(contract);++i){
        p.present[i]=GetProcAddress(runtime,contract[i].name)!=nullptr;
        if(p.present[i])++p.count;
    }
    std::lock_guard guard(serviceMutex);
    index=p;
}
static void retire(){
    std::lock_guard guard(serviceMutex);
    index={};
}
static bool exported(size_t i){
    return index.feature?index.present[i]:vice::has(contract[i].name);
}
static bool active(){
    return servicesVisible && g && !g->portable && !g->adapter && g_pluginsRun.load() &&
        !g->guard.Latched() && bool(g->viceHost)==bool(index.feature);
}
static int snapshot(shvi_vice_snapshot_v1* out){
    if(!out)return 0;
    std::lock_guard guard(serviceMutex);
    *out={sizeof(*out),index.feature?SHVI_VICE_OFFICIAL:SHVI_VICE_LOCAL,SHVI_VICE_CONTRACT_VERSION,
          index.version,static_cast<uint32_t>(std::size(contract)),
          index.feature?index.count:localCount,active()?1u:0u,0};
    return 1;
}
static int entry(uint32_t i,shvi_vice_entry_v1* out){
    if(!out)return 0;
    *out={};
    if(i>=std::size(contract))return 0;
    std::lock_guard guard(serviceMutex);
    out->size=sizeof(*out);
    out->exported=exported(i)?1u:0u;
    strcpy_s(out->name,contract[i].name);
    strcpy_s(out->since,contract[i].since);
    return 1;
}
static int feature(const char* name){
    if(!name || !*name || strnlen_s(name,64)>=64)return -1;
    const auto key=std::string_view(name);
    const auto* c=std::lower_bound(std::begin(contract),std::end(contract),key,
        [](const Contract& x,std::string_view s){return std::string_view(x.name)<s;});
    if(c==std::end(contract) || key!=c->name)return -1;
    Probe fn{};
    {
        std::lock_guard guard(serviceMutex);
        if(!exported(static_cast<size_t>(c-std::begin(contract))))return -1;
        if(!active() || !CanDispatch() || g->scriptTid.load()!=GetCurrentThreadId())return 0;
        fn=index.feature;
    }
    // Local feature checks call back into the service registry. The host
    // owns its code for the full lifetime of this plugin's script turn.
    const auto rc=fn?fn(c->name):shviViceFeature(c->name);
    return rc==1?1:0;
}
static const shvi_vice_v1 api{sizeof(shvi_vice_v1),1,0,snapshot,entry,feature};
} // namespace vice_directory
