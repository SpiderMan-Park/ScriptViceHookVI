#pragma once
#include "profiles.h"
#include "joaat.h"
#include <cstring>
#include <shvi/mount.h>
#include <string_view>

namespace shvi::game_mount {
inline constexpr uint64_t modBudget = uint64_t{1} << 30;
inline constexpr uint64_t sessionBudget = 4 * modBudget;
inline constexpr uint32_t sourceLimit = 250;
inline bool Admissible(const shvi_mount_summary_v1& stage) noexcept {
    return !stage.scan_status && stage.game_build == profiles::scarlett.build &&
           !stage.title_id[0] && !stage.external_verified &&
           stage.file_count <= SHVI_MOUNT_MAX_FILES && stage.file_count > 0 &&
           stage.file_count >= stage.stream_count && stage.total_bytes > 0 && stage.total_bytes <= sessionBudget;
}
inline bool PlatformTable(std::string_view path) noexcept {
    return path.starts_with("platform/") && path.ends_with(".zmt") && path.size()>13 &&
           path.find("..")==path.npos && path.rfind('.')==path.find('.');
}
inline bool StreamAsset(std::string_view path) noexcept {
    if (!path.starts_with("stream/")) return false;
    path.remove_prefix(7);
    const auto end = path.rfind('.');
    if (!end || end == path.npos || path.front() == '.') return false;
    const auto stem = path.substr(0,end);
    if (stem.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_+-") != stem.npos) return false;
    const auto suffix = path.substr(end);
    return suffix == ".zdd" || suffix == ".zfid" || suffix == ".zkit" || suffix == ".zsm" || suffix == ".zcd";
}
// Only the single-page, uncompressed Scarlett ClipStore layout. Verify the
// root page map (needed on eviction), stem, bucket bounds and key chains.
inline bool ClipPage(std::string_view key,const unsigned char* file,size_t size) noexcept {
    if(!file||size<0x100||size>0x10000||(size&15)||!StreamAsset(key)||!key.ends_with(".zcd"))return false;
    const auto stem=key.substr(7,key.size()-11);
    const size_t length=size-16;
    auto word=[&](size_t i){uint32_t x;std::memcpy(&x,file+i,4);return x;};
    auto ptr=[&](size_t i){uint64_t x;std::memcpy(&x,file+16+i,8);return x;};
    auto valid=[&](uint64_t addr,size_t span){
        return addr>=0x500000b0ull&&addr<=0x50000000ull+length&&span<=length-(addr-0x50000000ull);
    };
    if(word(0)!=0x38435352||word(4)!=0x1f41||word(8)!=(length|4u)||word(12)!=1)return false;
    const auto map=ptr(8),name=ptr(0x38),buckets=ptr(0x48);
    const auto count=word(16+0x50),clips=word(16+0x58)&0xffffu,hash=Joaat(stem);
    if(!valid(map,32)||file[16+map-0x50000000ull+8]!=1||!valid(name,stem.size()+1)||
       std::memcmp(file+16+(name-0x50000000ull),stem.data(),stem.size())||
       file[16+name-0x50000000ull+stem.size()]||word(16+0x68)!=hash||
       !count||count>4096||!clips||clips>1024||!valid(buckets,8ull*count)||!valid(ptr(0x70),16))return false;
    unsigned visited=0;
    for(unsigned i=0;i<count;++i){
        auto node=ptr(buckets-0x50000000ull+i*8);
        while(node){
            if(!valid(node,24)||++visited>clips)return false;
            const auto at=node-0x50000000ull,id=ptr(at);
            if((id>>32)!=hash||id%count!=i||!valid(ptr(at+8),16))return false;
            node=ptr(at+16);
        }
    }
    return visited==clips;
}
}
