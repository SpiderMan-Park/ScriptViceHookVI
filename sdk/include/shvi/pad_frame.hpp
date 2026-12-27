// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "action_phase.hpp"
#include "controls.h"

#define SHVI_PAD_FRAME_VERSION 1u
namespace shvi::input {
// MR1 logical actions use the hash of an INPUT_ name, not a virtual key,
// XInput button mask or GTA V Control ordinal. Only group zero is mapped.
enum class PadStatus { Unknown, Baseline, Ready, Duplicate };
struct PadReading {
    PadStatus status{PadStatus::Unknown};
    uint32_t frame{},action{};
    bool held{},pressed{},released{},hasNormal{};
    float normal{};
};
class PadFrame {
    using Script=motion::Script;
    using Sample=shvi_motion_sample_v1;
    uint32_t action_{},frame_{},focus_{};
    motion::action_detail::Identity owner_{};
    static uint32_t focus(){
        const auto* c=static_cast<const shvi_controls_v1*>(
            shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
    }
    static uint32_t action_key(const char* name){
        constexpr char prefix[]="INPUT_";
        if(!name)return 0;
        for(unsigned i=0;i<6;++i)if(name[i]!=prefix[i])return 0;
        if(!name[6])return 0;
        for(unsigned i=6;i<96;++i){
            const char c=name[i];
            if(!c)return motion::key(name);
            if(!(c=='_'||(c>='A'&&c<='Z')||(c>='0'&&c<='9')))return 0;
        }
        return 0;
    }
public:
    // Supply a known MR1 action. A successful native read cannot prove
    // that an arbitrary name exists or that gameplay has enabled it.
    explicit PadFrame(const char* name):action_(action_key(name)){}
    PadFrame(const PadFrame&)=delete;
    PadFrame& operator=(const PadFrame&)=delete;
    bool available(const Script& vm)const{
        if(!action_||!vm.ready()||!focus())return false;
        for(auto name:{"GET_FRAME_COUNT","IS_CONTROL_PRESSED",
                       "IS_CONTROL_JUST_PRESSED","IS_CONTROL_JUST_RELEASED"})
            if(vm.api->native_exists(shvi_engine_hash(name))!=1)return false;
        return true;
    }
    void reset(){owner_={};focus_=frame_=0;}
    // Read on the regular script tick. Suppress edges on first observation,
    // after focus/owner changes, and after skipped frames. Never synthesize
    // an edge from the held state. Normal is optional and independently valid.
    [[nodiscard]] PadReading read(const Script& vm,const Sample& s,uint64_t gen,
                                  bool analog=false){
        const auto f=focus();
        if(!f||!action_||!vm.ready()||!(s.flags&SHVI_SAMPLE_FOREGROUND)||
           !(s.flags&SHVI_SAMPLE_CUTSCENE_VALID)||(s.flags&SHVI_SAMPLE_CUTSCENE_ACTIVE)||
           !motion::action_detail::current(s,gen)||
           !motion::action_detail::frame_matches(vm,s.frame)){
            reset();return {};
        }
        const bool same=focus_==f&&owner_.matches(s,gen);
        if(same&&s.frame==frame_)return {PadStatus::Duplicate,s.frame,action_};
        const bool continuous=same&&uint32_t(s.frame-frame_)==1u;
        const int held=vm.check("IS_CONTROL_PRESSED",{0,action_});
        const int down=continuous?vm.check("IS_CONTROL_JUST_PRESSED",{0,action_}):0;
        const int up=continuous?vm.check("IS_CONTROL_JUST_RELEASED",{0,action_}):0;
        PadReading result{continuous?PadStatus::Ready:PadStatus::Baseline,
                          s.frame,action_,held==1,down==1,up==1};
        uint64_t value{};
        if(analog&&vm.call("GET_CONTROL_NORMAL",{0,action_},&value)){
            const float v=shvi_u2f(value);
            if(std::isfinite(v)){result.normal=v;result.hasNormal=true;}
        }
        if(held<0||down<0||up<0||!motion::action_detail::current(s,gen)||
           !motion::action_detail::frame_matches(vm,s.frame)||focus()!=f){
            reset();return {};
        }
        owner_={s.entity,s.epoch,gen};frame_=s.frame;focus_=f;
        return result;
    }
};
} // namespace shvi::input
