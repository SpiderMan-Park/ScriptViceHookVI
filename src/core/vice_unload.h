// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <mutex>
namespace shvi::vice_unload {
using Callback = void(*)();
// No allocations during unregister / reload. Never call foreign code while locked.
class Handlers final {
    struct Handler {void* owner; Callback fn;};
    static constexpr size_t capacity=512;
    std::mutex mu;
    std::array<Handler,capacity> pending{};
    size_t count=0;
public:
    struct Batch {
        std::array<Callback,capacity> calls{};
        size_t count=0;
    };
    template<class Alive>
    bool add(void* owner, Callback fn, Alive stillLoaded) {
        if(!owner||!fn)return false;
        std::lock_guard lock(mu);
        if(count==capacity||!stillLoaded())return false;
        pending[count++]={owner,fn};
        return true;
    }
    bool any(void* owner) {
        std::lock_guard lock(mu);
        for(size_t n=0;n<count;++n)if(pending[n].owner==owner)return true;
        return false;
    }
    Batch take(void* owner) {
        Batch out;
        std::lock_guard lock(mu);
        size_t dst=0;
        for(size_t i=0;i<count;++i){
            const Handler item=pending[i];
            if(owner==item.owner)out.calls[out.count++]=item.fn;
            else pending[dst++]=item;
        }
        while(count>dst) pending[--count]={};
        return out;
    }
};
} // namespace shvi::vice_unload
