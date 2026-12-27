// SPDX-License-Identifier: GPL-3.0-or-later
namespace entity_link {
using Ref=shvi_entity_ref;
using U=uint64_t;
using motion_control::check;
using motion_control::same;
using motion_sample::live;
using motion_sample::clockState;
using motion_sample::Saved;
static_assert(offsetof(shvi_link_request_v1,bone_id)==4 && offsetof(shvi_link_request_v1,child)==8);
static_assert(shvi_bone_key_valid(0xb35aba83u)&&shvi_bone_key_valid(0xa54d1d66u));
static_assert(uint32_t(shvi_bone_key_field(0xb35aba83u))==0xb35aba83u);
static_assert(uint32_t(shvi_bone_key_field(0xa54d1d66u))==0xa54d1d66u);
static_assert(!shvi_bone_key_valid(0u)&&!shvi_bone_key_valid(UINT32_MAX));
static_assert(shvi_bone_index_valid(0u)&&!shvi_bone_index_valid(UINT16_MAX)&&
              !shvi_bone_index_valid(UINT32_MAX));
struct Binding {
    U token{},deadline{};
    uintptr_t pool{},peds{};
    Ref child{},parent{};
    void* childIdentity{};
    void* parentIdentity{};
    uint32_t focus{};
    U epoch{};
    bool retiring{},detachAttempted{},detachAcknowledged{};
    U nextPendingLog{};
    uint32_t retireTick{};
};
static Binding link;
#include "entity_link_trace.inc"
static U serial{};
static std::atomic<void*> owner{};
// One current report for the single exclusive link. The plugin provides the
// impulse only at commit. No vector, callback or code address is queued.
struct Handoff {
    shvi_link_status_v1 report{};
    Binding source{};
    U until{};
    bool armed{};
};
static Handoff ticket;
static std::atomic<void*> observer{};
static void terminal(uint32_t stage,int result){
    ticket.armed=false;
    ticket.report.stage=stage;
    ticket.report.result=result;
    ticket.until=0;
}
static void invalidate(){
    if(ticket.armed)terminal(SHVI_LINK_CANCELLED,SHVI_LINK_STALE);
}
static void attached(void* module){
    ticket={};
    ticket.source=link;
    auto& r=ticket.report;
    r.size=sizeof(r);r.stage=SHVI_LINK_HELD;r.token=link.token;r.epoch=link.epoch;
    r.child=link.child;r.parent=link.parent;r.result=SHVI_LINK_OK;
    r.receipt.size=sizeof(r.receipt);r.receipt.status=SHVI_MOVE_NO_DATA;
    observer.store(module);
}
static void age(){
    if(!ticket.armed)return;
    if(!observer.load()||clockState.epoch!=ticket.source.epoch||
       getFocusEpoch()!=ticket.source.focus||ticket.source.pool!=motion_fx::referencePool||
       ticket.source.peds!=motion_fx::pedPool)invalidate();
    else if(GetTickCount64()>=ticket.until)terminal(SHVI_LINK_EXPIRED,SHVI_LINK_STALE);
}
static bool tracking(){
    return link.token&&link.token==ticket.report.token;
}
static void completed(int result){
    if(!tracking())return;
    auto& r=ticket.report;
    r.detach_attempted=link.detachAttempted;
    r.detach_confirmed=result==SHVI_LINK_OK&&link.detachAcknowledged;
    age();
    if(!ticket.armed){
        if(r.stage==SHVI_LINK_HELD||r.stage==SHVI_LINK_CLEANING)
            terminal(r.detach_confirmed?SHVI_LINK_RELEASED:SHVI_LINK_FAILED,
                     !r.detach_confirmed&&result==SHVI_LINK_OK?SHVI_LINK_UNCONFIRMED:result);
        return;
    }
    if(result!=SHVI_LINK_OK||!r.detach_confirmed){
        terminal(SHVI_LINK_FAILED,result==SHVI_LINK_OK?SHVI_LINK_UNCONFIRMED:result);
        return;
    }
    r.stage=SHVI_LINK_READY;r.result=SHVI_LINK_OK;
    ticket.until=std::min<U>(ticket.until,GetTickCount64()+SHVI_LINK_READY_MS);
}
static void removeOwner(void* module){
    if(module){
        auto other=module;
        observer.compare_exchange_strong(other,nullptr);
        owner.compare_exchange_strong(module,nullptr);
    }
}
static void forget(){owner.store(nullptr);link={};}
static int available(){
    if(!motion_control::ready())return 0;
    for(auto name:{"ATTACH_ENTITY_TO_ENTITY","DETACH_ENTITY","IS_ENTITY_ATTACHED",
        "IS_ENTITY_ATTACHED_TO_ENTITY","GET_ENTITY_ATTACHED_TO","GET_PED_BONE_INDEX",
        "GET_ENTITY_COLLISION_DISABLED","IS_ENTITY_A_MISSION_ENTITY","HAS_ENTITY_CLEAR_LOS_TO_ENTITY",
        "HAS_COLLISION_LOADED_AROUND_ENTITY","IS_ENTITY_WAITING_FOR_WORLD_COLLISION",
        "IS_PED_A_PLAYER","IS_PED_ENTERING_ANY_TRANSPORT","IS_PED_IN_ANY_VEHICLE","IS_PED_HUMAN","_IS_ENTITY_FROZEN",
        "_HAS_PLAYER_GOT_MISSION_INVENTORY","_IS_CUTSCENE_PLAYING","IS_ENTITY_A_PED",
        "IS_ENTITY_AN_OBJECT","IS_ENTITY_DEAD","PLAYER_PED_ID","GET_ENTITY_COORDS"})
        if(ApiNativeExists(EngineHash(name))!=1)return 0;
    return 1;
}
static bool sameWorld(){
    return link.epoch==clockState.epoch&&link.pool==motion_fx::referencePool&&link.peds==motion_fx::pedPool;
}
static void* identity(Ref entity){
    alignas(16) const U cells[]{entity.lo,entity.hi};
    return g->profile->EntityPtr(cells);
}
// Negative native reads are inconclusive, not evidence that a pair vanished.
// A changed resolved identity or a proven missing entity ends ownership.
static int identityStatus(){
    if(!sameWorld()||identity(link.child)!=link.childIdentity||
       identity(link.parent)!=link.parentIdentity)return SHVI_LINK_STALE;
    for(auto ref:{link.child,link.parent}){
        const int exists=motion_sample::existence(ref);
        if(exists<0)return SHVI_LINK_UNCONFIRMED;
        if(!exists)return SHVI_LINK_STALE;
    }
    return SHVI_LINK_OK;
}
static int pairStatus(){
    const auto c=link.child,p=link.parent;
    const int match=check("IS_ENTITY_ATTACHED_TO_ENTITY",{c.lo,c.hi,p.lo,p.hi});
    if(match<0)return SHVI_LINK_UNCONFIRMED;
    if(!match)return SHVI_LINK_TAKEN;
    U raw{};
    if(!toolkit::call("GET_ENTITY_ATTACHED_TO",{c.lo,c.hi},raw)||!raw)
        return SHVI_LINK_UNCONFIRMED;
    return same(p,{raw,staging.result[1]})?SHVI_LINK_OK:SHVI_LINK_TAKEN;
}
static int guard(Ref c,Ref p){
    U player{};
    if(!live(c)||!live(p)||!toolkit::call("PLAYER_PED_ID",{},player)||
       !same(p,{player,staging.result[1]}))return SHVI_LINK_STALE;
    const auto args={c.lo,c.hi};
    if(check("_HAS_PLAYER_GOT_MISSION_INVENTORY",{})!=0||check("_IS_CUTSCENE_PLAYING",{})!=0||
       check("IS_PLAYER_SWITCH_IN_PROGRESS",{})!=0||check("IS_SCREEN_FADED_IN",{})!=1||
       check("IS_ENTITY_A_MISSION_ENTITY",args)!=0||check("IS_ENTITY_DEAD",{p.lo,p.hi})!=0||
       check("IS_ENTITY_DEAD",args)!=0||check("IS_PED_IN_ANY_VEHICLE",{p.lo,p.hi,1,0,0})!=0||
       check("IS_PED_ENTERING_ANY_TRANSPORT",{p.lo,p.hi})!=0)
        return SHVI_LINK_PROTECTED;
    const int ped=check("IS_ENTITY_A_PED",args);
    if(ped<0||(!ped&&check("IS_ENTITY_AN_OBJECT",args)!=1))return SHVI_LINK_PROTECTED;
    if(ped&&(check("IS_PED_A_PLAYER",args)!=0||check("IS_PED_HUMAN",args)!=1||
        check("IS_PED_IN_ANY_VEHICLE",{c.lo,c.hi,1,0,0})!=0||
        check("IS_PED_ENTERING_ANY_TRANSPORT",args)!=0))return SHVI_LINK_PROTECTED;
    if(check("GET_ENTITY_COLLISION_DISABLED",args)!=0)return SHVI_LINK_COLLISION;
    for(auto r:{c,p})
        if(check("HAS_COLLISION_LOADED_AROUND_ENTITY",{r.lo,r.hi})!=1||
           check("IS_ENTITY_WAITING_FOR_WORLD_COLLISION",{r.lo,r.hi})!=0)
            return SHVI_LINK_UNLOADED;
    return SHVI_LINK_OK;
}
// Serialized by PluginCodeTurn. Limit each gate independently. Capture
// the original owner result: rechecking could schedule an extra owner tick.
enum class Denial { Module, Focus, Owner, DetachOwner, Count };
static int contextDenied(Denial gate,const char* focusState,uint32_t focus,int status=SHVI_OK){
    static U next[unsigned(Denial::Count)]{};
    auto& deadline=next[unsigned(gate)];
    const U now=GetTickCount64();
    if(now>=deadline){
        deadline=now+1000;
        const bool detach=gate==Denial::DetachOwner;
        const bool checked=detach||gate==Denial::Owner;
        const bool callback=t_inTickCallback||FiberScheduler::InScript();
        const char* why=gate==Denial::Module?"module_unresolved":
            gate==Denial::Focus?"focus":
            status==SHVI_E_BLOCKED?"guard_blocked":
            !g||!g->profile?"profile_unavailable":
            !callback?"outside_callback":
            status==SHVI_E_NOT_READY?"owner_not_ready":"owner_error";
        SHVI_LOG("entity_link context op=%s rc=%d reason=%s tick=%u worker=%lu module=%s focus=%s focusEpoch=%u callback=%d ownerChecked=%d ownerRc=%d",
                 detach?"detach":"attach",SHVI_LINK_CONTEXT,why,g?unsigned(g->frameNo.load()):0u,
                 GetCurrentThreadId(),detach?"unchecked":gate==Denial::Module?"unresolved":"known",
                 focusState,focus,int(callback),int(checked),status);
    }
    return SHVI_LINK_CONTEXT;
}
static int pending(const char* why){
    const U now=GetTickCount64();
    if(now>=link.nextPendingLog){
        link.nextPendingLog=now+1000;
        SHVI_LOG("entity_link cleanup pending token=%llu since=%u tick=%u attempted=%d reason=%s",
                 link.token,link.retireTick,unsigned(g->frameNo.load()),int(link.detachAttempted),why);
    }
    return SHVI_LINK_UNCONFIRMED;
}
static int finish(int status,const char* why,int active=-1,int collisionDisabled=-1){
    completed(status);
    SHVI_LOG("entity_link cleanup end token=%llu since=%u tick=%u attempted=%d reason=%s attached=%d collisionDisabled=%d rc=%d",
             link.token,link.retireTick,unsigned(g->frameNo.load()),int(link.detachAttempted),
             why,active,collisionDisabled,status);
    forget();
    return status;
}
static int separated(){
    const auto c=link.child;
    const int disabled=check("GET_ENTITY_COLLISION_DISABLED",{c.lo,c.hi});
    if(!link.detachAttempted)return finish(SHVI_LINK_STALE,"already_separate",0,disabled);
    if(disabled<0)return finish(SHVI_LINK_UNCONFIRMED,"collision_unknown",0);
    return finish(disabled?SHVI_LINK_COLLISION:SHVI_LINK_OK,"separate",0,disabled);
}
// Only the host retries permission and observations. A detach is consumed
// before dispatch, and a delayed observation can never dispatch an impulse.
static int close(){
    link.retiring=true;
    if(tracking()&&ticket.report.stage==SHVI_LINK_HELD){
        ticket.report.stage=SHVI_LINK_CLEANING;
        ticket.report.result=SHVI_LINK_UNCONFIRMED;
    }
    if(!link.retireTick)link.retireTick=unsigned(g->frameNo.load());
    if(!sameWorld())return finish(SHVI_LINK_STALE,"world_changed");
    const int ids=identityStatus();
    if(ids==SHVI_LINK_UNCONFIRMED){invalidate();return pending("existence_unknown");}
    if(ids!=SHVI_LINK_OK)return finish(ids,"identity_lost");
    const auto c=link.child;
    const int active=check("IS_ENTITY_ATTACHED",{c.lo,c.hi});
    if(active<0){invalidate();return pending("state_unknown");}
    if(!active){
        link_trace::stamp("observed_separate");
        return separated();
    }
    const int pair=pairStatus();
    if(pair==SHVI_LINK_UNCONFIRMED){invalidate();return pending("pair_unknown");}
    if(pair!=SHVI_LINK_OK)return finish(pair,"pair_mismatch",1);
    if(link.detachAttempted){
        link_trace::pose("still_attached");
        return pending("still_attached");
    }
    const int ownerResult=ApiScriptOwnerTick();
    if(ownerResult!=SHVI_OK)return contextDenied(Denial::DetachOwner,"unchecked",0,ownerResult);
    link.detachAttempted=true;
    link_trace::info.attemptedAt=GetTickCount64();
    U unused{};
    if(!toolkit::call("DETACH_ENTITY",{c.lo,c.hi,1,1},unused)){
        if(tracking()&&ticket.armed)terminal(SHVI_LINK_FAILED,SHVI_LINK_UNCONFIRMED);
        return pending("dispatch_uncertain");
    }
    link.detachAcknowledged=true;
    const int immediate=check("IS_ENTITY_ATTACHED",{c.lo,c.hi});
    if(immediate!=0){
        if(immediate<0)invalidate();
        link_trace::stamp(immediate>0?"detach_active":"detach_read_unknown");
        return pending("awaiting_separation");
    }
    return separated();
}
static int verify(){
    if(link.retiring||!owner.load()||GetTickCount64()>=link.deadline||link.focus!=getFocusEpoch())
        return SHVI_LINK_STALE;
    const int ids=identityStatus();
    if(ids!=SHVI_LINK_OK)return ids;
    const int pair=pairStatus();
    if(pair!=SHVI_LINK_OK)return pair;
    return guard(link.child,link.parent);
}
static void checkTicket();
static void reap(){
    if(!motion_control::ready()||(!link.token&&!ticket.armed))return;
    Saved saved;
    if(ticket.armed)checkTicket();
    if(!link.token)return;
    if(verify()!=SHVI_LINK_OK){
        const int result=close();
        if(tracking()&&ticket.armed)ticket.report.result=result;
    }else link_trace::pose("held");
}
__declspec(noinline) static int attach(const shvi_link_request_v1* request,U* token){
    if(!request||!token||request->size<sizeof(*request))return SHVI_LINK_INVALID;
    *token=0;
    if(!available())return SHVI_LINK_UNAVAILABLE;
    if(link.token||serial==UINT64_MAX)return SHVI_LINK_BUSY;
    const auto r=*request;
    const auto c=r.child,p=r.parent;
    const uint32_t boneKey=uint32_t(r.bone_id);
    if(!c.lo||!p.lo||same(c,p)||!shvi_bone_key_valid(boneKey)||
       !(std::hypot(r.x,r.y,r.z)<=3.f))return SHVI_LINK_INVALID;
    void* module=canvasOwner(_ReturnAddress());
    const char* detail="unchecked";
    uint32_t focus{};
    {
        std::lock_guard lock(serviceMutex);
        focus=foregroundEpochLocked(&detail);
    }
    if(!module)return contextDenied(Denial::Module,detail,focus);
    if(!focus)return contextDenied(Denial::Focus,detail,focus);
    const int ownerResult=ApiScriptOwnerTick();
    if(ownerResult!=SHVI_OK)return contextDenied(Denial::Owner,detail,focus,ownerResult);
    Saved saved;
    const int status=guard(c,p);
    if(status!=SHVI_LINK_OK)return status;
    if(check("IS_ENTITY_ATTACHED",{c.lo,c.hi})!=0||check("IS_ENTITY_ATTACHED",{p.lo,p.hi})!=0||
       check("_IS_ENTITY_FROZEN",{c.lo,c.hi})!=0)return SHVI_LINK_TAKEN;
    float x{},y{},z{},u{},v{},w{};
    if(!motion_sample::point("GET_ENTITY_COORDS",c,x,y,z)||!motion_sample::point("GET_ENTITY_COORDS",p,u,v,w)||
       std::hypot(x-u,y-v,z-w)>4.f||check("HAS_ENTITY_CLEAR_LOS_TO_ENTITY",{p.lo,p.hi,c.lo,c.hi,1,1})!=1)
        return SHVI_LINK_BLOCKED;
    U bone{},ignored{};
    if(!toolkit::call("GET_PED_BONE_INDEX",{p.lo,p.hi,boneKey},bone)||
       !shvi_bone_index_valid(uint32_t(bone)))return SHVI_LINK_INVALID;
    auto ci=identity(c);
    auto pi=identity(p);
    if(!ci||!pi||focus!=getFocusEpoch())return SHVI_LINK_STALE;
    // A new binding supersedes the old report even if its native fails.
    observer.store(nullptr);ticket={};
    link={++serial,GetTickCount64()+SHVI_ENTITY_LINK_TTL_MS,motion_fx::referencePool,
          motion_fx::pedPool,c,p,ci,pi,focus,clockState.epoch};
    owner.store(module);
    link_trace::info={};
    link_trace::info.key=boneKey;
    link_trace::info.index=uint32_t(bone);
    link_trace::info.local={r.x,r.y,r.z};
    link_trace::info.attachedAt=GetTickCount64();
    const U xy=shvi_f2u(r.x)|(shvi_f2u(r.y)<<32);
    if(!toolkit::call("ATTACH_ENTITY_TO_ENTITY",{c.lo,c.hi,p.lo,p.hi,uint32_t(bone),
         xy,shvi_f2u(r.z),0,0,0,0,1,0,2},ignored)){
        link.retiring=true;return SHVI_LINK_UNCONFIRMED;
    }
    const int result=verify();
    if(result!=SHVI_LINK_OK){link.retiring=true;return result==SHVI_LINK_TAKEN?SHVI_LINK_UNCONFIRMED:result;}
    link_trace::stamp("attach");
    link_trace::pose("attached");
    attached(module);
    *token=link.token;return SHVI_LINK_OK;
}
static bool callerOwns(void* caller,U token){
    if(!token||!motion_control::ready()||token!=link.token||link.retiring)return false;
    void* module=canvasOwner(caller);
    return module&&owner.load()==module;
}
__declspec(noinline) static int renew(U token){
    if(!callerOwns(_ReturnAddress(),token))return SHVI_LINK_STALE;
    Saved saved;
    const int status=verify();
    if(status==SHVI_LINK_OK)link.deadline=GetTickCount64()+SHVI_ENTITY_LINK_TTL_MS;
    else close();
    return status;
}
__declspec(noinline) static int release(U token,int impulse,float x,float y,float z,shvi_move_receipt_v1* out){
    void* caller=_ReturnAddress();
    if(!callerOwns(caller,token))return SHVI_LINK_STALE;
    if(impulse&&(!out||out->size<sizeof(*out)||!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)))
        return SHVI_LINK_INVALID;
    const auto c=link.child;
    const auto ci=link.childIdentity;
    const auto focus=link.focus;
    if(impulse){*out={};out->size=sizeof(*out);out->status=SHVI_MOVE_NO_DATA;}
    {
        Saved saved;
        const int status=verify();
        const int result=close();
        if(status!=SHVI_LINK_OK)return status;
        if(result!=SHVI_LINK_OK||!impulse)return result;
    }
    shvi_motion_sample_v1 fresh{};fresh.size=sizeof(fresh);
    const bool launched=motion_sample::sample(c,&fresh,caller)&&focus==getFocusEpoch()&&
        identity(c)==ci&&motion_control::issue(caller,motion_control::Op::Center,&fresh,SHVI_MOVE_FRAME,x,y,z,out)==SHVI_MOVE_OK;
    const int result=launched?SHVI_LINK_OK:SHVI_LINK_NO_IMPULSE;
    ticket.report.receipt=*out;
    terminal(launched?SHVI_LINK_SENT:SHVI_LINK_FAILED,result);
    return result;
}
// A delayed impulse is permitted only when the old identity is still
// nearby and free. Any observed takeover or context loss disarms it.
static int freePair(){
    const auto& b=ticket.source;
    const auto c=b.child,p=b.parent;
    if(identity(c)!=b.childIdentity||identity(p)!=b.parentIdentity)return SHVI_LINK_STALE;
    const int status=guard(c,p);
    if(status!=SHVI_LINK_OK)return status;
    U partner{};
    if(!toolkit::call("VI_GET_SECONDARY_PLAYER_PED",{},partner)||
       same(c,{partner,staging.result[1]}))return SHVI_LINK_PROTECTED;
    if(check("IS_ENTITY_ATTACHED",{c.lo,c.hi})!=0||check("IS_ENTITY_ATTACHED",{p.lo,p.hi})!=0||
       check("IS_ENTITY_ATTACHED_TO_ENTITY",{c.lo,c.hi,p.lo,p.hi})!=0||
       check("_IS_ENTITY_FROZEN",{c.lo,c.hi})!=0)return SHVI_LINK_TAKEN;
    float x{},y{},z{},u{},v{},w{};
    if(!motion_sample::point("GET_ENTITY_COORDS",c,x,y,z)||!motion_sample::point("GET_ENTITY_COORDS",p,u,v,w)||
       !(std::hypot(x-u,y-v,z-w)<=4.f)||check("HAS_ENTITY_CLEAR_LOS_TO_ENTITY",{p.lo,p.hi,c.lo,c.hi,1,1})!=1)
        return SHVI_LINK_BLOCKED;
    return SHVI_LINK_OK;
}
static void checkTicket(){
    age();
    if(!ticket.armed)return;
    if(ticket.report.stage==SHVI_LINK_READY){
        const int status=freePair();
        if(status!=SHVI_LINK_OK)terminal(SHVI_LINK_FAILED,status);
    }else if(link.retiring&&tracking()){
        const int status=guard(link.child,link.parent);
        if(status!=SHVI_LINK_OK)terminal(SHVI_LINK_FAILED,status);
    }
}
static bool ticketCaller(void* caller,U token){
    if(!token||!motion_control::ready()||ticket.report.token!=token)return false;
    void* module=canvasOwner(caller);
    return module&&observer.load()==module;
}
__declspec(noinline) static int beginRelease(U token,uint32_t windowMs){
    if(!windowMs||windowMs>SHVI_LINK_MAX_WINDOW_MS)return SHVI_LINK_INVALID;
    void* caller=_ReturnAddress();
    if(!callerOwns(caller,token)||!ticketCaller(caller,token)||
       ticket.report.stage!=SHVI_LINK_HELD)return SHVI_LINK_STALE;
    Saved saved;
    const int status=verify();
    if(status!=SHVI_LINK_OK){terminal(SHVI_LINK_FAILED,status);close();return status;}
    ticket.until=GetTickCount64()+windowMs;
    ticket.armed=true;
    auto& r=ticket.report;
    r.stage=SHVI_LINK_WAITING;
    const int result=close();
    if(ticket.armed&&r.stage==SHVI_LINK_WAITING)r.result=result;
    age();
    return ticket.armed?SHVI_LINK_OK:r.result;
}
__declspec(noinline) static int status(U token,shvi_link_status_v1* out){
    if(!out||out->size<sizeof(*out)||!ticketCaller(_ReturnAddress(),token))return 0;
    age();
    auto r=ticket.report;
    if(tracking()){
        r.detach_attempted=link.detachAttempted;
        if(r.stage==SHVI_LINK_HELD&&(link.focus!=getFocusEpoch()||
           !sameWorld()||GetTickCount64()>=link.deadline)){
            r.stage=SHVI_LINK_EXPIRED;r.result=SHVI_LINK_STALE;
        }
    }
    const U now=GetTickCount64();
    const U until=r.stage==SHVI_LINK_HELD&&tracking()?link.deadline:ticket.until;
    r.remaining_ms=until>now?uint32_t(until-now):0;
    *out=r;
    return 1;
}
__declspec(noinline) static int cancelTicket(U token){
    if(!ticketCaller(_ReturnAddress(),token))return SHVI_LINK_STALE;
    age();
    if(!ticket.armed)return SHVI_LINK_STALE;
    terminal(SHVI_LINK_CANCELLED,SHVI_LINK_OK);
    return SHVI_LINK_OK;
}
static bool commitReady(void* module){
    const auto& b=ticket.source;
    return module&&observer.load()==module&&!link.token&&b.epoch==clockState.epoch&&
           b.pool==motion_fx::referencePool&&b.peds==motion_fx::pedPool&&
           b.focus==getFocusEpoch()&&identity(b.child)==b.childIdentity&&
           identity(b.parent)==b.parentIdentity&&GetTickCount64()<ticket.until;
}
__declspec(noinline) static int launch(U token,float x,float y,float z,shvi_move_receipt_v1* out){
    if(!out||out->size<sizeof(*out))return SHVI_LINK_INVALID;
    *out={};out->size=sizeof(*out);out->status=SHVI_MOVE_NO_DATA;
    void* caller=_ReturnAddress();
    if(!ticketCaller(caller,token))return SHVI_LINK_STALE;
    age();
    auto& r=ticket.report;
    if(!ticket.armed||r.stage!=SHVI_LINK_READY)return SHVI_LINK_STALE;
    // Consume before any subsequent native. This API never retries an
    // unknown result, including failures in the final dispatch.
    ticket.armed=false;
    auto fail=[](int rc){terminal(SHVI_LINK_FAILED,rc);return rc;};
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z))return fail(SHVI_LINK_INVALID);
    {
        Saved saved;
        const int status=freePair();
        if(status!=SHVI_LINK_OK)return fail(status);
    }
    shvi_motion_sample_v1 fresh{};fresh.size=sizeof(fresh);
    if(!motion_sample::sample(r.child,&fresh,caller)||!commitReady(canvasOwner(caller)))
        return fail(SHVI_LINK_STALE);
    const auto result=motion_control::issue(caller,motion_control::Op::Center,&fresh,SHVI_MOVE_FRAME,
                                            x,y,z,out,SHVI_FORCE_WORLD,commitReady);
    r.receipt=*out;
    if(result!=SHVI_MOVE_OK||!out->id||out->dispatched!=1)return fail(SHVI_LINK_NO_IMPULSE);
    terminal(SHVI_LINK_SENT,SHVI_LINK_OK);
    return SHVI_LINK_OK;
}
static const shvi_entity_link_v1 api{sizeof(shvi_entity_link_v1),1,1,available,attach,renew,release,
                                     beginRelease,status,launch,cancelTicket};
} // namespace entity_link
