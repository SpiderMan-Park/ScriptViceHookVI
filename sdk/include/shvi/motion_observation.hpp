// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion_control.h"
#include <cmath>

#define SHVI_MOTION_OBSERVATION_VERSION 1u
namespace shvi::motion {
// Snapshot the generation while the sample is still current. A subsequent
// sample can replace its stamp. Never treat a script tick as a physics step.
struct Observation {
    shvi_motion_sample_v1 sample{};
    uint64_t generation{};
    bool capture(const shvi_motion_samples_v1* api,const shvi_motion_sample_v1& s){
        generation=0;
        if(s.size<sizeof(s)||!s.epoch||!s.entity.lo||!(s.flags&SHVI_SAMPLE_SCRIPT_READ)||
           !std::isfinite(s.x)||!std::isfinite(s.y)||!std::isfinite(s.z)||
           !std::isfinite(s.vx)||!std::isfinite(s.vy)||!std::isfinite(s.vz)||
           !std::isfinite(s.speed)||s.speed<0)return false;
        generation=shvi_motion_generation(api,&s);
        if(!generation)return false;
        sample=s;return true;
    }
    bool current(const shvi_motion_samples_v1* api)const{
        return generation&&shvi_motion_generation(api,&sample)==generation;
    }
    bool follows(const Observation& previous)const{
        const auto& a=previous.sample;
        const auto& b=sample;
        return generation&&generation==previous.generation&&b.epoch==a.epoch&&
            b.entity.lo==a.entity.lo&&b.entity.hi==a.entity.hi&&
            b.observed_us>a.observed_us&&b.observed_us-a.observed_us<=1000000u&&
            b.frame!=a.frame&&uint32_t(b.frame-a.frame)<0x80000000u;
    }
};

struct Travel {
    uint32_t frames{},game_ms{};
    uint64_t elapsed_us{};
    float dx{},dy{},dz{},distance{},wall_mps{},game_mps{};
    bool game_time_valid{};
};
// World-space chord between two reads, not path length or integrated
// velocity. The later sample carries the engine-reported speed and vector.
inline bool travel(const Observation& a,const Observation& b,Travel& out){
    out={};
    if(!b.follows(a))return false;
    Travel d{};
    d.frames=b.sample.frame-a.sample.frame;
    d.elapsed_us=b.sample.observed_us-a.sample.observed_us;
    d.game_ms=b.sample.game_ms-a.sample.game_ms;
    d.dx=b.sample.x-a.sample.x;d.dy=b.sample.y-a.sample.y;d.dz=b.sample.z-a.sample.z;
    d.distance=std::hypot(d.dx,d.dy,d.dz);
    d.wall_mps=d.distance*1000000.f/static_cast<float>(d.elapsed_us);
    if(!std::isfinite(d.wall_mps))return false;
    d.game_time_valid=d.game_ms>0&&d.game_ms<0x80000000u;
    if(d.game_time_valid)d.game_mps=d.distance*1000.f/static_cast<float>(d.game_ms);
    out=d;return true;
}
} // namespace shvi::motion
