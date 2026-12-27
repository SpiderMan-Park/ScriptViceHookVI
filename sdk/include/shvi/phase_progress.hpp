// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "clip_control.hpp"

#define SHVI_PHASE_PROGRESS_VERSION 1u

namespace shvi::motion {

// fresh refers only to the independently read phase on this frame.
// ended is a transition from observed playback to observed absence.
// It cannot establish why an animation stopped or whether it completed.
struct PhaseWindow {
    uint32_t frame{},samples{},gameMs{},wraps{};
    uint64_t elapsedUs{};
    float current{},delta{},progress{};
    bool fresh{},advanced{},unchanged{},wrapped{},ended{},controlAgrees{};
    int eventFired{-1};
    PhaseSpan span{};
    bool crossed(float mark)const noexcept{return fresh&&span.crossed(mark);}
};

// One observer per forward playback. Reset on replay, seek or direction
// changes. The engine exposes no unique instance for the same dict/name.
// This observer neither drives the controller nor writes any native state.
class PhaseProgress {
    using Sample=shvi_motion_sample_v1;
    struct Reading {
        uint64_t us{};
        uint32_t gameMs{};
        float value{};
        bool wrap{};
    };
    static constexpr uint32_t capacity=32;
    static constexpr uint64_t horizonUs=250000;
    Reading readings_[capacity]{};
    action_detail::Identity id_{};
    uint32_t head_{},count_{},frame_{},dict_{},name_{},focus_{};
    bool looping_{};

    static uint32_t focus(){
        const auto* c=static_cast<const shvi_controls_v1*>(
            shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
    }
    const Reading& at(uint32_t i)const noexcept{return readings_[(head_+i)%capacity];}
    void drop()noexcept{head_=(head_+1u)%capacity;--count_;}
    void summarize(PhaseWindow& out)const noexcept{
        out.samples=count_;
        const auto& first=at(0);
        const auto& last=at(count_-1);
        out.elapsedUs=last.us-first.us;
        out.gameMs=last.gameMs-first.gameMs;
        for(uint32_t i=1;i<count_;++i)if(at(i).wrap)++out.wraps;
        out.progress=(float(out.wraps)-first.value)+last.value;
        out.advanced=out.progress>0.f;
        // Equal phase readings alone cannot prove a paused animation.
        // Require three distinct frames and at least 50 ms of game time.
        out.unchanged=count_>=3&&out.gameMs>=50&&!out.wraps&&first.value==last.value;
    }
public:
    void reset()noexcept{
        id_={};head_=count_=frame_=dict_=name_=focus_=0;looping_=false;
    }
    static bool supported(const Script& vm){
        const auto* m=shvi_find_motion_samples();
        const auto* c=static_cast<const shvi_controls_v1*>(
            shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        if(!vm.ready()||!m||m->abi_minor<3||m->size<sizeof(*m)||!m->generation||
           !SHVI_CONTROLS_HAS(c,focus_epoch))return false;
        for(auto n:{"GET_FRAME_COUNT","IS_ENTITY_PLAYING_ANIM","GET_ENTITY_ANIM_CURRENT_TIME"})
            if(vm.api->native_exists(shvi_engine_hash(n))!=1)return false;
        return true;
    }
    // Call once per game frame with the latest sample. Supply the flags
    // actually used for playback (bit 0 = looping). If supplied, poll the
    // matching controller first. controlAgrees requires the same identity,
    // clip, frame, focus and value, but cannot distinguish identical replays.
    // eventKey is optional. eventFired is -1 unknown, 0 false or 1 true
    // for the entity, with no claim of clip attribution or physical impact.
    // A false return clears out, including on a repeated frame. A true
    // return with fresh=false means the named clip was observed absent.
    [[nodiscard]] bool read(const Script& vm,const Sample& s,uint64_t gen,
                            const Clip& clip,PhaseWindow& out,
                            const ClipControl* control=nullptr,uint32_t eventKey=0){
        out={};
        const auto f=focus();
        if(!f||!clip.dict||!clip.name||!(s.flags&SHVI_SAMPLE_FOREGROUND)||
           !(s.flags&SHVI_SAMPLE_CUTSCENE_VALID)||(s.flags&SHVI_SAMPLE_CUTSCENE_ACTIVE)||
           !action_detail::current(s,gen)){reset();return false;}
        const bool loop=(clip.flags&1u)!=0;
        const bool same=id_.matches(s,gen)&&dict_==clip.dict&&name_==clip.name&&
                        looping_==loop&&focus_==f;
        if(same&&s.frame==frame_)return false;
        const int playing=vm.playing(s.entity,clip);
        float value{};
        if(playing<0||(playing==1&&!vm.phase(s.entity,clip,value))){
            reset();return false;
        }
        const int event=eventKey?anim_event_fired(vm,s.entity,eventKey):-1;
        if(!action_detail::frame_matches(vm,s.frame)||!action_detail::current(s,gen)||focus()!=f){
            reset();return false;
        }
        if(!same||uint32_t(s.frame-frame_)!=1u)count_=0;
        id_={s.entity,s.epoch,gen};dict_=clip.dict;name_=clip.name;
        looping_=loop;focus_=f;frame_=s.frame;
        out.frame=s.frame;out.eventFired=event;
        if(count_){
            const auto& prior=at(count_-1);
            if(s.observed_us<=prior.us||s.observed_us-prior.us>horizonUs||
               uint32_t(s.game_ms-prior.gameMs)>=0x80000000u)count_=0;
        }
        if(!playing){
            out.ended=count_!=0;
            count_=0;
            return true;
        }
        out.fresh=true;out.current=value;
        float stored{};
        out.controlAgrees=control&&control->observed_phase(s,gen,clip,f,stored)&&stored==value;
        while(count_&&(count_==capacity||s.observed_us-at(0).us>horizonUs))drop();
        float prior=count_?at(count_-1).value:value;
        // Only a large backwards transition in a declared loop suggests
        // wrap. A smaller reversal, gap or discontinuity starts a baseline.
        out.wrapped=count_&&loop&&prior-value>.5f;
        if(value<prior&&!out.wrapped){count_=0;prior=value;}
        out.span={prior,value,s.frame,count_!=0,out.wrapped};
        out.delta=out.wrapped?(1.f-prior)+value:value-prior;
        readings_[(head_+count_)%capacity]={s.observed_us,s.game_ms,value,out.wrapped};
        ++count_;
        summarize(out);
        return true;
    }
};
} // namespace shvi::motion
