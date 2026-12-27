// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "volume_contact.hpp"

#define SHVI_VOLUME_TRACE_VERSION 1u
namespace shvi::world {
enum class VolumeTraceState {
    Unknown, Unloaded, Pending, Busy, Expired, NoOverlap, NoHit,
    Obstructed, Outside, Confirmed
};
struct VolumeTraceResult {
    VolumeTraceState state{VolumeTraceState::Unknown};
    uint32_t confirmedMask{};
    Result hit{}; // Populated only for Confirmed. Check hit.hasNormal separately.
};

// One line, one intended target, up to six immutable world-space volumes.
// NoHit describes only this sampled line. It cannot clear a volume, a path
// or an entity. Membership is evidence for a contact, not authorization
// to act on the entity. Never carry confirmation across game frames.
class VolumeTrace {
    using Obs=motion::Observation;
    using Status=VolumeTraceState;
    struct Identity {
        Ref entity{};
        uint64_t generation{};
        bool matches(const Obs& o)const{
            return generation&&generation==o.generation&&
                   entity.lo==o.sample.entity.lo&&entity.hi==o.sample.entity.hi;
        }
    };
    Probe probe_{};
    Identity owner_{},target_{};
    uint64_t epoch_{},model_{},started_{};
    uint32_t frame_{},window_{},count_{},mask_{};
    Volume volumes_[6]{};
    OrientedBox submittedBox_{};

    static VolumeTraceResult status(State s){
        switch(s){
        case State::Busy:return {Status::Busy};
        case State::Pending:return {Status::Pending};
        case State::Unloaded:return {Status::Unloaded};
        case State::Expired:return {Status::Expired};
        case State::Clear:return {Status::NoHit};
        default:return {};
        }
    }
    bool current(const Script& vm,const Obs& observer,const Obs& target)const{
        const auto* samples=shvi_find_motion_samples();
        uint64_t model{};
        return vm.ready()&&epoch_&&owner_.matches(observer)&&target_.matches(target)&&
               observer.sample.epoch==epoch_&&target.sample.epoch==epoch_&&
               observer.sample.frame==target.sample.frame&&observer.sample.tick==target.sample.tick&&
               uint32_t(observer.sample.frame-frame_)<=Probe::maxFrames&&
               observer.current(samples)&&
               bounds_detail::current(vm,target,samples,window_,model)&&model==model_&&
               GetTickCount64()-started_<=Probe::maxAgeMs;
    }
    static bool aimed(Point from,Point to,const OrientedBox& box){
        namespace geom=shvi::vehicle::surface_detail;
        const Point delta=geom::sub(from,box.centre);
        const Point ray=geom::sub(to,from);
        double entry=0.,exit=1.;
        bool outside=false;
        auto clip=[&](Point axis,double half){
            const double p=geom::dot(delta,axis),v=geom::dot(ray,axis);
            if(std::abs(p)>half)outside=true;
            if(v==0.)return std::abs(p)<=half;
            const double a=(-half-p)/v,b=(half-p)/v;
            const double nearT=a<b?a:b,farT=a<b?b:a;
            if(nearT>entry)entry=nearT;
            if(farT<exit)exit=farT;
            return entry<=exit;
        };
        return clip(box.axisX,box.half.x)&&clip(box.axisY,box.half.y)&&
               clip(box.axisZ,box.half.z)&&outside;
    }
public:
    VolumeTrace()=default;
    VolumeTrace(const VolumeTrace&)=delete;
    VolumeTrace& operator=(const VolumeTrace&)=delete;
    bool pending()const{return probe_.pending();}
    // Discard locally. Probe still enforces its same-frame start limit.
    void reset(){probe_.reset();mask_=count_=0;epoch_=0;}

    // Supply an actual external origin and a nonzero segment directed at
    // the intended entity. The observer is the only ignored entity.
    VolumeTraceResult begin(const Script& vm,const Obs& observer,const Obs& target,
                            Point from,Point to,const Volume* volumes,uint32_t count){
        if(pending())return {Status::Busy};
        if(!vm.ready()||!volumes||!count||count>6||
           !Volume::finite(from)||!Volume::finite(to)||
           vehicle::surface_detail::same(observer.sample.entity,target.sample.entity))return {};
        const float distance=std::hypot(to.x-from.x,to.y-from.y,to.z-from.z);
        if(!(distance>=.01f&&distance<=120.f))return {};
        for(uint32_t i=0;i<count;++i){
            if(!volumes[i].valid())return {};
            volumes_[i]=volumes[i];
        }
        count_=count;
        owner_={observer.sample.entity,observer.generation};
        target_={target.sample.entity,target.generation};
        epoch_=observer.sample.epoch;frame_=observer.sample.frame;
        window_=vehicle::surface_detail::focus();
        started_=GetTickCount64();
        OrientedBox box{};
        Contacts6 contacts{};
        if(!observer.current(shvi_find_motion_samples())||
           !bounds_detail::current(vm,target,shvi_find_motion_samples(),window_,model_)||
           !model_box(vm,target,box)||!aimed(from,to,box)||
           !contacts6(box,volumes_,count_,contacts))return {};
        if(!current(vm,observer,target))return {Status::Expired};
        mask_=contacts.mask;
        if(!mask_)return {Status::NoOverlap};
        submittedBox_=box;
        const auto r=probe_.begin(vm,owner_.entity,from,to,Shape::Line,&observer.sample);
        if(r.state==State::Pending&&(r.startFrame!=frame_||!current(vm,observer,target))){
            reset();return {Status::Expired};
        }
        return status(r.state);
    }
    // Poll with observations captured on the current tick. A terminal
    // result is consumed once. Never issue a replacement line here.
    VolumeTraceResult poll(const Script& vm,const Obs& observer,const Obs& target){
        if(!pending())return {};
        if(!current(vm,observer,target)){reset();return {Status::Expired};}
        const auto r=probe_.poll(vm,&observer.sample);
        if(r.state!=State::Hit)return status(r.state);
        if(r.startFrame!=frame_||r.ageMs>Probe::maxAgeMs)return {Status::Expired};
        if(!r.hasEntity||!vehicle::surface_detail::same(r.entity,target_.entity))
            return {Status::Obstructed};
        if(!r.hasPoint||!Volume::finite(r.point))return {};
        OrientedBox box{};
        Contacts6 contacts{};
        if(!model_box(vm,target,box)||!contacts6(box,volumes_,count_,contacts)||
           !current(vm,observer,target))return {Status::Expired};
        const uint32_t both=mask_&contacts.mask;
        if(!both)return {Status::NoOverlap};
        // Overlap alone is insufficient for a moving target. Reject stale
        // surface points outside either model pose, even if another corner
        // still intersects the same volume. Use the probe's point tolerance
        // only for the two box checks, never to inflate the requested volume.
        const Volume point=Volume::sphere(r.point,.025f);
        VolumeContact before{},after{};
        if(!nearest_contact(submittedBox_,point,before)||!nearest_contact(box,point,after))
            return {};
        if(!before.overlaps||!after.overlaps)return {Status::Outside};
        uint32_t confirmed=0;
        for(uint32_t i=0;i<count_;++i){
            const uint32_t bit=1u<<i;
            if((both&bit)&&volumes_[i].contains(r.point))confirmed|=bit;
        }
        if(!confirmed)return {Status::Outside};
        return {Status::Confirmed,confirmed,r};
    }
};
} // namespace shvi::world
