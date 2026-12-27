// SPDX-License-Identifier: GPL-3.0-or-later
// Serialize immutable draw masks directly into the current allocator's upload.
// Shader offsets are in bytes. Offset zero is a valid parent, not a sentinel.
#pragma once
#include "engine/draw.h"
#include <array>
#include <cstring>
#include <cstdint>

namespace shvi::canvas_mask {
class Packet final {
    using Kind=draw::Item::Kind;
    static constexpr uint32_t header=16;
    static constexpr uint32_t budget=uint32_t(draw::DrawList::maskBudget);
    static constexpr uint32_t limit=2*budget;
    static uint32_t stride(uint32_t pixels) noexcept{return header+((pixels+3u)&~3u);}
    static bool valid(const draw::Item& it) noexcept{
        return it.mask&&it.w>=1.f&&it.w<=512.f&&it.h>=1.f&&it.h<=512.f&&
               it.w==float(uint32_t(it.w))&&it.h==float(uint32_t(it.h))&&
               it.mask->size()==size_t(it.w)*size_t(it.h);
    }
    uint8_t* out_{};
    uint32_t capacity_{},used_{},pixels_{};
    struct State {uint32_t head=UINT32_MAX,depth=0;};
    State state_{};
    std::array<State,draw::DrawList::maxScopes> parents_{};
    size_t opens_{};
public:
    static constexpr uint32_t none=UINT32_MAX, blocked=none-1;
    static uint32_t required(const draw::Frame& frame) noexcept{
        uint32_t bytes=0,charge=0;
        for(const auto& it:frame)if(it.kind==Kind::MaskPush&&valid(it)){
            const auto n=uint32_t(it.mask->size());
            const auto step=stride(n);
            if(step>limit-bytes||n>budget-charge)return 0;
            bytes+=step;charge+=n;
        }
        return bytes;
    }
    void attach(void* bytes,uint32_t count) noexcept{
        out_=static_cast<uint8_t*>(bytes);capacity_=count<=limit?count:0;
    }
    uint32_t head() const noexcept{return state_.head;}
    uint32_t written() const noexcept{return used_;}
    void push(const draw::Item& it) noexcept{
        if(opens_>=parents_.size()){++opens_;state_.head=blocked;return;}
        parents_[opens_++]=state_;
        if(!it.mask&&it.scale>=0)return; // invalid caller grid is a paired no-op
        if(!out_||state_.head==blocked||state_.depth>=draw::DrawList::maskLimit||!valid(it)){
            state_.head=blocked;return;
        }
        const auto n=uint32_t(it.mask->size());
        const auto step=stride(n);
        if(step>capacity_-used_||n>budget-pixels_){state_.head=blocked;return;}
        const uint32_t words[]{state_.head,uint32_t(it.w),uint32_t(it.h),0};
        auto* dst=out_+used_;
        std::memcpy(dst,words,header);
        std::memcpy(dst+header,it.mask->data(),n);
        std::memset(dst+header+n,0,step-header-n);
        state_={used_,state_.depth+1};
        used_+=step;pixels_+=n;
    }
    void pop() noexcept{
        if(opens_&&--opens_<parents_.size())state_=parents_[opens_];
    }
};
}
