// SPDX-License-Identifier: GPL-3.0-or-later
// One slot per live plugin generation. Registrations share a handle, but no
// registry mutex, file access or heap allocation is needed to time a callback.
#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace shvi::cost {
using U=std::uint64_t;
inline U microseconds() noexcept {
    return static_cast<U>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
struct Report { float average{}, high{}; };

class Meter {
    // One producer closes frames; keyboard and tick threads may both contribute.
    // Store a timestamp (ms modulo 2^32) and duration (us) in one atomic word.
    // 2048 samples cover the requested 2 s even at 1000 frames per second.
    static constexpr unsigned capacity=2048;
    std::array<std::atomic<U>,capacity> ring{};
    std::atomic<U> pending{},head{};
    bool warned{};
    double smoothBefore{},smooth{};
    U previousEpoch{};
    std::uint32_t previousFrame{};
public:
    void add(U us) noexcept{pending.fetch_add(us,std::memory_order_relaxed);}
    U close(U nowMs,U epoch=0,std::uint32_t frame=0) noexcept {
        U duration=pending.exchange(0,std::memory_order_relaxed);
        const U cursor=head.load(std::memory_order_relaxed);
        // A maintenance or focus callback may run again on the same engine
        // frame. Only merge on a proven match, never on elapsed wall time.
        const bool again=epoch && epoch==previousEpoch && frame==previousFrame && cursor;
        const U pos=again?cursor-1:cursor;
        if(again)duration+=static_cast<std::uint32_t>(ring[pos%capacity].load(std::memory_order_relaxed));
        if(!again)smoothBefore=smooth;
        smooth=smoothBefore+(static_cast<double>(duration)-smoothBefore)/30.0;
        previousEpoch=epoch;previousFrame=frame;
        const U word=(nowMs<<32)|(duration>UINT32_MAX?UINT32_MAX:duration);
        ring[pos%capacity].store(word,std::memory_order_release);
        if(!again)head.store(cursor+1,std::memory_order_release);
        return duration;
    }
    bool firstSlow() noexcept{return smooth>5000.0 && !std::exchange(warned,true);}
    Report read(U nowMs) const noexcept {
        const auto now=static_cast<std::uint32_t>(nowMs);
        auto cursor=head.load(std::memory_order_acquire);
        U sum=0,high=0;unsigned frames=0;
        for(unsigned n=0;cursor && n<capacity;++n){
            const auto word=ring[--cursor%capacity].load(std::memory_order_acquire);
            const auto age=now-static_cast<std::uint32_t>(word>>32);
            if(age>=0x80000000u)continue; // producer advanced after nowMs
            if(age>=2000)break;
            const auto duration=static_cast<std::uint32_t>(word);
            if(duration>high)high=duration;
            if(age<1000){sum+=duration;++frames;}
        }
        return {frames?float(sum)/(1000.f*frames):0.f,float(high)/1000.f};
    }
};
using Ticket=std::shared_ptr<Meter>;
class Registry {
    std::mutex mutex;
    std::unordered_map<void*,std::weak_ptr<Meter>> slots;
public:
    Ticket bind(void* owner){
        if(!owner)return {};
        std::lock_guard guard(mutex);
        auto& slot=slots[owner];
        if(auto meter=slot.lock())return meter;
        auto meter=std::make_shared<Meter>();slot=meter;
        return meter;
    }
    void forget(void* owner){
        std::lock_guard guard(mutex);
        slots.erase(owner);
    }
};
inline Registry registry;
inline Ticket bind(void* owner){return registry.bind(owner);}
inline void forget(void* owner){registry.forget(owner);}
class Slice {
    Meter* meter;
    U begin;
    U nested{};
    static inline thread_local Slice* top{};
    Slice* parent{};
public:
    // The caller keeps its Ticket alive until finish(), including on removal.
    explicit Slice(const Ticket& ref) noexcept:meter(ref.get()),begin(meter?microseconds():0){
        if(meter)parent=std::exchange(top,this);
    }
    Slice(const Slice&)=delete;
    Slice& operator=(const Slice&)=delete;
    U start()const noexcept{return begin;}
    U finish() noexcept {
        auto* m=std::exchange(meter,nullptr);
        if(!m)return 0;
        const auto duration=microseconds()-begin;
        top=parent;
        if(parent)parent->nested+=duration;
        m->add(duration>nested?duration-nested:0);
        return duration;
    }
    ~Slice(){finish();}
};
} // namespace shvi::cost
