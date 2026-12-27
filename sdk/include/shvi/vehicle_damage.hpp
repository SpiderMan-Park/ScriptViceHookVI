// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scripted_motion.hpp"

namespace shvi::vehicle {
// Typed offline 1.0.2.1 calls. Always select a valid vehicle first. No
// mutation is retried or reported as physical deformation without readback.
struct Damage {
    motion::Script vm;
    using Entity=shvi_entity_ref;
    using U=uint64_t;
    // Legacy pane hints only. No model-to-pane mapping is guaranteed.
    // Neither value is a verified damage part ID.
    static constexpr int windscreen=6;
    static constexpr int rear_windscreen=7;
    enum class Glass { Smash, Eject, Remove };
    bool vehicle(Entity car)const{
        return (car.lo|car.hi)&&vm.check("DOES_ENTITY_EXIST",{car.lo,car.hi})==1&&
            vm.check("IS_ENTITY_A_VEHICLE",{car.lo,car.hi})==1;
    }
    // -1 unavailable, 0 not intact, 1 intact. Never infer an existing
    // windscreen solely from the model, door count or a side-window query.
    int intact(Entity car,int pane)const{
        if(pane<0||pane>7||!vehicle(car))return -1;
        return vm.check("IS_VEHICLE_WINDOW_INTACT",{car.lo,car.hi,uint32_t(pane)});
    }
    bool glass(Entity car,int pane,Glass op)const{
        if(intact(car,pane)!=1)return false;
        const char* name=nullptr;
        switch(op){
        case Glass::Smash:name="SMASH_VEHICLE_WINDOW";break;
        case Glass::Eject:name="_EJECT_VEHICLE_WINDOW";break;
        case Glass::Remove:name="REMOVE_VEHICLE_WINDOW";break;
        default:return false;
        }
        return vm.call(name,{car.lo,car.hi,uint32_t(pane)});
    }
    bool deformation(Entity car,float& value)const{
        U bits{};
        if(!vehicle(car)||!vm.call("_GET_VEHICLE_PERMANENT_DEFORMATION",{car.lo,car.hi},&bits))return false;
        const float raw=shvi_u2f(bits);
        if(!std::isfinite(raw))return false;
        value=raw;
        return true;
    }
    // This changes the response to impacts. It cannot place a dent.
    bool deformation_scale(Entity car,float scale)const{
        return std::isfinite(scale)&&scale>=0&&vehicle(car)&&
            vm.call("_SET_VEHICLE_DEFORMATION_SCALE",{car.lo,car.hi,shvi_f2u(scale)});
    }
    struct PartReading { float raw{},relative{},maximum{}; };
    // Require evidence of a damage capacity. Do not treat a zero-filled
    // result for an absent part as a healthy panel. Keep output intact on
    // errors. No inference about the scale of the relative reading.
    bool read_part(Entity car,int32_t part,PartReading& out)const{
        if(part<0||!vehicle(car))return false;
        auto read=[&](const char* name,float& value){
            U bits{};
            if(!vm.call(name,{car.lo,car.hi,uint32_t(part)},&bits))return false;
            value=shvi_u2f(bits);
            return std::isfinite(value)&&value>=0;
        };
        PartReading next{};
        if(!read("_GET_VEHICLE_PART_MAX_DAMAGE",next.maximum)||next.maximum<=0||
           !read("_GET_VEHICLE_PART_RAW_DAMAGE",next.raw)||
           !read("_GET_VEHICLE_PART_RELATIVE_DAMAGE",next.relative))return false;
        out=next;
        return true;
    }
    // Explicit native cells only. No assumption about how a part ID maps
    // to geometry or what the two flags and the last integer should be.
    // A group hash, window slot, door index or bone index is not a part ID.
    // A positive capacity cannot prove that the ID names the intended panel.
    bool part_damage(Entity car,int32_t part,float amount,bool flag1,bool flag2,
                     Entity source,int32_t parameter)const{
        return part>=0&&std::isfinite(amount)&&amount>=0&&vehicle(car)&&
            (source.lo|source.hi)&&vm.check("DOES_ENTITY_EXIST",{source.lo,source.hi})==1&&
            vm.call("_SET_VEHICLE_PART_DAMAGE",{car.lo,car.hi,uint32_t(part),shvi_f2u(amount),
                U(flag1),U(flag2),source.lo,source.hi,uint32_t(parameter)});
    }
};
} // namespace shvi::vehicle
