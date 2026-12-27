// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "controls.h"
#include "motion_query.hpp"
#include "motion_sample.h"
#include <cstdint>

#define SHVI_WORLD_PROBE_VERSION 2

namespace shvi::world {
using Script = shvi::motion::Script;
using Point = Script::Point;
using Ref = shvi_entity_ref;
using Sample = shvi_motion_sample_v1;

// Script tick only. The pool total can exceed capacity. Only [0,count)
// contains usable references. A reference is not permission to modify it.
struct PoolResult {
    int status{SHVI_E_NOT_READY},total{},count{},skipped{};
    bool truncated{};
};

inline PoolResult enumerate(const Script& vm,uint32_t kind,Ref* out,int capacity){
    if(kind>SHVI_ENTITY_PICKUP||capacity<0||capacity>1048576||(!out&&capacity))
        return {SHVI_E_INVALID_ARG};
    if(!vm.api||!SHVI_API_HAS(vm.api,world_get_all)||!vm.api->world_get_all)
        return {SHVI_E_UNSUPPORTED};
    if(vm.api->is_blocked&&vm.api->is_blocked())return {SHVI_E_BLOCKED};
    if(!vm.ready())return {};
    if(kind==SHVI_ENTITY_PICKUP)return {SHVI_E_UNSUPPORTED};
    const int total=vm.api->world_get_all(kind,out,capacity);
    if(total<0)return {total};
    const int written=total<capacity?total:capacity;
    PoolResult result{SHVI_OK,total,0,0,total>capacity};
    for(int i=0;i<written;++i){
        const Ref e=out[i];
        const int live=e.lo?vm.check("DOES_ENTITY_EXIST",{e.lo,e.hi}):0;
        if(live<0){
            for(int k=0;k<written;++k)out[k]={};
            return {SHVI_E_FAILED,total,0,written,result.truncated};
        }
        if(live)out[result.count++]=e;
    }
    result.skipped=written-result.count;
    for(int i=result.count;i<written;++i)out[i]={};
    return result;
}

enum class Shape { Line, Capsule, SweptSphere };
// The two MR1 int32 arguments are explicit for a swept sphere. The
// signature alone cannot establish their gameplay-specific semantics.
struct SweepFilter { int32_t flags,options; };
enum class State { Unknown, Unloaded, Pending, Clear, Hit, Expired, Busy };
struct Result {
    State state{State::Unknown};
    Point point{},normal{};
    Ref entity{};
    bool hasNormal{},hasEntity{},hasPoint{};
    uint32_t startFrame{},ageMs{};
};

// Single owner, one outstanding world-space query. Never interpret an
// incomplete result as clear. Recheck moving endpoints and camera pose
// before using a result. The service does not reserve engine ticket slots.
class Probe {
    using Query = shvi::motion::Query;
    struct Stamp { uint64_t epoch{},generation{};uint32_t frame{},focus{}; };
    Query q_{};
    Stamp start_{};
    Ref ignore_{};
    uint64_t startedMs_{};
    uint32_t lastPoll_{};
    bool launched_{},polled_{};
    float radius_{};

