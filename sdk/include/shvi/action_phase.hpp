// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scripted_motion.hpp"
#include "motion_sample.h"

#define SHVI_ACTION_PHASE_VERSION 1u

namespace shvi::motion {

// MR1 entity-level event. The caller supplies a verified event hash.
// -1 unavailable, 0 false, 1 true. The native does not identify a clip,
// return a contact position or distinguish repeated reads in one frame.
inline int anim_event_fired(const Script& vm,shvi_entity_ref entity,uint32_t eventKey){
    if(!entity.lo||!eventKey||eventKey==UINT32_MAX||
       vm.check("DOES_ENTITY_EXIST",{entity.lo,entity.hi})!=1)return -1;
    return vm.check("HAS_ANIM_EVENT_FIRED",{entity.lo,entity.hi,eventKey});
}

namespace action_detail {
inline bool current(const shvi_motion_sample_v1& s,uint64_t generation){
    return generation&&s.size>=sizeof(s)&&s.epoch&&s.entity.lo&&
        (s.flags&SHVI_SAMPLE_SCRIPT_READ)&&
        shvi_motion_generation(shvi_find_motion_samples(),&s)==generation;
}
inline bool frame_matches(const Script& vm,uint32_t frame){
    uint64_t raw{};
    return vm.call("GET_FRAME_COUNT",{},&raw)&&uint32_t(raw)==frame;
}
struct Identity {
    shvi_entity_ref entity{};
    uint64_t epoch{},generation{};
    bool matches(const shvi_motion_sample_v1& s,uint64_t gen)const{
        return epoch==s.epoch&&generation==gen&&entity.lo==s.entity.lo&&entity.hi==s.entity.hi;
    }
};
}

struct PhaseSpan {
    float previous{},current{};
    uint32_t frame{};
    bool continuous{},wrapped{};
    // Forward interval (previous, current]. At a wrap 1 is the outgoing
    // end and 0 the incoming start. Pick one for a single loop marker.
    bool crossed(float mark)const noexcept{
        if(!continuous||!(mark>=0.f&&mark<=1.f))return false;
        return wrapped?(mark>previous||mark<=current):(mark>previous&&mark<=current);
    }
};

// One tracker per playback. Reset explicitly on seeking, restarting the
// same clip, or changing its direction. Native samples cannot distinguish
// these cases from normal progression or detect multiple missed loops.
class PhaseTracker {
    action_detail::Identity id_{};
    uint32_t dict_{},name_{},frame_{};
    float value_{};
    bool looping_{};
public:
    void reset()noexcept{*this=PhaseTracker{};}
    // Uses a fresh sample from this tick. False clears out, including on
    // duplicate callbacks. The first valid read is always a baseline.
    bool read(const Script& vm,const shvi_motion_sample_v1& s,uint64_t generation,
              const Clip& clip,bool looping,PhaseSpan& out){
        out={};
        if(!action_detail::current(s,generation)){reset();return false;}
        const bool same=id_.matches(s,generation)&&clip.dict==dict_&&
                        clip.name==name_&&looping_==looping;
        if(same&&s.frame==frame_)return false;
        float value{};
        if(!vm.phase(s.entity,clip,value)||!action_detail::frame_matches(vm,s.frame)||
           !action_detail::current(s,generation)){reset();return false;}
        const bool adjacent=same&&uint32_t(s.frame-frame_)==1u;
        // A backwards nudge is not a wrap. A large backwards transition
        // on a declared forward loop is an inference, not an engine event.
        const bool wrap=adjacent&&looping&&value_-value>.5f;
        const bool continuous=adjacent&&(wrap||value>=value_);
        out={continuous?value_:value,value,s.frame,continuous,wrap};
        id_={s.entity,s.epoch,generation};dict_=clip.dict;name_=clip.name;
        frame_=s.frame;value_=value;looping_=looping;
        return true;
    }
};

// One owned native bone attachment. Keep the asset loaded. No automatic
// fallback to an unrelated bone, world point or an unverified token.
// Explicitly stop on a script tick. Destruction never invokes the runtime.
class BoneLoop {
    using Vec=shvi_fx_vec3_v1;
    action_detail::Identity id_{};
    uint32_t key_{},asset_{},effect_{};
    int index_{-1},token_{};
    uint64_t expiresAfter_{};
    static bool finite(Vec v){
        return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);
    }
public:
    BoneLoop()=default;
    BoneLoop(const BoneLoop&)=delete;
    BoneLoop& operator=(const BoneLoop&)=delete;
    int token()const noexcept{return token_;}
    static bool supported(const shvi_motion_fx_v1* fx){
        return SHVI_MOTION_FX_HAS(fx,attach)&&SHVI_MOTION_FX_HAS(fx,stop);
    }
    int status(const shvi_motion_fx_v1* fx)const{
        return token_&&SHVI_MOTION_FX_HAS(fx,status)?fx->status(token_):SHVI_FX_UNKNOWN;
    }
    // Drop only local bookkeeping. Return the previous token for separate
    // monitoring, or zero if still owned or uncertain before its deadline.
    // This does not stop the effect or confirm disappearance. The host keeps
    // its isolation and retirement records. Never pass the old token to attach.
    [[nodiscard]] int forget_retired(const shvi_motion_fx_v1* fx){
        if(!token_||!SHVI_MOTION_FX_HAS(fx,status))return 0;
        const int state=status(fx);
        if(state!=SHVI_FX_ISOLATED&&state!=SHVI_FX_ABSENT&&
           !(state==SHVI_FX_UNKNOWN&&expiresAfter_&&GetTickCount64()>expiresAfter_))return 0;
        const int previous=token_;
        token_=0;expiresAfter_=0;
        return previous;
    }
    // True means no token, confirmed absence or acceptance of retirement.
    // Save the prior token for later v1.3 status if confirmation is needed.
    bool stop(const shvi_motion_fx_v1* fx){
        if(!token_)return true;
        if(!SHVI_MOTION_FX_HAS(fx,stop))return false;
        const int state=status(fx);
        if(state==SHVI_FX_ISOLATED)return false;
        if(state!=SHVI_FX_ABSENT&&state!=SHVI_FX_REMOVE_SENT&&fx->stop(token_)!=1)
            return false;
        token_=0;expiresAfter_=0;
        return true;
    }
    // True means the host accepted create/renew. This cannot certify
    // rendering. A changed binding requires a separate stop first.
    bool update(const Script& vm,const shvi_motion_fx_v1* fx,const shvi_motion_sample_v1& s,
                uint64_t generation,uint32_t boneKey,uint32_t asset,uint32_t effect,
                Vec offset,Vec rotation,float scale,uint32_t ttlMs){
        if(!supported(fx)||!shvi_bone_key_valid(boneKey)||!asset||!effect||
           !finite(offset)||!finite(rotation)||!(scale>0.f&&scale<=10.f)||
           !ttlMs||ttlMs>600||!action_detail::current(s,generation))return false;
        if(token_&&(!id_.matches(s,generation)||boneKey!=key_||asset!=asset_||
                    effect!=effect_))return false;
        if(SHVI_MOTION_FX_HAS(fx,asset_ready)&&fx->asset_ready(asset)!=1)return false;
        int index=-1;
        if(!vm.bone_index(s.entity,shvi_bone_key_field(boneKey),index)||
           (token_&&index_!=index)||!action_detail::frame_matches(vm,s.frame)||
           !action_detail::current(s,generation))return false;
        const int next=fx->attach(token_,asset,effect,s.entity,index,offset,rotation,scale,ttlMs);
        if(next<=0)return false;
        id_={s.entity,s.epoch,generation};index_=index;key_=boneKey;
        asset_=asset;effect_=effect;token_=next;
        expiresAfter_=GetTickCount64()+ttlMs;
        return true;
    }
};
} // namespace shvi::motion
