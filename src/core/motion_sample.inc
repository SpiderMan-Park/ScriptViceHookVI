// SPDX-License-Identifier: GPL-3.0-or-later
// Observation only. No plugin code, native invocation or queued action
// is added to the experimental physics fence.
namespace motion_sample {
using U=uint64_t;
struct Clock {
    U epoch{},seq{},last{},gap{};
    uintptr_t pool{},peds{};
};
// Protected by PluginCodeTurn, including the optional fence.
static Clock clockState;
static thread_local bool reading{};
static U epochSource{};
static frame_admission::Gate admitted;
static frame_admission::Stamp entering;
static U enteredAt{};
static bool clockRead{};
static void worldEnded(){clockState={}; admitted.reset(); entering={};}
static U timeUs(){
    return U(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
// A worker handoff is not a session boundary. A missing observation
// suspends access. The world observer explicitly reports teardown even
// when both pool addresses are later reused.
static void tick(bool open){
    if(!open||!motion_fx::worldReady)return;
    auto& c=clockState;
    if(c.epoch&&c.pool==motion_fx::referencePool&&c.peds==motion_fx::pedPool)return;
    c={};
    if(epochSource==UINT64_MAX)return;
    c.epoch=++epochSource;
    c.pool=motion_fx::referencePool;
    c.peds=motion_fx::pedPool;
}
static void fence(){
    auto& c=clockState;
    if(!c.epoch||!motion_fx::worldReady)return;
    const U now=timeUs();
    c.gap=c.last&&now>c.last?now-c.last:0;
    c.last=now;
    ++c.seq;
}
// Keep the engine identity private. A changed pointer, epoch, missing
// reference or cache eviction ends continuity. No reuse of an old serial.
struct Seen {
    shvi_entity_ref entity{};
    void* identity{};
    U epoch{},generation{},stamp{};
    uint32_t tick{};
    // Only the latest published read can be reused by observe(). Never
    // reuse another plugin's observation or carry it across a host turn.
    void* reader{};
    uint32_t focus{};
    shvi_motion_sample_v1 latest{};
};
static Seen seen[128]{};
static U serial{};
// Retain at most one identity against LRU pressure for the lifetime of
// its last verified local-player receipt. Generation serials never repeat.
// This does not pin a timestamp, a pointer, a dead reference or a session.
static U playerGeneration{},playerUntil{};
static void retainPlayer(U generation,U until){
    playerGeneration=generation;playerUntil=until;
}
static void* identityOf(shvi_entity_ref entity){
    alignas(16) const U cells[]{entity.lo,entity.hi};
    return g->profile->EntityPtr(cells);
}
static Seen* find(shvi_entity_ref e){
    for(auto& item:seen)
        if(item.epoch==clockState.epoch&&item.entity.lo==e.lo&&item.entity.hi==e.hi)return &item;
    return nullptr;
}
static void remember(const shvi_motion_sample_v1& s,void* id,void* reader,uint32_t focus){
    auto* slot=find(s.entity);
    if(!id){if(slot)*slot={};return;}
    if(!slot){
        for(auto& item:seen){
            if(item.epoch!=s.epoch){slot=&item;break;}
            if(item.generation==playerGeneration&&s.observed_us<playerUntil)continue;
            if(!slot||item.stamp<slot->stamp)slot=&item;
        }
        if(!slot)return;
        *slot={};
    }
    if(slot->identity!=id){
        if(serial==UINT64_MAX){*slot={};return;}
        *slot={s.entity,id,s.epoch,++serial};
    }
    slot->stamp=s.observed_us;
    slot->tick=s.tick;
    slot->reader=reader;
    slot->focus=focus;
    slot->latest=s;
}
static U generationOf(const shvi_motion_sample_v1* sample){
    if(!sample||sample->size<sizeof(*sample)||sample->epoch!=clockState.epoch||
       !motion_fx::ready()||!motion_fx::worldReady||sample->tick!=g->frameNo.load())return 0;
    const auto* item=find(sample->entity);
    if(!item||item->stamp!=sample->observed_us||item->tick!=sample->tick||
       identityOf(sample->entity)!=item->identity)return 0;
    return item->generation;
}
__declspec(noinline) static U generation(const shvi_motion_sample_v1* s){
    return motion_fx::ready()&&canvasOwner(_ReturnAddress())?generationOf(s):0;
}
struct Saved {
    Staging previous=staging;
    Saved(){reading=true;}
    ~Saved(){staging=previous;reading=false;}
};
static bool point(const char* name,shvi_entity_ref entity,float& x,float& y,float& z){
    U bits{};
    if(!toolkit::call(name,{entity.lo,entity.hi,0},bits))return false;
    x=shvi_u2f(bits);y=shvi_u2f(bits>>32);z=shvi_u2f(staging.result[1]);
    return std::isfinite(x)&&std::isfinite(y)&&std::isfinite(z);
}
static int existence(shvi_entity_ref e){
    U bits{};
    if(!toolkit::call("DOES_ENTITY_EXIST",{e.lo,e.hi},bits))return -1;
    const auto result=motionFxFlag(bits);
    if(result==0){if(auto* prior=find(e))*prior={};}
    return result;
}
static bool live(shvi_entity_ref e){return existence(e)==1;}
static bool scalar(const char* name,std::initializer_list<U> args,float& out){
    U raw{};
    if(!toolkit::call(name,args,raw))return false;
    const auto x=shvi_u2f(raw);
    if(!std::isfinite(x)||x<0)return false;
    out=x;return true;
}
// Read only the engine frame before a worker handoff. No entity read,
// motion, queue, SDK receipt or plugin invocation takes place here.
static bool engineFrame(uint32_t& frame){
    if(t_inTickCallback || motion_fx::inGameTick || FiberScheduler::InScript())return false;
    struct Scope {
        Scope(){t_inTickCallback=motion_fx::inGameTick=true;}
        ~Scope(){t_inTickCallback=motion_fx::inGameTick=false;}
    } scope;
    // The outer script turn can migrate. The only operation before worker
    // handoff here is a read of the engine frame counter. Both owners must
    // still agree with the token issued under the profile's busy guard.
    const auto valid=[]{
        const auto& h=t_scriptFrame;
        return h.epoch && h.prior && h.candidate==GetCurrentThreadId() &&
            h.fenceOwner && h.fenceOwner->load(std::memory_order_acquire)==h.prior &&
            g->scriptTid.load()==h.prior && !reading && motion_fx::contextReady() &&
            motion_fx::worldReady && clockState.epoch==h.epoch;
    };
    if(!valid())return false;
    U now{};
    {
        Saved saved;
        if(!toolkit::call("GET_FRAME_COUNT",{},now))return false;
    }
    if(!valid())return false;
    frame=uint32_t(now);
    return true;
}
static bool advancedFrame(){
    uint32_t now{};
    if(!t_scriptFrame.probe || !engineFrame(now))return false;
    const auto elapsed=now-t_scriptFrame.frame;
    t_scriptFrame.unchanged=elapsed==0u;
    if(!elapsed || elapsed>=0x80000000u)return false;
    t_scriptFrame.frame=now;
    return true;
}
// Protected by PluginCodeTurn. A normal turn still goes through readiness,
// guard and world observation. Unknown clocks use the original dispatch
// path. A probe has already validated its counter and both owners above.
static bool duplicateTurn(bool open){
    auto& h=t_scriptFrame;
    entering={};
    clockRead=false;
    if(!open || !h.fenceOwner || !motion_fx::worldReady || !clockState.epoch){
        h.epoch=0;
        admitted.reset();
        return false;
    }
    if(g->ready.Changed())admitted.reset();
    enteredAt=timeUs();
    entering.epoch=clockState.epoch;
    if(h.probe){
        clockRead=h.epoch==entering.epoch;
        entering.frame=h.frame;
    }else{
        h.epoch=entering.epoch;
        clockRead=engineFrame(entering.frame);
    }
    // Use the real focus epoch, without requesting a window on behalf of
    // plugins which do not use keyboard input. Never consume a key edge.
    {
        std::lock_guard guard(serviceMutex);
        entering.focus=foregroundEpochLocked(nullptr,false);
    }
    if(!clockRead || !admitted.skip(entering,enteredAt,frame_admission::current.required))
        return false;
    h.frame=entering.frame;
    h.unchanged=true;
    frame_admission::current.skipped=true;
    return true;
}
// A full SDK observation, when available, is later than the entrance read.
// Commit only after the complete turn, so a busy or rejected worker never
// consumes a frame. Never pass the entrance read off as an SDK sample.
static frame_admission::Stamp completeTurn(){
    auto& h=t_scriptFrame;
    if(!entering.epoch || entering.epoch!=clockState.epoch ||
       (!clockRead && !h.sampled) || h.epoch!=entering.epoch){
        admitted.reset();
        return {};
    }
    if(h.sampled)entering.frame=h.frame;
    else h.frame=entering.frame;
    admitted.complete(entering,enteredAt);
    frame_admission::current.dispatched=true;
    return entering;
}

// A receipt read has a minimum frame and optionally a fence. Reject these
// cases before publishing a sample, including when a later read would
// supersede a perfectly current public observation with an invisible one.
struct ReceiptRead {
    U generation{},fence{},until{};
    uint32_t frame{};
    bool fenced{},busy{},stale{};
};
static int sample(shvi_entity_ref entity,shvi_motion_sample_v1* out,void* caller,
                  ReceiptRead* receipt=nullptr){
    if(!out||out->size<sizeof(*out)||!entity.lo||reading||
       !motion_fx::ready()||!motion_fx::worldReady||!clockState.epoch)return 0;
    void* reader=canvasOwner(caller);
    if(!reader)return 0;
    Saved saved;
    const Clock before=clockState;
    auto identity=identityOf(entity);
    if(!identity){if(auto* prior=find(entity))*prior={};return 0;}
    shvi_motion_sample_v1 s{};
    s.size=sizeof(s);
    s.entity=entity;
    s.epoch=before.epoch;
    s.tick=g->frameNo.load();
    U frame{},timer{},end{};
    if(!toolkit::call("GET_FRAME_COUNT",{},frame)||!live(entity)||
       !toolkit::call("GET_GAME_TIMER",{},timer))return 0;
    s.frame=uint32_t(frame);
    s.game_ms=uint32_t(timer);
    if(receipt){
        auto* prior=find(entity);
        if(!prior||prior->generation!=receipt->generation||prior->identity!=identity){
            if(prior&&prior->identity!=identity)*prior={};
            receipt->stale=true;
            return 0;
        }
        const uint32_t elapsed=s.frame-receipt->frame;
        if(timeUs()>=receipt->until||elapsed>=0x80000000u||
           (receipt->fenced&&before.seq<receipt->fence)){
            receipt->stale=true;
            return 0;
        }
        if(!elapsed||(receipt->fenced&&before.seq==receipt->fence)){
            receipt->busy=true;
            return 0;
        }
        const auto& cached=prior->latest;
        const auto window=getFocusEpoch();
        if(window&&prior->focus==window&&prior->reader==reader&&
           cached.tick==s.tick&&cached.frame==s.frame&&cached.game_ms==s.game_ms&&
           cached.epoch==s.epoch&&cached.fence_seq==before.seq){
            if(!toolkit::call("GET_FRAME_COUNT",{},end)||uint32_t(end)!=s.frame||
               clockState.seq!=before.seq||getFocusEpoch()!=window||
               generationOf(&cached)!=receipt->generation)return 0;
            *out=cached;
            return 1;
        }
    }
    if(scalar("GET_FRAME_TIME",{},s.frame_time))s.flags|=SHVI_SAMPLE_FRAME_TIME;
    else if(staging.error==SHVI_E_FAILED)return 0;
    if(scalar("GET_SYSTEM_TIME_STEP",{},s.system_step))s.flags|=SHVI_SAMPLE_SYSTEM_STEP;
    else if(staging.error==SHVI_E_FAILED)return 0;
    s.flags|=SHVI_SAMPLE_SCRIPT_READ;
    auto flag=[&](const char* name,unsigned valid,unsigned bit){
        U raw{};
        if(!toolkit::call(name,{entity.lo,entity.hi},raw))return staging.error!=SHVI_E_FAILED;
        const int value=motionFxFlag(raw);
        if(value>=0)s.flags|=valid|(value?bit:0u);
        return true;
    };
    if(!flag("IS_ENTITY_IN_AIR",SHVI_SAMPLE_AIR_VALID,SHVI_SAMPLE_IN_AIR)||
       !flag("HAS_ENTITY_COLLIDED_WITH_ANYTHING",SHVI_SAMPLE_HIT_VALID,SHVI_SAMPLE_COLLIDED)||
       !flag("HAS_COLLISION_LOADED_AROUND_ENTITY",SHVI_SAMPLE_LOADED_VALID,SHVI_SAMPLE_LOADED)||
       !flag("IS_ENTITY_WAITING_FOR_WORLD_COLLISION",SHVI_SAMPLE_WAIT_VALID,SHVI_SAMPLE_WAIT_COLLISION)||
       !flag("IS_ENTITY_IN_WATER",SHVI_SAMPLE_WATER_VALID,SHVI_SAMPLE_IN_WATER))return 0;
    U rawCut{};
    const int cut=toolkit::call("_IS_CUTSCENE_PLAYING",{},rawCut)?motionFxFlag(rawCut):-1;
    if(cut>=0)s.flags|=SHVI_SAMPLE_CUTSCENE_VALID|(cut?SHVI_SAMPLE_CUTSCENE_ACTIVE:0u);
    else if(staging.error==SHVI_E_FAILED)return 0;
    const auto focus=getFocusEpoch();
    if(focus)s.flags|=SHVI_SAMPLE_FOREGROUND;
    s.observed_us=timeUs();
    if(!point("GET_ENTITY_COORDS",entity,s.x,s.y,s.z)||
       !point("GET_ENTITY_SPEED_VECTOR",entity,s.vx,s.vy,s.vz)||
       !scalar("GET_ENTITY_SPEED",{entity.lo,entity.hi},s.speed)||
       !live(entity)||!toolkit::call("GET_FRAME_COUNT",{},end)||
       uint32_t(end)!=s.frame||s.tick!=g->frameNo.load()||before.seq!=clockState.seq||
       s.epoch!=clockState.epoch||!motion_fx::ready())return 0;
    if(before.seq){
        s.flags|=SHVI_SAMPLE_FENCE_SEEN;
        s.fence_seq=before.seq;s.fence_us=before.last;s.fence_gap_us=before.gap;
        if(before.gap)s.flags|=SHVI_SAMPLE_FENCE_INTERVAL;
    }
    if(identityOf(entity)!=identity){remember(s,nullptr,nullptr,0);return 0;}
    if(focus!=getFocusEpoch())return 0;
    // Preserve strict ordering even when two reads share a clock quantum.
    if(const auto* previous=find(entity);previous&&previous->identity==identity&&
       previous->tick==s.tick&&previous->stamp>=s.observed_us)return 0;
    if(receipt&&timeUs()>=receipt->until){receipt->stale=true;return 0;}
    remember(s,identity,reader,focus);
    if(!receipt && !t_scriptFrame.sampled){
        t_scriptFrame.epoch=s.epoch;
        t_scriptFrame.frame=s.frame;
        t_scriptFrame.sampled=true;
    }
    static U reportedEpoch{},lastReport{};
    static int reportedCut=-2;
    static uint32_t reportedFocus{};
    if((reportedEpoch!=s.epoch||cut!=reportedCut||focus!=reportedFocus)&&
       (!lastReport||s.observed_us-lastReport>=500000)){
        SHVI_LOG("motion_sample 1.3: epoch=%llu tick=%u frame=%u worker=%lu focusEpoch=%u _IS_CUTSCENE_PLAYING=%d",
                 s.epoch,s.tick,s.frame,GetCurrentThreadId(),focus,cut);
        reportedEpoch=s.epoch;reportedCut=cut;reportedFocus=focus;lastReport=s.observed_us;
    }
    *out=s;
    return 1;
}
__declspec(noinline) static int read(shvi_entity_ref entity,shvi_motion_sample_v1* out){
    return sample(entity,out,_ReturnAddress());
}
static const shvi_motion_samples_v1 api{sizeof(shvi_motion_samples_v1),1,SHVI_MOTION_SAMPLE_ABI_MINOR,read,generation};
} // namespace motion_sample
