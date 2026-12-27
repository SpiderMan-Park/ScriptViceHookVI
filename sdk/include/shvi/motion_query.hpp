// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scripted_motion.hpp"
#define SHVI_MOTION_QUERY_VERSION 1
namespace shvi::motion {
// Script tick only. Keep a Query per outstanding probe. Never treat an
// unreadable or pending result as a clear corridor.
struct Query {
    using Point=Script::Point;
    using U=uint64_t;
    enum class State { Unknown, Unloaded, Pending, Clear, Hit };
    struct Result {
        State state{State::Unknown};
        Point point{},normal{};
        shvi_entity_ref entity{};
        bool hasNormal{},hasEntity{};
    };
    uint32_t ticket{};
    Point from{},to{};
    static bool finite(Point p){
        return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
    }
    static U xy(Point p){return shvi_f2u(p.x)|(shvi_f2u(p.y)<<32);}
    static int loaded(const Script& vm,Point p){
        return vm.check("HAS_COLLISION_LOADED_AROUND_POSITION",{xy(p),shvi_f2u(p.z)});
    }
    Result poll(const Script& vm){
        if(!ticket)return {};
        alignas(16) U hit[4]{~U(0)};
        struct alignas(16) Vec {float x,y,z,pad;};
        Vec p{},n{};
        alignas(16) shvi_entity_ref target{};
        U raw{};
        if(!vm.call("GET_SHAPE_TEST_RESULT",{ticket,shvi_p2u(hit),shvi_p2u(&p),
                   shvi_p2u(&n),shvi_p2u(&target),0},&raw)){ticket=0;return {};}
        if(uint32_t(raw)==1)return {State::Pending};
        ticket=0;
        if(uint32_t(raw)!=2||uint8_t(hit[0])>1)return {};
        if(!uint8_t(hit[0])){
            if(target.lo||target.hi)return {};
            return coverage(vm,from,to);
        }
        Result out{State::Hit};
        out.point={p.x,p.y,p.z};out.normal={n.x,n.y,n.z};
        if(!finite(out.point))return {};
        const float length=std::hypot(n.x,n.y,n.z);
        out.hasNormal=finite(out.normal)&&length>.95f&&length<1.05f;
        if((target.lo||target.hi)&&vm.check("DOES_ENTITY_EXIST",{target.lo,target.hi})==1){
            out.entity=target;out.hasEntity=true;
        }
        return out;
    }
    // Check the two endpoints and midpoint. Coverage cannot prove that
    // every collision tile along a long segment is resident.
    static Result coverage(const Script& vm,Point a,Point b){
        Point m{(a.x+b.x)*.5f,(a.y+b.y)*.5f,(a.z+b.z)*.5f};
        for(auto p:{a,m,b}){
            const int ready=loaded(vm,p);
            if(ready==0)return {State::Unloaded};
            if(ready!=1)return {};
        }
        return {State::Clear};
    }
    Result begin(const Script& vm,shvi_entity_ref ignore,Point a,Point b,float radius,
                 int32_t mask=-1,uint32_t options=7){
        if(ticket)return {State::Pending};
        if(!finite(a)||!finite(b)||!std::isfinite(radius)||radius<0||!mask||
           vm.check("DOES_ENTITY_EXIST",{ignore.lo,ignore.hi})!=1||
           !(std::hypot(a.x-b.x,a.y-b.y,a.z-b.z)>0))return {};
        const auto ready=coverage(vm,a,b);
        if(ready.state!=State::Clear)return ready;
        U value{};
        const auto az=shvi_f2u(a.z),bz=shvi_f2u(b.z);
        const auto bits=uint32_t(mask);
        const bool ok=radius>0?
            vm.call("START_SHAPE_TEST_CAPSULE",{xy(a),az,xy(b),bz,shvi_f2u(radius),bits,
                    ignore.lo,ignore.hi,options},&value):
            vm.call("START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE",{xy(a),az,xy(b),bz,bits,
                    ignore.lo,ignore.hi,options},&value);
        if(!ok||!uint32_t(value))return {};
        ticket=uint32_t(value);from=a;to=b;
        return poll(vm);
    }
};
// One tracker per pair. Read an edge only after a valid baseline.
// This observes whole-entity contact, not a named animation event.
struct Contact {
    shvi_entity_ref first{},second{};
    int prior{-1};
    enum class Event { Unknown, Clear, Began, Touching, Ended };
    Event update(const Script& vm,shvi_entity_ref a,shvi_entity_ref b){
        if(first.lo!=a.lo||first.hi!=a.hi||second.lo!=b.lo||second.hi!=b.hi){
            first=a;second=b;prior=-1;
        }
        if(!(a.lo|a.hi)||!(b.lo|b.hi)||vm.check("DOES_ENTITY_EXIST",{a.lo,a.hi})!=1||
           vm.check("DOES_ENTITY_EXIST",{b.lo,b.hi})!=1){prior=-1;return Event::Unknown;}
        const int prev=prior;
        prior=vm.check("IS_ENTITY_TOUCHING_ENTITY",{a.lo,a.hi,b.lo,b.hi});
        if(prior<0)return Event::Unknown;
        if(prior)return prev==0?Event::Began:Event::Touching;
        return prev==1?Event::Ended:Event::Clear;
    }
};
} // namespace shvi::motion
