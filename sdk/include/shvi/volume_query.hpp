// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "world_probe.hpp"
#include "motion_observation.hpp"

#define SHVI_VOLUME_QUERY_VERSION 1u
namespace shvi::world {
// Pure geometry. A coincident pair of endpoints describes a sphere.
// Distance is to the closest axis point, not to the object's surface.
struct Volume {
    Point a{},b{};
    float radius{};
    static Volume sphere(Point centre,float r){return {centre,centre,r};}
    static Volume capsule(Point start,Point end,float r){return {start,end,r};}
    static bool finite(Point p){
        return std::abs(p.x)<30000.f&&std::abs(p.y)<30000.f&&std::abs(p.z)<8000.f;
    }
    bool valid()const{
        return finite(a)&&finite(b)&&radius>0&&radius<=120.f&&
               std::hypot(b.x-a.x,b.y-a.y,b.z-a.z)<=120.f;
    }
    float distance(Point p)const{
        if(!valid()||!finite(p))return -1.f;
        const auto x=b.x-a.x,y=b.y-a.y,z=b.z-a.z;
        const float norm=x*x+y*y+z*z;
        const float f=norm>0?((p.x-a.x)*x+(p.y-a.y)*y+(p.z-a.z)*z)/norm:0.f;
        const float t=f<0?0.f:(f>1?1.f:f);
        return std::hypot((p.x-a.x)-t*x,(p.y-a.y)-t*y,(p.z-a.z)-t*z);
    }
    bool contains(Point p)const{
        const float d=distance(p);
        return d>=0&&d<=radius;
    }
};
struct Candidate {
    Ref entity{};
    Point origin{};
    uint32_t volumes{}; // bit 0 for the first volume, bit 1 for the second
    float distance{};
};
struct Selection {
    int status{SHVI_E_NOT_READY};
    unsigned count{},matched{},unresolved{};
    uint32_t frame{};
    bool truncated{};
};
// At most 64 supplied pool references, each resolved once for both volumes.
// No native item sets, no writes and no shape tickets. The caller brings
// the latest observer sample. Results never authorize an effect or prove
// line of sight. Resolve targets and check obstruction before any action.
inline Selection select_origins(const Script& vm,const motion::Observation& observer,
                                const Volume& first,const Volume* second,
                                const Ref* refs,unsigned count,Candidate* output,unsigned capacity){
    if(!first.valid()||(second&&!second->valid())||(!refs&&count)||count>64||
       !output||!capacity||capacity>64)return {SHVI_E_INVALID_ARG};
    const auto* samples=shvi_find_motion_samples();
    if(!vm.ready()||!observer.current(samples))return {};
    const auto& s=observer.sample;
    const auto* c=static_cast<const shvi_controls_v1*>(shvi_find_service(SHVI_CONTROLS_SERVICE,1));
    if(!SHVI_CONTROLS_HAS(c,focus_epoch))return {SHVI_E_UNSUPPORTED};
    const uint32_t focus=c->focus_epoch();
    auto coherent=[&](){
        uint64_t f{};
        return focus&&c->focus_epoch()==focus&&observer.current(samples)&&
               vm.call("GET_FRAME_COUNT",{},&f)&&uint32_t(f)==s.frame;
    };
    if(!coherent())return {};
    const auto hash=shvi_engine_hash("GET_ENTITY_COORDS");
    if(vm.api->native_exists(hash)!=1)return {SHVI_E_UNSUPPORTED};
    Candidate hits[64]{};
    Selection result{SHVI_OK};
    result.frame=s.frame;
    for(unsigned i=0;i<count;++i){
        const Ref e=refs[i];
        if(e.lo==s.entity.lo&&e.hi==s.entity.hi)continue;
        bool duplicate=false;
        for(unsigned k=0;k<i;++k)
            if(refs[k].lo==e.lo&&refs[k].hi==e.hi){duplicate=true;break;}
        if(duplicate)continue;
        const int alive=e.lo?vm.check("DOES_ENTITY_EXIST",{e.lo,e.hi}):0;
        if(alive<0)return {SHVI_E_FAILED};
        if(!alive){++result.unresolved;continue;}
        vm.api->native_init(hash);
        vm.api->native_push64(e.lo);vm.api->native_push64(e.hi);vm.api->native_push64(0);
        const auto* r=vm.api->native_call();
        if(!r||vm.error()!=SHVI_OK)return {SHVI_E_FAILED};
        const Point p{shvi_u2f(r[0]),shvi_u2f(r[0]>>32),shvi_u2f(r[1])};
        if(!Volume::finite(p)||!(p.x||p.y||p.z)){++result.unresolved;continue;}
        const float u=first.distance(p),v=second?second->distance(p):-1.f;
        const bool left=u>=0&&u<=first.radius,right=second&&v>=0&&v<=second->radius;
        if(!left&&!right)continue;
        const float distance=right&&(!left||v<u)?v:u;
        unsigned j=result.matched++;
        while(j&&hits[j-1].distance>distance){hits[j]=hits[j-1];--j;}
        hits[j]={e,p,(left?1u:0u)|(right?2u:0u),distance};
    }
    if(!coherent())return {};
    result.truncated=result.matched>capacity;
    result.count=result.truncated?capacity:result.matched;
    for(unsigned i=0;i<result.count;++i)output[i]=hits[i];
    return result;
}
} // namespace shvi::world
