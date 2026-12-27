// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "clip_control.hpp"

#define SHVI_CLIP_REENTRY_VERSION 1u

namespace shvi::motion {

// One sequence per instance. The caller must exclusively control this
// player's named clip. MR1 has no playback instance ID or stop-cause ID.
// This is an explicit second launch, never an in-place pause or seek.
// The first frame of observed absence after stop is the only opportunity
// to request reentry. Polling alone never submits a stop or another play.
class ClipReentry {
    using Sample=shvi_motion_sample_v1;
    using State=ClipState;
    ClipControl control_{};
    action_detail::Identity id_{};
    Clip original_{};
    uint32_t window_{},started_{},lastFrame_{},lastGameMs_{},pointMs_{};
    float point_{};
    bool used_{},cut_{},armed_{},cancelled_{},havePoint_{};

    static uint32_t focus(){
        const auto* c=static_cast<const shvi_controls_v1*>(
            shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
    }
    bool same(const Script& vm,const Sample& s,uint64_t gen)const{
        return window_&&focus()==window_&&id_.matches(s,gen)&&
               (s.flags&SHVI_SAMPLE_FOREGROUND)&&(s.flags&SHVI_SAMPLE_CUTSCENE_VALID)&&
               !(s.flags&SHVI_SAMPLE_CUTSCENE_ACTIVE)&&
               action_detail::current(s,gen)&&vm.check("GET_IS_LOADING_SCREEN_ACTIVE",{})==0&&
               action_detail::frame_matches(vm,s.frame)&&focus()==window_;
    }
    bool record(const Script& vm,const Sample& s,uint64_t gen,const float* expected=nullptr){
        float value{};
        if(!vm.phase(s.entity,original_,value)||!same(vm,s,gen)||
           !(value>original_.phase&&value<1.f)||(havePoint_&&value<point_)||
           (expected&&value!=*expected))return false;
        point_=value;pointMs_=s.game_ms;havePoint_=true;
        return true;
    }
public:
    ClipReentry()=default;
    ClipReentry(const ClipReentry&)=delete;
    ClipReentry& operator=(const ClipReentry&)=delete;
    static bool supported(const Script& vm){
        return ClipControl::supported(vm)&&
               vm.api->native_exists(shvi_engine_hash("GET_IS_LOADING_SCREEN_ACTIVE"))==1;
    }
    State state()const noexcept{return control_.state();}
    // Read the phase cached by poll on this frame, e.g. for deciding when
    // to cut. cut rechecks the actual phase before requesting the stop.
    bool observed_phase(const Sample& s,uint64_t gen,float& out)const noexcept{
        return control_.observed_phase(s,gen,original_,window_,out);
    }
    // An observation only. reenter checks the current frame and identity
    // again. Historical phase is still available after cancellation.
    bool can_reenter()const noexcept{return armed_&&!cancelled_;}
    bool checkpoint(float& phase)const noexcept{
        if(!havePoint_)return false;
        phase=point_;return true;
    }
    // Permanently disarm this instance without touching a native task.
    void cancel()noexcept{cancelled_=true;armed_=false;}

    // Only finite, non-looping, non-hold primary or upper-body presets
    // accepted by ClipControl. Dictionary loading remains the caller's job.
    [[nodiscard]] State begin(const Script& vm,const Sample& s,uint64_t gen,const Clip& c){
        if(used_||cancelled_||(c.flags&3u)||!supported(vm))return State::Rejected;
        id_={s.entity,s.epoch,gen};window_=focus();
        if(!same(vm,s,gen))return State::Rejected;
        original_=c;started_=lastGameMs_=s.game_ms;lastFrame_=s.frame;
        used_=true;
        const State result=control_.start(vm,s,gen,original_);
        if(result!=State::Starting||focus()!=window_)cancel();
        return result;
    }

    // Read on every game frame. A missed frame loses continuity. Continue
    // sampling during blend-out to avoid restarting from an older pose.
    [[nodiscard]] State poll(const Script& vm,const Sample& s,uint64_t gen){
        if(!used_)return state();
        const auto prior=state();
        const auto step=uint32_t(s.frame-lastFrame_);
        if(!cancelled_&&(step>1u||uint32_t(s.game_ms-lastGameMs_)>=0x80000000u||
           uint32_t(s.game_ms-started_)>=uint32_t(original_.duration)||
           (armed_&&step)||!same(vm,s,gen)))cancel();
        const State result=control_.poll(vm,s,gen);
        if(!cancelled_){
            if(result==State::Indeterminate||result==State::Lost)cancel();
            else if(cut_&&step==1u&&prior==State::Stopping){
                if(result==State::Stopping){
                    if(!record(vm,s,gen))cancel();
                }else if(result==State::Stopped&&havePoint_&&same(vm,s,gen)){
                    armed_=true;
                }else cancel();
            }else if(result==State::Stopped&&!armed_)cancel();
        }
        lastFrame_=s.frame;lastGameMs_=s.game_ms;
        return result;
    }

    // Call only after poll reported Playing on this frame. An explicit
    // stop is consumed once, even when its outcome is indeterminate.
    [[nodiscard]] State cut(const Script& vm,const Sample& s,uint64_t gen){
        float phase{};
        if(!used_||cancelled_||cut_||state()!=State::Playing||s.frame!=lastFrame_||
           s.game_ms!=lastGameMs_||!same(vm,s,gen)||
           !observed_phase(s,gen,phase)||!record(vm,s,gen,&phase))return State::Rejected;
        cut_=true;
        const State result=control_.stop(vm,s,gen);
        if(result!=State::Stopping)cancel();
        return result;
    }

    // The first explicit attempt consumes eligibility. Start at the last
    // measured phase, never a caller-supplied bookmark. Requested rates do
    // not prove actual playback speed. Preserve at most the unused rate-
    // weighted duration at that reading AND the original game-time deadline.
    // Duration is a command limit, not an authored clip-length estimate.
    [[nodiscard]] State reenter(const Script& vm,const Sample& s,uint64_t gen,float rate){
        if(!can_reenter())return State::Rejected;
        cancel();
        if(state()!=State::Stopped||s.frame!=lastFrame_||s.game_ms!=lastGameMs_||
           !(rate>=.25f&&rate<=2.5f)||!same(vm,s,gen))return State::Rejected;
        const uint32_t limit=uint32_t(original_.duration);
        const uint32_t elapsed=s.game_ms-started_,atPoint=pointMs_-started_;
        if(elapsed>=limit||atPoint>elapsed)return State::Rejected;
        const uint32_t remaining=limit-elapsed;
        const double weighted=double(limit-atPoint)*double(original_.rate)/double(rate);
        Clip next=original_;
        next.phase=point_;next.rate=rate;
        next.duration=int32_t(weighted<remaining?weighted:double(remaining));
        if(next.duration<1||vm.playing(s.entity,next)!=0||!same(vm,s,gen))
            return State::Rejected;
        return control_.start(vm,s,gen,next);
    }
};
} // namespace shvi::motion
