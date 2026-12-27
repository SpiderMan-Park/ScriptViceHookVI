// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion_observation.hpp"
#include "world_probe.hpp"

#define SHVI_VEHICLE_SURFACE_VERSION 3u
namespace shvi::vehicle {
// A contact on the collision representation, in vehicle-root coordinates.
// Neither this contact nor its later projection measures mesh deformation.
struct SurfacePose {world::Point point{},normal{};};

namespace surface_detail {
using Point=world::Point;
using Script=motion::Script;
using Car=motion::Observation;
using Ref=shvi_entity_ref;
inline Point add(Point a,Point b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Point sub(Point a,Point b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Point mul(Point a,float f){return {a.x*f,a.y*f,a.z*f};}
inline float dot(Point a,Point b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline float length(Point p){return std::hypot(p.x,p.y,p.z);}
inline bool close(Point a,Point b){return length(sub(a,b))<=.025f;}
inline bool unit(Point p,Point& out){
    const float n=length(p);
    if(!(n>.95f&&n<1.05f))return false;
    out=mul(p,1.f/n);
    return true;
}
inline bool same(Ref a,Ref b){return a.lo==b.lo&&a.hi==b.hi;}
inline uint32_t focus(){
    const auto* c=static_cast<const shvi_controls_v1*>(shvi_find_service(SHVI_CONTROLS_SERVICE,1));
    return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
}
struct Identity {
    Ref ref{};
    uint64_t epoch{},generation{};
    uint64_t model{};
    uint32_t window{};
    bool current(const Script& vm,const Car& car)const{
        uint64_t m{},frame{};
        return ref.lo&&epoch&&generation&&model&&window&&focus()==window&&
               same(ref,car.sample.entity)&&epoch==car.sample.epoch&&generation==car.generation&&
               car.current(shvi_find_motion_samples())&&
               vm.check("DOES_ENTITY_EXIST",{ref.lo,ref.hi})==1&&
               vm.check("IS_ENTITY_A_VEHICLE",{ref.lo,ref.hi})==1&&
               vm.call("GET_ENTITY_MODEL",{ref.lo,ref.hi},&m)&&m==model&&
               vm.call("GET_FRAME_COUNT",{},&frame)&&uint32_t(frame)==car.sample.frame;
    }
};
// Both MR1 offset commands take a full entity ref plus a packed vector.
// Transform a normal as the difference of two points, never as a position.
inline bool convert(const Script& vm,Ref car,Point p,bool toWorld,Point& out){
    if(!vm.ready()||!motion::Query::finite(p))return false;
    const auto h=shvi_engine_hash(toWorld?"GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS":
                                        "GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS");
    auto* api=vm.api;
    if(api->native_exists(h)!=1)return false;
    api->native_init(h);
    api->native_push64(car.lo);api->native_push64(car.hi);
    api->native_push64(motion::Query::xy(p));api->native_push64(shvi_f2u(p.z));
    const auto* r=api->native_call();
    if(!r)return false;
    const Point value{shvi_u2f(r[0]),shvi_u2f(r[0]>>32),shvi_u2f(r[1])};
    if(vm.error()!=SHVI_OK||!(std::abs(value.x)<30000.f&&std::abs(value.y)<30000.f&&
                              std::abs(value.z)<8000.f))return false;
    out=value;return true;
}
inline bool transform(const Script& vm,Ref car,const SurfacePose& in,bool toWorld,SurfacePose& out){
    Point a{},b{},n{},checkA{},checkB{};
    const auto tip=add(in.point,in.normal);
    if(!convert(vm,car,in.point,toWorld,a)||!convert(vm,car,tip,toWorld,b)||
       !unit(sub(b,a),n)||!convert(vm,car,a,!toWorld,checkA)||
       !convert(vm,car,add(a,n),!toWorld,checkB)||!close(checkA,in.point)||!close(checkB,tip))
        return false;
    out={a,n};return true;
}
// Snapshot the rigid transform at submission. A late contact must also
// agree with this transform, including the normal's unit-length endpoint.
struct Basis {
    Point origin{},x{},y{},z{};
    bool capture(const Script& vm,Ref car){
        Point a{},b{},c{};
        if(!convert(vm,car,{},true,origin)||!convert(vm,car,{1,0,0},true,a)||
           !convert(vm,car,{0,1,0},true,b)||!convert(vm,car,{0,0,1},true,c))return false;
        x=sub(a,origin);y=sub(b,origin);z=sub(c,origin);
        return std::abs(length(x)-1.f)<.005f&&std::abs(length(y)-1.f)<.005f&&
               std::abs(length(z)-1.f)<.005f&&std::abs(dot(x,y))<.005f&&
               std::abs(dot(x,z))<.005f&&std::abs(dot(y,z))<.005f;
    }
    Point project(Point p)const{
        return add(origin,add(mul(x,p.x),add(mul(y,p.y),mul(z,p.z))));
    }
};
} // namespace surface_detail

class SurfacePoint {
    friend class SurfaceProbe;
    friend class SurfaceRecheck;
    surface_detail::Identity id_{};
    SurfacePose local_{};
    shvi_entity_ref ignored_{};
    uint32_t hitFrame_{},hitTick_{};
    uint64_t stamp_{};
public:
    SurfacePose local()const{return local_;}
    // Reprojection tracks the vehicle root, not moving doors or detached
    // parts. To prove continued contact, perform a fresh line probe.
    bool resolve(const motion::Script& vm,const motion::Observation& car,SurfacePose& out)const{
        out={};
        SurfacePose next{};
        if(!id_.current(vm,car)||!surface_detail::transform(vm,id_.ref,local_,true,next)||
           !id_.current(vm,car))return false;
        out=next;return true;
    }
};

class SurfaceProbe {
    world::Probe probe_{};
    surface_detail::Identity id_{};
    surface_detail::Basis start_{};
    world::Point direction_{};
    shvi_entity_ref ignored_{};
    uint32_t frame_{};
public:
    static bool available(const motion::Script& vm){
        if(!world::Probe::available(vm,world::Shape::Line))return false;
        for(const auto* n:{"IS_ENTITY_A_VEHICLE","GET_ENTITY_MODEL",
                          "GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS",
                          "GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS"})
            if(vm.api->native_exists(shvi_engine_hash(n))!=1)return false;
        return true;
    }
    bool pending()const{return probe_.pending();}
    void reset(){probe_.reset();id_={};}
    // Only line contacts are accepted. A sweep may report the shape
    // centre rather than a point on the vehicle. Use a different ignore ref.
    world::State begin(const motion::Script& vm,const motion::Observation& car,
                       shvi_entity_ref ignore,world::Point from,world::Point to,
                       world::Shape shape=world::Shape::Line,
                       const shvi_motion_sample_v1* ignoreSample=nullptr){
        using namespace surface_detail;
        using State=world::State;
        if(pending())return State::Busy;
        const auto ref=car.sample.entity;
        if(shape!=world::Shape::Line||!available(vm)||!ignore.lo||same(ignore,ref)||
           !car.current(shvi_find_motion_samples()))return State::Unknown;
        const Point d=sub(to,from);
        const float size=length(d);
        uint64_t model{};
        if(!(size>=.01f&&size<=120.f)||!vm.call("GET_ENTITY_MODEL",{ref.lo,ref.hi},&model))
            return State::Unknown;
        id_={ref,car.sample.epoch,car.generation,model,focus()};
        if(!id_.current(vm,car)||!start_.capture(vm,ref)||!id_.current(vm,car))return State::Unknown;
        frame_=car.sample.frame;
        ignored_=ignore;
        direction_=mul(d,1.f/size);
        const auto r=probe_.begin(vm,ignore,from,to,shape,ignoreSample);
        if(r.state==State::Pending&&(r.startFrame!=frame_||!id_.current(vm,car))){
            reset();return State::Expired;
        }
        return r.state;
    }
    // Pass a fresh observation each tick. Only Hit populates out. Unknown
    // includes intervening geometry, ambiguous normals and foreign hits.
    world::State poll(const motion::Script& vm,const motion::Observation& car,
                      SurfacePoint& out,const shvi_motion_sample_v1* ignoreSample=nullptr){
        using namespace surface_detail;
        using State=world::State;
        out={};
        if(!pending())return State::Unknown;
        if(!id_.current(vm,car)){reset();return State::Expired;}
        const auto r=probe_.poll(vm,ignoreSample);
        if(r.state!=State::Hit)return r.state;
        Point n{};
        if(r.startFrame!=frame_||!r.hasPoint||!r.hasNormal||!r.hasEntity||
           !same(id_.ref,r.entity)||!(r.point.x||r.point.y||r.point.z)||
           !unit(r.normal,n)||dot(n,direction_)>=-.02f)return State::Unknown;
        SurfacePose p{};
        if(!transform(vm,id_.ref,{r.point,n},false,p))return State::Unknown;
        if(!close(start_.project(p.point),r.point)||
           !close(start_.project(add(p.point,p.normal)),add(r.point,n))||
           !id_.current(vm,car))return State::Expired;
        out.id_=id_;out.local_=p;out.ignored_=ignored_;
        out.hitFrame_=car.sample.frame;out.hitTick_=car.sample.tick;
        out.stamp_=car.sample.observed_us;
        return State::Hit;
    }
};
} // namespace shvi::vehicle
