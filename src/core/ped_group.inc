// SPDX-License-Identifier: GPL-3.0-or-later
namespace ped_group {
using U=uint64_t;
using Ref=shvi_entity_ref;
using motion_control::same;
using motion_control::check;
using motion_sample::clockState;
static bool valid(Ref ref){return (ref.lo|ref.hi)!=0;}
struct Evidence {
    std::atomic<void*> owner{};
    U epoch{};
    uint32_t frame{};
    Ref group{},source{};
    void* identity{};
};
static Evidence sources[32]{};
static unsigned cursor{};
static void removeOwner(void* module){
    if(module)for(auto& e:sources){
        auto expected=module;
        e.owner.compare_exchange_strong(expected,nullptr);
    }
}
static void record(void* owner,const shvi_ped_group_v1& r,void* identity){
    auto& slot=sources[cursor++%std::size(sources)];
    slot.owner.store(nullptr);
    slot.group=r.group;slot.source=r.ped;slot.identity=identity;
    slot.epoch=r.epoch;slot.frame=r.frame;
    slot.owner.store(owner);
}
static bool refCall(const char* name,Ref ped,Ref& out){
    U low{};
    if(!toolkit::call(name,{ped.lo,ped.hi},low))return false;
    out={low,staging.result[1]};
    return true;
}
static bool observed(void* owner,Ref group,uint32_t frame){
    for(auto& e:sources){
        if(e.owner.load()!=owner||e.epoch!=clockState.epoch||frame!=e.frame||
           !same(e.group,group)||motion_sample::identityOf(e.source)!=e.identity)continue;
        Ref current{};
        if(motion_sample::live(e.source)&&refCall("GET_PED_GROUP_INDEX",e.source,current)&&
           same(group,current)&&e.owner.load()==owner)return true;
    }
    return false;
}
struct Snapshot {
    Ref ped{};
    void* identity{};
    uint32_t frame{},tick{};
    U epoch{};
    int start(Ref p){
        U raw{};
        ped=p;epoch=clockState.epoch;tick=g->frameNo.load();
        if(!toolkit::call("GET_FRAME_COUNT",{},raw))return SHVI_GROUP_UNAVAILABLE;
        frame=uint32_t(raw);
        identity=motion_sample::identityOf(p);
        if(!identity||!motion_sample::live(p)||check("IS_ENTITY_A_PED",{p.lo,p.hi})!=1)
            return SHVI_GROUP_STALE;
        return SHVI_GROUP_OK;
    }
    bool finish()const{
        U raw{};
        return epoch==clockState.epoch&&tick==g->frameNo.load()&&
               identity==motion_sample::identityOf(ped)&&
               toolkit::call("GET_FRAME_COUNT",{},raw)&&frame==uint32_t(raw);
    }
};
__declspec(noinline) static int read(Ref p,shvi_ped_group_v1* out){
    if(!valid(p)||!out||out->size<sizeof(*out))return SHVI_GROUP_INVALID;
    if(!motion_control::ready())return SHVI_GROUP_CONTEXT;
    void* owner=canvasOwner(_ReturnAddress());
    if(!owner)return SHVI_GROUP_CONTEXT;
    motion_sample::Saved saved;
    Snapshot s;
    const int rc=s.start(p);
    if(rc!=SHVI_GROUP_OK)return rc;
    shvi_ped_group_v1 r{sizeof(r),s.frame,s.epoch,p,{},{},-1,-1,-1,-1,SHVI_GROUP_INDEX_UNKNOWN,s.tick};
    r.in_group_0=check("IS_PED_IN_GROUP",{p.lo,p.hi,0});
    r.in_group_1=check("IS_PED_IN_GROUP",{p.lo,p.hi,1});
    if(refCall("GET_PED_GROUP_INDEX",p,r.group)){
        if(!valid(r.group))r.index_state=SHVI_GROUP_INDEX_EMPTY;
        else{
            r.exists=check("DOES_GROUP_EXIST",{r.group.lo,r.group.hi});
            if(!r.exists)r.index_state=SHVI_GROUP_INDEX_MISSING;
            if(r.exists==1){
                r.index_state=SHVI_GROUP_INDEX_LIVE;
                if(refCall("GET_PED_AS_GROUP_LEADER",r.group,r.leader)){
                    if(!valid(r.leader))r.leader_known=0;
                    else if(motion_sample::live(r.leader)&&
                            check("IS_ENTITY_A_PED",{r.leader.lo,r.leader.hi})==1)r.leader_known=1;
                }
            }
        }
    }
    if(!s.finish())return SHVI_GROUP_STALE;
    if(r.index_state==SHVI_GROUP_INDEX_LIVE)record(owner,r,s.identity);
    *out=r;
    return SHVI_GROUP_OK;
}
__declspec(noinline) static int relation(Ref p,Ref group,shvi_group_relation_v1* out){
    if(!valid(p)||!valid(group)||!out||out->size<sizeof(*out))return SHVI_GROUP_INVALID;
    if(!motion_control::ready())return SHVI_GROUP_CONTEXT;
    void* owner=canvasOwner(_ReturnAddress());
    if(!owner)return SHVI_GROUP_CONTEXT;
    motion_sample::Saved saved;
    Snapshot s;
    const int rc=s.start(p);
    if(rc!=SHVI_GROUP_OK)return rc;
    if(!observed(owner,group,s.frame))return SHVI_GROUP_STALE;
    shvi_group_relation_v1 r{sizeof(r),s.frame,s.epoch,p,group,-1,-1,-1,-1,s.tick,0};
    r.exists=check("DOES_GROUP_EXIST",{group.lo,group.hi});
    if(r.exists==1){
        r.leader=check("IS_PED_GROUP_LEADER",{p.lo,p.hi,group.lo,group.hi});
        r.member_0=check("IS_PED_GROUP_MEMBER",{p.lo,p.hi,group.lo,group.hi,0});
        r.member_1=check("IS_PED_GROUP_MEMBER",{p.lo,p.hi,group.lo,group.hi,1});
        if(check("DOES_GROUP_EXIST",{group.lo,group.hi})!=1)return SHVI_GROUP_STALE;
    }
    if(!s.finish())return SHVI_GROUP_STALE;
    *out=r;
    return SHVI_GROUP_OK;
}
static const shvi_ped_group_api_v1 api{sizeof(shvi_ped_group_api_v1),1,0,read,relation};
}
