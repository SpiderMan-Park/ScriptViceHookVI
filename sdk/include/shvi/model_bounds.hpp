// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "vehicle_surface.hpp"
#include <limits>

#define SHVI_MODEL_BOUNDS_VERSION 1u
namespace shvi::world {
// World-space model bounds in metres. Axes are unit right, forward and up.
// The model origin need not be at the centre. This is a broad-phase box,
// not a posed skeleton, a contact test or a measurement of body damage.
struct OrientedBox {
    Point centre{},axisX{},axisY{},axisZ{},half{};
};

namespace bounds_detail {
namespace geom=shvi::vehicle::surface_detail;

inline Point cross(Point a,Point b){
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
inline bool dimensions(const motion::Script& vm,uint64_t model,Point& middle,Point& half){
    // MR1 uses the entire model key and two packed float-vector outputs.
    // Reserve space for wider layouts but reject unexpected writes rather
    // than interpreting partial data or guessing an alternative layout.
    alignas(16) float lo[8],hi[8];
    for(unsigned i=0;i<8;++i)lo[i]=hi[i]=std::numeric_limits<float>::quiet_NaN();
    if(!model||!vm.call("GET_MODEL_DIMENSIONS",{model,shvi_p2u(lo),shvi_p2u(hi)}))return false;
    for(unsigned i=4;i<8;++i)if(!std::isnan(lo[i])||!std::isnan(hi[i]))return false;
    for(unsigned i=0;i<3;++i){
        const float span=hi[i]-lo[i];
        if(!(span>0.f&&span<200.f&&std::abs(lo[i])<200.f&&std::abs(hi[i])<200.f))return false;
    }
    const Point a{lo[0],lo[1],lo[2]},b{hi[0],hi[1],hi[2]};
    half=geom::mul(geom::sub(b,a),.5f);
    middle=geom::add(a,half);
    return half.x>0.f&&half.y>0.f&&half.z>0.f;
}
inline bool current(const motion::Script& vm,const motion::Observation& o,
                    const shvi_motion_samples_v1* samples,uint32_t window,uint64_t& model){
    uint64_t frame{};
    const Ref ref=o.sample.entity;
    return window&&geom::focus()==window&&ref.lo&&o.current(samples)&&
           vm.check("DOES_ENTITY_EXIST",{ref.lo,ref.hi})==1&&
           vm.call("GET_ENTITY_MODEL",{ref.lo,ref.hi},&model)&&model&&
           vm.call("GET_FRAME_COUNT",{},&frame)&&uint32_t(frame)==o.sample.frame;
}
} // namespace bounds_detail

// One current vehicle or ped observation on the integrated script tick.
// No estimated dimensions, heading-only fallback or model-key truncation.
// On failure the output is empty. Never reuse it on another frame.
inline bool model_box(const motion::Script& vm,const motion::Observation& o,OrientedBox& out){
    namespace geom=shvi::vehicle::surface_detail;
    out={};
    if(!vm.ready())return false;
    const auto* samples=shvi_find_motion_samples();
    const auto window=geom::focus();
    uint64_t model{},after{};
    if(!bounds_detail::current(vm,o,samples,window,model))return false;
    const Ref ref=o.sample.entity;
    const int vehicle=vm.check("IS_ENTITY_A_VEHICLE",{ref.lo,ref.hi});
    if(vehicle<0||(!vehicle&&vm.check("IS_ENTITY_A_PED",{ref.lo,ref.hi})!=1))return false;

    Point mid{},back{};
    OrientedBox b{};
    geom::Basis basis{};
    if(!bounds_detail::dimensions(vm,model,mid,b.half)||!basis.capture(vm,ref))return false;
    // Orthonormalize the sampled basis before using it in separating-axis
    // tests. Reject degenerate, mirrored or unstable native transforms.
    if(!geom::unit(basis.x,b.axisX)||
       !geom::unit(bounds_detail::cross(b.axisX,basis.y),b.axisZ)||
       !geom::unit(bounds_detail::cross(b.axisZ,b.axisX),b.axisY)||
       !geom::close(b.axisY,basis.y)||!geom::close(b.axisZ,basis.z))return false;
    if(!geom::convert(vm,ref,mid,true,b.centre)||!geom::close(basis.project(mid),b.centre)||
       !geom::convert(vm,ref,b.centre,false,back)||!geom::close(back,mid))return false;
    if(!bounds_detail::current(vm,o,samples,window,after)||after!=model)return false;
    out=b;
    return true;
}
} // namespace shvi::world
