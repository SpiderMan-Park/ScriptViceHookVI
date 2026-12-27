// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "action_phase.hpp"
#include "controls.h"

#define SHVI_FRAME_WAIT_VERSION 1u

namespace shvi::motion {
enum class FrameWaitState { Idle, Waiting, Ready, Expired, Invalidated };

// Cooperative timing for integrated script tick callbacks, where script_wait
// is not legal. One object per sequence. Use only on the script thread.
// A terminal poll consumes the wait. No callback, native write, entity task,
// script context or engine pointer is retained for delayed execution.
class FrameWait {
    using Sample=shvi_motion_sample_v1;
    using State=FrameWaitState;
    action_detail::Identity player_{};
    uint64_t started_{};
    uint32_t focus_{},frame_{},gameMs_{},delay_{},timeout_{},remaining_{};
    bool pending_{};

    static const shvi_controls_v1* controls(){
        return static_cast<const shvi_controls_v1*>(shvi_find_service(SHVI_CONTROLS_SERVICE,1));
    }
    static uint32_t focus(){
        const auto* c=controls();
        return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
    }
    static bool coherent(const Script& vm,const Sample& s,uint64_t gen,uint32_t window){
        if(!window||!vm.ready()||!action_detail::current(s,gen)||
           !(s.flags&SHVI_SAMPLE_FOREGROUND)||!(s.flags&SHVI_SAMPLE_CUTSCENE_VALID)||
           (s.flags&SHVI_SAMPLE_CUTSCENE_ACTIVE)||focus()!=window)return false;
        const auto* api=vm.api;
        api->native_init(shvi_engine_hash("PLAYER_PED_ID"));
        const auto* actor=api->native_call();
        if(!actor||vm.error()!=SHVI_OK||actor[0]!=s.entity.lo||actor[1]!=s.entity.hi)
            return false;
        return vm.check("IS_ENTITY_DEAD",{s.entity.lo,s.entity.hi})==0&&
            vm.check("IS_PLAYER_SWITCH_IN_PROGRESS",{})==0&&
            vm.check("GET_IS_LOADING_SCREEN_ACTIVE",{})==0&&
            vm.check("IS_SCREEN_FADED_IN",{})==1&&
            action_detail::frame_matches(vm,s.frame)&&
            action_detail::current(s,gen)&&focus()==window;
    }
    State finish(State result)noexcept{
        pending_=false;
        return result;
    }
public:
    FrameWait()=default;
    FrameWait(const FrameWait&)=delete;
    FrameWait& operator=(const FrameWait&)=delete;
    static bool supported(const Script& vm){
        const auto* c=controls();
        const auto* m=shvi_find_motion_samples();
        if(!vm.ready()||!SHVI_CONTROLS_HAS(c,focus_epoch)||!m||m->abi_minor<3||
           m->size<sizeof(*m)||!m->generation)return false;
        for(auto name:{"PLAYER_PED_ID","GET_FRAME_COUNT","IS_ENTITY_DEAD",
                       "GET_IS_LOADING_SCREEN_ACTIVE","IS_SCREEN_FADED_IN",
                       "IS_PLAYER_SWITCH_IN_PROGRESS","_IS_CUTSCENE_PLAYING"})
            if(vm.api->native_exists(shvi_engine_hash(name))!=1)return false;
        return true;
    }
    bool pending()const noexcept{return pending_;}
    // Also cancel on feature disable, with lost input ownership, on a missed
    // player sample or before unloading the plugin. Cancellation is local.
    bool cancel()noexcept{
        const bool active=pending_;
        pending_=false;
        return active;
    }
    // Wall-clock milliseconds. Zero delay still requires a later game
    // frame. Both the frame count and delay must be satisfied strictly
    // before the timeout. A rejected begin never replaces a pending wait.
    [[nodiscard]] bool begin(const Script& vm,const Sample& s,uint64_t generation,
                             uint32_t delayMs=0,uint32_t timeoutMs=1000,uint32_t frames=1){
        if(pending_||!frames||delayMs>=timeoutMs||!supported(vm))return false;
        const auto window=focus();
        if(!coherent(vm,s,generation,window))return false;
        player_={s.entity,s.epoch,generation};
        focus_=window;frame_=s.frame;gameMs_=s.game_ms;
        delay_=delayMs;timeout_=timeoutMs;remaining_=frames;
        started_=GetTickCount64();pending_=true;
        return true;
    }
    // Supply a current player sample on each game frame. Never spin on
    // Waiting. Duplicate callbacks do not advance the count. Missing a
    // frame loses continuity. Ready is a timing indication only. Recheck
    // current intent, input, target and permissions before taking action.
    [[nodiscard]] State poll(const Script& vm,const Sample& s,uint64_t generation){
        if(!pending_)return State::Idle;
        if(GetTickCount64()-started_>=timeout_)return finish(State::Expired);
        if(!player_.matches(s,generation)||!coherent(vm,s,generation,focus_))
            return finish(State::Invalidated);
        const auto elapsed=GetTickCount64()-started_;
        if(elapsed>=timeout_)return finish(State::Expired);
        const uint32_t step=s.frame-frame_;
        const uint32_t gameStep=s.game_ms-gameMs_;
        if(step>1u||gameStep>=0x80000000u)return finish(State::Invalidated);
        if(!step)return State::Waiting;
        frame_=s.frame;gameMs_=s.game_ms;
        if(remaining_)--remaining_;
        // A static game timer is not evidence of active simulation.
        if(!gameStep||remaining_||elapsed<delay_)return State::Waiting;
        return finish(State::Ready);
    }
};
} // namespace shvi::motion
