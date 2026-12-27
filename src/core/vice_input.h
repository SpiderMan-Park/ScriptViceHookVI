// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace shvi::vice_input {
using Mask=std::uint32_t;
constexpr Mask padSupported=0xf3ffu|0x0f0000u;
constexpr Mask cleanMask(Mask supplied) noexcept {
    return (supplied&~padSupported) ? 0u : supplied&~Mask(0x10u);
}
// A button which was already down during a hold cannot leak a press into
// the title on the first frame after a menu closes. Sticks resume immediately.
struct ReleaseLatch {
    std::atomic<Mask> held{};
    Mask filter(Mask physical,Mask active,bool live=true) noexcept {
        if(!live){held.store(0,std::memory_order_relaxed);return 0;}
        const auto down=physical&0x3ffffu;
        Mask was=held.load(std::memory_order_relaxed);
        Mask next{};
        do { next=down&(active|was); }
        while(!held.compare_exchange_weak(was,next,std::memory_order_relaxed));
        return next|active;
    }
};
struct Registry {
    struct Owner { int id; void* mod; std::string name; Mask block; };
    struct Claim { int id; void* mod; std::string name,label; std::array<int,3> keys; };
    struct Pad {void* mod;Mask bits;};
    std::vector<Owner> owners;
    std::vector<Claim> claims;
    std::vector<Pad> pads;
    int serial{};
    int next() noexcept {return serial==std::numeric_limits<int>::max()?0:++serial;}
    int push(void* mod,std::string name,Mask block) {
        if (!mod||name.empty()||name.size()>128||owners.size()>=128) return 0;
        const auto id=next();
        if(id) owners.push_back({id,mod,std::move(name),block});
        return id;
    }
    bool pop(int id) {
        return id>0 && std::erase_if(owners,[id](auto& x){return x.id==id;})!=0;
    }
    bool muted(void* mod) const {
        return mod && !owners.empty() && owners.back().mod!=mod &&
            std::any_of(owners.begin(),owners.end(),[=](auto& x){return x.mod==mod;});
    }
    int claim(void* mod,std::string owner,std::string label,const int* key,int n) {
        if (!mod||!key||n<1||n>3||claims.size()>=4096||owner.empty()||label.empty()) return 0;
        std::array<int,3> keys{};
        for(int i=0;i<n;i++){
            if (key[i]<1||key[i]>254) return 0;
            for (int j=0;j<i;j++) if(key[i]==key[j])return 0;
            keys[i]=key[i];
        }
        std::sort(keys.begin(),keys.end());
        auto id=next();
        if(id)claims.push_back({id,mod,std::move(owner),std::move(label),keys});
        return id;
    }
    int conflicts(int id,std::string& text) const {
        const auto it=std::find_if(claims.begin(),claims.end(),[id](auto& e){return e.id==id;});
        if(it==claims.end())return -1;
        int n=0;
        for(auto& c:claims) if(c.id!=id&&it->keys==c.keys){
            if(n++)text+="\n";
            text+=c.name+" | "+c.label;
        }
        return n;
    }
    bool hold(void* mod,Mask bits) {
        if(!mod||!cleanMask(bits))return false;
        for(auto& x:pads)if(x.mod==mod){x.bits|=cleanMask(bits);return true;}
        if(pads.size()>=512)return false;
        pads.push_back({mod,cleanMask(bits)});
        return true;
    }
    Mask consume() {
        Mask mask=0;
        for(auto& x:pads)mask|=x.bits;
        pads.clear();
        return mask;
    }
    void remove(void* mod) {
        auto match=[mod](auto& x){return x.mod==mod;};
        std::erase_if(owners,match); std::erase_if(claims,match); std::erase_if(pads,match);
    }
};
}
