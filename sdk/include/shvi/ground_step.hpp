// SPDX-License-Identifier: GPL-3.0-or-later
// ScriptHookVI SDK extension, offline script callbacks on Scarlett 1.0.2.1.
// Adapted from Flash 1.29.5 strike.hpp:2055-2125 and update_window.hpp.
// Keep position recovery separate from motion_control's velocity receipt:
// this operation has no physics receipt and cannot be stacked with a push.
#pragma once
#include <shvi/entity_update.h>
#include <shvi/motion_query.hpp>
#include <shvi/motion_sample.h>

namespace shvi::motion {
class GroundStep {
public:
    using Point=Script::Point;
    enum class Result { Idle, Unavailable, Unsafe, Busy, Dispatched, Refused, Arrived, Missed, Stale };
    // Diagnostic only. A failed preflight or stale read grants no movement.
    enum class Check { None, Actor, Transport, Scenario, Collision, Streaming,
                       Disabled, Survey, Landing, Frame, Service, Dispatch, Pending };
    Check lastCheck()const noexcept{return check_;}
    // 0 = no query yet, 1 = before the survey, 2 = after the survey.
    unsigned serviceGate()const noexcept{return serviceGate_;}
    int serviceCode()const noexcept{return serviceCode_;}
    static constexpr float limit=.60f;
    static constexpr float rise=.020f;
    bool pending()const{return waiting_;}
    bool available(const shvi_motion_sample_v1& s,uint64_t generation)const{
        return !waiting_ && (!have_ || !matches(s,generation) ||
            (s.frame!=frame_ && (!failed_ || s.observed_us>=retry_)));
    }
    // A successful return from the native alone is never interpreted as travel.
    Result observe(const shvi_motion_sample_v1& s,uint64_t generation){
        if(!waiting_)return Result::Idle;
        if(!matches(s,generation)||s.size<sizeof(s)||!generation||
           !(s.flags&SHVI_SAMPLE_SCRIPT_READ)||!(s.flags&SHVI_SAMPLE_FOREGROUND)||
           !Query::finite({s.x,s.y,s.z})||s.observed_us<at_||s.observed_us-at_>250000||
           uint32_t(s.frame-frame_)>8){*this={};return Result::Stale;}
        if(s.frame==frame_)return Result::Idle;
        const float dx=to_.x-from_.x,dy=to_.y-from_.y,n=std::hypot(dx,dy);
        const float px=s.x-from_.x,py=s.y-from_.y;
        if(uint32_t(s.frame-frame_)==1&&std::hypot(px,py,s.z-from_.z)<.012f&&
           s.observed_us-at_<=125000)return Result::Idle;
        waiting_=false;
        const float along=(px*dx+py*dy)/n;
        const float side=std::abs(px*dy-py*dx)/n;
        failed_=!(along>=.60f*n && side<.026f &&
                  std::hypot(s.x-to_.x,s.y-to_.y)<.026f && std::abs(s.z-from_.z)<=rise);
        retry_=s.observed_us+300000;
        return failed_?Result::Missed:Result::Arrived;
    }
    // The caller owns the actor and the only write slot this frame. Survey
    // must check current ground, full body path and destination before use.
    template<class Survey>
    Result request(const Script& vm,const shvi_entity_update_v1* service,
                   const shvi_motion_samples_v1* samples,const shvi_motion_sample_v1& s,
                   uint64_t generation,Point delta,Survey&& survey){
        const auto entity=s.entity;
        serviceGate_=0;serviceCode_=0;
        check_=Check::Pending;
        if(!available(s,generation))return Result::Busy;
        check_=Check::Service;
        if(!shvi_entity_update_supported(service)||!vm.ready()||
           vm.api->native_exists(shvi_engine_hash("SET_ENTITY_COORDS_NO_OFFSET"))!=1)return Result::Unavailable;
        check_=Check::Actor;
        const float len=std::hypot(delta.x,delta.y);
        constexpr auto required=SHVI_SAMPLE_SCRIPT_READ|SHVI_SAMPLE_FOREGROUND|SHVI_SAMPLE_LOADED_VALID|
            SHVI_SAMPLE_LOADED|SHVI_SAMPLE_WAIT_VALID|SHVI_SAMPLE_CUTSCENE_VALID;
        if(!entity.lo||!generation||s.size<sizeof(s)||(s.flags&required)!=required||
           (s.flags&(SHVI_SAMPLE_WAIT_COLLISION|SHVI_SAMPLE_CUTSCENE_ACTIVE))||
           !Query::finite(delta)||delta.z!=0.f||!(len>=.015f&&len<=limit+.0001f)||
           !Query::finite({s.x,s.y,s.z})||!samples||shvi_motion_generation(samples,&s)!=generation)return Result::Unsafe;
        check_=Check::Service;
        serviceGate_=1;serviceCode_=service->query(entity);
        if(serviceCode_!=SHVI_OK)return Result::Busy;
        const auto a={entity.lo,entity.hi};
        check_=Check::Transport;
        if(vm.check("IS_PED_IN_ANY_VEHICLE",{entity.lo,entity.hi,1,0,0})!=0||
           vm.check("IS_PED_ENTERING_ANY_TRANSPORT",a)!=0)return Result::Unsafe;
        check_=Check::Scenario;
        if(vm.check("IS_PED_USING_ANY_SCENARIO",{entity.lo,entity.hi,0})!=0)return Result::Unsafe;
        check_=Check::Collision;
        if(vm.check("HAS_ENTITY_COLLIDED_WITH_ANYTHING",a)!=0)return Result::Unsafe;
        check_=Check::Streaming;
        if(vm.check("HAS_COLLISION_LOADED_AROUND_ENTITY",a)!=1)return Result::Unsafe;
        check_=Check::Disabled;
        if(vm.check("GET_ENTITY_COLLISION_DISABLED",a)!=0)return Result::Unsafe;
        Point to{s.x+delta.x,s.y+delta.y,s.z};
        check_=Check::Survey;
        if(!survey(to))return Result::Unsafe;
        check_=Check::Landing;
        if(!Query::finite(to)||std::abs(to.z-s.z)>rise||
           std::hypot(to.x-s.x,to.y-s.y,to.z-s.z)>limit+.001f||
           std::hypot(to.x-s.x-delta.x,to.y-s.y-delta.y)>.006f)return Result::Unsafe;
        check_=Check::Frame;
        uint64_t frame{};
        if(!vm.call("GET_FRAME_COUNT",{},&frame)||uint32_t(frame)!=s.frame||
           shvi_motion_generation(samples,&s)!=generation||!vm.ready())return Result::Stale;
        check_=Check::Service;
        serviceGate_=2;serviceCode_=service->query(entity);
        if(serviceCode_!=SHVI_OK)return Result::Busy;
        // SuperGTA main.luau 2614-18, short fallback only. VI's packed
        // argument layout and retained tasks match the shipped VI strike.
        have_=true;who_=entity;generation_=generation;epoch_=s.epoch;at_=s.observed_us;
        frame_=s.frame;from_={s.x,s.y,s.z};to_=to;
        waiting_=vm.call("SET_ENTITY_COORDS_NO_OFFSET",
            {entity.lo,entity.hi,Query::xy(to),shvi_f2u(to.z),1,1,0,shvi_f2u(-1.f)});
        check_=waiting_?Check::None:Check::Dispatch;
        failed_=!waiting_;retry_=at_+300000;
        return waiting_?Result::Dispatched:Result::Refused;
    }
private:
    bool matches(const shvi_motion_sample_v1& s,uint64_t generation)const{
        return s.entity.lo==who_.lo&&s.entity.hi==who_.hi&&generation_==generation&&epoch_==s.epoch;
    }
    Check check_{};
    unsigned serviceGate_{};
    int serviceCode_{};
    bool have_{},waiting_{},failed_{};
    shvi_entity_ref who_{};
    uint64_t generation_{},epoch_{},at_{},retry_{};
    uint32_t frame_{};
    Point from_{},to_{};
};
} // namespace shvi::motion
