// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "action_phase.hpp"
#include "controls.h"
#include "motion_fx_diag.h"
#include "motion_observation.hpp"

#define SHVI_ATTACHED_BURST_VERSION 1u
namespace shvi::motion {
enum class BurstState {
    Invalid, Unavailable, Context, NotLoaded, Duplicate, Indeterminate, Dispatched
};
// The MR1 one-shot commands have no usable particle handle. A zero
// native result is normal. This class never submits twice for one action.
// Keep one instance per emitter and use strictly increasing action IDs.
class AttachedBurst {
    uint64_t consumed_{},epoch_{};
    uint32_t frame_{};
    static uint64_t xy(Script::Point v){
        return shvi_f2u(v.x)|(shvi_f2u(v.y)<<32);
    }
    static bool permitted(const shvi_motion_sample_v1& s){
        const auto* api=shvi_find_motion_fx_diag();
        shvi_fx_diag_v1 diag{};diag.size=sizeof(diag);
        return api&&api->read(&diag)==1&&diag.tick==s.tick&&diag.world_ready&&
               !diag.fault&&diag.owner_rc==SHVI_OK;
    }
    static uint32_t focus(){
        const auto* c=static_cast<const shvi_controls_v1*>(
            shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
    }
public:
    AttachedBurst()=default;
    AttachedBurst(const AttachedBurst&)=delete;
    AttachedBurst& operator=(const AttachedBurst&)=delete;
    static bool available(const Script& vm,bool onPedBone){
        if(!vm.ready()||!shvi_find_motion_fx_diag())return false;
        const auto* samples=shvi_find_motion_samples();
        const auto* controls=static_cast<const shvi_controls_v1*>(
            shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        if(!samples||samples->abi_minor<3||samples->size<sizeof(*samples)||
           !samples->generation||!SHVI_CONTROLS_HAS(controls,focus_epoch))return false;
        for(auto n:{"GET_FRAME_COUNT","DOES_ENTITY_EXIST","HAS_NAMED_PTFX_ASSET_LOADED",
                    "USE_PARTICLE_FX_ASSET",onPedBone?"_0x57CE79C1E5D77DA6":"_0xECCBF9DEA3198DF7"})
            if(vm.api->native_exists(shvi_engine_hash(n))!=1)return false;
        return !onPedBone||(vm.api->native_exists(shvi_engine_hash("IS_ENTITY_A_PED"))==1&&
            vm.api->native_exists(shvi_engine_hash("GET_PED_BONE_INDEX"))==1&&
            vm.api->native_exists(shvi_engine_hash("GET_WORLD_POSITION_OF_ENTITY_BONE"))==1);
    }
    // The caller holds a loaded asset and supplies a known one-shot effect.
    // Zero boneKey means entity root. A nonzero key is resolved on the
    // current ped. Angles are raw MR1 engine values. There is no auto-retry.
    [[nodiscard]] BurstState emit(const Script& vm,const Observation& target,
                                  uint64_t action,uint32_t asset,uint32_t effect,
                                  Script::Point offset,Script::Point rotation,float scale,
                                  uint32_t boneKey=0){
        const auto& s=target.sample;
        if(!action||!asset||!effect||boneKey==UINT32_MAX||
           !(scale>0&&scale<=4&&std::abs(offset.x)<30000&&std::abs(offset.y)<30000&&
             std::abs(offset.z)<8000&&std::isfinite(rotation.x)&&
             std::isfinite(rotation.y)&&std::isfinite(rotation.z)))return BurstState::Invalid;
        if(action<=consumed_||(epoch_&&epoch_==s.epoch&&frame_==s.frame))
            return BurstState::Duplicate;
        if(!available(vm,boneKey!=0))return BurstState::Unavailable;
        const uint32_t window=focus();
        const auto e=s.entity;
        if(!window||!(s.flags&SHVI_SAMPLE_FOREGROUND)||!(s.flags&SHVI_SAMPLE_CUTSCENE_VALID)||
           (s.flags&SHVI_SAMPLE_CUTSCENE_ACTIVE)||!action_detail::current(s,target.generation)||
           !permitted(s)||vm.check("DOES_ENTITY_EXIST",{e.lo,e.hi})!=1)return BurstState::Context;
        int index=-1;
        Script::Point p{};
        if(boneKey&&(vm.check("IS_ENTITY_A_PED",{e.lo,e.hi})!=1||
                    !vm.bone_index(e,shvi_bone_key_field(boneKey),index)||
                    !vm.bone_position(e,index,p)||!(p.x||p.y||p.z)))return BurstState::Invalid;
        const int loaded=vm.check("HAS_NAMED_PTFX_ASSET_LOADED",{asset});
        if(loaded!=1)return loaded==0?BurstState::NotLoaded:BurstState::Unavailable;
        if(!action_detail::current(s,target.generation)||!action_detail::frame_matches(vm,s.frame)||
           !permitted(s)||focus()!=window)return BurstState::Context;
        // Consume before the first mutation. An uncertain dispatch may
        // have executed. Never substitute a second effect or looped call.
        consumed_=action;epoch_=s.epoch;frame_=s.frame;
        if(!vm.call("USE_PARTICLE_FX_ASSET",{asset}))return BurstState::Indeterminate;
        const auto z=shvi_f2u(offset.z),rz=shvi_f2u(rotation.z),size=shvi_f2u(scale);
        const bool dispatched=boneKey?
            vm.call("_0x57CE79C1E5D77DA6",{effect,e.lo,e.hi,uint32_t(index),
                    xy(offset),z,xy(rotation),rz,size,0,0,0,0,0}):
            vm.call("_0xECCBF9DEA3198DF7",{effect,e.lo,e.hi,
                    xy(offset),z,xy(rotation),rz,size,0,0,0,0,0});
        return dispatched?BurstState::Dispatched:BurstState::Indeterminate;
    }
};
} // namespace shvi::motion
