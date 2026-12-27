// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion_observation.hpp"
#include "scripted_motion.hpp"
#include "controls.h"

#define SHVI_FORCE_SPACE_VERSION 1u

namespace shvi::motion {
enum class ForceFrame : uint32_t { World, Body };

// Options for submit(), the existing mass-scaled centre impulse only.
// A zero entity offset is not necessarily the centre of mass. Request the
// separate fixed entity preset explicitly through submit_entity().
struct ForceOptions {
    ForceFrame space{ForceFrame::World};
    uint32_t source{SHVI_MOVE_FRAME};
    uint32_t type{1}; // SHVDN InternalImpulse
    bool centerOfMass{true},scaleByMass{true},applyToChildren{};
    bool relativeOffset{},triggerAudio{},customTimeScale{};
    Script::Point offset{};
};

// Integrated offline MR1 script tick. Body means the entity root basis,
// not the camera, a bone, a collider or a point offset. The centre path
// converts a free vector before submission. The entity path uses the MR1
// directional flag and keeps the input vector in its original space.
struct ForceSpace {
    Script vm;
    using Point=Script::Point;
private:
    static bool options(const ForceOptions& o){
        return (o.space==ForceFrame::World||o.space==ForceFrame::Body)&&
            (o.source==SHVI_MOVE_FRAME||o.source==SHVI_MOVE_FENCE)&&o.type==1&&
            o.centerOfMass&&o.scaleByMass&&!o.applyToChildren&&!o.relativeOffset&&
            !o.triggerAudio&&!o.customTimeScale&&
            o.offset.x==0.f&&o.offset.y==0.f&&o.offset.z==0.f;
    }
    static uint32_t focus(){
        const auto* c=static_cast<const shvi_controls_v1*>(
            shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
    }
    static float length(Point p){return std::hypot(p.x,p.y,p.z);}
    static Point sub(Point a,Point b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
    static Point add(Point a,Point b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
    static Point scaled(Point a,float k){return {a.x*k,a.y*k,a.z*k};}
    static bool bounded(Point p){
        return std::abs(p.x)<30000.f&&std::abs(p.y)<30000.f&&std::abs(p.z)<8000.f;
    }
    bool current(const Observation& a)const{
        uint64_t frame{};
        return a.current(shvi_find_motion_samples())&&
            vm.call("GET_FRAME_COUNT",{},&frame)&&uint32_t(frame)==a.sample.frame;
    }
    bool point(shvi_entity_ref entity,bool toWorld,Point input,Point& output)const{
        if(!bounded(input)||!vm.ready())return false;
        const auto code=shvi_engine_hash(toWorld?"GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS":
                                                 "GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS");
        const auto* api=vm.api;
        if(api->native_exists(code)!=1)return false;
        api->native_init(code);
        api->native_push64(entity.lo);api->native_push64(entity.hi);
        api->native_push64(shvi_f2u(input.x)|(shvi_f2u(input.y)<<32));
        api->native_push64(shvi_f2u(input.z));
        const auto* p=api->native_call();
        if(!p||vm.error()!=SHVI_OK)return false;
        output={shvi_u2f(p[0]),shvi_u2f(p[0]>>32),shvi_u2f(p[1])};
        return bounded(output);
    }
    bool transform(const Observation& a,Point vector,bool toWorld,Point& result)const{
        if(!current(a))return false;
        const float magnitude=length(vector);
        if(!std::isfinite(magnitude))return false;
        if(magnitude==0.f){result={};return true;}
        // Use a fixed test chord to avoid subtracting tiny world differences
        // or using the impulse magnitude as a world-space displacement.
        constexpr float chord=8.f,tolerance=.01f;
        const Point axis{vector.x/magnitude,vector.y/magnitude,vector.z/magnitude};
        const auto e=a.sample.entity;
        Point root{},p{},q{},back{},tip{};
        if(!point(e,true,{},root))return false;
        const Point start=toWorld?Point{}:root;
        const Point end=add(start,scaled(axis,chord));
        if(toWorld)p=root;
        else if(!point(e,false,start,p)||length(p)>tolerance)return false;
        if(!point(e,toWorld,end,q))return false;
        const Point delta=sub(q,p);
        const float n=length(delta);
        if(!(std::abs(n-chord)<=tolerance)||
           !point(e,!toWorld,p,back)||!point(e,!toWorld,q,tip)||
           length(sub(start,back))>tolerance||length(sub(end,tip))>tolerance||
           !current(a))return false;
        const Point value=scaled(scaled(delta,1.f/n),magnitude);
        if(!std::isfinite(length(value))||length(value)==0.f)return false;
        result=value;
        return true;
    }
public:
    // Fixed MR1 type 1, no offset. Space is the input direction frame.
    // Optional worldDirection is for interpreting later observations only.
    // Never apply a pre-rotated world vector in Body mode.
    [[nodiscard]] int submit_entity(const Observation& before,Point v,ForceFrame space,
                                    uint32_t source,shvi_move_receipt_v1& receipt,
                                    Point* worldDirection=nullptr)const{
        receipt={};receipt.size=sizeof(receipt);receipt.source=source;
        const auto reject=[&](int rc){receipt.status=rc;return rc;};
        if((space!=ForceFrame::World&&space!=ForceFrame::Body)||
           (source!=SHVI_MOVE_FRAME&&source!=SHVI_MOVE_FENCE))
            return reject(SHVI_MOVE_UNSUPPORTED);
        const auto* api=shvi_find_motion_control();
        if(!vm.ready()||!shvi_motion_has_entity_impulse(api)||!(api->capabilities()&source))
            return reject(SHVI_MOVE_UNSUPPORTED);
        const float magnitude=length(v);
        if(!std::isfinite(magnitude)||magnitude<=0.f)return reject(SHVI_MOVE_INVALID);
        const auto& s=before.sample;
        const uint32_t f=focus();
        if(!f||!(s.flags&SHVI_SAMPLE_FOREGROUND))return reject(SHVI_MOVE_BUSY);
        if(!current(before)||(source==SHVI_MOVE_FENCE&&
           (!(s.flags&SHVI_SAMPLE_FENCE_SEEN)||!s.fence_seq)))return reject(SHVI_MOVE_STALE);
        Point world=v;
        if(worldDirection&&space==ForceFrame::Body&&!to_world(before,v,world))
            return reject(SHVI_MOVE_NO_DATA);
        if(!current(before)||focus()!=f)return reject(SHVI_MOVE_STALE);
        const uint32_t mode=space==ForceFrame::Body?SHVI_FORCE_BODY:SHVI_FORCE_WORLD;
        const int rc=api->entity_impulse(&s,source,mode,v.x,v.y,v.z,&receipt);
        if(worldDirection&&rc==SHVI_MOVE_OK&&receipt.dispatched==1)*worldDirection=world;
        return rc;
    }
    bool to_world(const Observation& a,Point body,Point& out)const{
        return transform(a,body,true,out);
    }
    bool to_body(const Observation& a,Point world,Point& out)const{
        return transform(a,world,false,out);
    }
    // Capability only. The host still enforces current entity, focus,
    // mission, collision, ownership and shared velocity/impulse deduplication.
    bool available(const ForceOptions& o={})const{
        if(!options(o)||!vm.ready())return false;
        const auto* api=shvi_find_motion_control();
        const auto* samples=shvi_find_motion_samples();
        const auto* c=static_cast<const shvi_controls_v1*>(
            shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        if(!samples||samples->abi_minor<3||samples->size<sizeof(*samples)||
           !samples->generation||!SHVI_CONTROLS_HAS(c,focus_epoch)||
           !shvi_motion_has_impulse(api)||!(api->capabilities()&o.source)||
           vm.api->native_exists(shvi_engine_hash("GET_FRAME_COUNT"))!=1)return false;
        return o.space==ForceFrame::World||
            (vm.api->native_exists(shvi_engine_hash("GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS"))==1&&
             vm.api->native_exists(shvi_engine_hash("GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS"))==1);
    }
    // One call to the existing service at most. A nonzero receipt ID consumes
    // the attempt, even on failure. Never retry it. On successful dispatch
    // submittedWorld can feed FeedbackTracker without a second transform.
    [[nodiscard]] int submit(const Observation& before,Point v,const ForceOptions& o,
                             shvi_move_receipt_v1& receipt,Point* submittedWorld=nullptr)const{
        receipt={};receipt.size=sizeof(receipt);receipt.source=o.source;
        const auto reject=[&](int rc){receipt.status=rc;return rc;};
        if(!available(o))return reject(SHVI_MOVE_UNSUPPORTED);
        const float magnitude=length(v);
        if(!std::isfinite(magnitude)||magnitude<=0.f)return reject(SHVI_MOVE_INVALID);
        const auto& s=before.sample;
        const uint32_t f=focus();
        if(!f||!(s.flags&SHVI_SAMPLE_FOREGROUND))return reject(SHVI_MOVE_BUSY);
        if(!current(before)||(o.source==SHVI_MOVE_FENCE&&
           (!(s.flags&SHVI_SAMPLE_FENCE_SEEN)||!s.fence_seq)))return reject(SHVI_MOVE_STALE);
        Point world=v;
        if(o.space==ForceFrame::Body&&!to_world(before,v,world))return reject(SHVI_MOVE_NO_DATA);
        const auto* api=shvi_find_motion_control();
        if(!shvi_motion_has_impulse(api))return reject(SHVI_MOVE_UNSUPPORTED);
        if(!current(before)||focus()!=f)return reject(SHVI_MOVE_STALE);
        const int rc=api->impulse(&s,o.source,world.x,world.y,world.z,&receipt);
        if(submittedWorld&&rc==SHVI_MOVE_OK&&receipt.dispatched==1)*submittedWorld=world;
        return rc;
    }
};
} // namespace shvi::motion