    static const shvi_controls_v1* controls(){
        return static_cast<const shvi_controls_v1*>(shvi_find_service(SHVI_CONTROLS_SERVICE,1));
    }
    static uint32_t focus(){
        const auto* c=controls();
        return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
    }
    static bool valid(Point p){
        return std::abs(p.x)<30000.f&&std::abs(p.y)<30000.f&&std::abs(p.z)<8000.f;
    }
    static bool frameIs(const Script& vm,uint32_t frame){
        uint64_t value{};
        return vm.call("GET_FRAME_COUNT",{},&value)&&uint32_t(value)==frame;
    }
    static bool stamp(const Script& vm,Ref e,const Sample* current,Stamp& s){
        if(!vm.ready()||!e.lo||!(s.focus=focus()))return false;
        const auto* api=shvi_find_motion_samples();
        if(!api)return false;
        Sample local{};
        if(!current){
            local.size=sizeof(local);
            if(api->read(e,&local)!=1)return false;
            current=&local;
        }
        if(current->size<sizeof(Sample)||current->entity.lo!=e.lo||current->entity.hi!=e.hi||
           !(current->flags&SHVI_SAMPLE_SCRIPT_READ)||!current->epoch)return false;
        s.epoch=current->epoch;s.frame=current->frame;
        s.generation=shvi_motion_generation(api,current);
        return s.generation&&frameIs(vm,s.frame)&&focus()==s.focus;
    }
    bool contactPoint(Point p)const{
        if(!valid(p))return false;
        const Point a=q_.from,b=q_.to;
        const Point d{b.x-a.x,b.y-a.y,b.z-a.z};
        const float projected=((p.x-a.x)*d.x+(p.y-a.y)*d.y+(p.z-a.z)*d.z)/
                              (d.x*d.x+d.y*d.y+d.z*d.z);
        const float t=projected<0.f?0.f:(projected>1.f?1.f:projected);
        return std::hypot(p.x-(a.x+t*d.x),p.y-(a.y+t*d.y),p.z-(a.z+t*d.z))<=radius_+.025f;
    }
    Result finish(State state){
        q_.ticket=0;
        Result r{state};
        r.startFrame=start_.frame;r.ageMs=uint32_t(GetTickCount64()-startedMs_);
        return r;
    }
public:
    static constexpr float capsuleRadius=.30f;
    static constexpr uint32_t maxAgeMs=150,maxFrames=2;
    Probe()=default;
    Probe(const Probe&)=delete;
    Probe& operator=(const Probe&)=delete;
    bool pending()const{return q_.ticket!=0;}
    // Abandon local ownership. No native cancellation or deferred restart.
    void reset(){q_.ticket=0;}
    static bool available(const Script& vm,Shape shape){
        if(!vm.ready()||(shape!=Shape::Line&&shape!=Shape::Capsule&&shape!=Shape::SweptSphere))return false;
        const auto* api=shvi_find_motion_samples();
        const auto* c=controls();
        if(!api||api->abi_minor<2||api->size<sizeof(*api)||!api->generation||
           !SHVI_CONTROLS_HAS(c,focus_epoch))return false;
        for(const char* name:{"GET_FRAME_COUNT","DOES_ENTITY_EXIST",
            "HAS_COLLISION_LOADED_AROUND_POSITION","GET_SHAPE_TEST_RESULT",
            shape==Shape::Line?"START_SHAPE_TEST_LOS_PROBE":
            shape==Shape::Capsule?"START_SHAPE_TEST_CAPSULE":"START_SHAPE_TEST_SWEPT_SPHERE"})
            if(vm.api->native_exists(shvi_engine_hash(name))!=1)return false;
        return true;
    }
    // Legacy begin supports only Line and Capsule. For SweptSphere use
    // begin_radius with an explicit filter, even when available() is true.
    // Pass the latest motion sample for this tick and ignored entity when
    // available. Reading another sample supersedes its observation stamp.
    Result begin(const Script& vm,Ref ignore,Point from,Point to,Shape shape,
                 const Sample* current=nullptr){
        return begin_radius(vm,ignore,from,to,shape,shape==Shape::Line?0.f:capsuleRadius,current);
    }
    // Radius is in metres. The SDK limits sweeps to 8 m radius. The
    // zero-length case is deliberately excluded. Use the volume selector
    // for stationary origin queries. Only the first native contact is read.
    Result begin_radius(const Script& vm,Ref ignore,Point from,Point to,Shape shape,
                        float radius,const Sample* current=nullptr,const SweepFilter* sweep=nullptr){
        if(pending())return {State::Busy};
        if(shape==Shape::Line?radius!=0.f:!(radius>0.f&&radius<=8.f))return {};
        if(shape==Shape::SweptSphere?(!sweep||!sweep->flags):sweep!=nullptr)return {};
        if(!valid(from)||!valid(to)||!available(vm,shape))return {};
        const float length=std::hypot(to.x-from.x,to.y-from.y,to.z-from.z);
        if(length<.01f||length>120.f)return {};
        Stamp s{};
        if(!stamp(vm,ignore,current,s))return {};
        if(launched_&&s.frame==start_.frame&&s.epoch==start_.epoch)return {State::Busy};
        const auto coverage=Query::coverage(vm,from,to);
        if(coverage.state==Query::State::Unloaded)return {State::Unloaded};
        if(coverage.state!=Query::State::Clear||!frameIs(vm,s.frame)||focus()!=s.focus)return {};
        start_=s;ignore_=ignore;launched_=true;polled_=false;
        startedMs_=GetTickCount64();
        radius_=radius;
        uint64_t raw{};
        const auto a=Query::xy(from),b=Query::xy(to),az=shvi_f2u(from.z),bz=shvi_f2u(to.z);
        const bool ok=shape==Shape::SweptSphere?
            vm.call("START_SHAPE_TEST_SWEPT_SPHERE",{a,az,b,bz,shvi_f2u(radius_),
                uint32_t(sweep->flags),ignore.lo,ignore.hi,uint32_t(sweep->options)},&raw):
            shape==Shape::Capsule?
            vm.call("START_SHAPE_TEST_CAPSULE",{a,az,b,bz,shvi_f2u(radius_),0xffffffffu,
                                               ignore.lo,ignore.hi,7},&raw):
            vm.call("START_SHAPE_TEST_LOS_PROBE",{a,az,b,bz,0xffffffffu,
                                                 ignore.lo,ignore.hi,7},&raw);
        // MR1 returns a signed int. Do not poll an ambiguous nonpositive ticket.
        if(!ok||!uint32_t(raw)||uint32_t(raw)>uint32_t(INT32_MAX))return finish(State::Unknown);
        q_.ticket=uint32_t(raw);q_.from=from;q_.to=to;
        Result r{State::Pending};r.startFrame=s.frame;
        return r;
    }
    Result poll(const Script& vm,const Sample* current=nullptr){
        if(!pending())return {};
        Stamp s{};
        if(GetTickCount64()-startedMs_>maxAgeMs||!stamp(vm,ignore_,current,s)||
           s.epoch!=start_.epoch||s.generation!=start_.generation||s.focus!=start_.focus||
           uint32_t(s.frame-start_.frame)>maxFrames||GetTickCount64()-startedMs_>maxAgeMs)
            return finish(State::Expired);
        Result r{State::Pending};r.startFrame=start_.frame;
        r.ageMs=uint32_t(GetTickCount64()-startedMs_);
        if(polled_&&s.frame==lastPoll_)return r;
        polled_=true;lastPoll_=s.frame;
        const auto raw=q_.poll(vm);
        if(raw.state==Query::State::Hit){
            const auto check=Query::coverage(vm,q_.from,q_.to);
            if(check.state==Query::State::Unloaded)return finish(State::Unloaded);
            if(check.state!=Query::State::Clear)return finish(State::Unknown);
        }
        if(!frameIs(vm,s.frame)||focus()!=s.focus||GetTickCount64()-startedMs_>maxAgeMs)
            return finish(State::Expired);
        switch(raw.state){
        case Query::State::Clear:return finish(State::Clear);
        case Query::State::Unloaded:return finish(State::Unloaded);
        case Query::State::Pending:return r;
        case Query::State::Hit:
            r=finish(State::Hit);
            if(contactPoint(raw.point)&&(raw.point.x||raw.point.y||raw.point.z)){
                r.hasPoint=true;r.point=raw.point;
                if(raw.hasNormal){r.hasNormal=true;r.normal=raw.normal;}
                if(raw.hasEntity&&raw.entity.lo&&
                   (raw.entity.lo!=ignore_.lo||raw.entity.hi!=ignore_.hi)){
                    r.hasEntity=true;r.entity=raw.entity;
                }
            }
            return r;
        default:return finish(State::Unknown);
        }
    }
};
} // namespace shvi::world
