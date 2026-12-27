// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "action_phase.hpp"
#include "controls.h"

#define SHVI_CLIP_CONTROL_VERSION 2u

namespace shvi::motion {

enum class ClipState : uint32_t {
    Idle, Rejected, Starting, Playing, Stopping, Stopped, Lost, Indeterminate
};

// Local player only. Call from a regular integrated script tick with the
// latest sample. Keep one controller per playback and poll every game frame.
// The caller must coordinate exclusive use of the dict/clip pair. MR1 does
// not expose a unique instance ID for two plays of the same named clip.
// No destructor writes, background work, in-place seek, pause or live rate.
class ClipControl {
    using Sample=shvi_motion_sample_v1;
    using State=ClipState;
    action_detail::Identity id_{};
    Clip clip_{};
    uint32_t focus_{},frame_{},startMs_{};
    State state_{State::Idle};
    float stopAt_{-1.f},lastPhase_{};
    bool measured_{};

    static const shvi_controls_v1* controls(){
        return static_cast<const shvi_controls_v1*>(shvi_find_service(SHVI_CONTROLS_SERVICE,1));
    }
    static uint32_t focus(){
        const auto* c=controls();
        return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
    }
    static bool valid(const Clip& c,float mark){
        if(!c.dict||!c.name||c.header||c.ik||c.blendOverride!=-1.f)return false;
        for(auto v:c.reserved)if(v)return false;
        for(auto v:c.extra)if(v)return false;
        // Keep the SDK's finite upper-body and primary presets only.
        const bool upper=c.secondary==1&&(c.flags&~uint64_t(3))==(16u|32u);
        const bool full=c.secondary==0&&!c.filter&&c.flags<=1;
        const auto limit=upper&&(c.flags&2u)?30000:5000;
        return (upper||full)&&c.duration>0&&c.duration<=limit&&
            c.phase>=0&&c.phase<1&&c.rate>=.25f&&c.rate<=2.5f&&
            c.weight>0&&c.weight<=1&&c.fadeIn>=0&&c.fadeIn<=1&&
            c.fadeOut>=0&&c.fadeOut<=1&&
            (mark==-1.f||(mark>c.phase&&mark<=1.f));
    }
    static bool context(const Script& vm,const Sample& s,uint64_t gen,uint32_t epoch){
        if(!epoch||!vm.ready()||!action_detail::current(s,gen)||
           !(s.flags&SHVI_SAMPLE_FOREGROUND)||!(s.flags&SHVI_SAMPLE_CUTSCENE_VALID)||
           (s.flags&SHVI_SAMPLE_CUTSCENE_ACTIVE)||focus()!=epoch)return false;
        const auto* api=vm.api;
        api->native_init(shvi_engine_hash("PLAYER_PED_ID"));
        const auto* p=api->native_call();
        if(!p||vm.error()!=SHVI_OK||p[0]!=s.entity.lo||p[1]!=s.entity.hi)return false;
        return vm.check("IS_ENTITY_DEAD",{s.entity.lo,s.entity.hi})==0&&
            vm.check("IS_PLAYER_SWITCH_IN_PROGRESS",{})==0&&
            vm.check("IS_SCREEN_FADED_IN",{})==1&&
            vm.check("_HAS_PLAYER_GOT_MISSION_INVENTORY",{})==0&&
            action_detail::frame_matches(vm,s.frame)&&focus()==epoch;
    }
    bool active()const{
        return state_==State::Starting||state_==State::Playing||state_==State::Stopping;
    }
    State lose(){
        measured_=false;
        return state_=State::Lost;
    }
    State request_stop(const Script& vm,const Sample& s){
        // Consume the stop before the void call. Never replay a fault.
        frame_=s.frame;
        state_=State::Indeterminate;
        if(vm.stop(s.entity,clip_))state_=State::Stopping;
        return state_;
    }
public:
    ClipControl()=default;
    ClipControl(const ClipControl&)=delete;
    ClipControl& operator=(const ClipControl&)=delete;
    static bool supported(const Script& vm){
        const auto* c=controls();
        const auto* m=shvi_find_motion_samples();
        if(!vm.ready()||!SHVI_CONTROLS_HAS(c,focus_epoch)||!m||m->abi_minor<3||
           m->size<sizeof(*m)||!m->generation)return false;
        for(auto n:{"PLAYER_PED_ID","IS_ENTITY_DEAD","IS_PLAYER_SWITCH_IN_PROGRESS",
                    "IS_SCREEN_FADED_IN","_HAS_PLAYER_GOT_MISSION_INVENTORY",
                    "GET_FRAME_COUNT","HAS_ANIM_DICT_LOADED","IS_ENTITY_PLAYING_ANIM",
                    "GET_ENTITY_ANIM_CURRENT_TIME","PLAY_ENTITY_SCRIPTED_ANIM","STOP_ANIM_TASK"})
            if(vm.api->native_exists(shvi_engine_hash(n))!=1)return false;
        return true;
    }
    State state()const noexcept{return state_;}
    // Last valid phase observation, not the requested start or stop point.
    bool phase(float& out)const noexcept{
        if(!measured_)return false;
        out=lastPhase_;return true;
    }
    // Compare a separate read only with playback sampled on this frame.
    // Two instances of the same named animation remain indistinguishable.
    bool observed_phase(const Sample& s,uint64_t gen,const Clip& clip,
                        uint32_t window,float& out)const noexcept{
        return state_==State::Playing&&window&&focus_==window&&frame_==s.frame&&
            id_.matches(s,gen)&&clip_.dict==clip.dict&&clip_.name==clip.name&&
            clip_.flags==clip.flags&&clip_.secondary==clip.secondary&&
            clip_.filter==clip.filter&&phase(out);
    }
    // Explicitly retire an uncertain request only after its entire finite
    // duration has elapsed and the same player no longer plays the clip.
    // This does not confirm the original command or send a replacement.
    // Discard the controller on world or character changes.
    [[nodiscard]] bool retire(const Script& vm,const Sample& s,uint64_t gen){
        if(state_!=State::Lost&&state_!=State::Indeterminate)return false;
        const uint32_t elapsed=s.game_ms-startMs_;
        const auto epoch=focus();
        if(!id_.matches(s,gen)||elapsed<uint32_t(clip_.duration)||elapsed>=0x80000000u||
           !context(vm,s,gen,epoch)||vm.playing(s.entity,clip_)!=0||
           !action_detail::frame_matches(vm,s.frame)||focus()!=epoch)return false;
        state_=State::Idle;measured_=false;
        return true;
    }
    // Preload the dictionary. Phase and rate apply at launch only.
    // stopAt=-1 disables the automatic stop. A marker must be above the
    // initial phase. The first observed sample at or above it requests a
    // stop, which may overshoot. Never assume a phase of 1 is sampled.
    [[nodiscard]] State start(const Script& vm,const Sample& s,uint64_t gen,
                              const Clip& clip,float stopAt=-1.f){
        if(active()||state_==State::Lost||state_==State::Indeterminate)return state_;
        measured_=false;
        const auto epoch=focus();
        if(!valid(clip,stopAt)||!supported(vm)||!context(vm,s,gen,epoch)||
           vm.check("HAS_ANIM_DICT_LOADED",{clip.dict})!=1||
           vm.playing(s.entity,clip)!=0||!action_detail::frame_matches(vm,s.frame)||
           focus()!=epoch)return state_=State::Rejected;
        id_={s.entity,s.epoch,gen};focus_=epoch;clip_=clip;stopAt_=stopAt;
        startMs_=s.game_ms;frame_=s.frame;
        state_=State::Indeterminate;
        if(vm.submit(s.entity,clip_))state_=State::Starting;
        return state_;
    }
    // Reads are frame-idempotent. Absence after Playing or Stopping is
    // observable. Absence before first playback is not a stop confirmation.
    [[nodiscard]] State poll(const Script& vm,const Sample& s,uint64_t gen){
        if(!active())return state_;
        if(!id_.matches(s,gen)||!context(vm,s,gen,focus_))return lose();
        if(s.frame==frame_)return state_;
        if(uint32_t(s.frame-frame_)!=1u)return lose();
        frame_=s.frame;
        const int playing=vm.playing(s.entity,clip_);
        if(playing<0||!action_detail::frame_matches(vm,s.frame))return lose();
        if(!playing&&state_!=State::Starting)return state_=State::Stopped;
        // Allow one second of observation past the finite clip duration.
        // An indistinguishable replay must not trap the state machine or
        // be stopped again. The grace is SDK policy, not engine timing.
        if(state_==State::Stopping){
            if(uint32_t(s.game_ms-startMs_)>=uint32_t(clip_.duration)+1000u)return lose();
            return state_;
        }
        // Never stop a later replay beyond this finite request's duration.
        if(uint32_t(s.game_ms-startMs_)>=uint32_t(clip_.duration))return lose();
        if(!playing)return state_;
        float value{};
        if(!vm.phase(s.entity,clip_,value)||!action_detail::frame_matches(vm,s.frame)||
           !action_detail::current(s,gen)||focus()!=focus_)return lose();
        if(measured_&&value<lastPhase_&&!(clip_.flags&1u))return lose();
        measured_=true;lastPhase_=value;state_=State::Playing;
        if(stopAt_>=0.f&&value>=stopAt_)return request_stop(vm,s);
        return state_;
    }
    // A stop is permitted only for a clip actually observed this frame.
    // Poll first. A Starting clip is never stopped speculatively.
    [[nodiscard]] State stop(const Script& vm,const Sample& s,uint64_t gen){
        if(state_!=State::Playing)return state_;
        if(!id_.matches(s,gen)||!context(vm,s,gen,focus_))return lose();
        if(s.frame!=frame_)return state_;
        return request_stop(vm,s);
    }
};
} // namespace shvi::motion
