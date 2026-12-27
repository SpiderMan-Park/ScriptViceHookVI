// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "controls.h"
#include "scripted_motion.hpp"
#include "services.h"

#define SHVI_FRAME_INPUT_VERSION 1u
namespace shvi::input {
enum class KeyState { Unavailable, Unfocused, Busy, Primed, Repeat, Ready };
struct KeyFrame {
    KeyState state{KeyState::Unavailable};
    uint32_t frame{};
    bool pressed{},held{},released{},cancelled{};
    shvi_key_edges_v1 edges{};
};

// One explicit keyboard VK per plugin, one exclusive slot in the host.
// Read on every integrated script tick. No key masking, character events,
// global input registration or fallback to polling an unfocused window.
// The host retains the latest gesture only. A newer press can supersede
// an unread gesture. Never combine raw and client mouse deltas.
class FrameKey {
    const int vk_;
    uint32_t focus_{},mouseEpoch_{},frame_{},seen_{},active_{},trackEpoch_{};
    uint32_t trackMouse_{};
    bool tracked_{};

    static const shvi_controls_v1* controls(){
        return static_cast<const shvi_controls_v1*>(shvi_find_service(SHVI_CONTROLS_SERVICE,1));
    }
    static bool supported(const shvi_controls_v1* c){
        return SHVI_CONTROLS_HAS(c,focus_epoch)&&c->abi_minor>=3&&
               SHVI_CONTROLS_HAS(c,track_key)&&SHVI_CONTROLS_HAS(c,key_edges)&&
               SHVI_CONTROLS_HAS(c,relative_mouse);
    }
    KeyFrame discard(KeyState state){
        KeyFrame f{state};
        f.cancelled=active_!=0;
        focus_=mouseEpoch_=frame_=seen_=active_=0;
        return f;
    }
    static bool valid(const shvi_key_edges_v1& e,uint32_t mouseEpoch){
        if(e.held>1)return false;
        if(!e.down_seq)return !e.held&&!e.up_seq;
        if(e.down.size<sizeof(e.down)||e.down.epoch!=mouseEpoch)return false;
        if(e.held)return e.up_seq!=e.down_seq;
        return e.up_seq==e.down_seq&&e.up.size>=sizeof(e.up)&&
               e.up.epoch==mouseEpoch&&e.up_ms>=e.down_ms;
    }
public:
    explicit FrameKey(int keyboardVk):vk_(keyboardVk){}
    FrameKey(const FrameKey&)=delete;
    FrameKey& operator=(const FrameKey&)=delete;
    static bool available(const motion::Script& vm){
        return vm.ready()&&supported(controls())&&
               vm.api->native_exists(shvi_engine_hash("GET_FRAME_COUNT"))==1;
    }
    // Release on the plugin's script tick before changing keys. Destruction
    // never calls into a possibly unloaded host. Focus loss also untracks.
    bool release(){
        discard(KeyState::Unavailable);
        if(!tracked_)return true;
        const auto* c=controls();
        if(!supported(c))return false;
        const uint32_t focus=c->focus_epoch();
        if(!focus)return false;
        if(focus==trackEpoch_){
            shvi_key_edges_v1 e{};
            e.size=sizeof(e);
            shvi_relative_mouse_v1 now{};
            now.size=sizeof(now);
            if(c->relative_mouse(&now)!=1||!now.epoch||c->focus_epoch()!=focus)return false;
            // A resize or DPI reset also drops the slot without changing
            // the focus epoch. Never release a new slot across that reset.
            if(now.epoch==trackMouse_&&
               (c->key_edges(vk_,&e)!=1||e.vk!=uint32_t(vk_)||
                e.focus_epoch!=focus||c->focus_epoch()!=focus||c->track_key(0)!=1))
                return false;
        }
        tracked_=false;
        trackEpoch_=trackMouse_=0;
        return true;
    }
    // Primed adopts a clean baseline and ignores a preexisting hold.
    // Repeat never consumes another edge. Ignore that callback. Other
    // non-Ready states invalidate any local gesture. On Ready, process
    // cancelled first, then pressed before released. Both can occur in
    // one frame. A release includes its original press and mouse samples.
    KeyFrame read(const motion::Script& vm){
        if(vk_<8||vk_>254||!vm.ready())return discard(KeyState::Unavailable);
        const auto* c=controls();
        if(!supported(c))return discard(KeyState::Unavailable);
        const uint32_t focus=c->focus_epoch();
        if(!focus)return discard(KeyState::Unfocused);
        uint64_t word{},end{};
        if(!vm.call("GET_FRAME_COUNT",{},&word))return discard(KeyState::Unavailable);
        const auto frame=uint32_t(word);
        shvi_relative_mouse_v1 initial{};
        initial.size=sizeof(initial);
        if(c->relative_mouse(&initial)!=1||!initial.epoch||c->focus_epoch()!=focus)
            return discard(KeyState::Unavailable);
        if(c->track_key(vk_)!=1)return discard(KeyState::Busy);
        tracked_=true;trackEpoch_=focus;trackMouse_=initial.epoch;
        shvi_key_edges_v1 e{};
        shvi_relative_mouse_v1 mouse{};
        e.size=sizeof(e);mouse.size=sizeof(mouse);
        if(c->key_edges(vk_,&e)!=1||e.size<sizeof(e)||e.vk!=uint32_t(vk_)||
           e.focus_epoch!=focus||c->relative_mouse(&mouse)!=1||!mouse.epoch||
           !valid(e,mouse.epoch)||!vm.call("GET_FRAME_COUNT",{},&end)||
           uint32_t(end)!=frame||c->focus_epoch()!=focus)
            return discard(KeyState::Unavailable);
        if(mouse.epoch!=trackMouse_){
            // A resize may have preceded or followed track_key. Remember
            // the new epoch only if this key still owns its slot.
            if(c->key_edges(vk_,&e)==1&&c->focus_epoch()==focus)trackMouse_=mouse.epoch;
            return discard(KeyState::Unavailable);
        }
        if(focus_!=focus||mouseEpoch_!=mouse.epoch||uint32_t(frame-frame_)>=0x80000000u||
           (seen_&&!e.down_seq)){
            KeyFrame f=discard(KeyState::Primed);
            f.frame=frame;frame_=frame;focus_=focus;mouseEpoch_=mouse.epoch;seen_=e.down_seq;
            return f;
        }
        if(frame==frame_)return {KeyState::Repeat,frame};
        frame_=frame;
        KeyFrame f{KeyState::Ready,frame};
        if(e.down_seq&&e.down_seq!=seen_){
            f.cancelled=active_!=0;
            f.pressed=true;
            active_=seen_=e.down_seq;
        }
        if(active_&&e.down_seq==active_){
            f.held=e.held!=0;
            f.released=!f.held;
            f.edges=e;
            if(f.released)active_=0;
            else{
                // An unmatched up belongs to an earlier gesture.
                f.edges.up_seq=0;f.edges.up_ms=0;f.edges.up={};
            }
        }
        return f;
    }
};
} // namespace shvi::input
