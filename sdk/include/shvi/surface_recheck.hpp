// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "vehicle_surface.hpp"

#define SHVI_SURFACE_RECHECK_VERSION 1u
namespace shvi::vehicle {
// The two contacts can belong to different collision features (a door,
// glass or a changing collider). Never infer a panel ID or vertex damage.
struct SurfaceDifference {
    SurfacePose oldLocal{},newLocal{};
    float alongNormal{},lateral{},normalCosine{};
    uint32_t baselineFrame{},resultFrame{};
};

// Recast a line at an earlier contact, in the car's new rigid frame.
// Nothing is written. Negative alongNormal is towards the interior when
// the first returned normal points outwards. No-hit is not zero change.
class SurfaceRecheck {
    using Obs=motion::Observation;
    using State=world::State;
    SurfacePoint baseline_{};
    SurfaceProbe probe_{};
    uint32_t frame_{};
    uint64_t observerGeneration_{};
    shvi_entity_ref observer_{};
    float front_{},back_{};
    bool captured_{};
    static bool coherent(const Obs& car,const Obs& observer){
        const auto* samples=shvi_find_motion_samples();
        const auto& a=car.sample;
        const auto& b=observer.sample;
        return !surface_detail::same(a.entity,b.entity)&&a.epoch==b.epoch&&
               a.tick==b.tick&&a.frame==b.frame&&a.fence_seq==b.fence_seq&&
               (a.flags&SHVI_SAMPLE_FOREGROUND)&&(b.flags&SHVI_SAMPLE_FOREGROUND)&&
               car.current(samples)&&observer.current(samples);
    }
public:
    bool pending()const{return probe_.pending();}
    void reset(){probe_.reset();captured_=false;baseline_={};observerGeneration_=0;}
    // Supply a freshly confirmed SurfaceProbe hit and both observations.
    // An invalid baseline cannot be retained after a failed capture.
    bool capture(const motion::Script& vm,const Obs& car,const Obs& observer,
                 const SurfacePoint& hit){
        if(pending())return false;
        reset();
        SurfacePose pose{};
        if(hit.hitFrame_!=car.sample.frame||hit.hitTick_!=car.sample.tick||
           hit.stamp_!=car.sample.observed_us||
           !surface_detail::same(hit.ignored_,observer.sample.entity)||
           !coherent(car,observer)||!hit.resolve(vm,car,pose)||!coherent(car,observer))return false;
        baseline_=hit;frame_=car.sample.frame;
        observer_=observer.sample.entity;observerGeneration_=observer.generation;
        captured_=true;
        return true;
    }
    // Outward and inward extents are explicit metres on either side of
    // the anchor. The caller must provide a clear exterior start.
    State begin(const motion::Script& vm,const Obs& car,const Obs& observer,
                float outward,float inward){
        using namespace surface_detail;
        if(pending())return State::Busy;
        if(!captured_||!(outward>0.f&&inward>0.f&&outward+inward<=120.f))
            return State::Unknown;
        const uint32_t frames=car.sample.frame-frame_;
        if(!frames)return State::Busy;
        SurfacePose p{};
        if(frames>=0x80000000u||!coherent(car,observer)||observerGeneration_!=observer.generation||
           !same(observer_,observer.sample.entity)||!baseline_.resolve(vm,car,p)){
            reset();return State::Expired;
        }
        front_=outward;back_=inward;
        return probe_.begin(vm,car,observer_,add(p.point,mul(p.normal,outward)),
                            sub(p.point,mul(p.normal,inward)),world::Shape::Line,&observer.sample);
    }
    State poll(const motion::Script& vm,const Obs& car,const Obs& observer,SurfaceDifference& out){
        using namespace surface_detail;
        out={};
        if(!pending())return State::Unknown;
        if(!coherent(car,observer)||observerGeneration_!=observer.generation||
           !same(observer_,observer.sample.entity)){reset();return State::Expired;}
        SurfacePoint hit{};
        const auto state=probe_.poll(vm,car,hit,&observer.sample);
        if(state!=State::Hit)return state;
        SurfacePose pose{};
        if(!baseline_.resolve(vm,car,pose)||!coherent(car,observer)){
            reset();return State::Expired;
        }
        const auto a=baseline_.local(),b=hit.local();
        const Point delta=sub(b.point,a.point);
        const float along=dot(delta,a.normal);
        const float side=length(sub(delta,mul(a.normal,along)));
        const float cosine=dot(a.normal,b.normal);
        // Same tolerance as the underlying surface transform and line.
        if(!(along>=-back_&&along<=front_&&side<=.025f&&cosine>.02f))
            return State::Unknown;
        out={a,b,along,side,cosine>1.f?1.f:cosine,frame_,car.sample.frame};
        return State::Hit;
    }
};
} // namespace shvi::vehicle
