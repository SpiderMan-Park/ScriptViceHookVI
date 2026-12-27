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
    // Preserve raw names and canonical IDs, only add lookup synonyms.
    const auto alias=[this](const char* label,std::uint64_t id){
        if(!toName.contains(id))return;
        auto [it,ok]=toId.emplace(EngineHash(label),id);
        if(!ok&&it->second!=id)error="ambiguous native alias";
    };
    alias("_START_PTFX_LOOPED_AT_COORD",0x98DF1D7AC33CD18Cull);
    alias("_START_PTFX_LOOPED_ON_ENTITY",0x5841BD5608DDAE5Full);
    alias("_START_PTFX_LOOPED_ON_ENTITY_BONE",0x4F8D9BFB6F7973B3ull);
    alias("SMASH_VEHICLE_WINDOW",0x6E20D1C36CF323AEull);
    alias("_EJECT_VEHICLE_WINDOW",0x68DE53D66EC185BEull);
    alias("_GET_VEHICLE_PERMANENT_DEFORMATION",0x67DBA2EBEC606795ull);
    alias("_SET_VEHICLE_DEFORMATION_SCALE",0x900563B76B45FEF7ull);
    alias("_SET_VEHICLE_DEFORMATION_DISABLED",0xDD0FC4180A6C4582ull);
    alias("_GET_VEHICLE_PART_RAW_DAMAGE",0x3AF90116C7183177ull);
    alias("_GET_VEHICLE_PART_RELATIVE_DAMAGE",0x5D3957FD8E8CFC2Dull);
    alias("_GET_VEHICLE_PART_MAX_DAMAGE",0x127FAA37E18754BCull);
    alias("_SET_VEHICLE_PART_DAMAGE",0x7D6D6C67FD875D32ull);
    alias("_SET_VEHICLE_PART_DAMAGE_STATE",0x51DC189B5D8AEC27ull);
    alias("_SET_VEHICLE_PART_GROUP_DAMAGE",0xAE3C5DD8D5A27CA5ull);
    alias("_IS_CUTSCENE_PLAYING",0x5729033625EDA6F2ull);
    alias("_TRIGGER_PARTICLE_FX_NON_LOOPED_AT_COORD",0xAEF262DAD70A4BA1ull);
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

