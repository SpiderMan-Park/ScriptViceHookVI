// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only evidence for a live, verified attachment. Never used to decide
// ownership or issue gameplay writes. No absolute positions are logged.
namespace link_trace {
struct V {float x{},y{},z{};};
struct Trace {
    uint32_t key{},index{},lastFrame{},count{};
    V local{};
    U attachedAt{},attemptedAt{},next{};
};
static Trace info{};
struct Restore {
    Staging previous=staging;
    ~Restore(){staging=previous;}
};
static V sub(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
static V axis(V point,V origin){
    const auto d=sub(point,origin);
    return {4*d.x,4*d.y,4*d.z};
}
static float norm(V a){return std::hypot(a.x,a.y,a.z);}
static U xy(V a){return shvi_f2u(a.x)|(shvi_f2u(a.y)<<32);}
static bool point(const char* name,std::initializer_list<U> args,V& out){
    U cells{};
    if(!toolkit::call(name,args,cells))return false;
    out={shvi_u2f(cells),shvi_u2f(cells>>32),shvi_u2f(staging.result[1])};
    return std::isfinite(out.x)&&std::isfinite(out.y)&&std::isfinite(out.z)&&
           (out.x!=0||out.y!=0||out.z!=0);
}
static void stamp(const char* stage){
    Restore restore;
    U timer{},frame{},script{},thread{};
    const bool clockOk=toolkit::call("GET_GAME_TIMER",{},timer)&&toolkit::call("GET_FRAME_COUNT",{},frame);
    const bool scriptOk=toolkit::call("GET_HASH_OF_THIS_SCRIPT_NAME",{},script)&&
                        toolkit::call("GET_ID_OF_THIS_THREAD",{},thread);
    const U now=GetTickCount64();
    SHVI_LOG("entity_link timing token=%llu stage=%s tick=%u wallMs=%llu afterAttemptMs=%llu clockOk=%d gameMs=%u frame=%u scriptOk=%d scriptHash=%08x scriptThread=%u",
        link.token,stage,unsigned(g->frameNo.load()),now-info.attachedAt,
        info.attemptedAt?now-info.attemptedAt:0ull,int(clockOk),uint32_t(timer),uint32_t(frame),
        int(scriptOk),uint32_t(script),uint32_t(thread));
}
static void pose(const char* stage){
    const U now=GetTickCount64();
    if(info.count>=8||now<info.next||!link.token)return;
    Restore restore;
    info.next=now+250;
    U frame{},end{},idx{};
    if(!toolkit::call("GET_FRAME_COUNT",{},frame))return;
    if(info.count&&uint32_t(frame)==info.lastFrame){info.next=now+16;return;}
    info.next=info.count?now+1000:now;
    info.lastFrame=uint32_t(frame);
    ++info.count;
    const auto p=link.parent,c=link.child;
    const auto k=info.key;
    auto bone=[&](V d,V& result){
        return point("GET_PED_BONE_COORDS",{p.lo,p.hi,k,xy(d),shvi_f2u(d.z)},result);
    };
    V origin{},x{},y{},z{},wanted{},entityTarget{},child{},parent{},indexed{};
    if(!toolkit::call("GET_PED_BONE_INDEX",{p.lo,p.hi,k},idx)||uint32_t(idx)!=info.index||
       !bone({},origin)||!bone({.25f,0,0},x)||!bone({0,.25f,0},y)||!bone({0,0,.25f},z)||
       !bone(info.local,wanted)||!point("GET_ENTITY_COORDS",{c.lo,c.hi,0},child)||
       !point("GET_ENTITY_COORDS",{p.lo,p.hi,0},parent)||
       !point("GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS",{p.lo,p.hi,xy(info.local),shvi_f2u(info.local.z)},entityTarget)){
        SHVI_LOG("entity_link pose token=%llu stage=%s unavailable key=%08x requestedIndex=%u",
                 link.token,stage,k,info.index);
        return;
    }
    const bool indexedOk=point("GET_WORLD_POSITION_OF_ENTITY_BONE",{p.lo,p.hi,info.index},indexed);
    if(!toolkit::call("GET_FRAME_COUNT",{},end)||uint32_t(end)!=uint32_t(frame)){
        SHVI_LOG("entity_link pose token=%llu stage=%s frame_changed",link.token,stage);
        return;
    }
    const V a=axis(x,origin),b=axis(y,origin),d=axis(z,origin),o=info.local;
    const V delta=sub(child,origin),expected=sub(wanted,origin),ent=sub(entityTarget,parent);
    const V fit{a.x*o.x+b.x*o.y+d.x*o.z,a.y*o.x+b.y*o.y+d.y*o.z,a.z*o.x+b.z*o.y+d.z*o.z};
    SHVI_LOG("entity_link pose token=%llu stage=%s frame=%u pairMatch=1 requestedKey=%08x resolvedIndex=%u actualBone=unknown local=(%.3f,%.3f,%.3f) childMinusBone=(%.3f,%.3f,%.3f) expectedDz=%.3f",
        link.token,stage,uint32_t(frame),k,info.index,o.x,o.y,o.z,delta.x,delta.y,delta.z,expected.z);
    SHVI_LOG("entity_link axes token=%llu frame=%u X=(%.3f,%.3f,%.3f) Y=(%.3f,%.3f,%.3f) Z=(%.3f,%.3f,%.3f) fitErr=%.4f indexErr=%.4f boneErr=%.4f entityAxesErr=%.4f worldAxesErr=%.4f rootErr=%.4f",
        link.token,uint32_t(frame),a.x,a.y,a.z,b.x,b.y,b.z,d.x,d.y,d.z,
        norm(sub(fit,expected)),indexedOk?norm(sub(indexed,origin)):-1.f,
        norm(sub(delta,expected)),norm(sub(delta,ent)),norm(sub(delta,o)),norm(sub(child,entityTarget)));
}
} // namespace link_trace
