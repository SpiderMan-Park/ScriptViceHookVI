// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion_observation.hpp"
#include "controls.h"

#define SHVI_MOTION_FEEDBACK_VERSION 2u

namespace shvi::motion {
enum class FeedbackState { Idle, Waiting, Complete, Expired, Invalidated };
enum class FeedbackKind { None, Forward, Lateral, Reverse, VelocityOnly, Stationary };

// World-space chord from the supplied pre-command observation to one later
// observation. The command can coincide with input, animation, collision or
// unrelated motion. No category proves causality, integration or a step ID.
// after is historical evidence, not a fresh write sample. Capture a new one
// before submitting another command. sawVelocityChange covers all observed
// samples in the window. velocityDelta describes the reported sample only.
struct Feedback {
    FeedbackKind kind{FeedbackKind::None};
    uint64_t id{};
    int observeStatus{SHVI_MOVE_NO_DATA};
    Observation after{};
    Travel travel{};
    float along{},lateral{},velocityDelta{};
    bool sawVelocityChange{};
};

// One tracker per action stream for the lifetime of the runtime. Pass the
// actual Observation used to submit this receipt. The v1 receipt contains
// no copy of its input. Never associate an ID with a different baseline.
// The only command service operation here is observe(). No claim, write,
// stop, automatic retry or deferred command is performed.
class FeedbackTracker {
    using State=FeedbackState;
    using Kind=FeedbackKind;
    Observation before_{};
    Feedback last_{};
    uint64_t highId_{},startedMs_{};
    uint32_t source_{},focus_{},waitMs_{};
    float x_{},y_{},z_{},minimum_{};
    bool waiting_{};

    static uint32_t focus(){
        const auto* c=static_cast<const shvi_controls_v1*>(
            shvi_find_service(SHVI_CONTROLS_SERVICE,1));
        return SHVI_CONTROLS_HAS(c,focus_epoch)?c->focus_epoch():0;
    }
    State end(State state,Feedback& out,int status){
        waiting_=false;
        if(state==State::Complete)out=last_;
        out.id=highId_;
        out.observeStatus=status;
        return state;
    }
public:
    FeedbackTracker()=default;
    FeedbackTracker(const FeedbackTracker&)=delete;
    FeedbackTracker& operator=(const FeedbackTracker&)=delete;
    bool pending()const noexcept{return waiting_;}
    // Abandon only the local wait. The receipt stays consumed on this tracker.
    void reset()noexcept{waiting_=false;last_={};before_={};}

