// SPDX-License-Identifier: GPL-3.0-or-later
// Optional frame telemetry. No sampling callbacks, file access or waits on a frame.
#pragma once
#include <windows.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include "log.h"

namespace shvi::timing {
using Us = unsigned long long;
// One epoch per transition. Never turn a disabled interval into a hitch.
inline std::atomic<Us> serial{};
inline Us generation() noexcept {return serial.load(std::memory_order_relaxed);}
inline bool active() noexcept {return (generation()&1u)!=0;}
inline void enable(bool on) noexcept {
    auto old=generation();
    while(bool(old&1u)!=on && !serial.compare_exchange_weak(old,old+1,std::memory_order_relaxed)){}
}
struct Window {
    Us epoch{},start{},samples{},work{},peak{},gapPeak{},slow{};
    bool add(Us state,Us now,Us duration,Us gap) noexcept{
        if(epoch!=state||now<start){*this={state,now};gap=0;}
        ++samples;work+=duration;
        if(duration>peak)peak=duration;
        if(gap>gapPeak)gapPeak=gap;
        if(duration>5000)++slow;
        return now-start>=10000000;
    }
    void flush(Us now,const char* label) noexcept{
        if(samples)SHVI_LOG("[perf window] %s us=%llu n=%llu avg=%llu max=%llu gapMax=%llu over5ms=%llu",
            label,now-start,samples,work/samples,peak,gapPeak,slow);
        *this={epoch,now};
    }
};
inline Us stamp() noexcept {
    return static_cast<Us>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
inline Us cycles() noexcept {
    ULONG64 value{};
    return QueryThreadCycleTime(GetCurrentThread(), &value) ? value : 0;
}
struct Span {
    Us start{}, last{}, max{}, beginCycles{};
    const char* name{"none"};
    explicit Span(bool on) noexcept {
        if (on) { beginCycles = cycles(); last = start = stamp(); }
    }
    void mark(const char* phase) noexcept {
        if (!start) return;
        const auto now = stamp();
        if (now - last > max) { max = now - last; name = phase; }
        last = now;
    }
};
// Serialized by the existing script turn. Include repeated callbacks and early exits.
struct Turn {
    const Us state=generation();
    Span span{bool(state&1u)};
    const char* next{"ready"};
    unsigned frame{};
    void mark(const char* phase) noexcept {
        span.mark(next); next=phase;
    }
    ~Turn() noexcept {
        if (!span.start) return;
        span.mark(next);
        if(state!=generation())return;
        static Us previous{};
        static Window ticks;
        const auto gap = ticks.epoch==state && previous && span.start>previous ? span.start-previous : 0;
        previous = span.last;
        if(ticks.add(state,span.start,span.last-span.start,gap))ticks.flush(span.start,"hook");
        if (span.last-span.start>=11000 || gap>=80000) {
            const auto end=cycles();
            SHVI_LOG("[perf hook] t=%llu thread=%lu tick=%u outside=%llu total=%llu top=%s max=%llu cycles=%llu",
                span.start,GetCurrentThreadId(),frame,gap,span.last-span.start,span.name,span.max,
                end>span.beginCycles ? end-span.beginCycles : 0);
        }
    }
};
// Only the selected chain writes, and only under the overlay's existing lock.
struct Presents {
    Us last{}, span[32]{}, draw[32]{}, locked[32]{};
    unsigned count{};
    Window paints{};
    void add(Us start,Us got,Us done) noexcept {
        const auto state=generation();
        if(!(state&1u)||start>got||got>done)return;
        if(paints.epoch!=state){count=0;last=0;}
        if (start<=last) return;
        if(paints.add(state,start,done-start,last?start-last:0))paints.flush(start,"overlay");
        if (last) {
            span[count]=start-last; draw[count]=done-got; locked[count]=got-start;
            ++count;
        }
        last=start;
        if (count!=32) return;
        char text[1680]{};
        size_t used=0;
        for (unsigned i=0;i<count;++i) {
            const auto wrote=std::snprintf(text+used,sizeof(text)-used,"%s%llu/%llu/%llu",
                i?",":"",span[i],locked[i],draw[i]);
            if (wrote<0 || static_cast<size_t>(wrote)>=sizeof(text)-used) break;
            used+=static_cast<size_t>(wrote);
        }
        count=0;
        SHVI_LOG("[perf present] end=%llu us=%s",start,text);
    }
};
}
