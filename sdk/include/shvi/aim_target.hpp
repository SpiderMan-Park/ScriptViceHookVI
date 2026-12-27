// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion_observation.hpp"
#include "scripted_motion.hpp"
#include "controls.h"

#define SHVI_AIM_TARGET_VERSION 1u

namespace shvi::world {
enum class AimSource : uint32_t { Free, Lock };
enum class AimState : uint32_t { Invalid, Unavailable, Empty, Target };

// MR1 active script callback only. Neither native returns a surface point
// or proves visibility. No cone search, fallback target or game writes.
struct AimTarget {
    motion::Observation target{};
    AimSource source{};
    uint32_t focus_epoch{};

private:
    using VM=motion::Script;
    using Obs=motion::Observation;
    using Entity=shvi_entity_ref;
    static const char* name(AimSource mode){
        if(mode==AimSource::Free)return "GET_ENTITY_PLAYER_IS_FREE_AIMING_AT";
        if(mode==AimSource::Lock)return "GET_PLAYER_TARGET_ENTITY";
        return nullptr;
    }
    static bool same(Entity a,Entity b){return a.lo==b.lo&&a.hi==b.hi;}
    static const shvi_controls_v1* controls(){
        return static_cast<const shvi_controls_v1*>(shvi_find_service(SHVI_CONTROLS_SERVICE,1));
    }
    static bool valid(const Obs& obs,const shvi_motion_samples_v1* api){
        const auto& s=obs.sample;
        constexpr uint32_t need=SHVI_SAMPLE_SCRIPT_READ|SHVI_SAMPLE_FOREGROUND|SHVI_SAMPLE_CUTSCENE_VALID;
        return s.size>=sizeof(s)&&s.epoch&&s.entity.lo&&(s.flags&need)==need&&
            !(s.flags&SHVI_SAMPLE_CUTSCENE_ACTIVE)&&std::abs(s.x)<30000.f&&
            std::abs(s.y)<30000.f&&std::abs(s.z)<8000.f&&(s.x!=0||s.y!=0||s.z!=0)&&
            obs.current(api);
    }
    static bool matches_position(const VM& vm,const Obs& obs){
        const auto& s=obs.sample;
        if(vm.check("DOES_ENTITY_EXIST",{s.entity.lo,s.entity.hi})!=1)return false;
        vm.api->native_init(shvi_engine_hash("GET_ENTITY_COORDS"));
        vm.api->native_push64(s.entity.lo);
        vm.api->native_push64(s.entity.hi);
        vm.api->native_push64(0);
        const auto* r=vm.api->native_call();
        if(!r||vm.error()!=SHVI_OK)return false;
        const float x=shvi_u2f(r[0]),y=shvi_u2f(r[0]>>32),z=shvi_u2f(r[1]);
        return (x!=0||y!=0||z!=0)&&std::hypot(x-s.x,y-s.y,z-s.z)<=.02f;
    }
    static bool owner(const VM& vm,const Obs& player,uint32_t& index){
        uint64_t raw{};
        if(!vm.call("GET_PLAYER_INDEX",{},&raw)||uint32_t(raw)>=32)return false;
        index=uint32_t(raw);
        vm.api->native_init(shvi_engine_hash("PLAYER_PED_ID"));
        const auto* p=vm.api->native_call();
        return p&&vm.error()==SHVI_OK&&same({p[0],p[1]},player.sample.entity);
    }
public:
    // Capability only. The two target natives are independent.
    static bool available(const VM& vm,AimSource mode){
        if(!name(mode)||!vm.ready())return false;
        const auto* api=shvi_find_motion_samples();
        const auto* c=controls();
        if(!api||api->abi_minor<3||api->size<sizeof(*api)||!api->generation||
           !SHVI_CONTROLS_HAS(c,focus_epoch))return false;
        for(const char* n:{"GET_PLAYER_INDEX","PLAYER_PED_ID","DOES_ENTITY_EXIST",
                           "GET_ENTITY_COORDS","GET_FRAME_COUNT",name(mode)})
            if(vm.api->native_exists(shvi_engine_hash(n))!=1)return false;
        return true;
    }

    // Pass a current known target to avoid any sample publication. A different
    // reference or stale sample is Invalid. Otherwise read() publishes a new
    // target sample, superseding its old stamp even if later checks fail. The
    // player is never resampled. Output is cleared unless Target is returned.
    // Empty means the selected native returned false in a stable context.
    AimState read(const VM& vm,const Obs& observer,AimSource mode,const Obs* known=nullptr){
        const Obs player=observer;
        Obs candidate=known?*known:Obs{};
        *this={};
        if(!name(mode))return AimState::Invalid;
        if(!available(vm,mode))return AimState::Unavailable;
        const auto* api=shvi_find_motion_samples();
        const auto* c=controls();
        if(!api||!SHVI_CONTROLS_HAS(c,focus_epoch))return AimState::Unavailable;
        const auto focus=c->focus_epoch();
        uint32_t index{};
        if(!focus||!valid(player,api)||!owner(vm,player,index)||
           !matches_position(vm,player))return AimState::Invalid;
        auto stable=[&](){
            uint32_t current{};
            uint64_t frame{};
            return owner(vm,player,current)&&index==current&&
                vm.call("GET_FRAME_COUNT",{},&frame)&&uint32_t(frame)==player.sample.frame&&
                player.current(api)&&c->focus_epoch()==focus;
        };
        alignas(16) Entity entity{};
        const int found=vm.check(name(mode),{index,shvi_p2u(&entity)});
        if(found<0)return AimState::Unavailable;
        if(!stable())return AimState::Invalid;
        if(!found)return AimState::Empty;
        if(!entity.lo||same(entity,player.sample.entity))return AimState::Invalid;
        if(!known){
            shvi_motion_sample_v1 sample{};
            sample.size=sizeof(sample);
            if(api->read(entity,&sample)!=1||!candidate.capture(api,sample))return AimState::Invalid;
        }
        const auto& t=candidate.sample;
        const auto& p=player.sample;
        if(!same(t.entity,entity)||t.epoch!=p.epoch||t.tick!=p.tick||t.frame!=p.frame||
           t.fence_seq!=p.fence_seq||!valid(candidate,api)||!matches_position(vm,candidate))
            return AimState::Invalid;
        alignas(16) Entity again{};
        const int confirmed=vm.check(name(mode),{index,shvi_p2u(&again)});
        if(confirmed<0)return AimState::Unavailable;
        if(!confirmed||!same(again,entity)||!stable()||!candidate.current(api))return AimState::Invalid;
        target=candidate;
        source=mode;
        focus_epoch=focus;
        return AimState::Target;
    }
};
} // namespace shvi::world
