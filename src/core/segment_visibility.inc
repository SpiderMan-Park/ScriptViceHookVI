// SPDX-License-Identifier: GPL-3.0-or-later
// Bounded, read-only collision observations. No synchronous probes, camera
// movement, line drawing, depth access or deferred plugin callbacks.
namespace segment_visibility {
using U=uint64_t;
using P=shvi_los_point_v1;
using S=shvi_los_segment_v1;
using R=shvi_los_result_v1;
using Ref=shvi_entity_ref;
using T=shvi_los_target_v1;
using toolkit::call;
struct View {
    U epoch{},session{},token{},cameraSerial{};
    Ref player{};
    void* actor{};
    P eye{};
    uint32_t frame{},focus{};
};
struct Job {
    View view{};
    S s{};
    U time{};
    T target{};
    P origin{};
    uint32_t tickets[6]{},tested{},hits{},nearHits{},lastPoll{};
    bool failed{},polled{};
    bool pending()const{
        for(auto id:tickets)if(id)return true;
        return false;
    }
};
struct Client {
    std::atomic<void*> owner{};
    uint32_t frame{},cursor{};
    U last{};
    bool queried{};
    // These are completed observations only. Their original time, frame,
    // target identity and camera are immutable, even on repeated reuse.
    Job complete[SHVI_LOS_BATCH]{};
};
static Client clients[8];
struct Slot {Client* client{};Job job{};};
static Slot slots[8];
struct Budget {U epoch{};uint32_t frame{},starts{},polls{};};
static Budget budget{};
static void removeOwner(void* owner){
    if(!owner)return;
    for(auto& c:clients){auto p=owner;c.owner.compare_exchange_strong(p,nullptr);}
}
static void clear(Client& c){
    for(auto& s:slots)if(s.client==&c)s={};
    c.queried=false;c.cursor=0;c.last=0;
    for(auto& j:c.complete)j={};
}
static void reset(){
    for(auto& c:clients){clear(c);c.owner.store(nullptr);}
    budget={};
}
static Client* acquire(void* owner,U now){
    Client* freeSlot=nullptr;
    for(auto& c:clients){
        void* p=c.owner.load();
        if(p==owner)return &c;
        if(!freeSlot&&(!p||now-c.last>1000))freeSlot=&c;
    }
    if(freeSlot){clear(*freeSlot);freeSlot->owner.store(owner);}
    return freeSlot;
}
static U xy(P p){return shvi_f2u(p.x)|(shvi_f2u(p.y)<<32);}
static P mid(P a,P b){return {(a.x+b.x)*.5f,(a.y+b.y)*.5f,(a.z+b.z)*.5f};}
static float distance(P a,P b){return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);}
static bool valid(P p){return std::abs(p.x)<30000&&std::abs(p.y)<30000&&std::abs(p.z)<8000;}
static bool valid(S s,P eye){
    const float n=distance(s.a,s.b);
    if(!s.key||!valid(s.a)||!valid(s.b)||n<.01f||n>SHVI_LOS_MAX_LENGTH)return false;
    for(auto p:{s.a,mid(s.a,s.b),s.b}){
        const float r=distance(eye,p);
        if(r<.05f||r>SHVI_LOS_MAX_RANGE)return false;
    }
    return true;
}
static bool specified(const T& t){
    return t.entity.lo||t.entity.hi||t.epoch||t.generation;
}
static bool sameTarget(const T& a,const T& b){
    return motion_control::same(a.entity,b.entity)&&a.epoch==b.epoch&&a.generation==b.generation;
}
// Only accept this tick's observation of a non-player ped or vehicle.
// The origin is re-read independently. A guessed reference, foreign epoch
// or a caller-supplied radius can never enlarge the endpoint exception.
static bool verifyTarget(const T& t,const View& v,P b,P& origin){
    const Ref e=t.entity;
    if(!e.lo||!t.epoch||!t.generation||v.epoch!=t.epoch||motion_control::same(e,v.player))return false;
    const auto* seen=motion_sample::find(e);
    if(!seen||seen->generation!=t.generation||seen->tick!=g->frameNo.load()||
       seen->identity!=motion_sample::identityOf(e)||!motion_sample::live(e))return false;
    const int ped=motion_control::check("IS_ENTITY_A_PED",{e.lo,e.hi});
    if(ped<0)return false;
    if(ped){
        if(motion_control::check("IS_PED_A_PLAYER",{e.lo,e.hi})!=0)return false;
    }else if(motion_control::check("IS_ENTITY_A_VEHICLE",{e.lo,e.hi})!=1)return false;
    return motion_sample::point("GET_ENTITY_COORDS",e,origin.x,origin.y,origin.z)&&
           valid(origin)&&(origin.x||origin.y||origin.z)&&
           distance(origin,b)<=SHVI_LOS_TARGET_ORIGIN_TOLERANCE&&
           seen->identity==motion_sample::identityOf(e);
}
static bool nearEnd(const Job& j,unsigned k,Ref ref,P hit){
    if((k!=2&&k!=3)||!j.target.generation||!motion_control::same(j.target.entity,ref)||
       !valid(hit)||!(hit.x||hit.y||hit.z)||distance(j.s.b,hit)>SHVI_LOS_TARGET_RADIUS||
       distance(j.origin,hit)>SHVI_LOS_TARGET_RADIUS)return false;
    const P a=k==2?j.view.eye:j.s.a,b=j.s.b;
    const P d{b.x-a.x,b.y-a.y,b.z-a.z};
    const float dd=d.x*d.x+d.y*d.y+d.z*d.z;
    if(!(dd>0))return false;
    const float u=((hit.x-a.x)*d.x+(hit.y-a.y)*d.y+(hit.z-a.z)*d.z)/dd;
    if(!(u>0&&u<=1))return false;
    const P projected{a.x+u*d.x,a.y+u*d.y,a.z+u*d.z};
    return distance(projected,hit)<=.025f;
}
static unsigned coverage(P eye,const S& s){
    const P m=mid(s.a,s.b);
    for(auto p:{eye,s.a,m,s.b,mid(eye,s.a),mid(eye,m),mid(eye,s.b)}){
        const int loaded=motion_control::check("HAS_COLLISION_LOADED_AROUND_POSITION",{xy(p),shvi_f2u(p.z)});
        if(loaded<0)return SHVI_LOS_NATIVE;
        if(!loaded)return SHVI_LOS_UNLOADED;
    }
    return SHVI_LOS_OK;
}
static bool position(P& p){
    U bits{};
    if(!call("GET_FINAL_RENDERED_CAM_COORD",{},bits))return false;
    p={shvi_u2f(bits),shvi_u2f(bits>>32),shvi_u2f(staging.result[1])};
    return valid(p)&&(p.x||p.y||p.z);
}
static bool view(void* owner,U token,View& v){
    v.epoch=motion_sample::clockState.epoch;v.session=camera_lease::session;
    v.token=token;v.cameraSerial=camera_lease::serial;v.focus=getFocusEpoch();
    if(!v.focus||camera_lease::inside||camera_lease::paused)return false;
    if(token){
        if(!camera_lease::canRun()||camera_lease::state.token!=token||
           camera_lease::holder.load()!=owner)return false;
        camera_lease::Context context;
        if(!camera_lease::owned(context,owner,token))return false;
    }else if(camera_lease::state.token||motion_control::check("IS_GAMEPLAY_CAM_RENDERING",{})!=1)return false;
    U first{};
    if(motion_control::check("_IS_CUTSCENE_PLAYING",{})!=0||
       motion_control::check("IS_PLAYER_SWITCH_IN_PROGRESS",{})!=0||
       motion_control::check("IS_SCREEN_FADED_IN",{})!=1||
       !call("PLAYER_PED_ID",{},first))return false;
    v.player={first,staging.result[1]};
    if(!first||!(v.actor=motion_sample::identityOf(v.player))||!motion_sample::live(v.player)||
       !position(v.eye))return false;
    if(token){
        const auto& p=camera_lease::state.pose;
        if(distance(v.eye,{p.x,p.y,p.z})>SHVI_LOS_EYE_TOLERANCE||
           !motion_control::same(v.player,camera_lease::state.player))return false;
    }
    return true;
}
static bool sameView(const View& a,const View& b){
    return a.epoch==b.epoch&&a.session==b.session&&a.token==b.token&&a.cameraSerial==b.cameraSerial&&a.focus==b.focus&&
           a.actor==b.actor&&motion_control::same(a.player,b.player);
}
static bool expired(const Job& j,U now,uint32_t frame){
    if(j.target.generation)return now-j.time>SHVI_LOS_TARGET_MAX_AGE_MS||uint32_t(frame-j.view.frame)>1;
    return now-j.time>SHVI_LOS_MAX_AGE_MS||uint32_t(frame-j.view.frame)>SHVI_LOS_MAX_AGE_FRAMES;
}
static bool frameNumber(uint32_t& frame){
    U word{};
    if(!call("GET_FRAME_COUNT",{},word))return false;
    frame=uint32_t(word);
    const U epoch=motion_sample::clockState.epoch;
    if(budget.epoch!=epoch||budget.frame!=frame)budget={epoch,frame};
    return true;
}
// Never poll a ticket more than once per game frame. A terminal invalid
// result is unknown. Never infer a miss from zero-initialized output.
static void poll(Job& j,uint32_t frame){
    if(j.polled&&j.lastPoll==frame)return;
    j.polled=true;j.lastPoll=frame;
    for(unsigned k=0;k<6;++k){
        auto& id=j.tickets[k];
        if(!id||budget.polls>=SHVI_LOS_POLLS_PER_FRAME)continue;
        ++budget.polls;
        alignas(16) U hit[4]{~U(0)};
        alignas(16) float p[4]{},n[4]{};
        alignas(16) Ref ref{};
        U state{};
        const bool ok=call("GET_SHAPE_TEST_RESULT",{id,shvi_p2u(hit),shvi_p2u(p),
                           shvi_p2u(n),shvi_p2u(&ref),0},state);
        if(ok&&uint32_t(state)==1)continue;
        id=0;
        if(!ok||uint32_t(state)!=2||uint8_t(hit[0])>1||
           (!uint8_t(hit[0])&&(ref.lo||ref.hi))){j.failed=true;continue;}
        j.tested|=1u<<k;
        if(uint8_t(hit[0])){
            j.hits|=1u<<k;
            if(nearEnd(j,k,ref,{p[0],p[1],p[2]}))j.nearHits|=1u<<k;
        }
    }
}
static bool unique(uint32_t id){
    bool good=true;
    for(auto& slot:slots)if(slot.client)
        for(auto& other:slot.job.tickets)if(other==id){
            other=0;slot.job.failed=true;good=false;
        }
    return good;
}
static unsigned inFlight(){
    unsigned n=0;
    for(auto& slot:slots)if(slot.client)
        for(auto id:slot.job.tickets)if(id)++n;
    return n;
}
static void start(Job& j,shvi_los_usage_v1& usage){
    const P m=mid(j.s.a,j.s.b);
    // The extra full paths ignore only the target, not the player.
    // A nearer target cannot hide a second collider on the way to B.
    const P end[]{j.s.a,m,j.s.b,j.s.b,j.s.b,j.s.b};
    for(unsigned k=0;k<(j.target.generation?6u:4u);++k){
        const auto ref=k>=4?j.target.entity:j.view.player;
        const P a=(k==3||k==5)?j.s.a:j.view.eye,b=end[k];
        U raw{};
        ++budget.starts;++usage.starts;
        if(!call("START_SHAPE_TEST_LOS_PROBE",{xy(a),shvi_f2u(a.z),xy(b),shvi_f2u(b.z),
             0xffffffffu,ref.lo,ref.hi,7},raw)||!uint32_t(raw)||uint32_t(raw)==UINT32_MAX||
             !unique(uint32_t(raw))){j.failed=true;++usage.start_failures;break;}
        j.tickets[k]=uint32_t(raw);
    }
}
// Complete outstanding probes even if the consumer stops submitting.
// Do not touch a native ticket from a different world or after its TTL.
static void reap(){
    bool any=false;
    for(const auto& slot:slots)if(slot.client){any=true;break;}
    if(!any)return;
    if(!motion_control::ready()){reset();return;}
    motion_sample::Saved saved;
    uint32_t frame{};
    if(!frameNumber(frame)){reset();return;}
    const U now=GetTickCount64();
    for(auto& slot:slots)if(slot.client){
        auto& j=slot.job;
        if(!slot.client->owner.load()||now-slot.client->last>SHVI_LOS_MAX_AGE_MS*2||
           j.view.epoch!=budget.epoch||j.view.session!=camera_lease::session){
            slot={};continue;
        }
        if(expired(j,now,frame)){
            // Keep metadata for TIMEOUT reporting but never poll or reserve
            // admission capacity for a ticket past its original lifetime.
            for(auto& ticket:j.tickets)ticket=0;
            continue;
        }
        if(j.pending())poll(j,frame);
    }
}
static void answer(Job& j,const View& v,S s,const T& t,R& out,U now){
    out={s.key,SHVI_LOS_UNKNOWN,SHVI_LOS_OK,j.view.frame,uint32_t(now-j.time),j.tested,j.hits};
    if(!sameView(j.view,v)||!sameTarget(j.target,t)){out.state=SHVI_LOS_EXPIRED;out.reason=SHVI_LOS_SESSION;return;}
    if(expired(j,now,v.frame)){out.state=SHVI_LOS_EXPIRED;out.reason=SHVI_LOS_TIMEOUT;return;}
    if(distance(j.view.eye,v.eye)>SHVI_LOS_EYE_TOLERANCE||
       distance(j.s.a,s.a)>SHVI_LOS_POINT_TOLERANCE||distance(j.s.b,s.b)>SHVI_LOS_POINT_TOLERANCE){
        out.state=SHVI_LOS_EXPIRED;out.reason=SHVI_LOS_MOVED;return;
    }
    if(j.failed){out.reason=SHVI_LOS_NATIVE;return;}
    if(t.generation){
        P origin{};
        if(!verifyTarget(t,v,s.b,origin)){
            out.state=SHVI_LOS_EXPIRED;out.reason=SHVI_LOS_SESSION;return;
        }
        if(distance(origin,j.origin)>SHVI_LOS_TARGET_DRIFT||
           distance(j.view.eye,v.eye)>SHVI_LOS_TARGET_DRIFT||
           distance(j.s.a,s.a)>SHVI_LOS_TARGET_DRIFT||distance(j.s.b,s.b)>SHVI_LOS_TARGET_DRIFT){
            out.state=SHVI_LOS_EXPIRED;out.reason=SHVI_LOS_MOVED;return;
        }
    }
    if(j.hits&~j.nearHits){out.state=SHVI_LOS_OCCLUDED;return;}
    if(j.pending()){out.state=SHVI_LOS_PENDING;return;}
    if(j.tested!=(t.generation?SHVI_LOS_TARGET_TESTS:15u)){out.reason=SHVI_LOS_NATIVE;return;}
    if(j.view.frame!=v.frame)out.reason=coverage(v.eye,s);
    if(out.reason==SHVI_LOS_OK)out.state=SHVI_LOS_VISIBLE;
}
static bool supported(){
    for(auto name:{"GET_FINAL_RENDERED_CAM_COORD","GET_FRAME_COUNT","HAS_COLLISION_LOADED_AROUND_POSITION",
                  "START_SHAPE_TEST_LOS_PROBE","GET_SHAPE_TEST_RESULT"})
        if(ApiNativeExists(EngineHash(name))!=1)return false;
    return true;
}
static bool complete(const Job& j,const R& r){
    return !j.failed&&!j.pending()&&r.reason==SHVI_LOS_OK&&
           (r.state==SHVI_LOS_VISIBLE||r.state==SHVI_LOS_OCCLUDED)&&
           j.tested==(j.target.generation?SHVI_LOS_TARGET_TESTS:15u);
}
static bool identical(P a,P b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
static int queryImpl(void* caller,U token,const S* input,const T* targets,uint32_t count,R* results,
                     uint32_t limit=SHVI_LOS_STARTS_PER_FRAME,shvi_los_usage_v1* report=nullptr){
    if(!input||!results||!count||count>SHVI_LOS_BATCH||!motion_control::ready())return 0;
    void* owner=canvasOwner(caller);
    if(!owner)return 0;
    motion_sample::Saved saved;
    shvi_los_usage_v1 usage{};
    usage.limit=limit>SHVI_LOS_STARTS_PER_FRAME?SHVI_LOS_STARTS_PER_FRAME:limit;
    if(report)*report=usage;
    S batch[SHVI_LOS_BATCH]{};
    T ends[SHVI_LOS_BATCH]{};
    for(unsigned i=0;i<count;++i){batch[i]=input[i];if(targets)ends[i]=targets[i];}
    auto unknown=[&](unsigned reason){
        for(unsigned i=0;i<count;++i)results[i]={batch[i].key,SHVI_LOS_UNKNOWN,reason};
        return 1;
    };
    if(!supported())return unknown(SHVI_LOS_UNSUPPORTED);
    const U now=GetTickCount64();
    View v{};
    if(!frameNumber(v.frame))return unknown(SHVI_LOS_NATIVE);
    usage.frame=v.frame;usage.frame_starts=budget.starts;usage.in_flight=inFlight();
    if(report)*report=usage;
    Client* client=acquire(owner,now);
    if(!client)return unknown(SHVI_LOS_BUDGET);
    auto& c=*client;
    if(c.queried&&c.frame==v.frame)return unknown(SHVI_LOS_REPEAT);
    c.queried=true;c.frame=v.frame;c.last=now;
    if(!view(owner,token,v)){
        for(auto& old:c.complete)old={};
        for(auto& slot:slots)if(slot.client==client)slot.job.failed=true;
        return unknown(SHVI_LOS_VIEW);
    }
    unknown(SHVI_LOS_BUDGET);
    for(unsigned i=0;i<count;++i){
        if(!valid(batch[i],v.eye))results[i].reason=SHVI_LOS_INVALID;
        for(unsigned k=0;k<i;++k)if(batch[k].key==batch[i].key)
            results[k].reason=results[i].reason=SHVI_LOS_INVALID;
    }
    // A cache hit still needs the current view, live target, unchanged
    // geometry, collision coverage and the original age checks. Never use
    // this cache to turn a failed, partial or absent sample into VISIBLE.
    Job keep[SHVI_LOS_BATCH]{};
    bool reused[SHVI_LOS_BATCH]{};
    for(auto& old:c.complete){
        if(!old.s.key||expired(old,now,v.frame)||!sameView(old.view,v)||
           !identical(old.view.eye,v.eye))continue;
        unsigned i=0;
        while(i<count&&batch[i].key!=old.s.key)++i;
        if(i==count||results[i].reason==SHVI_LOS_INVALID||!sameTarget(old.target,ends[i])||
           !identical(old.s.a,batch[i].a)||!identical(old.s.b,batch[i].b))continue;
        answer(old,v,batch[i],ends[i],results[i],now);
        if(results[i].state==SHVI_LOS_OCCLUDED){
            const auto check=coverage(v.eye,batch[i]);
            if(check!=SHVI_LOS_OK){
                results[i].state=SHVI_LOS_UNKNOWN;results[i].reason=check;
            }
        }
        if(complete(old,results[i])){keep[i]=old;reused[i]=true;}
    }
    unsigned outstanding=0;
    for(auto& slot:slots)if(slot.client==client){
        auto& j=slot.job;
        unsigned i=0;
        while(i<count&&batch[i].key!=j.s.key)++i;
        const bool found=i<count&&results[i].reason!=SHVI_LOS_INVALID;
        if(found){
            answer(j,v,batch[i],ends[i],results[i],now);
            keep[i]=complete(j,results[i])?j:Job{};
            reused[i]=false;
        }
        if(!j.pending()||expired(j,now,v.frame)){slot={};continue;}
        if(!found||results[i].state==SHVI_LOS_EXPIRED)j.failed=true;
        ++outstanding;
    }
    // Reserve a full segment before launching. The shared cap covers both
    // legacy services and this optional request, including prior live tickets.
    const unsigned first=c.cursor%count;
    unsigned attempts=0;
    for(unsigned k=0;k<count&&attempts<4&&outstanding<4;++k){
        if(usage.starts+SHVI_LOS_STANDARD_STARTS>usage.limit||
           budget.starts+SHVI_LOS_STANDARD_STARTS>SHVI_LOS_STARTS_PER_FRAME)break;
        const unsigned i=(first+k)%count;
        const auto s=batch[i];
        auto& out=results[i];
        if(out.reason==SHVI_LOS_INVALID||keep[i].s.key)continue;
        const bool targeted=specified(ends[i]);
        const unsigned cost=targeted?SHVI_LOS_TARGET_STARTS:SHVI_LOS_STANDARD_STARTS;
        if(usage.starts+cost>usage.limit||budget.starts+cost>SHVI_LOS_STARTS_PER_FRAME||
           inFlight()+cost>SHVI_LOS_MAX_IN_FLIGHT)continue;
        Slot* empty=nullptr;
        bool exists=false;
        for(auto& slot:slots){
            if(slot.client==client&&slot.job.s.key==s.key)exists=true;
            if(!slot.client&&!empty)empty=&slot;
        }
        if(exists||!empty)continue;
        ++attempts;c.cursor=(i+1)%count;
        P origin{};
        if(targeted&&!verifyTarget(ends[i],v,s.b,origin)){
            out={s.key,SHVI_LOS_UNKNOWN,SHVI_LOS_INVALID};continue;
        }
        const unsigned reason=coverage(v.eye,s);
        if(reason!=SHVI_LOS_OK){out={s.key,SHVI_LOS_UNKNOWN,reason};continue;}
        auto& j=empty->job;
        empty->client=client;
        j={};j.s=s;j.view=v;j.time=now;j.target=ends[i];j.origin=origin;
        start(j,usage);
        const unsigned previousPolls=budget.polls;
        poll(j,v.frame);
        usage.polls+=budget.polls-previousPolls;
        answer(j,v,s,ends[i],out,now);
        if(complete(j,out))keep[i]=j;
        const bool failed=j.failed;
        if(j.pending())++outstanding;
        else *empty={};
        if(failed)break;
    }
    usage.frame_starts=budget.starts;usage.in_flight=inFlight();
    if(report)*report=usage;
    uint32_t end{};
    if(!frameNumber(end)||end!=v.frame||getFocusEpoch()!=v.focus||c.owner.load()!=owner||
       (token&&(camera_lease::state.token!=token||camera_lease::holder.load()!=owner||
                GetTickCount64()>=camera_lease::state.deadline))){
        for(auto& old:c.complete)old={};
        for(auto& slot:slots)if(slot.client==client)slot.job.failed=true;
        return unknown(SHVI_LOS_VIEW);
    }
    const U elapsed=GetTickCount64()-now;
    for(auto& old:c.complete)old={};
    for(unsigned i=0;i<count;++i){
        auto& r=results[i];
        if(r.state==SHVI_LOS_UNKNOWN)continue;
        if(U(r.age_ms)+elapsed>(specified(ends[i])?SHVI_LOS_TARGET_MAX_AGE_MS:SHVI_LOS_MAX_AGE_MS)){
            r.state=SHVI_LOS_EXPIRED;r.reason=SHVI_LOS_TIMEOUT;
        }
        r.age_ms+=uint32_t(elapsed);
        if(keep[i].s.key&&complete(keep[i],r)){
            c.complete[i]=keep[i];
            if(reused[i])++usage.reused;
        }
    }
    if(report)*report=usage;
    return 1;
}
__declspec(noinline) static int query(U token,const S* input,uint32_t count,R* results){
    return queryImpl(_ReturnAddress(),token,input,nullptr,count,results);
}
__declspec(noinline) static int targetQuery(U token,const S* input,const T* targets,uint32_t count,R* results){
    return queryImpl(_ReturnAddress(),token,input,targets,count,results);
}
static_assert(sizeof(T)==32&&sizeof(shvi_segment_targets_v1)==16);
static const shvi_segment_targets_v1 targetsApi{sizeof(shvi_segment_targets_v1),1,0,targetQuery};
__declspec(noinline) static int budgetQuery(U token,const S* input,const T* targets,uint32_t count,
                                           uint32_t limit,R* results,shvi_los_usage_v1* usage){
    return queryImpl(_ReturnAddress(),token,input,targets,count,results,limit,usage);
}
static_assert(sizeof(shvi_los_usage_v1)==32&&sizeof(shvi_segment_budget_v1)==16);
static const shvi_segment_budget_v1 budgetApi{sizeof(shvi_segment_budget_v1),1,0,budgetQuery};
static_assert(sizeof(S)==28&&sizeof(R)==28&&sizeof(shvi_segment_visibility_v1)==16);
static const shvi_segment_visibility_v1 api{sizeof(shvi_segment_visibility_v1),1,0,query};
} // namespace segment_visibility
