// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion_fx_diag.h"
#include "segment_budget.h"
#include <cmath>
#include <cstdint>
#define SHVI_WORLD_FX_VERSION 1u

namespace shvi::motion {
// One short, straight span of native world loops, with no new ray requests.
// Pass the exact segment, usage and result from THIS frame's successful
// segment_budget.query batch. A result alone carries its original probe
// frame, not the frame of the successful validation. Do not save or reuse
// that batch. Stop on view changes. No beam primitive or depth-buffer claim.
class WorldFxSpan {
    int tokens_[3]{};
    uint32_t asset_{},effect_{},key_{},frame_{};
    uint64_t epoch_{},camera_{};
    bool attempted_{};
    using Point=shvi_los_point_v1;
    static bool finite(Point v){
        return std::abs(v.x)<30000&&std::abs(v.y)<30000&&std::abs(v.z)<8000;
    }
public:
    enum class Result { Invalid, Hidden, Duplicate, Unavailable, Busy, Rejected, Submitted };
    WorldFxSpan()=default;
    WorldFxSpan(const WorldFxSpan&)=delete;
    WorldFxSpan& operator=(const WorldFxSpan&)=delete;
    int token(unsigned index)const{return index<3?tokens_[index]:0;}
    // Relinquish each token exactly once. A false return leaves retirement
    // to the short host lease. The destructor never runs a native.
    bool stop(const shvi_motion_fx_v1* fx){
        bool ok=true;
        for(auto& id:tokens_){
            const auto prior=id;id=0;
            if(prior&&(!SHVI_MOTION_FX_HAS(fx,stop)||fx->stop(prior)!=1))ok=false;
        }
        return ok;
    }
    [[nodiscard]] Result update(const shvi_motion_fx_v1* fx,const shvi_motion_fx_diag_v1* diag,
        const shvi_motion_sample_v1& current,uint64_t cameraToken,
        const shvi_los_segment_v1& segment,const shvi_los_result_v1& result,
        const shvi_los_usage_v1& usage,uint32_t asset,uint32_t effect,float scale,uint32_t ttlMs){
        auto fail=[&](Result why){stop(fx);return why;};
        if(!SHVI_MOTION_FX_HAS(fx,emit_asset)||!SHVI_MOTION_FX_HAS(fx,stop)||
           !diag||diag->abi_major!=1||diag->size<offsetof(shvi_motion_fx_diag_v1,read)+sizeof(diag->read)||
           !diag->read)return fail(Result::Unavailable);
        const Point a=segment.a,b=segment.b;
        const float d=std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);
        if(!asset||!effect||!segment.key||!finite(a)||!finite(b)||!(d>.01f&&d<=SHVI_LOS_MAX_LENGTH)||
           !(scale>0&&scale<=10)||ttlMs<1||ttlMs>250)return fail(Result::Invalid);
        if(current.size<sizeof(current)||!current.epoch||!(current.flags&SHVI_SAMPLE_FOREGROUND)||
           !(current.flags&SHVI_SAMPLE_SCRIPT_READ)||!(current.flags&SHVI_SAMPLE_CUTSCENE_VALID)||
           (current.flags&SHVI_SAMPLE_CUTSCENE_ACTIVE)||current.frame!=usage.frame||
           result.key!=segment.key||result.state!=SHVI_LOS_VISIBLE||result.reason!=SHVI_LOS_OK||
           result.age_ms>SHVI_LOS_MAX_AGE_MS||uint32_t(current.frame-result.frame)>SHVI_LOS_MAX_AGE_FRAMES||
           result.hit_mask||result.tested_mask!=15u)return fail(Result::Hidden);
        if(tokens_[0]&&(asset!=asset_||effect!=effect_||segment.key!=key_||
           current.epoch!=epoch_||cameraToken!=camera_))return fail(Result::Invalid);
        if(attempted_&&frame_==current.frame&&epoch_==current.epoch)return Result::Duplicate;
        shvi_fx_diag_v1 info{};info.size=sizeof(info);
        if(!diag->read(&info)||!info.world_ready||info.fault||current.tick!=info.tick)
            return fail(Result::Unavailable);
        if(!tokens_[0]&&(info.owner_rc!=SHVI_OK||info.available<3))return Result::Busy;
        epoch_=current.epoch;frame_=current.frame;key_=segment.key;camera_=cameraToken;
        attempted_=true;asset_=asset;effect_=effect;
        for(unsigned i=0;i<3;++i){
            const float f=float(i)*.5f;
            const shvi_fx_vec3_v1 p{a.x+(b.x-a.x)*f,a.y+(b.y-a.y)*f,a.z+(b.z-a.z)*f};
            const int token=fx->emit_asset(tokens_[i],asset,effect,p,{},scale,ttlMs);
            if(token<=0)return fail(Result::Rejected);
            tokens_[i]=token;
        }
        return Result::Submitted;
    }
};
} // namespace shvi::motion
