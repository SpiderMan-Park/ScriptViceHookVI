// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion_control.h"
#include "scripted_motion.hpp"
#include <cmath>

#define SHVI_MOTION_PROGRESS_VERSION 1u

namespace shvi::motion {
// Evidence from script observations only. Neither a new frame, a fence,
// movement nor a velocity delta proves integration or identifies its cause.
// elapsedUs is wall time between observations, never a simulation timestep.
struct Progress {
    bool baseline{},newFrame{},newFence{},moved{},stationary{};
    bool velocityChanged{},velocityOnly{},repeated{};
    bool hasClaim{},movedSinceClaim{};
    uint32_t frameDelta{};
    uint64_t elapsedUs{};
    float distance{},velocityDelta{},distanceSinceClaim{};
};

// One tracker per controlled entity and continuous action. Call read on
// the newest host sample before claim. Consume the claim immediately before
// one velocity OR impulse submission. A claim is local, never permission
// to bypass host checks. There are no delayed writes or automatic retries.
class ProgressTracker {
    using Sample=shvi_motion_sample_v1;
    Sample last_{},claimed_{};
    uint64_t generation_{};
    uint32_t claimSource_{};
    bool fresh_{};

    static bool current(const Sample& s,uint64_t gen){
        return gen&&s.size>=sizeof(Sample)&&s.epoch&&s.entity.lo&&
            (s.flags&SHVI_SAMPLE_SCRIPT_READ)&&
            std::isfinite(s.x)&&std::isfinite(s.y)&&std::isfinite(s.z)&&
            std::isfinite(s.vx)&&std::isfinite(s.vy)&&std::isfinite(s.vz)&&
            shvi_motion_generation(shvi_find_motion_samples(),&s)==gen;
    }
    bool matches(const Sample& s,uint64_t gen)const{
        return generation_==gen&&last_.epoch==s.epoch&&
            last_.entity.lo==s.entity.lo&&last_.entity.hi==s.entity.hi;
    }
    static float displacement(const Sample& a,const Sample& b){
        return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);
    }
    static bool fence(const Sample& s){
        return (s.flags&SHVI_SAMPLE_FENCE_SEEN)&&s.fence_seq;
    }
public:
    static constexpr float positionTolerance=.001f; // metres
    static constexpr float velocityTolerance=.001f; // metres per second
    ProgressTracker()=default;
    ProgressTracker(const ProgressTracker&)=delete;
    ProgressTracker& operator=(const ProgressTracker&)=delete;

    // Only reset when ending an action or intentionally starting a new one.
    // Do not reset on a repeated observation or a failed command receipt.
    void reset()noexcept{
        last_={};claimed_={};generation_=0;claimSource_=0;fresh_=false;
    }
    // Failure invalidates eligibility, but keeps the last consumed baseline.
    // A new entity, generation or epoch always starts a separate baseline.
    bool read(const Sample& s,uint64_t gen,Progress& out){
        out={};fresh_=false;
        if(!current(s,gen))return false;
        if(!matches(s,gen)){
            reset();
            out.baseline=true;
        }else{
            const uint32_t frames=s.frame-last_.frame;
            if(frames>=0x80000000u||s.observed_us<last_.observed_us||
               (fence(last_)&&(!fence(s)||s.fence_seq<last_.fence_seq)))return false;
            const float d=displacement(s,last_);
            const float dv=std::hypot(s.vx-last_.vx,s.vy-last_.vy,s.vz-last_.vz);
            const float since=claimSource_?displacement(s,claimed_):0.f;
            if(!std::isfinite(d)||!std::isfinite(dv)||!std::isfinite(since))return false;
            out.frameDelta=frames;out.newFrame=frames!=0;
            out.elapsedUs=s.observed_us-last_.observed_us;
            out.newFence=fence(s)&&s.fence_seq!=last_.fence_seq;
            out.distance=d;out.velocityDelta=dv;
            out.moved=d>=positionTolerance;out.stationary=!out.moved;
            out.velocityChanged=dv>=velocityTolerance;
            out.velocityOnly=out.stationary&&out.velocityChanged;
            out.repeated=out.stationary&&!out.velocityChanged;
            out.hasClaim=claimSource_!=0;out.distanceSinceClaim=since;
            out.movedSinceClaim=out.hasClaim&&since>=positionTolerance;
        }
        last_=s;generation_=gen;fresh_=true;
        return true;
    }
    // The initial claim permits a launch from rest. Later claims require a
    // different game frame AND cumulative displacement from the last claim.
    // Neither a velocity echo nor a timer can rearm a stationary actor.
    // This policy intentionally suppresses continuous thrust at a standstill.
    bool claim(const Script& vm,const Sample& s,uint64_t gen,uint32_t source=SHVI_MOVE_FRAME){
        if(!fresh_||!matches(s,gen)||s.tick!=last_.tick||s.frame!=last_.frame||
           s.observed_us!=last_.observed_us||s.fence_seq!=last_.fence_seq||
           (source!=SHVI_MOVE_FRAME&&source!=SHVI_MOVE_FENCE)||
           (source==SHVI_MOVE_FENCE&&!fence(last_))||
           !(last_.flags&SHVI_SAMPLE_FOREGROUND)||!current(s,gen))return false;
        if(claimSource_){
            const uint32_t frames=last_.frame-claimed_.frame;
            if(!frames||frames>=0x80000000u||
               ((source==SHVI_MOVE_FENCE||claimSource_==SHVI_MOVE_FENCE)&&
                last_.fence_seq==claimed_.fence_seq)||
               displacement(last_,claimed_)<positionTolerance)return false;
        }
        uint64_t frame{};
        if(!vm.call("GET_FRAME_COUNT",{},&frame)||uint32_t(frame)!=last_.frame||
           !current(s,gen))return false;
        claimed_=last_;claimSource_=source;fresh_=false;
        return true;
    }
};
} // namespace shvi::motion
