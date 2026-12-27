// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "aim_target.hpp"
#include "world_probe.hpp"

#define SHVI_BONE_SIGHT_VERSION 1u
namespace shvi::world {
// A single world line from an actual player bone to the current aimed
// entity. A positive result describes this segment only. The camera may
// have a different view. Never infer that a particular bone was hit.
enum class SightState { Unknown, Busy, Unloaded, Pending, Expired, NoHit, Obstructed, Confirmed };
struct SightResult {
    SightState state{SightState::Unknown};
    Result contact{}; // only Confirmed carries a target contact
};
class BoneSight {
    using Obs=motion::Observation;
    struct End {
        Ref entity{};
        uint64_t generation{};
        uint32_t key{};
        int index{-1};
        Point point{};
        bool capture(const Script& vm,const Obs& o,uint32_t bone){
            entity=o.sample.entity;generation=o.generation;key=bone;
            if(!key)point={o.sample.x,o.sample.y,o.sample.z};
            else if(vm.check("IS_ENTITY_A_PED",{entity.lo,entity.hi})!=1||
                    !vm.bone_index(entity,shvi_bone_key_field(key),index)||
                    !vm.bone_position(entity,index,point))return false;
            return (point.x||point.y||point.z)&&motion::Query::finite(point);
        }
        bool matches(const End& e)const{
            return entity.lo==e.entity.lo&&entity.hi==e.entity.hi&&generation==e.generation&&
                key==e.key&&index==e.index&&
                std::hypot(point.x-e.point.x,point.y-e.point.y,point.z-e.point.z)<=.025f;
        }
    };
    Probe line_{};
    End start_{},end_{};
    AimSource source_{};
    uint32_t window_{};
    uint64_t epoch_{};
    static bool valid(const Script& vm,const Obs& player,const AimTarget& aim){
        const auto* samples=shvi_find_motion_samples();
        const auto* c=static_cast<const shvi_controls_v1*>(shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        const auto& a=player.sample;
        const auto& b=aim.target.sample;
        uint64_t frame{};
        return aim.focus_epoch&&SHVI_CONTROLS_HAS(c,focus_epoch)&&a.epoch==b.epoch&&
               a.tick==b.tick&&a.frame==b.frame&&a.fence_seq==b.fence_seq&&
               player.current(samples)&&aim.target.current(samples)&&
               vm.call("GET_FRAME_COUNT",{},&frame)&&uint32_t(frame)==a.frame&&
               c->focus_epoch()==aim.focus_epoch;
    }
    static SightResult status(State state){
        switch(state){
        case State::Busy:return {SightState::Busy};
        case State::Pending:return {SightState::Pending};
        case State::Unloaded:return {SightState::Unloaded};
        case State::Expired:return {SightState::Expired};
        case State::Clear:return {SightState::NoHit};
        default:return {};
        }
    }
public:
    bool pending()const{return line_.pending();}
    void reset(){line_.reset();start_={};end_={};window_=0;epoch_=0;}
    // Pass a successful AimTarget::read from this tick. Target key zero
    // aims at the observed entity origin, including for vehicles.
    SightResult begin(const Script& vm,const Obs& player,const AimTarget& aim,
                      uint32_t playerKey,uint32_t targetKey=0){
        if(pending())return {SightState::Busy};
        reset();
        if(!shvi_bone_key_valid(playerKey)||targetKey==UINT32_MAX||
           !valid(vm,player,aim)||!start_.capture(vm,player,playerKey)||
           !end_.capture(vm,aim.target,targetKey)||!valid(vm,player,aim))return {};
        source_=aim.source;window_=aim.focus_epoch;epoch_=player.sample.epoch;
        return status(line_.begin(vm,start_.entity,start_.point,end_.point,
                                  Shape::Line,&player.sample).state);
    }
    // Refresh the same aim mode first. Reset on a missing target or
    // changed intent. Movement beyond the probe tolerance expires the line.
    SightResult poll(const Script& vm,const Obs& player,const AimTarget& aim){
        if(!pending())return {};
        if(aim.source!=source_||aim.focus_epoch!=window_||
           player.sample.epoch!=epoch_||!valid(vm,player,aim)){
            reset();return {SightState::Expired};
        }
        End a{},b{};
        if(!a.capture(vm,player,start_.key)||!b.capture(vm,aim.target,end_.key)||
           !start_.matches(a)||!end_.matches(b)||!valid(vm,player,aim)){
            reset();return {SightState::Expired};
        }
        const auto r=line_.poll(vm,&player.sample);
        if(r.state!=State::Hit)return status(r.state);
        if(!valid(vm,player,aim))return {SightState::Expired};
        if(!r.hasPoint)return {};
        if(!r.hasEntity||r.entity.lo!=end_.entity.lo||r.entity.hi!=end_.entity.hi)
            return {SightState::Obstructed};
        return {SightState::Confirmed,r};
    }
};
} // namespace shvi::world
