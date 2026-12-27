// SPDX-License-Identifier: GPL-3.0-or-later
namespace motion_control {
using U=uint64_t;
using Ref=shvi_entity_ref;
using Sample=shvi_motion_sample_v1;
using Receipt=shvi_move_receipt_v1;
using motion_sample::clockState;
using motion_sample::timeUs;
static bool same(Ref a,Ref b){return a.lo==b.lo&&a.hi==b.hi;}
struct Record {
    std::atomic<void*> owner{};
    U epoch{},id{},fence{},until{},generation{};
    Ref entity{};
    uint32_t frame{},source{};
    bool sent{},stopped{},hasBaseline{};
    uint32_t focus{};
    Sample baseline{};
};
// The general receipt budget is unchanged. Only a confirmed PLAYER_PED_ID
// can claim the tail. The second position lets a new player issue a command
// while the previous player's last receipt is still observable.
static constexpr unsigned generalCount=64, playerCount=2;
static Record slots[generalCount+playerCount]{};
static U serial{};
static void removeOwner(void* owner){
    if(!owner)return;
    for(auto& slot:slots){
        auto expected=owner;
        slot.owner.compare_exchange_strong(expected,nullptr);
    }
}
static bool ready(){
    return motion_fx::ready()&&motion_fx::worldReady&&clockState.epoch&&!motion_sample::reading;
}
static uint32_t capabilities(){
    if(!ready()||ApiNativeExists(EngineHash("SET_ENTITY_VELOCITY"))!=1)return 0;
    unsigned flags=SHVI_MOVE_FRAME;
    if(clockState.seq)flags|=SHVI_MOVE_FENCE;
    if(ApiNativeExists(EngineHash("APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS"))==1)flags|=SHVI_MOVE_IMPULSE;
    if(ApiNativeExists(EngineHash("APPLY_FORCE_TO_ENTITY"))==1)flags|=SHVI_MOVE_ENTITY_IMPULSE;
    return flags;
}
static int check(const char* name,std::initializer_list<U> args){
    U bits{};
    return toolkit::call(name,args,bits)?motionFxFlag(bits):-1;
}
static int allowed(Ref e,bool& player,bool generalAvailable){
    U ped{};
    if(!toolkit::call("PLAYER_PED_ID",{},ped)||!ped)return SHVI_MOVE_BUSY;
    player=same(e,{ped,staging.result[1]});
    // The actor cannot choose its lane. Reject overflow before doing
    // additional collision and mission reads for ordinary entities.
    if(!player&&!generalAvailable)return SHVI_MOVE_BUSY;
    const auto args={e.lo,e.hi};
    if(!motion_sample::live(e)||check("IS_ENTITY_DEAD",args)!=0||
       check("IS_ENTITY_ATTACHED",args)!=0)return SHVI_MOVE_PROTECTED;
    if(check("HAS_COLLISION_LOADED_AROUND_ENTITY",args)!=1||
       check("IS_ENTITY_WAITING_FOR_WORLD_COLLISION",args)!=0||
       check("GET_ENTITY_COLLISION_DISABLED",args)!=0)return SHVI_MOVE_COLLISION_UNREADY;
    if(player){
        if(check("IS_PLAYER_SWITCH_IN_PROGRESS",{})!=0||check("GET_IS_LOADING_SCREEN_ACTIVE",{})!=0||
           check("_IS_CUTSCENE_PLAYING",{})!=0||check("IS_SCREEN_FADED_IN",{})!=1)
            return SHVI_MOVE_PROTECTED;
    }else{
        if(check("IS_ENTITY_A_MISSION_ENTITY",args)!=0)return SHVI_MOVE_PROTECTED;
        const int isPed=check("IS_ENTITY_A_PED",args);
        if(isPed<0||(isPed&&check("IS_PED_A_PLAYER",args)!=0))return SHVI_MOVE_PROTECTED;
    }
    return SHVI_MOVE_OK;
}
static bool duplicate(const Record& slot,const Sample& s,uint32_t source){
    if(slot.epoch!=s.epoch||!same(slot.entity,s.entity))return false;
    if(slot.frame==s.frame)return true;
    return (source==SHVI_MOVE_FENCE||slot.source==SHVI_MOVE_FENCE)&&slot.fence==s.fence_seq;
}
enum class Op { Velocity, Center, Entity };
static int issue(void* caller,Op op,const Sample* sample,uint32_t source,
                 float x,float y,float z,Receipt* out,uint32_t space=SHVI_FORCE_WORLD,bool (*commit)(void*)=nullptr){
    if(!out||out->size<sizeof(Receipt))return SHVI_MOVE_INVALID;
    Receipt reply{};reply.size=sizeof(reply);reply.source=source;
    auto done=[&](int result){reply.status=result;*out=reply;return result;};
    if(source!=SHVI_MOVE_FRAME&&source!=SHVI_MOVE_FENCE)return done(SHVI_MOVE_UNSUPPORTED);
    if(space!=SHVI_FORCE_WORLD&&space!=SHVI_FORCE_BODY)return done(SHVI_MOVE_UNSUPPORTED);
    if(!sample||sample->size<sizeof(Sample)||!std::isfinite(x)||!std::isfinite(y)||
       !std::isfinite(z)||!sample->entity.lo||!(sample->flags&SHVI_SAMPLE_SCRIPT_READ))
        return done(SHVI_MOVE_INVALID);
    if(!ready())return done(SHVI_MOVE_BUSY);
    void* owner=canvasOwner(caller);
    if(!owner)return done(SHVI_MOVE_PROTECTED);
    const uint32_t flags=capabilities();
    if(!(flags&source)||(op==Op::Center&&!(flags&SHVI_MOVE_IMPULSE))||
       (op==Op::Entity&&!(flags&SHVI_MOVE_ENTITY_IMPULSE)))return done(SHVI_MOVE_UNSUPPORTED);
    const Sample s=*sample;
    if(s.epoch!=clockState.epoch||s.tick!=g->frameNo.load()||s.fence_seq!=clockState.seq||
       (source==SHVI_MOVE_FENCE&&!(s.flags&SHVI_SAMPLE_FENCE_SEEN)))
        return done(SHVI_MOVE_STALE);
    const U generation=motion_sample::generationOf(&s);
    if(!generation)return done(SHVI_MOVE_STALE);
    Record* prior=nullptr;
    Record* general=nullptr;
    Record* reserved=nullptr;
    const auto now=timeUs();
    for(unsigned i=0;i<generalCount+playerCount;++i){
        auto& it=slots[i];
        if(duplicate(it,s,source))return done(SHVI_MOVE_DUPLICATE);
        Record*& candidate=i<generalCount?general:reserved;
        if(it.epoch==s.epoch&&same(it.entity,s.entity)){
            prior=&it;
            candidate=&it;
        }else if(!candidate&&(it.epoch!=s.epoch||
                 (it.until<=now&&it.frame!=s.frame&&(!s.fence_seq||it.fence!=s.fence_seq)))){
            candidate=&it;
        }
    }
    if((!general&&!reserved)||serial==UINT64_MAX)return done(SHVI_MOVE_BUSY);
    const auto focus=getFocusEpoch();
    if(!focus)return done(SHVI_MOVE_BUSY);
    motion_sample::Saved saved;
    bool player=false;
    const int guard=allowed(s.entity,player,general!=nullptr);
    if(guard!=SHVI_MOVE_OK)return done(guard);
    Record* slot=player&&reserved?reserved:general;
    if(!slot)return done(SHVI_MOVE_BUSY);
    U current{};
    if((player&&check("IS_PLAYER_SWITCH_IN_PROGRESS",{})!=0)||
       !toolkit::call("PLAYER_PED_ID",{},current)||!current||
       player!=same(s.entity,{current,staging.result[1]}))return done(SHVI_MOVE_STALE);
    U frame{};
    if(!toolkit::call("GET_FRAME_COUNT",{},frame)||uint32_t(frame)!=s.frame||
       clockState.seq!=s.fence_seq||clockState.epoch!=s.epoch)return done(SHVI_MOVE_STALE);
    // Consume before dispatch. A failed invocation may have partially run.
    if(getFocusEpoch()!=focus||motion_sample::generationOf(&s)!=generation)return done(SHVI_MOVE_STALE);
    if(commit&&!commit(owner))return done(SHVI_MOVE_STALE);
    // A role change can move this same entity between lanes. Retire only
    // its own prior receipt and only after every guard has passed. Never
    // evict another entity or leave two deduplication records for one ref.
    if(prior&&prior!=slot){
        prior->owner.store(nullptr);
        prior->epoch=prior->id=0;
    }
    const auto* seen=motion_sample::find(s.entity);
    // A legacy one-sample observation still has a submission focus.
    // Only a sample owned by this caller can provide a two-sample delta.
    slot->focus=focus;
    slot->hasBaseline=seen&&seen->reader==owner&&seen->focus==focus;
    slot->baseline=slot->hasBaseline?seen->latest:Sample{};
    slot->generation=generation;
    slot->owner.store(owner);
    slot->epoch=s.epoch;slot->entity=s.entity;slot->frame=s.frame;slot->source=source;
    slot->fence=s.fence_seq;slot->until=timeUs()+1000000;slot->id=++serial;
    if(player)motion_sample::retainPlayer(generation,slot->until);
    slot->stopped=slot->sent=false;reply.id=slot->id;
    const U xy=shvi_f2u(x)|(shvi_f2u(y)<<32);
    U unused{};
    switch(op){
    case Op::Velocity:
        slot->sent=toolkit::call("SET_ENTITY_VELOCITY",{s.entity.lo,s.entity.hi,xy,shvi_f2u(z)},unused);
        break;
    case Op::Center:
        slot->sent=toolkit::call("APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS",
            {s.entity.lo,s.entity.hi,1,xy,shvi_f2u(z),0,0,1,0},unused);
        break;
    case Op::Entity:
        // MR1 observed presets only. Two zero cells encode the offset,
        // followed by component zero and the five native boolean cells.
        slot->sent=toolkit::call("APPLY_FORCE_TO_ENTITY",
            {s.entity.lo,s.entity.hi,1,xy,shvi_f2u(z),0,0,0,space,1,1,0,1},unused);
        break;
    }
    reply.dispatched=slot->sent?1u:0u;
    return done(slot->sent?SHVI_MOVE_OK:SHVI_MOVE_FAILED);
}
static Record* lookup(U id,void* caller){
    if(!id||!ready())return nullptr;
    void* owner=canvasOwner(caller);
    if(owner)for(auto& s:slots)
        if(s.id==id&&s.owner.load()==owner&&s.epoch==clockState.epoch&&timeUs()<s.until)return &s;
    return nullptr;
}
static int observeFor(void* caller,U id,Sample* out){
    auto* s=lookup(id,caller);
    if(!s)return SHVI_MOVE_STALE;
    // A command predating a focus transition cannot prove movement in
    // another session. Preserve legacy callers without a reader baseline.
    const auto focus=s->focus;
    const auto generation=s->generation;
    if(!focus || focus!=getFocusEpoch())return SHVI_MOVE_STALE;
    if(s->stopped)return SHVI_MOVE_STOPPED;
    if(!s->sent)return SHVI_MOVE_FAILED;
    if(!out||out->size<sizeof(*out))return SHVI_MOVE_INVALID;
    Sample next{};next.size=sizeof(next);
    motion_sample::ReceiptRead request{s->generation,s->fence,s->until,s->frame,s->source==SHVI_MOVE_FENCE};
    if(!motion_sample::sample(s->entity,&next,caller,&request)){
        if(request.stale)return SHVI_MOVE_STALE;
        return request.busy?SHVI_MOVE_BUSY:SHVI_MOVE_NO_DATA;
    }
    if(s->id!=id||s->generation!=generation||s->focus!=focus||
       focus!=getFocusEpoch()||s->stopped||!s->sent||
       !same(next.entity,s->entity)||next.epoch!=s->epoch||s->owner.load()!=canvasOwner(caller)||
       motion_sample::generationOf(&next)!=generation||timeUs()>=s->until)return SHVI_MOVE_STALE;
    *out=next;
    return SHVI_MOVE_OK;
}
__declspec(noinline) static int observe(U id,Sample* out){
    return observeFor(_ReturnAddress(),id,out);
}
__declspec(noinline) static int measure(U id,shvi_move_measurement_v1* out){
    if(!out||out->size<sizeof(*out))return SHVI_MOVE_INVALID;
    void* caller=_ReturnAddress();
    auto* s=lookup(id,caller);
    if(!s||!s->hasBaseline||!s->focus||s->focus!=getFocusEpoch())return SHVI_MOVE_STALE;
    shvi_move_measurement_v1 m{};
    m.size=sizeof(m);m.id=id;m.generation=s->generation;m.before=s->baseline;
    m.after.size=sizeof(m.after);
    const int rc=observeFor(caller,id,&m.after);
    if(rc!=SHVI_MOVE_OK)return rc;
    const auto& a=m.before;
    const auto& b=m.after;
    if(!s->focus||s->focus!=getFocusEpoch()||s->id!=id||!same(a.entity,b.entity)||
       a.epoch!=b.epoch||a.frame!=s->frame||b.observed_us<=a.observed_us||
       !(a.flags&b.flags&SHVI_SAMPLE_FOREGROUND))return SHVI_MOVE_STALE;
    m.frames=b.frame-a.frame;
    if(!m.frames||m.frames>=0x80000000u)return SHVI_MOVE_STALE;
    m.elapsed_us=b.observed_us-a.observed_us;
    m.dx=b.x-a.x;m.dy=b.y-a.y;m.dz=b.z-a.z;
    m.distance=std::hypot(m.dx,m.dy,m.dz);
    m.dvx=b.vx-a.vx;m.dvy=b.vy-a.vy;m.dvz=b.vz-a.vz;
    if(!std::isfinite(m.distance)||!std::isfinite(m.dvx)||!std::isfinite(m.dvy)||
       !std::isfinite(m.dvz))return SHVI_MOVE_NO_DATA;
    *out=m;
    return SHVI_MOVE_OK;
}
__declspec(noinline) static int stop(U id){
    auto* s=lookup(id,_ReturnAddress());
    if(!s)return SHVI_MOVE_STALE;
    s->stopped=true;return SHVI_MOVE_OK;
}
__declspec(noinline) static int velocity(const Sample* s,uint32_t source,float x,float y,float z,Receipt* r){
    return issue(_ReturnAddress(),Op::Velocity,s,source,x,y,z,r);
}
__declspec(noinline) static int impulse(const Sample* s,uint32_t source,float x,float y,float z,Receipt* r){
    return issue(_ReturnAddress(),Op::Center,s,source,x,y,z,r);
}
__declspec(noinline) static int entityImpulse(const Sample* s,uint32_t source,uint32_t space,
                                              float x,float y,float z,Receipt* r){
    return issue(_ReturnAddress(),Op::Entity,s,source,x,y,z,r,space);
}
static const shvi_motion_control_v1 api{sizeof(shvi_motion_control_v1),1,3,capabilities,
                                        velocity,observe,stop,impulse,entityImpulse,measure};
} // namespace motion_control
