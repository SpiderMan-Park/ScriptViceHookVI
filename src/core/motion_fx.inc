// SPDX-License-Identifier: GPL-3.0-or-later
// Included after toolkit.inc. No invocation from unload, render, input or adapter callbacks.
namespace motion_fx {
using U=uint64_t;
static bool contextReady(){
    return inGameTick&&CanDispatch()&&g_pluginsRun.load()&&g->guard.Allowed()&&
        !g->adapter&&!g->portable&&g->profile&&ApiGameBuild()==1794606036u&&!staging.pending;
}
static bool ready(){
    return contextReady()&&g->scriptTid.load()==GetCurrentThreadId();
}
using V=shvi_fx_vec3_v1;
using Style=PluginMotionFx::Style;
// All updates below run under the serialized script turn. A closed ready
// gate or an unreadable world pauses access without invalidating any lease.
static uintptr_t referencePool{},pedPool{};
static bool worldReady{};
// One immediate emission receipt per serialized tick, visible only to its
// caller. Observations and cleanup must not overwrite it.
static void* lastEmitter{};
static shvi_fx_diag_v1 lastEmission{};
struct Engine {
    shvi_fx_diag_v1* diag{};
    void reject(uint32_t reason){
        if(diag&&diag->reason==SHVI_FXD_NONE)diag->reason=reason;
    }
    void nativeResult(int result){
        if(diag){diag->native_error_valid=1;diag->native_rc=result;}
    }
    int missing(){
        reject(SHVI_FXD_MISSING_NATIVE);
        return 0;
    }
    inline static bool fault{};
    inline static unsigned submitted{},verified{},postponed{};
    static U now(){ return GetTickCount64(); }
    bool deniedThisTurn{};
    bool ownerTick(){
        if(deniedThisTurn||!worldReady||!ready())return false;
        const int rc=ApiScriptOwnerTick();
        if(diag&&!diag->input_token){diag->owner_checked=1;diag->attempt_owner_rc=rc;}
        if(rc==SHVI_OK)return true;
        deniedThisTurn=true;
        if(!postponed++)SHVI_LOG("motion_fx 1.3: waiting for native script ownership");
        return false;
    }
    static void confirmed(int h){
        ++verified;
        if(verified<=8||verified%32==0)SHVI_LOG("motion_fx 1.3: removal confirmed h=%d verified=%u submitted=%u",h,verified,submitted);
    }
    static void unconfirmed(int h){
        SHVI_LOG("motion_fx 1.3: removal readback timed out h=%d, isolated for observation only",h);
    }
    static void collision(int h){
        SHVI_LOG("motion_fx 1.3: ambiguous loop handle h=%d, both tokens denied",h);
    }
    static void recovered(int h){
        SHVI_LOG("motion_fx 1.3: isolated handle h=%d absent, slot released",h);
    }
    static constexpr uint32_t core=0xC27BFEA1u;
    bool call(const char* name,std::initializer_list<U> args,U& out){
        if(fault||!ready())return false;
        if(diag&&ApiNativeExists(EngineHash(name))!=1){missing();return false;}
        if(toolkit::call(name,args,out))return true;
        nativeResult(staging.error);
        if(staging.error==SHVI_E_FAILED){
            fault=true;
            SHVI_LOG("motion_fx 1.3: creation and updates disabled after %s failed, cleanup retained",name);
        }
        return false;
    }
    bool loaded(){return assetLoaded(core);}
    bool assetLoaded(uint32_t asset){
        U out{};
        if(!asset||ApiNativeExists(EngineHash("HAS_NAMED_PTFX_ASSET_LOADED"))!=1){
            missing();return false;
        }
        if(!call("HAS_NAMED_PTFX_ASSET_LOADED",{asset},out)){
            reject(SHVI_FXD_ASSET_UNKNOWN);return false;
        }
        const int state=motionFxFlag(out);
        if(diag)diag->asset_ready=state;
        if(state!=1)reject(state==0?SHVI_FXD_ASSET_PENDING:SHVI_FXD_ASSET_UNKNOWN);
        return state==1;
    }
    bool live(shvi_entity_ref entity){
        U out{};
        return call("DOES_ENTITY_EXIST",{entity.lo,entity.hi},out)&&motionFxFlag(out)==1;
    }
    static U xy(V v){return shvi_f2u(v.x)|(shvi_f2u(v.y)<<32);}
    int start(uint32_t asset,uint32_t fx,shvi_entity_ref ref,int bone,V p,V r,float scale){
        const bool attached=(ref.lo|ref.hi)!=0;
        const char* startName=!attached?"_START_PTFX_LOOPED_AT_COORD":
            bone<0?"_START_PTFX_LOOPED_ON_ENTITY":"_START_PTFX_LOOPED_ON_ENTITY_BONE";
        for(auto name:{startName,"DOES_PARTICLE_FX_LOOPED_EXIST","SET_PARTICLE_FX_LOOPED_OFFSETS",
                       "SET_PARTICLE_FX_LOOPED_SCALE","REMOVE_PARTICLE_FX"})
            if(ApiNativeExists(EngineHash(name))!=1)return missing();
        if(ApiNativeExists(EngineHash("USE_PARTICLE_FX_ASSET"))!=1)return missing();
        U out{};
        if(!call("USE_PARTICLE_FX_ASSET",{asset},out)){
            reject(SHVI_FXD_ASSET_SELECT);return 0;
        }
        // Keep the original VM cells including the unused legacy BOOL.
        const U z=shvi_f2u(p.z),rz=shvi_f2u(r.z),size=shvi_f2u(scale);
        const bool created=!attached?
            call(startName,{fx,xy(p),z,xy(r),rz,size,0,0,0,0,0},out):
            bone<0?call(startName,{fx,ref.lo,ref.hi,xy(p),z,xy(r),rz,size,0,0,0,0,0},out):
            call(startName,{fx,ref.lo,ref.hi,uint32_t(bone),xy(p),z,xy(r),rz,size,0,0,0,0,0},out);
        if(!created){reject(SHVI_FXD_START_FAILED);return 0;}
        nativeResult(SHVI_OK);
        return int(uint32_t(out));
    }
    bool position(int h,V p,V r,float scale,bool resize){
        U out{};
        return call("SET_PARTICLE_FX_LOOPED_OFFSETS",{uint32_t(h),xy(p),shvi_f2u(p.z),xy(r),shvi_f2u(r.z)},out)&&
            (!resize||call("SET_PARTICLE_FX_LOOPED_SCALE",{uint32_t(h),shvi_f2u(scale)},out));
    }
    // A failed optional style call must not disable existing loop cleanup.
    static bool colour(int h,V c){
        U out{};
        return ready()&&toolkit::call("SET_PARTICLE_FX_LOOPED_COLOUR",
            {uint32_t(h),shvi_f2u(c.x),shvi_f2u(c.y),shvi_f2u(c.z),0},out);
    }
    static bool alpha(int h,float a){
        U out{};
        return ready()&&toolkit::call("SET_PARTICLE_FX_LOOPED_ALPHA",{uint32_t(h),shvi_f2u(a)},out);
    }
    static int exists(int h){
        U value{};
        // Readback and retirement must survive unrelated emission faults.
        return worldReady&&ready()&&toolkit::call("DOES_PARTICLE_FX_LOOPED_EXIST",{uint32_t(h)},value)
            ?motionFxFlag(value):-1;
    }
    static int entityExists(shvi_entity_ref entity){
        U value{};
        return worldReady&&ready()&&toolkit::call("DOES_ENTITY_EXIST",{entity.lo,entity.hi},value)
            ?motionFxFlag(value):-1;
    }
    int create(uint32_t fx,float x,float y,float z,float scale){
        return start(core,fx,{},-1,{x,y,z},{},scale);
    }
    bool move(int h,float x,float y,float z,float scale,bool resize){
        U out{},xy=shvi_f2u(x)|(shvi_f2u(y)<<32);
        return call("SET_PARTICLE_FX_LOOPED_OFFSETS",{uint32_t(h),xy,shvi_f2u(z),0,0},out)&&
            (!resize||call("SET_PARTICLE_FX_LOOPED_SCALE",{uint32_t(h),shvi_f2u(scale)},out));
    }
    bool uncertain{};
    bool removalUncertain()const{return uncertain;}
    bool remove(int h){
        U out{};
        uncertain=false;
        // Stock 1794606036 declares a scalar int handle. STOP caused a
        // native fault on this title, despite a positive existence read.
        // Submit REMOVE once on an owner tick, then verify on a later tick.
        if(!worldReady||!ready())return false;
        if(!toolkit::call("REMOVE_PARTICLE_FX",{uint32_t(h),0},out)){
            uncertain=staging.error==SHVI_E_FAILED;
            if(uncertain)SHVI_LOG("motion_fx 1.3: removal fault h=%d, isolated without retry",h);
            return false;
        }
        ++submitted;
        if(submitted<=8||submitted%32==0)SHVI_LOG("motion_fx 1.3: submitted removal h=%d count=%u",h,submitted);
        return true;
    }
};
static void abandonSession(){
    lastEmitter=nullptr;
    motion_sample::worldEnded();
    g->motionFx.abandonSession();
    referencePool=pedPool=0;
    worldReady=false;
    Engine::fault=false;
}
static void observeWorld(Readiness readiness){
    lastEmitter=nullptr;
    worldReady=false;
    uintptr_t references{},peds{};
    if(!g->profile->EntityWorld(references,peds))return;
    if(!references||!peds){
        if(referencePool&&!references&&!peds&&readiness==Readiness::NotReady)
            abandonSession();
        return;
    }
    if(readiness!=Readiness::Ready)return;
    // A player swap can change the actor, but it does not rebuild both
    // the script reference pool and the pedestrian pool. Never try old
    // handles on a replacement world, including before the first reap.
    if(referencePool&&referencePool!=references&&pedPool!=peds)
        abandonSession();
    // An incomplete handover proves neither continuity nor teardown.
    if(referencePool&&(referencePool!=references||pedPool!=peds))return;
    if(!referencePool){referencePool=references;pedPool=peds;}
    worldReady=true;
}
static void reap(){
    if(!worldReady||!ready())return;
    Engine engine;
    g->motionFx.reap(engine,GetTickCount64(),[](void* p){return KnownPlugin(static_cast<HMODULE>(p));});
}
template<class Fn>
static int attempt(void* caller,uint32_t op,int token,uint32_t asset,uint32_t effect,Fn fn){
    try{
        if(!ready())return 0;
        void* owner=canvasOwner(caller);
        if(!owner)return 0;
        lastEmitter=owner;
        lastEmission={};
        auto& d=lastEmission;
        d.tick=g->frameNo.load();d.op=op;d.input_token=token;
        d.asset=asset;d.effect=effect;d.asset_ready=-1;
        if(!worldReady){d.reason=SHVI_FXD_WORLD;return 0;}
        if(Engine::fault){d.reason=SHVI_FXD_FAULT;return 0;}
        Engine engine;
        engine.diag=&d;
        int result{};
        try{result=fn(engine,owner);}
        catch(...){d.reason=SHVI_FXD_INTERNAL;return 0;}
        if(result>0)d.reason=SHVI_FXD_OK;
        else if(d.reason==SHVI_FXD_NONE)d.reason=SHVI_FXD_INTERNAL;
        return result;
    }catch(...){return 0;}
}
__declspec(noinline) static int readDiagnostics(shvi_fx_diag_v1* out){
    try{
        if(!out||out->size<sizeof(*out)||!ready())return 0;
        void* owner=canvasOwner(_ReturnAddress());
        if(!owner)return 0;
        const auto tick=g->frameNo.load();
        shvi_fx_diag_v1 view{};view.asset_ready=-1;
        if(lastEmitter==owner&&lastEmission.tick==tick)view=lastEmission;
        view.size=sizeof(view);view.tick=tick;
        view.world_ready=worldReady;view.fault=Engine::fault;
        view.owner_rc=worldReady?g->profile->PeekOwnerTick():SHVI_E_NOT_READY;
        g->motionFx.capacity(owner,GetTickCount64(),view);
        *out=view;return 1;
    }catch(...){return 0;}
}
__declspec(noinline) static int inspectToken(int token,shvi_fx_token_v1* out){
    try{
        if(!out||out->size<sizeof(*out)||token<=0||!ready()||!worldReady||Engine::fault)return 0;
        auto* caller=_ReturnAddress();
        void* owner=canvasOwner(caller);
        if(!owner)return 0;
        const auto tick=g->frameNo.load();
        auto valid=[&](){return ready()&&worldReady&&!Engine::fault&&g->frameNo.load()==tick&&
            canvasOwner(caller)==owner;};
        auto eligible=[&](){return valid()&&g->profile->PeekOwnerTick()==SHVI_OK;};
        struct Restore {
            Staging saved=staging;
            ~Restore(){staging=saved;}
        } restore;
        shvi_fx_token_v1 view{};
        Engine engine;
        if(!g->motionFx.inspect(engine,owner,token,eligible,view)||!valid())return 0;
        view.tick=tick;
        *out=view;
        return 1;
    }catch(...){return 0;}
}
static_assert(sizeof(shvi_fx_diag_v1)==92&&sizeof(shvi_fx_token_v1)==88);
__declspec(noinline) static int cleanupInfo(int token,shvi_fx_cleanup_v1* out){
    if(!out||out->size<sizeof(*out)||token<=0||!ready()||!worldReady)return 0;
    void* caller=canvasOwner(_ReturnAddress());
    shvi_fx_cleanup_v1 report{};
    if(!g->motionFx.cleanupInfo(caller,token,GetTickCount64(),report))return 0;
    *out=report;
    return 1;
}
static_assert(offsetof(shvi_motion_fx_diag_v1,inspect)==16&&
              offsetof(shvi_motion_fx_diag_v1,cleanup)==24&&sizeof(shvi_motion_fx_diag_v1)==32);
static const shvi_motion_fx_diag_v1 diagApi{sizeof(shvi_motion_fx_diag_v1),1,2,readDiagnostics,inspectToken,cleanupInfo};
__declspec(noinline) static int emit(int token,uint32_t fx,float x,float y,float z,float scale,uint32_t ttl){
    return attempt(_ReturnAddress(),SHVI_FXD_EMIT,token,Engine::core,fx,[&](Engine& engine,void* owner){
        return g->motionFx.emit(engine,owner,GetTickCount64(),token,fx,x,y,z,scale,ttl);
    });
}
__declspec(noinline) static int stop(int token){
    try{
        if(!ready()||!worldReady)return 0;
        void* owner=canvasOwner(_ReturnAddress());
        Engine engine;
        return g->motionFx.stop(engine,owner,token);
    }catch(...){return 0;}
}
static int style(void* caller,int token,Style kind,V v){
    try{
        if(!ready()||!worldReady||Engine::fault)return 0;
        Engine engine;
        return g->motionFx.style(engine,canvasOwner(caller),GetTickCount64(),token,kind,v);
    }catch(...){return 0;}
}
__declspec(noinline) static int orient(int token,float x,float y,float z){
    return style(_ReturnAddress(),token,Style::Rotation,{x,y,z});
}
__declspec(noinline) static int colour(int token,float r,float g0,float b){
    return style(_ReturnAddress(),token,Style::Colour,{r,g0,b});
}
__declspec(noinline) static int alpha(int token,float a){
    return style(_ReturnAddress(),token,Style::Alpha,{a,0,0});
}
static int place(void* caller,uint32_t op,int token,uint32_t asset,uint32_t fx,shvi_entity_ref entity,int bone,
                 V position,V rotation,float scale,uint32_t ttl){
    return attempt(caller,op,token,asset,fx,[&](Engine& engine,void* owner){
        if(op==SHVI_FXD_ATTACH&&!(entity.lo|entity.hi)){engine.reject(SHVI_FXD_INVALID);return 0;}
        return g->motionFx.place(engine,owner,GetTickCount64(),token,asset,fx,
                                 entity,bone,position,rotation,scale,ttl);
    });
}
__declspec(noinline) static int emitAsset(int token,uint32_t asset,uint32_t fx,
                                         V pos,V rot,float scale,uint32_t ttl){
    return place(_ReturnAddress(),SHVI_FXD_EMIT_ASSET,token,asset,fx,{},-1,pos,rot,scale,ttl);
}
__declspec(noinline) static int attach(int token,uint32_t asset,uint32_t fx,shvi_entity_ref entity,
                                       int32_t bone,V offset,V rot,float scale,uint32_t ttl){
    return place(_ReturnAddress(),SHVI_FXD_ATTACH,token,asset,fx,entity,bone,offset,rot,scale,ttl);
}
__declspec(noinline) static int assetReady(uint32_t asset){
    if(!ready()||!worldReady||Engine::fault||!asset||!canvasOwner(_ReturnAddress()))return -1;
    U result{};
    Engine engine;
    return engine.call("HAS_NAMED_PTFX_ASSET_LOADED",{asset},result)?motionFxFlag(result):-1;
}
__declspec(noinline) static int status(int token){
    if(!ready()||!worldReady||Engine::fault)return SHVI_FX_UNKNOWN;
    Engine engine;
    return g->motionFx.status(engine,canvasOwner(_ReturnAddress()),token);
}
static_assert(offsetof(shvi_motion_fx_v1,orient)==24&&offsetof(shvi_motion_fx_v1,asset_ready)==64);
static_assert(sizeof(shvi_motion_fx_v1)==80);
static const shvi_motion_fx_v1 api{sizeof(shvi_motion_fx_v1),1,3,emit,stop,orient,colour,alpha,emitAsset,attach,assetReady,status};
__declspec(noinline) static int blur(float cx,float cy,float px,float py,float meter,
                                    float strength,float brake,float pulse){
    if(!ready()||!canvasOwner(_ReturnAddress())||!overlay::MotionBlurAvailable())return 0;
    try{
        return draw::List().AddMotionBlur(GetTickCount(),cx,cy,px,py,meter,strength,brake,pulse)?1:0;
    }catch(...){return 0;}
}
static const shvi_motion_blur_v1 blurApi{sizeof(shvi_motion_blur_v1),1,0,blur};
} // namespace motion_fx
