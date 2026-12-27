// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scripted_motion.hpp"
#include "controls.h"
#include "services.h"

namespace shvi::ped {
enum class Reason : uint32_t {
    Unavailable, Argument, Focus, Transition, Attacker, Target, Protected,
    Weapon, Staging, Submitted, Indeterminate, Rejected
};
struct Receipt {
    Reason reason{Reason::Unavailable};
    int error{SHVI_E_UNSUPPORTED};
    // Consume the hit even if the host cannot confirm dispatch. In particular
    // an invocation fault can occur after the handler has changed game state.
    bool attempted()const noexcept{
        return reason==Reason::Submitted||reason==Reason::Indeterminate;
    }
    bool submitted()const noexcept{return reason==Reason::Submitted;}
};

// MR1 local player to ambient human NPC, on an integrated offline script tick.
// The caller verifies the hit, distance, LOS and target generation on this
// tick and consumes each attack once. No queue, health setter or retry.
struct Damage {
    motion::Script vm;
    using Entity=shvi_entity_ref;
    static constexpr uint64_t handler=0x29C0E72B968EA831ULL;
    static const shvi_controls_v1* controls(){
        return static_cast<const shvi_controls_v1*>(shvi_find_service(SHVI_CONTROLS_SERVICE,1));
    }
    bool available()const{
        const auto* api=vm.api;
        if(!vm.ready()||!SHVI_API_HAS(api,native_hash_from_id)||!api->native_hash_from_id||
           api->native_hash_from_id(handler)!=shvi_engine_hash("APPLY_DAMAGE_TO_PED"))return false;
        const auto* c=controls();
        if(!SHVI_CONTROLS_HAS(c,focus_epoch))return false;
        for(auto name:{"APPLY_DAMAGE_TO_PED","PLAYER_PED_ID","DOES_ENTITY_EXIST",
            "IS_ENTITY_A_PED","IS_PED_A_PLAYER","IS_ENTITY_DEAD","IS_PED_HUMAN",
            "IS_ENTITY_A_MISSION_ENTITY","_HAS_PLAYER_GOT_MISSION_INVENTORY",
            "_IS_CUTSCENE_PLAYING","IS_PLAYER_SWITCH_IN_PROGRESS","IS_SCREEN_FADED_IN",
            "IS_WEAPON_VALID"})
            if(api->native_exists(shvi_engine_hash(name))!=1)return false;
        return true;
    }
    bool player(Entity actor)const{
        if(!actor.lo||!vm.ready())return false;
        const auto* api=vm.api;
        const auto key=shvi_engine_hash("PLAYER_PED_ID");
        if(api->native_exists(key)!=1)return false;
        api->native_init(key);
        const auto* p=api->native_call();
        return p&&vm.error()==SHVI_OK&&p[0]==actor.lo&&p[1]==actor.hi;
    }
    // The optional unarmed lookup is separate from the damage capability.
    // A missing or invalid hash never selects an invented fallback.
    uint32_t unarmed(Entity attacker)const{
        uint64_t hash{};
        if(!player(attacker)||!vm.call("_GET_DEFAULT_UNARMED_WEAPON_HASH",
            {attacker.lo,attacker.hi},&hash))return 0;
        const uint32_t w=uint32_t(hash);
        return w&&w!=UINT32_MAX&&vm.check("IS_WEAPON_VALID",{w})==1?w:0;
    }
    [[nodiscard]] Receipt apply(Entity victim,int32_t amount,Entity attacker,uint32_t weapon)const{
        if(!victim.lo||!attacker.lo||(victim.lo==attacker.lo&&victim.hi==attacker.hi)||
           amount<=0||!weapon||weapon==UINT32_MAX)return {Reason::Argument,SHVI_E_INVALID_ARG};
        if(!available())return {};
        const auto* c=controls();
        const uint32_t focus=SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
        if(!focus)return {Reason::Focus,SHVI_E_NOT_READY};
        if(vm.check("_IS_CUTSCENE_PLAYING",{})!=0||vm.check("IS_SCREEN_FADED_IN",{})!=1||
           vm.check("IS_PLAYER_SWITCH_IN_PROGRESS",{})!=0)
            return {Reason::Transition,SHVI_E_NOT_READY};
        if(!player(attacker)||vm.check("IS_ENTITY_DEAD",{attacker.lo,attacker.hi})!=0)
            return {Reason::Attacker,SHVI_E_NOT_READY};
        const auto target={victim.lo,victim.hi};
        if(vm.check("DOES_ENTITY_EXIST",target)!=1||vm.check("IS_ENTITY_A_PED",target)!=1||
           vm.check("IS_ENTITY_DEAD",target)!=0)return {Reason::Target,SHVI_E_NOT_READY};
        if(vm.check("IS_PED_A_PLAYER",target)!=0||vm.check("IS_PED_HUMAN",target)!=1||
           vm.check("IS_ENTITY_A_MISSION_ENTITY",target)!=0||
           vm.check("_HAS_PLAYER_GOT_MISSION_INVENTORY",{})!=0)
            return {Reason::Protected,SHVI_E_NOT_READY};
        if(vm.check("IS_WEAPON_VALID",{weapon})!=1)return {Reason::Weapon,SHVI_E_INVALID_ARG};
        if(!vm.ready()||c->focus_epoch()!=focus)return {Reason::Focus,SHVI_E_NOT_READY};
        // MR1 vi.json, eight cells. Kerosene and Riptide animals.cpp use
        // (victim, amount, 0, attacker, false, weapon). Keep both opaque
        // arguments fixed. This void native cannot report health loss.
        const uint64_t cells[]={victim.lo,victim.hi,uint32_t(amount),0,
                                attacker.lo,attacker.hi,0,weapon};
        const auto* api=vm.api;
        api->native_init(shvi_engine_hash("APPLY_DAMAGE_TO_PED"));
        for(auto word:cells)api->native_push64(word);
        if(const int e=vm.error();e!=SHVI_OK)return {Reason::Staging,e};
        const auto* reply=api->native_call();
        const int e=vm.error();
        // In the integrated MR1 host these four errors are returned before
        // invoker->Call(). A failed invocation may already have had effects.
        if(e==SHVI_E_NOT_READY||e==SHVI_E_INVALID_ARG||e==SHVI_E_BLOCKED||
           e==SHVI_E_UNSUPPORTED)return {Reason::Rejected,e};
        if(!reply||e!=SHVI_OK)return {Reason::Indeterminate,e==SHVI_OK?SHVI_E_FAILED:e};
        return {Reason::Submitted,SHVI_OK};
    }
};
} // namespace shvi::ped
