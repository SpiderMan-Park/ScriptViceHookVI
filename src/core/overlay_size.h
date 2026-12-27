// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>

namespace shvi::overlay {
struct DrawSize {
    std::uint32_t width{},height{},generation{};
    bool operator==(const DrawSize&) const=default;
};
namespace detail {
// G->mu serializes writers. A reader neither takes that lock nor spins.
// Both dimensions and the swap-chain lifetime travel in one 64-bit word.
// D3D12 back buffers have at most 16384 pixels on either axis.
class DrawSizeState {
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    std::atomic<std::uint64_t> packed{},seen{};
    std::uint32_t generation=1;
public:
    void clear() noexcept{
        if(packed.exchange(0,std::memory_order_acq_rel) && !++generation)generation=1;
    }
    void publish(std::uint32_t w,std::uint32_t h,std::uint64_t ms) noexcept{
        if(!w || !h || w>16384 || h>16384){clear();return;}
        const auto dimensions=(w<<16)|h;
        const auto old=packed.load(std::memory_order_relaxed);
        const auto tick=seen.load(std::memory_order_relaxed);
        if(old && (std::uint32_t(old)!=dimensions || ms-tick>=2000))clear();
        seen.store(ms,std::memory_order_release);
        packed.store((std::uint64_t(generation)<<32)|dimensions,std::memory_order_release);
    }
    DrawSize get(std::uint64_t ms) const noexcept{
        const auto value=packed.load(std::memory_order_acquire);
        if(!value)return {};
        const auto tick=seen.load(std::memory_order_acquire);
        if((ms>=tick && ms-tick>=2000) || value!=packed.load(std::memory_order_acquire))return {};
        return {std::uint32_t(value>>16)&65535u,std::uint32_t(value)&65535u,std::uint32_t(value>>32)};
    }
};
}
// Zero before the first supported submission, on resize, disable or expiry.
DrawSize GetDrawSize() noexcept;
}
