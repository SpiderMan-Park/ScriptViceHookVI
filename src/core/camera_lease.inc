// SPDX-License-Identifier: GPL-3.0-or-later
// Optional SHVI scripted-camera lease. All engine work stays inside the
// existing owner-tick dispatcher. The only cross-thread operation is revoke.
namespace camera_lease {
using U=uint64_t;
using Ref=shvi_entity_ref;
using Pose=shvi_camera_pose_v1;
constexpr float rad=0.01745329251994329577f;
constexpr U ttl=SHVI_CAMERA_LEASE_TTL_MS;
// Once a setter has succeeded, the next read can still return the preceding
// pose. Suspend all client writes. Only the host can confirm this exact
// generation on a later frame. Legacy callers always retire on mismatch.
struct PendingReadback {
    void* owner{};
    Pose previous{};
    U began{};
    uint32_t frame{};
    unsigned attempts{},cleanupFrames{},progress{};
    bool resume{},trace{},checked{};
};
struct State {
    U token{},deadline{},session{},retryAt{};
    unsigned retries{},delays{};
    U retireUntil{},retryCleanupAt{};
    unsigned cleanupRejects{};
    uintptr_t script{};
    uint32_t focus{};
    Ref player{};
    int handle{-1};
    Pose pose{};
    bool waiting{},retiring{},renderRequested{},destroySent{},deactivated{},disableSent{};
    PendingReadback delayed{};
};
static State state;
static shvi_camera_status_v1 report{};
static shvi_camera_timing_v1 timingReport{};
static U lastReap{};
static void recordTurn(U now){
    if(!lastReap||now<lastReap){lastReap=now;return;}
    const U gap=now-lastReap;
    timingReport.last_tick_gap_ms=gap;
    timingReport.max_tick_gap_ms=std::max(gap,timingReport.max_tick_gap_ms);
    lastReap=now;
}
static void extend(U now,bool first){
    auto& r=timingReport;
    if(first)r.confirmed_ms=now;
    else{
        ++r.renewals;
        r.last_renew_gap_ms=now-r.last_renew_ms;
        r.max_renew_gap_ms=std::max(r.max_renew_gap_ms,r.last_renew_gap_ms);
    }
    r.last_renew_ms=now;
    state.deadline=now+r.lease_ms;
}
static std::atomic<void*> reporter{};
static void reason(unsigned code){
    if(state.token&&report.token==state.token&&!report.reason)report.reason=code;
}
static void expired(){
    reason(state.waiting?SHVI_CAMERA_PENDING_TIMEOUT:SHVI_CAMERA_EXPIRED);
    const U now=GetTickCount64();
    if(now>=state.deadline)report.late_ms=now-state.deadline;
}
static std::atomic<void*> holder{};
static U serial{},session=1;
static bool paused{};
static thread_local bool inside{};
// A service query can run off the script thread. Keep its rate limit
// independent of the time-critical owner checks, with no plugin data.
enum class Stage : unsigned { Query,Context,Start,Inspect,Retire,Request,Outcome,Count };
static bool note(Stage stage,const char* reason,int value=0){
    static constexpr const char* names[]={"query","context","start","inspect","retire","request","outcome"};
    static std::atomic<U> next[static_cast<unsigned>(Stage::Count)]{};
    const auto i=static_cast<unsigned>(stage);
    if(i>=static_cast<unsigned>(Stage::Count))return false;
    const U now=GetTickCount64();
    auto when=next[i].load(std::memory_order_relaxed);
    if(now>=when&&next[i].compare_exchange_strong(when,now+1000,std::memory_order_relaxed))
        SHVI_LOG("camera_lease 1.5: stage=%s reason=%s value=%d",names[i],reason,value);
    return false;
}
static void removeOwner(void* owner){
    if(owner){
        auto other=owner;
        holder.compare_exchange_strong(owner,nullptr);
        reporter.compare_exchange_strong(other,nullptr);
    }
}
static void retire(){
    // Host-only cleanup cannot revive a lease. Fix the cutoff once, including
    // when the very first host turn after expiry was itself late.
    if(!state.retiring)state.retireUntil=std::max<U>(state.deadline,GetTickCount64())+ttl;
    state.retiring=true;
    holder.store(nullptr);
}
static void sessionClosed(){
    if(!paused){
        paused=true;
        ++session;
        if(state.token){reason(SHVI_CAMERA_SESSION);retire();}
    }
}
static void forget(bool confirmed=true){
    if(state.token&&report.token==state.token)report.closed=confirmed;
    holder.store(nullptr);state={};
}
static bool canRun(){
    return !inside&&motion_fx::ready()&&g->profile->SupportsScriptCleanup();
}
struct Context {
    Staging saved;
    uintptr_t identity{};
    bool entered{},valid{};
    Context():saved(staging){
        inside=true;
        const int enter=g->profile->EnterCameraContext(identity);
        entered=enter==SHVI_OK;
        if(!entered){note(Stage::Context,"EnterCameraContext",enter);return;}
        if(!identity){note(Stage::Context,"missing script identity");return;}
        const int status=g->profile->ScriptCleanupTick();
        valid=status==SHVI_OK;
        if(!valid)note(Stage::Context,"ScriptCleanupTick",status);
    }
    ~Context(){
        if(entered)g->profile->LeaveScriptContext();
        staging=saved;
        inside=false;
    }
    Context(const Context&)=delete;
};
static bool call(const char* name,std::initializer_list<U> args,U* dst=nullptr){
    U value{};
    if(!inside||!motion_fx::ready()||!toolkit::call(name,args,value))return false;
    if(dst)*dst=value;
    return true;
}
static int flag(const char* name,std::initializer_list<U> args={}){
    U v{};
    return call(name,args,&v)?motionFxFlag(v):-1;
}
static U handle(){return uint32_t(state.handle);}
static bool same(Ref a,Ref b){return a.lo==b.lo&&a.hi==b.hi;}
static bool player(Ref& out){
    U first{};
    if(!call("PLAYER_PED_ID",{},&first))return false;
    out={first,staging.result[1]};
    return (out.lo|out.hi)!=0;
}
static bool expect(Stage stage,const char* name,int wanted,std::initializer_list<U> args={}){
    const int result=flag(name,args);
    return result==wanted||note(stage,name,result);
}
static bool transitionFree(Stage stage=Stage::Retire){
    U scenes{};
    if(ApiNativeExists(EngineHash("VI_CUTSCENES_PLAYING"))==1&&
       (!call("VI_CUTSCENES_PLAYING",{},&scenes)||int32_t(scenes)!=0))
        return note(stage,"VI_CUTSCENES_PLAYING",int32_t(scenes));
    return expect(stage,"_IS_CUTSCENE_PLAYING",0)&&expect(stage,"IS_INTERPOLATING_TO_SCRIPT_CAMS",0)&&
           expect(stage,"IS_INTERPOLATING_FROM_SCRIPT_CAMS",0)&&
           expect(stage,"IS_CINEMATIC_CAM_RENDERING",0)&&expect(stage,"IS_CINEMATIC_IDLE_CAM_RENDERING",0)&&
           expect(stage,"IS_PLAYER_SWITCH_IN_PROGRESS",0)&&expect(stage,"GET_IS_LOADING_SCREEN_ACTIVE",0)&&
           expect(stage,"IS_SCREEN_FADED_IN",1);
}
static bool control(Ref target,Stage stage){
    U index{};
    if(!transitionFree(stage)||!expect(stage,"IS_AIM_CAM_ACTIVE",0))return false;
    if(!call("GET_PLAYER_INDEX",{},&index)||uint32_t(index)>=32)return note(stage,"GET_PLAYER_INDEX");
    return expect(stage,"IS_PLAYER_PLAYING",1,{uint32_t(index)})&&
        expect(stage,"DOES_ENTITY_EXIST",1,{target.lo,target.hi})&&
        expect(stage,"IS_PED_DEAD_OR_DYING",0,{target.lo,target.hi,1});
}
static U xy(float x,float y){return shvi_f2u(x)|(shvi_f2u(y)<<32);}
static bool valid(const Pose* p){
    return p&&p->size>=sizeof(Pose)&&p->rotation_order==2&&
        std::abs(p->x)<30000&&std::abs(p->y)<30000&&std::abs(p->z)<8000&&
        std::abs(p->rot_x)<90&&std::abs(p->rot_y)<=180&&std::abs(p->rot_z)<=360&&
        p->fov_degrees>=1&&p->fov_degrees<=130;
}
static bool vector(const char* name,std::initializer_list<U> args,float& x,float& y,float& z){
    U first{};
    if(!call(name,args,&first))return false;
    x=shvi_u2f(first);y=shvi_u2f(first>>32);z=shvi_u2f(staging.result[1]);
    return std::isfinite(x)&&std::isfinite(y)&&std::isfinite(z);
}
static bool angle(float actual,float degrees){
    return std::abs(std::remainder(actual-degrees*rad,6.28318530718f))<.002f;
}
struct Readback {
    float x{},y{},z{},pitch{},roll{},yaw{},fov{};
    bool complete{},unreadable{};
    bool position(const Pose& p)const{
        return std::abs(x-p.x)<.015f&&std::abs(y-p.y)<.015f&&std::abs(z-p.z)<.015f;
    }
    bool rotation(const Pose& p)const{
        return angle(pitch,p.rot_x)&&angle(roll,p.rot_y)&&angle(yaw,p.rot_z);
    }
    bool lens(const Pose& p)const{return std::abs(fov-p.fov_degrees)<.05f;}
    // Each native writes a whole vector or the lens. Never accept a blend
    // of unrelated coordinates or an arbitrary nearby viewpoint.
    bool consistent(const Pose& old,const Pose& next)const{
        return complete&&(position(old)||position(next))&&
               (rotation(old)||rotation(next))&&(lens(old)||lens(next));
    }
    // Once a whole native field has moved unambiguously to the target,
    // a jump back to its old value is no longer a delayed write.
    bool follows(PendingReadback& d,const Pose& next)const{
        if(!consistent(d.previous,next))return false;
        const unsigned applied=unsigned(position(next))|(unsigned(rotation(next))<<1)|(unsigned(lens(next))<<2);
        const unsigned previous=unsigned(position(d.previous))|(unsigned(rotation(d.previous))<<1)|
                                (unsigned(lens(d.previous))<<2);
        if(d.progress&~applied)return false;
        d.progress|=applied&~previous;
        return true;
    }
};
static bool matches(const Pose& p,Stage stage=Stage::Retire,Pose* measured=nullptr,Readback* mismatch=nullptr,
                    Readback* snapshot=nullptr){
    Readback r{};
    if(mismatch)mismatch->unreadable=true;
    U f{};
    if(!vector("GET_CAM_COORD",{handle()},r.x,r.y,r.z))return note(stage,"GET_CAM_COORD failed");
    if(!mismatch&&!snapshot&&!r.position(p))return note(stage,"position mismatch");
    if(!vector("GET_CAM_ROT",{handle(),2},r.pitch,r.roll,r.yaw))return note(stage,"GET_CAM_ROT failed");
    if(!mismatch&&!snapshot&&!r.rotation(p))return note(stage,"rotation mismatch");
    if(!call("GET_CAM_FOV",{handle()},&f))return note(stage,"GET_CAM_FOV failed");
    r.fov=shvi_u2f(f);r.complete=true;
    if(snapshot)*snapshot=r;
    if(mismatch)mismatch->unreadable=false;
    if(!r.position(p)||!r.rotation(p)||!r.lens(p)){
        if(mismatch)*mismatch=r;
        return note(stage,!r.position(p)?"position mismatch":!r.rotation(p)?"rotation mismatch":"FOV mismatch");
    }
    if(measured)*measured=Pose{sizeof(Pose),r.x,r.y,r.z,r.pitch/rad,r.roll/rad,r.yaw/rad,2,r.fov};
    return true;
}
// Neither the numerical handle nor an active flag alone confers ownership.
static bool renders(){
    return flag("IS_CAM_INTERPOLATING",{handle()})==0&&
           flag("IS_CAM_ACTIVE",{handle()})==1&&
           flag("IS_GAMEPLAY_CAM_RENDERING")==0&&flag("IS_CAM_RENDERING",{handle()})==1;
}
// A waiting token is a reservation only. It cannot move the camera or
// renew, and a live lease can never drop back into the waiting state.
enum class View { Lost, Waiting, Rendering };
static View inspect(const Context& context,void* owner,U token,Pose* measured=nullptr,Readback* mismatch=nullptr){
    auto lost=[](const char* reason){note(Stage::Inspect,reason);return View::Lost;};
    if(!context.valid)return View::Lost;
    if(!owner||!token||state.retiring||state.handle<0||state.token!=token||holder.load()!=owner)
        return lost("owner or token revoked");
    if(state.session!=session||context.identity!=state.script)return lost("session or script changed");
    if(GetTickCount64()>=state.deadline)return lost("deadline expired");
    if(getFocusEpoch()!=state.focus)return lost("focus changed");
    Ref ped{};
    if(!player(ped)||!same(state.player,ped))return lost("player changed or unavailable");
    if(!control(ped,Stage::Inspect)||!expect(Stage::Inspect,"DOES_CAM_EXIST",1,{handle()})||
       !matches(state.pose,Stage::Inspect,measured,mismatch)||!expect(Stage::Inspect,"IS_CAM_INTERPOLATING",0,{handle()})||
       !expect(Stage::Inspect,"IS_CAM_ACTIVE",1,{handle()}))return View::Lost;
    const int gameplay=flag("IS_GAMEPLAY_CAM_RENDERING");
    const int rendering=flag("IS_CAM_RENDERING",{handle()});
    if(GetTickCount64()>=state.deadline||holder.load()!=owner||getFocusEpoch()!=state.focus)
        return lost("lease changed during inspection");
    if(rendering==1&&gameplay==0)return View::Rendering;
    // The gameplay flag may fall before the first render. Never infer
    // ownership from that gap. Only observe the outstanding request, never
    // reissue it or suppress another renderer. Any bad read cancels.
    if(state.waiting&&state.renderRequested&&rendering==0&&(gameplay==1||gameplay==0))
        return View::Waiting;
    if(rendering!=1)note(Stage::Inspect,"IS_CAM_RENDERING",rendering);
    else note(Stage::Inspect,"IS_GAMEPLAY_CAM_RENDERING",gameplay);
    return View::Lost;
}
static bool owned(const Context& context,void* owner,U token){
    return !state.waiting&&!state.delayed.owner&&inspect(context,owner,token)==View::Rendering;
}
// Called on initial submission or before plugin dispatch, never by a
// read-only poll. No repeated activation or global rendering command.
static bool advance(const Context& context,void* owner){
    const auto view=inspect(context,owner,state.token);
    if(view==View::Lost)return false;
    if(view==View::Rendering&&state.waiting){
        const U now=GetTickCount64();
        if(now>=state.deadline)return false;
        state.waiting=false;
        extend(now,true);
        SHVI_LOG("camera_lease 1.5: confirmed rendering handle=%08X",unsigned(handle()));
    }
    return true;
}
// Normal release has no client-side retry. Keep its observation window
// finite even if the script context is unavailable or a receipt never settles.
// A timeout ends only our local record. It proves neither destruction nor
// gameplay rendering, and the next lease must pass the usual gameplay checks.
static bool retiringInTime(){
    if(GetTickCount64()<state.retireUntil)return true;
    note(Stage::Retire,"unconfirmed hand-off timeout");
    report.gameplay_confirmed=0;
    forget(false);return false;
}
static bool submitRetirement(bool& sent,const char* name,std::initializer_list<U> args){
    if(sent||!retiringInTime())return false;
    // toolkit::call can decline before ApiNativeInit clears the staging area.
    // Context restores its caller's staging on exit. For these three commands,
    // only NOT_READY proves a temporary failure before invocation. An unknown
    // result may already have taken effect, so observe it but never replay it.
    staging.error=SHVI_E_NOT_READY;
    const bool accepted=call(name,args);
    if(!accepted&&staging.error==SHVI_E_NOT_READY){
        if(++state.cleanupRejects<4){
            state.retryCleanupAt=GetTickCount64()+(U{8}<<(state.cleanupRejects-1));
            return false;
        }
        note(Stage::Retire,"hand-off unavailable",int(state.cleanupRejects));
        report.gameplay_confirmed=0;
        forget(false);return false;
    }
    sent=true;
    state.cleanupRejects=0;
    state.retryCleanupAt=0;
    return accepted;
}
// A mismatched instance, player or pose invalidates the numeric handle.
// Never switch off the director for a displaced camera. All destruction
// uses the owning script only, never the all-threads option.
static bool restore(const Context& context){
    if(state.handle<0){forget();return true;}
    if(!context.valid)return false;
    if(context.identity!=state.script||state.session!=session){forget(false);return false;}
    const int exists=flag("DOES_CAM_EXIST",{handle()});
    if(exists==0){
        report.gameplay_confirmed=flag("IS_GAMEPLAY_CAM_RENDERING")==1;
        forget();return true;
    }
    if(exists!=1||state.destroySent||!transitionFree())return false;
    Ref ped{};
    if(!player(ped))return false;
    if(!same(ped,state.player)||!matches(state.pose)){forget(false);return false;}
    // A native may synchronously switch player, renderer or camera. Never
    // inherit the proof from the previous stage of the hand-off.
    auto current=[&](int active,int rendering){
        Ref currentPlayer{};
        if(!transitionFree()||flag("DOES_CAM_EXIST",{handle()})!=1||!matches(state.pose)||
           flag("IS_CAM_INTERPOLATING",{handle()})!=0||flag("IS_CAM_ACTIVE",{handle()})!=active||
           flag("IS_CAM_RENDERING",{handle()})!=rendering||flag("IS_AIM_CAM_ACTIVE")!=0||
           flag("IS_GAMEPLAY_CAM_RENDERING")!=1-rendering||!player(currentPlayer)||
           !same(state.player,currentPlayer)||state.session!=session){
            forget(false);return false;
        }
        return true;
    };
    if(flag("IS_CAM_INTERPOLATING",{handle()})!=0)return false;
    int rendering=flag("IS_CAM_RENDERING",{handle()});
    if(rendering<0)return false;
    if(rendering==1){
        if(!state.renderRequested||state.disableSent||flag("IS_AIM_CAM_ACTIVE")!=0||
           !renders())return false;
        if(!current(1,1)||!submitRetirement(state.disableSent,"RENDER_SCRIPT_CAMS",{0,0,0,1,0,0}))return false;
        rendering=flag("IS_CAM_RENDERING",{handle()});
        if(rendering!=0)return false;
    }
    if(!transitionFree()||flag("IS_CAM_INTERPOLATING",{handle()})!=0||
       flag("IS_GAMEPLAY_CAM_RENDERING")!=1)return false;
    const int active=flag("IS_CAM_ACTIVE",{handle()});
    if(active<0)return false;
    if(active){
        // An unrelated scripted viewpoint may now be in charge. Only
        // deactivate the exact camera this script activated.
        if(state.deactivated||flag("IS_CAM_RENDERING",{handle()})!=0)return false;
        if(!current(1,0)||!submitRetirement(state.deactivated,"SET_CAM_ACTIVE",{handle(),0}))return false;
        if(flag("IS_CAM_ACTIVE",{handle()})!=0)return false;
    }
    if(!current(0,0))return false;
    if(!submitRetirement(state.destroySent,"DESTROY_CAM",{handle(),0}))return false;
    if(flag("DOES_CAM_EXIST",{handle()})!=0)return false;
    const int gameplay=flag("IS_GAMEPLAY_CAM_RENDERING");
    report.gameplay_confirmed=gameplay==1;
    SHVI_LOG("camera_lease 1.5: released handle=%08X gameplay=%d",unsigned(handle()),gameplay);
    forget();return true;
}
static U cancel(const Context& context){
    if(!context.valid)reason(SHVI_CAMERA_CONTEXT);
    else if(GetTickCount64()>=state.deadline)expired();
    else if(getFocusEpoch()!=state.focus)reason(SHVI_CAMERA_FOCUS);
    else reason(SHVI_CAMERA_OWNER);
    retire();restore(context);return 0;
}
// Only an observed old/new pose combination immediately after a successful
// pose write can enter this path. An unknown pose never authorizes cleanup.
// No change to the deadline, the plugin token or an existing render request.
static void abandonReadback(const char* why){
    if(state.token&&GetTickCount64()>=state.deadline)expired();
    else reason(SHVI_CAMERA_READBACK);
    const U now=GetTickCount64();
    SHVI_LOG("camera_lease 1.5: deferred pose unconfirmed handle=%08X reason=%s attempts=%u age_ms=%llu lease_ms=%u remaining_ms=%llu",
             unsigned(handle()),why,state.delayed.attempts,
             static_cast<unsigned long long>(now>=state.delayed.began?now-state.delayed.began:0),
             unsigned(timingReport.lease_ms),static_cast<unsigned long long>(state.deadline>now?state.deadline-now:0));
    report.gameplay_confirmed=0;
    forget(false);
}
// A checked update uses the original negotiated deadline. After that deadline
// only the host may verify a hand-off, for at most one default TTL. No query,
// release or late frame can move this bound or revive a timed-out lease.
static bool sameRecord(bool hostCleanup=false){
    const auto& d=state.delayed;
    const U now=GetTickCount64();
    if(now<d.began)return false;
    if(!d.checked&&(now-d.began>ttl||now>=state.deadline))return false;
    if(now>=state.deadline&&(!hostCleanup||now-state.deadline>ttl))return false;
    return d.owner&&state.token&&state.token==report.token&&!state.waiting&&
           (d.resume?(!state.retiring&&holder.load()==d.owner):state.retiring)&&
           state.handle>=0&&state.renderRequested&&!paused&&state.session==session&&
           getFocusEpoch()==state.focus&&
           reporter.load()==d.owner&&KnownPlugin(static_cast<HMODULE>(d.owner));
}
static void retireExpiredReadback(){
    expired();
    state.delayed.resume=false;
    retire();
}
static bool sameGeneration(const Context& context){
    return context.valid&&context.identity==state.script&&sameRecord(true);
}
static bool sameFrame(const Context& context){
    U f{};
    return call("GET_FRAME_COUNT",{},&f)&&uint32_t(f)==state.delayed.frame&&sameGeneration(context);
}
static bool samePlayer(const Context& context){
    Ref ped{};
    return sameGeneration(context)&&player(ped)&&same(ped,state.player)&&control(ped,Stage::Retire);
}
static void deferReadback(const Context& context,void* owner,const Pose& previous,const Readback& seen,
                          bool resume=false,uint32_t submittedFrame=0,unsigned progress=0){
    if(!resume)retire();
    auto& d=state.delayed;
    d.owner=owner;d.previous=previous;d.began=GetTickCount64();d.resume=resume;d.progress=progress;
    d.checked=resume; // release clears resume but must retain the submission type.
    ++state.delays;
    d.trace=!resume||state.delays<=4||state.delays%64==0;
    const auto& p=state.pose;
    if(d.trace)SHVI_LOG("camera_lease 1.5: post-write handle=%08X old=(%.4f,%.4f,%.4f) requested=(%.4f,%.4f,%.4f) "
             "read=(%.4f,%.4f,%.4f) delta=(%.4f,%.4f,%.4f) rotation_ok=%d lens_ok=%d "
             "rotation_deg_old=(%.4f,%.4f,%.4f) target=(%.4f,%.4f,%.4f) read=(%.4f,%.4f,%.4f)",
             unsigned(handle()),previous.x,previous.y,previous.z,p.x,p.y,p.z,
             seen.x,seen.y,seen.z,seen.x-p.x,seen.y-p.y,seen.z-p.z,int(seen.rotation(p)),int(seen.lens(p)),
             previous.rot_x,previous.rot_y,previous.rot_z,p.rot_x,p.rot_y,p.rot_z,
             seen.pitch/rad,seen.roll/rad,seen.yaw/rad);
    U f{};
    if(!seen.follows(d,p))return abandonReadback("unrecognized pose");
    if(ApiNativeExists(EngineHash("GET_FRAME_COUNT"))!=1||!call("GET_FRAME_COUNT",{},&f))
        return abandonReadback("frame unavailable");
    d.frame=uint32_t(f);
    if(resume&&d.frame!=submittedFrame)return abandonReadback("cross-frame submission");
    if(!samePlayer(context)||flag("DOES_CAM_EXIST",{handle()})!=1||!renders()||!sameFrame(context))
        return abandonReadback("owner or camera changed");
    if(d.trace)SHVI_LOG("camera_lease 1.5: %s pending handle=%08X frame=%u count=%u",resume?"pose":"cleanup",unsigned(handle()),d.frame,state.delays);
}
// The old pose is evidence of lag only, never permission to mutate. Require
// the entire requested pose and the correct rendering phase at each write.
static bool safeToFinish(const Context& context,int active,int rendering){
    return sameGeneration(context)&&flag("DOES_CAM_EXIST",{handle()})==1&&matches(state.pose)&&samePlayer(context)&&
           flag("IS_CAM_INTERPOLATING",{handle()})==0&&flag("IS_CAM_ACTIVE",{handle()})==active&&
           flag("IS_GAMEPLAY_CAM_RENDERING")==1-rendering&&flag("IS_CAM_RENDERING",{handle()})==rendering&&
           sameFrame(context);
}
static void finishReadback(const Context& context){
    auto& d=state.delayed;
    if(!sameGeneration(context))return abandonReadback("generation or deadline");
    U f{};
    if(!call("GET_FRAME_COUNT",{},&f))return abandonReadback("frame unavailable");
    const auto frame=uint32_t(f);
    if(frame==d.frame)return;
    if(frame-d.frame>0x7fffffffu)return abandonReadback("frame rollback");
    // A fourth-frame readback may still need a delayed renderer stop,
    // deactivation and destruction. Keep a separate phase counter without
    // extending the wall-clock bound or the lease.
    auto& turns=state.disableSent?d.cleanupFrames:d.attempts;
    if(turns>=4)return abandonReadback("frame limit");
    ++turns;
    d.frame=frame;
    if(!samePlayer(context))return abandonReadback("owner or player changed");
    int exists=flag("DOES_CAM_EXIST",{handle()});
    if(!state.destroySent){
        if(exists!=1)return abandonReadback("handle lost");
        if(state.disableSent&&(!matches(state.pose)||flag("IS_CAM_INTERPOLATING",{handle()})!=0))
            return abandonReadback("view changed during hand-off");
        if(!state.disableSent){
            if(!renders())return abandonReadback("view changed");
            Readback seen{};
            if(!matches(state.pose,Stage::Retire,nullptr,&seen)){
                if(d.attempts<4&&seen.follows(d,state.pose)&&sameFrame(context)&&samePlayer(context)&&renders()&&
                   sameFrame(context))return;
                return abandonReadback("requested pose unconfirmed");
            }
            if(!safeToFinish(context,1,1))return abandonReadback("render proof lost");
            if(d.resume){
                if(!sameRecord(true))return abandonReadback("confirmation lost");
                const U now=GetTickCount64();
                if(now<state.deadline){
                    if(d.trace)SHVI_LOG("camera_lease 1.5: pose confirmed handle=%08X frame=%u attempts=%u elapsed_ms=%llu",
                             unsigned(handle()),d.frame,d.attempts,static_cast<unsigned long long>(now-d.began));
                    state.delayed={};
                    extend(now,false);
                    return;
                }
                // The clock can cross the deadline while fetching the pose.
                retireExpiredReadback();
                if(!safeToFinish(context,1,1))return abandonReadback("expired render proof lost");
            }
            state.disableSent=true;
            if(!call("RENDER_SCRIPT_CAMS",{0,0,0,1,0,0}))return abandonReadback("render release failed");
        }
        // A delayed hand-off can span multiple frames. A command is never
        // reissued, even if the native's effect cannot be read immediately.
        if(flag("IS_CAM_RENDERING",{handle()})!=0||flag("IS_GAMEPLAY_CAM_RENDERING")!=1)return;
        if(!state.deactivated){
            if(!safeToFinish(context,1,0))return abandonReadback("deactivation proof lost");
            state.deactivated=true;
            if(!call("SET_CAM_ACTIVE",{handle(),0}))return abandonReadback("deactivation failed");
        }
        if(flag("IS_CAM_ACTIVE",{handle()})!=0)return;
        if(!safeToFinish(context,0,0))return abandonReadback("destroy proof lost");
        state.destroySent=true;
        if(!call("DESTROY_CAM",{handle(),0}))return abandonReadback("destroy failed");
        exists=flag("DOES_CAM_EXIST",{handle()});
    }
    if(exists!=0)return;
    if(flag("IS_GAMEPLAY_CAM_RENDERING")!=1||!sameFrame(context))return abandonReadback("restore unconfirmed");
    report.gameplay_confirmed=1;
    SHVI_LOG("camera_lease 1.5: released handle=%08X gameplay=1 deferred=1 attempts=%u elapsed_ms=%llu",
             unsigned(handle()),d.attempts,static_cast<unsigned long long>(GetTickCount64()-d.began));
    forget();
}
// A cold factory can return -1 before it accepts the same camera type.
// Reserve only the original deadline. No render request or input capture
// until a camera exists, every owner/scene check passes and the pose matches.
static U materialize(const Context& context,void* owner){
    auto deny=[](const char* why)->U{note(Stage::Start,why);forget();return 0;};
    const auto pose=state.pose;
    const auto focus=state.focus;
    const auto ped=state.player;
    U raw{};
    const bool alternate=state.retries==2&&ApiNativeExists(EngineHash("CREATE_CAMERA"))==1;
    if(alternate){
        if(!call("CREATE_CAMERA",{Joaat("default_animated_camera"),0},&raw))return deny("CREATE_CAMERA failed");
    }else if(!call("CREATE_CAMERA_WITH_PARAMS",
             {Joaat("default_scripted_camera"),xy(pose.x,pose.y),shvi_f2u(pose.z),
              xy(pose.rot_x*rad,pose.rot_y*rad),shvi_f2u(pose.rot_z*rad),
              shvi_f2u(pose.fov_degrees),0,2},&raw))return deny("CREATE_CAMERA_WITH_PARAMS failed");
    if(uint32_t(raw)==0xffffffffu && state.waiting && state.retries<2){
        const U next=GetTickCount64()+(state.retries?58:1);
        if(next+50<state.deadline){
            ++state.retries;
            state.retryAt=next;
            SHVI_LOG("camera_lease 1.5: factory unavailable, retry=%u",state.retries);
            return state.token;
        }
    }
    if(int32_t(uint32_t(raw))<0)return deny("invalid camera handle");
    state.handle=int32_t(uint32_t(raw));
    state.retryAt=0;
    if(!expect(Stage::Start,"DOES_CAM_EXIST",1,{handle()})||
       !expect(Stage::Start,"IS_CAM_RENDERING",0,{handle()})||
       !expect(Stage::Start,"IS_CAM_ACTIVE",0,{handle()})||
       !expect(Stage::Start,"IS_CAM_INTERPOLATING",0,{handle()}))return cancel(context);
    if((alternate&&(!call("SET_CAM_COORD",{handle(),xy(pose.x,pose.y),shvi_f2u(pose.z),0})||
        !call("SET_CAM_ROT",{handle(),xy(pose.rot_x*rad,pose.rot_y*rad),shvi_f2u(pose.rot_z*rad),2,0})||
        !call("SET_CAM_FOV",{handle(),shvi_f2u(pose.fov_degrees)})))||!matches(pose,Stage::Start)){
        // Only this synchronous creation tick has provenance for an
        // inactive, never-activated camera with unexpected initial values.
        if(flag("IS_CAM_ACTIVE",{handle()})==0&&flag("IS_CAM_RENDERING",{handle()})==0&&
           flag("IS_CAM_INTERPOLATING",{handle()})==0)
            call("DESTROY_CAM",{handle(),0});
        forget();
        return 0;
    }
    auto abandon=[&](const char* why){note(Stage::Start,why);return cancel(context);};
    auto current=[&](){
        Ref actual{};
        return player(actual)&&same(ped,actual)&&state.session==session&&!state.retiring&&
               holder.load()==owner&&getFocusEpoch()==focus&&GetTickCount64()<state.deadline;
    };
    if(!control(ped,Stage::Start)||!expect(Stage::Start,"IS_GAMEPLAY_CAM_RENDERING",1))return cancel(context);
    if(!current())return abandon("owner changed or expired before activation");
    if(!call("SET_CAM_ACTIVE",{handle(),1}))return abandon("SET_CAM_ACTIVE failed");
    if(!expect(Stage::Start,"IS_CAM_ACTIVE",1,{handle()})||!transitionFree(Stage::Start))return cancel(context);
    if(getFocusEpoch()!=focus)return abandon("focus lost after activation");
    if(!expect(Stage::Start,"IS_GAMEPLAY_CAM_RENDERING",1)||
       !expect(Stage::Start,"IS_CAM_INTERPOLATING",0,{handle()}))return cancel(context);
    if(!current())return abandon("owner changed or expired before rendering");
    state.renderRequested=true;
    if(!call("RENDER_SCRIPT_CAMS",{1,0,0,1,0,0}))return abandon("RENDER_SCRIPT_CAMS failed");
    if(!advance(context,owner))return cancel(context);
    note(Stage::Outcome,state.waiting?"pending":"rendering");
    return state.token;
}
static void reap(){
    paused=false;
    if(!state.token||!canRun())return;
    if(state.delayed.owner){
        if(!sameRecord(true))return abandonReadback("generation or deadline");
        if(state.delayed.resume){
            const U now=GetTickCount64();
            recordTurn(now);
            if(now>=state.deadline)retireExpiredReadback();
        }
        Context context;
        // The profile may request an owner callback when cleanup is busy.
        // Wait without touching the camera or extending either deadline.
        if(!context.valid){
            if(context.identity&&context.identity!=state.script)abandonReadback("script changed");
            return;
        }
        finishReadback(context);
        return;
    }
    if(!state.retiring)recordTurn(GetTickCount64());
    auto* owner=holder.load();
    if(!state.retiring){
        if(!owner||!KnownPlugin(static_cast<HMODULE>(owner))||state.session!=session)retire();
        else if(GetTickCount64()>=state.deadline){
            expired();
            note(Stage::Retire,state.waiting?"activation timeout":"lease expired",
                 int(std::min<U>(report.late_ms,2147483647u)));
            retire();
        }
    }
    if(state.retiring&&(!retiringInTime()||GetTickCount64()<state.retryCleanupAt))return;
    // Check the natural owner before entering a borrowed story context.
    // OwnerTick requests an extra callback from the game's owner scheduler.
    if(state.handle<0){
        if(state.retiring||!state.retryAt||getFocusEpoch()!=state.focus){forget();return;}
        if(GetTickCount64()<state.retryAt||g->profile->OwnerTick()!=SHVI_OK)return;
        SHVI_LOG("camera_lease 1.5: owner callback retry=%u",state.retries);
    }
    Context context;
    if(!context.valid)return;
    if(state.handle<0){
        Ref current{};
        if(state.retiring||!state.retryAt||context.identity!=state.script||
           getFocusEpoch()!=state.focus||!player(current)||!same(current,state.player)||
           !control(current,Stage::Start)||!expect(Stage::Start,"IS_GAMEPLAY_CAM_RENDERING",1)){
            forget();return;
        }
        const U now=GetTickCount64();
        if(now>=state.deadline||holder.load()!=owner){forget();return;}
        if(now>=state.retryAt)materialize(context,owner);
        return;
    }
    if(state.retiring||!advance(context,owner))cancel(context);
}
static U start(const Pose* p,void* caller,bool deferred,uint32_t leaseMs=SHVI_CAMERA_LEASE_TTL_MS,
               uint32_t activationMs=SHVI_CAMERA_LEASE_PENDING_MS){
    auto deny=[](const char* why)->U{note(Stage::Start,why);return 0;};
    note(Stage::Request,deferred?"begin":"acquire");
    if(!canRun())return deny("ineligible tick or context");
    if(!valid(p))return deny("invalid pose");
    if(leaseMs<ttl||leaseMs>SHVI_CAMERA_MAX_TTL_MS||activationMs<SHVI_CAMERA_LEASE_PENDING_MS||
       activationMs>SHVI_CAMERA_MAX_PENDING_MS)return deny("invalid time window");
    if(state.token)return deny(state.retiring?"pending cleanup":"lease occupied");
    if(serial==UINT64_MAX)return deny("serial exhausted");
    void* owner=canvasOwner(caller);
    if(!owner)return deny("unknown caller");
    Context context;
    if(!context.valid)return 0;
    Ref ped{};
    const auto focus=getFocusEpoch();
    if(!focus)return deny("no foreground focus");
    if(!player(ped))return deny("PLAYER_PED_ID");
    if(!control(ped,Stage::Start)||!expect(Stage::Start,"IS_GAMEPLAY_CAM_RENDERING",1))return 0;
    const Pose pose=*p;
    state.pose=pose;
    state.focus=focus;
    state.player=ped;
    state.script=context.identity;
    state.session=session;
    state.token=++serial;
    report={};report.size=sizeof(report);report.token=state.token;
    reporter.store(owner);
    state.waiting=deferred;
    const U now=GetTickCount64();
    timingReport={sizeof(shvi_camera_timing_v1),leaseMs,activationMs,0,state.token,now};
    lastReap=now;
    state.deadline=now+(deferred?activationMs:leaseMs);
    holder.store(owner);
    const auto result=materialize(context,owner);
    if(result&&!deferred){
        timingReport.confirmed_ms=GetTickCount64();
        timingReport.last_renew_ms=now;
    }
    return result;
}
__declspec(noinline) static U acquire(const Pose* p){
    return start(p,_ReturnAddress(),false);
}
__declspec(noinline) static U begin(const Pose* p){
    return start(p,_ReturnAddress(),true);
}
__declspec(noinline) static int pending(U token){
    if(!token||!canRun()||!state.waiting||token!=state.token||state.retiring||
       state.session!=session||GetTickCount64()>=state.deadline||getFocusEpoch()!=state.focus)
        return 0;
    void* owner=canvasOwner(_ReturnAddress());
    // Only describes the unexpired reservation. The next eligible host
    // tick checks the scene and rendering before promoting or retiring it.
    return owner&&holder.load()==owner&&GetTickCount64()<state.deadline?1:0;
}
__declspec(noinline) static int owns(U token){
    if(!token||!canRun()||token!=state.token||state.retiring||state.waiting)return 0;
    void* owner=canvasOwner(_ReturnAddress());
    if(!owner||holder.load()!=owner)return 0;
    Context context;
    return owned(context,owner,token)?1:0;
}
static int update(U token,const Pose* p,void* caller,bool checked){
    if(!token||!canRun()||token!=state.token||state.retiring||state.delayed.owner)return 0;
    void* owner=canvasOwner(caller);
    if(!owner||holder.load()!=owner)return 0;
    Context context;
    if(!valid(p)){reason(SHVI_CAMERA_INVALID_POSE);cancel(context);return 0;}
    U frame{};
    const bool stamped=checked&&context.valid&&ApiNativeExists(EngineHash("GET_FRAME_COUNT"))==1&&
                       call("GET_FRAME_COUNT",{},&frame);
    Pose observed{};
    if(state.waiting||inspect(context,owner,token,&observed)!=View::Rendering){cancel(context);return 0;}
    auto stillOurs=[&](){
        if(!checked)return true;
        U f{};
        Ref ped{};
        if(context.identity==state.script&&state.session==session&&!paused&&!state.retiring&&
           flag("DOES_CAM_EXIST",{handle()})==1&&renders()&&player(ped)&&same(ped,state.player)&&
           (!stamped||(call("GET_FRAME_COUNT",{},&f)&&uint32_t(f)==uint32_t(frame)))&&
           holder.load()==owner&&getFocusEpoch()==state.focus&&GetTickCount64()<state.deadline)return true;
        reason(SHVI_CAMERA_OWNER);abandonReadback("submission proof lost");return false;
    };
    const auto pose=*p;
    auto& old=state.pose;
    const auto previous=old;
    PendingReadback proof{};
    proof.previous=previous;
    bool partial=false;
    auto beforeSetter=[&](){
        if(!checked)return true;
        if(partial){
            // A second setter must not overwrite a third party's pose.
            // Only the old pose and fields we already submitted can appear.
            Readback r{};
            matches(old,Stage::Inspect,nullptr,nullptr,&r);
            if(!r.follows(proof,old)||!r.consistent(observed,old)){
                abandonReadback("unrecognized pose between writes");return false;
            }
        }
        partial=true;
        return stillOurs();
    };
    if(old.x!=pose.x||old.y!=pose.y||old.z!=pose.z){
        if(!beforeSetter())return 0;
        if(!call("SET_CAM_COORD",{handle(),xy(pose.x,pose.y),shvi_f2u(pose.z),1})){
            reason(SHVI_CAMERA_SET_FAILED);cancel(context);return 0;
        }
        old.x=pose.x;old.y=pose.y;old.z=pose.z;
    }
    if(old.rot_x!=pose.rot_x||old.rot_y!=pose.rot_y||old.rot_z!=pose.rot_z){
        if(!beforeSetter())return 0;
        if(!call("SET_CAM_ROT",{handle(),xy(pose.rot_x*rad,pose.rot_y*rad),
                               shvi_f2u(pose.rot_z*rad),2,1})){
            reason(SHVI_CAMERA_SET_FAILED);cancel(context);return 0;
        }
        old.rot_x=pose.rot_x;old.rot_y=pose.rot_y;old.rot_z=pose.rot_z;
    }
    if(old.fov_degrees!=pose.fov_degrees){
        if(!beforeSetter())return 0;
        if(!call("SET_CAM_FOV",{handle(),shvi_f2u(pose.fov_degrees)})){
            reason(SHVI_CAMERA_SET_FAILED);cancel(context);return 0;
        }
        old.fov_degrees=pose.fov_degrees;
    }
    Readback mismatch{};
    if(inspect(context,owner,token,nullptr,&mismatch)!=View::Rendering){
        if(stamped&&mismatch.consistent(previous,pose)&&mismatch.consistent(observed,pose)){
            deferReadback(context,owner,previous,mismatch,true,uint32_t(frame),proof.progress);
            return state.token==token&&state.delayed.resume?SHVI_CAMERA_SETTLING:SHVI_CAMERA_REJECTED;
        }
        reason(SHVI_CAMERA_READBACK);
        if(checked)abandonReadback("post-write verification failed");
        else if(mismatch.complete)deferReadback(context,owner,previous,mismatch);
        else if(mismatch.unreadable){retire();abandonReadback("post-write pose unreadable");}
        else cancel(context);
        return 0;
    }
    if(!stillOurs())return 0;
    const auto now=GetTickCount64();
    if(now>=state.deadline){expired();cancel(context);return 0;}
    extend(now,false);
    return 1;
}
__declspec(noinline) static int renew(U token,const Pose* p){
    return update(token,p,_ReturnAddress(),false);
}
__declspec(noinline) static int renewChecked(U token,const Pose* p){
    return update(token,p,_ReturnAddress(),true);
}
__declspec(noinline) static int settling(U token){
    if(!token||token!=state.token||!canRun()||!state.delayed.resume)return 0;
    void* owner=canvasOwner(_ReturnAddress());
    return owner&&owner==state.delayed.owner&&sameRecord()?1:0;
}
__declspec(noinline) static int release(U token){
    if(!token||!canRun()||token!=state.token||state.retiring)return 0;
    void* owner=canvasOwner(_ReturnAddress());
    if(!owner||holder.load()!=owner)return 0;
    if(state.delayed.resume){
        if(GetTickCount64()>=state.deadline)expired();
        else reason(SHVI_CAMERA_RELEASE_REQUESTED);
        state.delayed.resume=false;
        retire();
        return 0;
    }
    Context context;
    if(state.handle<0){
        const bool valid=state.waiting&&state.session==session&&state.focus==getFocusEpoch()&&
            GetTickCount64()<state.deadline&&holder.load()==owner;
        if(GetTickCount64()>=state.deadline)expired();
        else reason(SHVI_CAMERA_RELEASE_REQUESTED);
        forget();return valid?1:0;
    }
    if(GetTickCount64()>=state.deadline)expired();
    else reason(SHVI_CAMERA_RELEASE_REQUESTED);
    const auto before=inspect(context,owner,token);
    const bool current=before==View::Rendering||before==View::Waiting;
    retire();
    const bool closed=restore(context);
    return current&&closed&&flag("IS_GAMEPLAY_CAM_RENDERING")==1?1:0;
}
__declspec(noinline) static int status(U token,shvi_camera_status_v1* out){
    if(!token||!out||out->size<sizeof(*out)||!canRun()||report.token!=token)return 0;
    auto caller=canvasOwner(_ReturnAddress());
    if(!caller||reporter.load()!=caller)return 0;
    auto copy=report;
    if(token==state.token){
        const U now=GetTickCount64();
        copy.remaining_ms=state.deadline>now?state.deadline-now:0;
        copy.pending=state.waiting&&!state.retiring;
        copy.retiring=state.retiring;
    }
    *out=copy;return 1;
}
__declspec(noinline) static U beginTimed(const Pose* p,uint32_t leaseMs,uint32_t activationMs){
    return start(p,_ReturnAddress(),true,leaseMs,activationMs);
}
__declspec(noinline) static int readTiming(U token,shvi_camera_timing_v1* out){
    if(!token||!out||out->size<sizeof(*out)||!canRun()||token!=timingReport.token)return 0;
    const auto* caller=canvasOwner(_ReturnAddress());
    if(!caller||reporter.load()!=caller)return 0;
    *out=timingReport;
    return 1;
}
static const shvi_camera_lease_v1 api{sizeof(shvi_camera_lease_v1),1,5,acquire,renew,release,owns,begin,pending,status,beginTimed,readTiming,renewChecked,settling};
static const shvi_camera_lease_v1* query(bool needView=false){
    std::lock_guard guard(serviceMutex);
    auto deny=[](const char* why)->const shvi_camera_lease_v1*{
        note(Stage::Query,why);
        return nullptr;
    };
    if(!servicesVisible||!g)return deny("services unavailable");
    if(g->adapter||g->portable||!g->invoker||!g->profile)return deny("unsupported host");
    if(g->guard.Latched())return deny("guard latched");
    if(ApiGameBuild()!=1794606036u)return deny("unsupported build");
    if(!g->profile->SupportsScriptCleanup())return deny("SupportsScriptCleanup unavailable");
    if(needView&&(ApiNativeExists(EngineHash("GET_FINAL_RENDERED_CAM_COORD"))!=1||
                  ApiNativeExists(EngineHash("GET_FRAME_COUNT"))!=1))return deny("view unavailable");
    for(const char* name:{"CREATE_CAMERA_WITH_PARAMS","SET_CAM_COORD","SET_CAM_ROT","SET_CAM_FOV",
        "SET_CAM_ACTIVE","DESTROY_CAM","RENDER_SCRIPT_CAMS","GET_CAM_COORD","GET_CAM_ROT",
        "GET_CAM_FOV","IS_CAM_RENDERING","IS_CAM_ACTIVE","IS_CAM_INTERPOLATING","DOES_CAM_EXIST",
        "PLAYER_PED_ID","GET_PLAYER_INDEX","IS_PLAYER_PLAYING","IS_PED_DEAD_OR_DYING","DOES_ENTITY_EXIST",
        "IS_GAMEPLAY_CAM_RENDERING","IS_CINEMATIC_CAM_RENDERING","IS_CINEMATIC_IDLE_CAM_RENDERING",
        "IS_AIM_CAM_ACTIVE","IS_PLAYER_SWITCH_IN_PROGRESS","GET_IS_LOADING_SCREEN_ACTIVE",
        "_IS_CUTSCENE_PLAYING","IS_SCREEN_FADED_IN","IS_INTERPOLATING_TO_SCRIPT_CAMS","IS_INTERPOLATING_FROM_SCRIPT_CAMS"})
        if(ApiNativeExists(EngineHash(name))!=1)return deny(name);
    return &api;
}
__declspec(noinline) static int readView(U token,shvi_camera_reading_v1* out){
    if(!token||!out||out->size<sizeof(*out)||!canRun()||state.token!=token||
       state.waiting||state.retiring||state.delayed.owner||paused)return 0;
    void* owner=canvasOwner(_ReturnAddress());
    if(!owner||owner!=holder.load())return 0;
    Context context;
    shvi_camera_reading_v1 r{};
    U first{},last{};
    if(!context.valid||!call("GET_FRAME_COUNT",{},&first)||
       !vector("GET_FINAL_RENDERED_CAM_COORD",{},r.eye_x,r.eye_y,r.eye_z)||
       !(r.eye_x||r.eye_y||r.eye_z)||std::abs(r.eye_x)>=30000||
       std::abs(r.eye_y)>=30000||std::abs(r.eye_z)>=8000||
       inspect(context,owner,token,&r.measured)!=View::Rendering||
       !call("GET_FRAME_COUNT",{},&last)||uint32_t(first)!=uint32_t(last)||
       token!=state.token||owner!=holder.load()||state.retiring||state.waiting||
       state.session!=session||getFocusEpoch()!=state.focus||GetTickCount64()>=state.deadline)return 0;
    r.size=sizeof(r);r.frame=uint32_t(first);r.token=token;
    r.eye_error=std::hypot(r.measured.x-r.eye_x,r.measured.y-r.eye_y,r.measured.z-r.eye_z);
    *out=r;
    return 1;
}
static_assert(sizeof(shvi_camera_view_v1)==16&&sizeof(shvi_camera_reading_v1)==72);
static const shvi_camera_view_v1 viewApi{sizeof(shvi_camera_view_v1),1,0,readView};
static const shvi_camera_view_v1* viewService(){
    return query(true)?&viewApi:nullptr;
}
} // namespace camera_lease
