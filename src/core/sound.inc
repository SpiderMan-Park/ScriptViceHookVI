// SPDX-License-Identifier: GPL-3.0-or-later
namespace game_sound {
using Point=shvi_sound_point_v1;
static_assert(sizeof(Point)==16&&offsetof(Point,z)==8);
// Media workers do not call natives. One camera read for all positioned
// sound sources, only inside a live script turn. Restore the dispatch frame.
static bool listener(Point& at){
    if(!motion_fx::inGameTick||!CanDispatch()||!g_pluginsRun.load()||!g->guard.Allowed()||
       g->portable||g->scriptTid.load()!=GetCurrentThreadId()||staging.pending)return false;
    const auto hash=EngineHash("GET_GAMEPLAY_CAM_COORD");
    if(ApiNativeExists(hash)!=1)return false;
    const auto saved=staging;
    ApiNativeInit(hash);
    const auto* raw=ApiNativeCall();
    const bool ok=raw&&staging.error==SHVI_OK;
    if(ok)at={shvi_u2f(raw[0]),shvi_u2f(raw[0]>>32),shvi_u2f(raw[1]),0.f};
    staging=saved;
    return ok&&PluginSound::Source::finite(at);
}
static void tick(){
    if(!g||!g->sounds.NeedsTick())return;
    const auto epoch=getFocusEpoch();
    if(!epoch){g->sounds.StopAll();return;}
    Point at{};
    const bool known=g->sounds.NeedsListener()&&listener(at);
    if(g->guard.Latched()||g->mouseHistory.focusEpoch()!=epoch){g->sounds.StopAll();return;}
    g->sounds.Update(epoch,known?&at:nullptr);
}
// Keep the original SHVI service restricted to script callbacks. Direct
// audio exports may run on a plugin thread, with the host lifetime locked
// and the original module verified. Neither path accepts anonymous tokens.
static int play(void* caller,const wchar_t* path,float gain,int loop,const Point* at,float range,bool direct){
    try{
        std::unique_lock life(serviceMutex,std::defer_lock);
        if(direct)life.lock();
        if((direct&&(!servicesVisible||!g||!g_pluginsRun.load()||!g->guard.Allowed()))||
           (!direct&&!CanDispatch()))return PluginSound::Fail("no active audio session");
        auto* owner=canvasOwner(caller);
        if(!owner)return PluginSound::Fail("unknown audio owner");
        const auto epoch=direct?foregroundEpochLocked():getFocusEpoch();
        if(!epoch)return PluginSound::Fail("game is out of focus");
        bool hit=false;
        const auto start=timing::active()?timing::stamp():0;
        const int id=g->sounds.Play(owner,g->pluginDir,path,gain,loop!=0,&hit,at,range,epoch,direct);
        if(id&&(g->guard.Latched()||!KnownPlugin(static_cast<HMODULE>(owner))||
                g->mouseHistory.focusEpoch()!=epoch)){
            g->sounds.Access(owner,id,0);
            return PluginSound::Fail("audio owner or focus changed");
        }
        if(start)SHVI_LOG("[perf audio] t=%llu id=%d cached=%d us=%llu",start,id,int(hit),
                          timing::stamp()-start);
        return id;
    }catch(...){return PluginSound::Fail("cannot start sound");}
}
static int access(void* caller,int id,int op,float gain=0,uint64_t* samples=nullptr,
                  float* heard=nullptr,const Point* position=nullptr){
    const int missing=op==2?-1:0;
    try{
        std::lock_guard life(serviceMutex);
        if(!servicesVisible||!g||g->guard.Latched())return missing;
        return g->sounds.Access(canvasOwner(caller),id,op,gain,samples,heard,true,position);
    }catch(...){return missing;}
}
__declspec(noinline) static int localPlay(const wchar_t* path,float gain,int loop){
    return play(_ReturnAddress(),path,gain,loop,nullptr,0.f,false);
}
__declspec(noinline) static int localPlayAt(const wchar_t* path,Point at,float range,float gain,int loop){
    return play(_ReturnAddress(),path,gain,loop,&at,range,false);
}
__declspec(noinline) static int localMove(int id,Point at){
    return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),id,5,0,nullptr,nullptr,false,&at):0;
}
__declspec(noinline) static int localStop(int id){
    return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),id,0):0;
}
__declspec(noinline) static int localVolume(int id,float gain){
    return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),id,1,gain):0;
}
__declspec(noinline) static int localPlaying(int id){
    return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),id,2):0;
}
__declspec(noinline) static int localState(int id,uint64_t* samples,float* gain){
    return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),id,6,0,samples,gain):0;
}
}
SHVIX int audioPlay(const wchar_t* path,float gain,int loop){
    return game_sound::play(_ReturnAddress(),path,gain,loop,nullptr,0.f,true);
}
SHVIX int audioPlayAt(const wchar_t* path,game_sound::Point pos,float range,float gain,int loop){
    return game_sound::play(_ReturnAddress(),path,gain,loop,&pos,range,true);
}
SHVIX int audioError(char* out,int cap){return PluginSound::Error(out,cap);}
SHVIX int audioStop(int id){return game_sound::access(_ReturnAddress(),id,0);}
SHVIX int audioVolume(int id,float gain){return game_sound::access(_ReturnAddress(),id,1,gain);}
SHVIX int audioPlaying(int id){return game_sound::access(_ReturnAddress(),id,2);}
SHVIX int audioState(int id,uint64_t* samples,float* gain){
    return game_sound::access(_ReturnAddress(),id,6,0,samples,gain);
}
SHVIX int audioMove(int id,game_sound::Point pos){
    return game_sound::access(_ReturnAddress(),id,5,0,nullptr,nullptr,&pos);
}
__declspec(noinline) static int panVoice(int token,float balance){
    return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),token,3,balance):0;
}
__declspec(noinline) static int pitchVoice(int token,float ratio){
    return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),token,4,ratio):0;
}
__declspec(noinline) static int prepareSound(){
    try{
        if(!CanDispatch()||!canvasOwner(_ReturnAddress()))return 0;
        return g->sounds.Prepare()?1:0;
    }catch(...){return 0;}
}
static_assert(offsetof(shvi_sound_v1,play)==8&&offsetof(shvi_sound_v1,stop)==16);
static_assert(offsetof(shvi_sound_v1,volume)==24&&offsetof(shvi_sound_v1,playing)==32);
static_assert(offsetof(shvi_sound_v1,state)==40&&offsetof(shvi_sound_v1,pan)==48);
static_assert(offsetof(shvi_sound_v1,pitch)==56&&offsetof(shvi_sound_v1,prepare)==64);
__declspec(noinline) static int preloadSound(const wchar_t* file){
    try{
        if(!g||!initializingModule||g_pluginsRun.load()||g->guard.Latched())return 0;
        auto* owner=canvasOwner(_ReturnAddress());
        return owner==initializingModule && g->sounds.Preload(owner,g->pluginDir,file)?1:0;
    }catch(...){return 0;}
}
static_assert(offsetof(shvi_sound_v1,preload)==72&&offsetof(shvi_sound_v1,play_at)==80);
static_assert(offsetof(shvi_sound_v1,move)==88&&offsetof(shvi_sound_v1,error)==96&&sizeof(shvi_sound_v1)==104);
static const shvi_sound_v1 soundApi{sizeof(shvi_sound_v1),1,4,game_sound::localPlay,game_sound::localStop,
                                    game_sound::localVolume,game_sound::localPlaying,game_sound::localState,
                                    panVoice,pitchVoice,prepareSound,preloadSound,game_sound::localPlayAt,
                                    game_sound::localMove,audioError};
