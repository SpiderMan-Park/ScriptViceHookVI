#include "builtin.h"
#include "profiles.h"
#include "trace.h"
#include <windows.h>
#include <string_view>

namespace shvi::db {
Catalog::Catalog(){
    HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&Embedded),&module)) {error="module unavailable";return;}
    HRSRC item=FindResourceW(module,MAKEINTRESOURCEW(profiles::scarlett.catalogResource),RT_RCDATA);
    HGLOBAL blob=item ? LoadResource(module,item) : nullptr;
    const char* bytes=blob?static_cast<const char*>(LockResource(blob)):nullptr;
    if(!bytes){error="catalog resource missing";return;}
    size_t skipped=0;
    if(!ParseNativeTable(std::string_view(bytes,SizeofResource(module,item)),&table,&error,&skipped))return;
    if(skipped || table.peTimestamp!=profiles::scarlett.build || table.natives.size()!=profiles::scarlett.nativeCount ||
       table.exe!="game_scarlett_master.exe" || table.version!=profiles::scarlett.version){
        error="wrong game/catalog";return;
    }
    toId.reserve(table.natives.size()*2);
    toName.reserve(table.natives.size());
    for(const auto& n:table.natives){
        const auto key=EngineHash(n.name);
        if(n.deny) continue;
        if(!toName.emplace(n.id,key).second || !toId.emplace(key,n.id).second){
            error="duplicate native key";return;
        }
    }
    for(const auto& n:table.natives){
        if(n.deny || n.space.empty()) continue;
        auto [it,ok]=toId.emplace(EngineHash(n.space+"::"+n.name),n.id);
        if(!ok && it->second!=n.id){error="ambiguous qualified name";return;}
    }
}
std::uint64_t Catalog::Id(std::uint64_t key)const{
    if(!Valid())return 0;
    if(auto it=toId.find(key);it!=toId.end())return it->second;
    return toName.contains(key)?key:0;
}
std::uint64_t Catalog::Normalize(std::uint64_t key)const{
    const auto id=Id(key);
    if(id) return toName.at(id);
    return key;
}
const Catalog& Embedded(){static const Catalog storage;return storage;}
}

