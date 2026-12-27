// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only subset of ViceHook gameState. Only the admitted offline script
// turn samples natives. A worker can enable the next sample and read a copy.
// Pause/map/shop/phone have no reliable public reader here: leave them UNKNOWN.
namespace vice_state {
using U=uint64_t;
constexpr uint32_t loading=1, faded=2, fading=4, switching=64, cutscene=128,
    dead=256, menu=2048, notReady=0x80000000u;

struct Flags {
    uint32_t on=notReady,known=notReady;
    void add(uint32_t mask,int value){
        if(value<0)return;
        known|=mask;
        if(value)on|=mask;
        else on&=~mask;
    }
};
struct Snapshot {
    Flags flags;
    U epoch{},stamp{};
    uint32_t frame{};
    bool observed{};
};
static std::atomic<bool> requested{};
static std::mutex publication;
static Snapshot latest;
static U revision{};
static void reset(){
    std::lock_guard lock(publication);
    ++revision;
    latest={};
    requested.store(false,std::memory_order_release);
}

// The Script API stores a boolean in the low byte. A missing binding or a
// malformed value is not a negative result. Stop on an invocation fault.
struct Sample {
    vice_world::Turn turn;
    bool failed{};
    bool live()const{return !failed && turn.live();}
    bool read(const char* name,std::initializer_list<U> args,U& value){
        if(!live() || !vice_world::bound(name))return false;
        if(toolkit::call(name,args,value))return live();
        if(staging.error==SHVI_E_FAILED)failed=true;
        return false;
    }
    int flag(const char* name,std::initializer_list<U> args={}){
        U raw{};
        return read(name,args,raw)?motionFxFlag(raw):-1;
    }
    bool player(shvi_entity_ref& ped){
        if(!read("PLAYER_PED_ID",{},ped.lo))return false;
        ped.hi=staging.result[1];
        return !vice_world::empty(ped);
    }
    void collect(Flags& f){
        f.add(loading,flag("GET_IS_LOADING_SCREEN_ACTIVE"));
        f.add(faded,flag("IS_SCREEN_FADED_OUT"));
        const int in=flag("IS_SCREEN_FADING_IN");
        const int out=flag("IS_SCREEN_FADING_OUT");
        if(in==1 || out==1)f.add(fading,1);
        else if(in==0 && out==0)f.add(fading,0);
        f.add(switching,flag("IS_PLAYER_SWITCH_IN_PROGRESS"));
        f.add(cutscene,flag("_IS_CUTSCENE_PLAYING"));

        shvi_entity_ref ped{},again{};
        if(!player(ped))return;
        auto* identity=motion_sample::identityOf(ped);
        if(!identity || flag("DOES_ENTITY_EXIST",{ped.lo,ped.hi})!=1)return;
        const int dying=flag("IS_PED_DEAD_OR_DYING",{ped.lo,ped.hi,1});
        if(!player(again) || !vice_world::same(ped,again) ||
           motion_sample::identityOf(again)!=identity)return;
        f.add(notReady,0);
        f.add(dead,dying);
    }
};

static void tick(){
    if(!requested.load(std::memory_order_acquire) || !motion_fx::inGameTick)return;
    if(!vice_world::ready()){
        // The script gate can stay open during a partial world handover.
        // Discard prior observations without rearming this frame's probes.
        std::lock_guard lock(publication);
        latest.flags={};
        return;
    }
    Sample sample;
    Snapshot next;
    next.epoch=sample.turn.epoch;
    next.stamp=GetTickCount64();
    U raw{};
    // The host already reads the frame before dispatch in the integrated
    // profile. A maintenance turn in a stopped frame must not renew freshness.
    if(motion_sample::clockRead && motion_sample::entering.epoch==next.epoch){
        next.frame=motion_sample::entering.frame;
        next.observed=true;
    }else if(sample.read("GET_FRAME_COUNT",{},raw)){
        next.frame=uint32_t(raw);
        next.observed=true;
    }
    U version{};
    {
        std::lock_guard lock(publication);
        if(!requested.load(std::memory_order_relaxed))return;
        if(next.observed && latest.observed && latest.epoch==next.epoch && latest.frame==next.frame)return;
        version=revision;
    }
    if(next.observed){
        sample.collect(next.flags);
        if(!sample.read("GET_FRAME_COUNT",{},raw) || uint32_t(raw)!=next.frame || !sample.live())
            next.flags={};
    }
    std::lock_guard lock(publication);
    if(revision==version)latest=next;
}

static Flags current(){
    // Serialize access to Core with service withdrawal. No native is invoked
    // under either mutex, and readers never access script-owned frame objects.
    std::lock_guard service(serviceMutex);
    if(!vice_world::published() || !g_pluginsRun.load(std::memory_order_acquire))return {};
    std::lock_guard lock(publication);
    const U now=GetTickCount64();
    Flags f;
    if(latest.observed && now>=latest.stamp && now-latest.stamp<250)f=latest.flags;
    f.add(menu,vice_control::stacked.load(std::memory_order_acquire)!=0);
    return f;
}
} // namespace vice_state

SHVIX uint32_t gameState(uint32_t* known){
    // A first request on the script thread need not wait a whole frame.
    // All subsequent reads, including those in plugin callbacks, use the copy.
    using namespace vice_state;
    if(!requested.exchange(true,std::memory_order_acq_rel) && motion_fx::inGameTick)tick();
    const auto f=current();
    if(known)*known=f.known;
    return f.on;
}
