// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion_observation.hpp"
#include "vehicle_damage.hpp"

#define SHVI_VEHICLE_OBSERVATION_VERSION 1u
namespace shvi::vehicle {
// Read-only, for a known MR1 damage part. Bone IDs and geometry coordinates
// cannot substitute for a part ID. No write, retry or attribution of damage.
struct PartObservation {
    motion::Observation actor{};
    int32_t part{-1};
    Damage::PartReading reading{};
    float body{};
    bool body_valid{};
    bool capture(const Damage& api,const motion::Observation& car,int32_t partID){
        part=-1;body_valid=false;reading={};body=0;
        const auto* samples=shvi_find_motion_samples();
        if(partID<0||!car.current(samples))return false;
        Damage::PartReading now{};
        if(!api.read_part(car.sample.entity,partID,now))return false;
        float total{};
        const bool haveBody=api.deformation(car.sample.entity,total);
        uint64_t frame{};
        if(!api.vm.call("GET_FRAME_COUNT",{},&frame)||uint32_t(frame)!=car.sample.frame||
           !car.current(samples))return false;
        actor=car;part=partID;reading=now;body=total;body_valid=haveBody;
        return true;
    }
};
struct PartDelta {
    float raw{},relative{},body{};
    bool body_valid{};
};
inline bool change(const PartObservation& a,const PartObservation& b,PartDelta& out){
    out={};
    if(a.part<0||a.part!=b.part||!b.actor.follows(a.actor)||
       a.reading.maximum!=b.reading.maximum||a.reading.maximum<=0)return false;
    out.raw=b.reading.raw-a.reading.raw;
    out.relative=b.reading.relative-a.reading.relative;
    if(a.body_valid&&b.body_valid){
        out.body=b.body-a.body;
        out.body_valid=std::isfinite(out.body);
    }
    return true;
}
} // namespace shvi::vehicle
