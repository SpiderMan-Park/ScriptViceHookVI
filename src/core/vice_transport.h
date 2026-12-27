// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cstring>
#include <array>
#include <atomic>
#include <string_view>
#include <shvi/shvi.h>
#include <vise.h>
namespace shvi::client {
// An official host handles native delivery but it does not supply SHVI's
// job fence, owner token or a guaranteed cleanup tick on hot reload. Keep
// those routes out of discovery AND dispatch. WAIT remains a local fiber call.
inline std::atomic<bool> external{false};
inline constexpr bool backed(std::string_view name) noexcept {
    return !name.empty() && name!="SET_ENTITY_COORDS_NO_OFFSET" &&
        name!="SET_ENTITY_COORDS" && name!="SET_TIME_SCALE" && name!="WAIT";
}
// A successfully returned packet is not proof of a hit. SHVI's independent
// entity reads and observed movement/health changes still decide those.
class CheckedCalls {
    // Bounded, allocation-free fault isolation on the official script turn.
    std::array<uint64_t,32> rejected{};
    unsigned count{};
public:
    bool allows(uint64_t id) const noexcept{
        if(!id || count>=rejected.size())return false;
        for(unsigned i=0;i<count;++i)if(rejected[i]==id)return false;
        return true;
    }
    int invoke(const vise_host_api_v1* h,uint64_t id,const uint64_t* args,
               unsigned length,uint64_t (&out)[4]) noexcept {
        std::memset(out,0,sizeof(out));
        if(!h||!h->invoke_native||!allows(id))return SHVI_E_UNSUPPORTED;
        if(length>VISE_NATIVE_MAX_ARGS||(!args&&length))return SHVI_E_INVALID_ARG;
        vise_native_ctx_v1 packet{};
        packet.size=sizeof(packet);
        packet.arg_count=length;
        if(length)std::memcpy(packet.args,args,length*sizeof(uint64_t));
        const auto rc=h->invoke_native(h->ctx,id,&packet);
        if(rc==VISE_ERR_UNAVAILABLE)return SHVI_E_NOT_READY;
        if(rc==VISE_ERR_INVALID_ARG)return SHVI_E_INVALID_ARG;
        if(rc==VISE_ERR_NOT_FOUND||rc==VISE_ERR_NOT_SUPPORTED)return SHVI_E_UNSUPPORTED;
        if(rc!=VISE_OK||packet.return_count>VISE_NATIVE_MAX_RETURNS){
            // Do not blind-retry a write that might already have taken effect.
            rejected[count++]=id;
            return SHVI_E_FAILED;
        }
        if(packet.return_count)std::memcpy(out,packet.returns,packet.return_count*sizeof(uint64_t));
        return SHVI_OK;
    }
};
} // namespace shvi::client