    // Start immediately after submission, before another read of this entity.
    // Direction is a world vector, not an endpoint. minDistance applies to
    // axial and lateral components separately, in metres. Receipt lifetime
    // is one second. Keep this observation window strictly inside it.
    [[nodiscard]] bool begin(const Observation& before,const shvi_move_receipt_v1& receipt,
                             float dx,float dy,float dz,uint32_t waitMs=250,
                             float minDistance=.01f){
        const auto& s=before.sample;
        const float length=std::hypot(dx,dy,dz);
        if(waiting_||receipt.size<sizeof(receipt)||receipt.status!=SHVI_MOVE_OK||
           receipt.dispatched!=1||receipt.id<=highId_||
           (receipt.source!=SHVI_MOVE_FRAME&&receipt.source!=SHVI_MOVE_FENCE)||
           (receipt.source==SHVI_MOVE_FENCE&&(!(s.flags&SHVI_SAMPLE_FENCE_SEEN)||!s.fence_seq))||
           !waitMs||waitMs>=1000||!std::isfinite(minDistance)||minDistance<=0||
           !std::isfinite(length)||length<.000001f||
           !(s.flags&SHVI_SAMPLE_FOREGROUND)||!shvi_find_motion_control())return false;
        const auto window=focus();
        if(!window||!before.current(shvi_find_motion_samples()))return false;
        before_=before;last_={};last_.id=highId_=receipt.id;
        source_=receipt.source;focus_=window;
        x_=dx/length;y_=dy/length;z_=dz/length;
        minimum_=minDistance;waitMs_=waitMs;startedMs_=GetTickCount64();
        waiting_=true;
        return true;
    }
    // Call once per game frame on the script tick. Older hosts can supersede
    // a sample even on BUSY. Check current() before reuse. Only Complete
    // emits a verdict, once. Waiting emits no intermediate movement claim.
    // Stationary means no displacement above tolerance was OBSERVED, not
    // proof the body was at rest. VelocityOnly may be a setter echo.
    [[nodiscard]] State poll(Feedback& out){
        return consume(out,nullptr);
    }
    // Receive the latest validated service sample independently of the
    // verdict. A late read may close a window using an earlier observation,
    // so Feedback::after must never be mistaken for the latest sample.
    // On no usable sample latest is cleared. Keep the input observation
    // separately. Always recheck current() before use.
    [[nodiscard]] State poll_and_capture(Feedback& out,Observation& latest){
        latest={};
        return consume(out,&latest);
    }
private:
    State consume(Feedback& out,Observation* latest){
        out={};
        if(!waiting_)return State::Idle;
        out.id=highId_;
        const auto* control=shvi_find_motion_control();
        const auto* samples=shvi_find_motion_samples();
        if(!control||!samples||focus()!=focus_)
            return end(State::Invalidated,out,SHVI_MOVE_STALE);
        shvi_motion_sample_v1 s{};s.size=sizeof(s);
        const int status=control->observe(highId_,&s);
        out.observeStatus=status;
        if(focus()!=focus_)return end(State::Invalidated,out,status);
        const bool limit=GetTickCount64()-startedMs_>=waitMs_;
        if(status==SHVI_MOVE_BUSY||status==SHVI_MOVE_NO_DATA)
            return limit?end(State::Expired,out,status):State::Waiting;
        if(status!=SHVI_MOVE_OK)return end(State::Invalidated,out,status);
        Observation after{};
        Travel d{};
        const auto& a=before_.sample;
        if(!(s.flags&SHVI_SAMPLE_FOREGROUND)||!after.capture(samples,s)||
           after.generation!=before_.generation||s.epoch!=a.epoch||
           s.entity.lo!=a.entity.lo||s.entity.hi!=a.entity.hi||
           (source_==SHVI_MOVE_FENCE&&
               (!(s.flags&SHVI_SAMPLE_FENCE_SEEN)||s.fence_seq<=a.fence_seq)))
            return end(State::Invalidated,out,status);
        // Check ordering even on the read that closes the window. A script
        // callback can observe a new timestamp or a setter echo in the same
        // game frame. Neither can replace the first accepted observation.
        const auto& prior=last_.kind==Kind::None?a:last_.after.sample;
        const uint32_t frames=s.frame-prior.frame;
        if(frames>=0x80000000u||s.observed_us<prior.observed_us)
            return end(State::Invalidated,out,status);
        if(latest)*latest=after;
        const uint64_t window=uint64_t(waitMs_)*1000u;
        if(!frames||s.observed_us==prior.observed_us){
            if(!limit&&s.observed_us-a.observed_us<window)return State::Waiting;
            return end(last_.kind==Kind::None?State::Expired:State::Complete,out,status);
        }
        if(!travel(before_,after,d))return end(State::Invalidated,out,status);
        // The first read after the deadline may validate identity, but its
        // displacement never counts toward an earlier observation window.
        if(d.elapsed_us>window)
            return end(last_.kind==Kind::None?State::Expired:State::Complete,out,status);
        const float axial=d.dx*x_+d.dy*y_+d.dz*z_;
        const float side=std::hypot(d.dx-axial*x_,d.dy-axial*y_,d.dz-axial*z_);
        const float dv=std::hypot(s.vx-a.vx,s.vy-a.vy,s.vz-a.vz);
        if(!std::isfinite(axial)||!std::isfinite(side)||!std::isfinite(dv))
            return end(State::Invalidated,out,status);
        last_.after=after;last_.travel=d;last_.along=axial;last_.lateral=side;
        last_.velocityDelta=dv;
        if(dv>=.001f)last_.sawVelocityChange=true;
        // Classify by the dominant component. Preserve both projections for
        // callers needing a tighter directional cone. Never sum frame chords.
        if(side>=minimum_&&side>std::abs(axial))last_.kind=Kind::Lateral;
        else if(axial>=minimum_)last_.kind=Kind::Forward;
        else if(axial<=-minimum_)last_.kind=Kind::Reverse;
        else{
            last_.kind=last_.sawVelocityChange?Kind::VelocityOnly:Kind::Stationary;
            if(!limit&&d.elapsed_us<window)return State::Waiting;
        }
        return end(State::Complete,out,status);
    }
};
} // namespace shvi::motion
