// Compatibility with explicit VISE 1.1 callback hosts. This path runs only after
// an explicit opt-in from outside the mods folder. It never maps or searches a game.
class CallbackProfile final:public GameProfile {
    uint32_t target_;
public:
    explicit CallbackProfile(uint32_t target=profiles::scarlett.build):target_(target){}
    const char* Name()const override{return "gta6";}
    bool Matches(const HostInfo&)const override{return false;}
    uint32_t Build()const override{return target_;}
    std::vector<std::wstring_view> AntiCheatModules()const override{
        return {L"BEClient_x64.dll",L"BEClient.dll",L"EasyAntiCheat_EOS.dll",L"EasyAntiCheat_x64.dll",L"EasyAntiCheat.dll"};
    }
    std::vector<std::wstring_view> OnlineCommandLineFlags()const override{return {L"-online",L"-goOnline",L"-multiplayer"};}
    ResolveResult Resolve(const HostInfo&,const pe::Module&,std::string*)override{return ResolveResult::Unsupported;}
    NativeTarget FindTarget(uint64_t)override{return {};}
    bool InstallTick(TickFn)override{return false;}
    void RemoveTick()override{}
    GameMode QueryMode(Invoker&)override{return GameMode::Unknown;}
};
static std::recursive_mutex adapterLock;
static thread_local bool busyTick=false;
static bool pendingStop=false;
static std::atomic<bool> callbackActive=false;
static bool callbackBlocked=false;
// Serialized by adapterLock. VISE copies this opaque value, never a Core
// address. A retired registration can outlive even its host table.
static uintptr_t callbackGeneration=0;
static DWORD portableThread=0;
static vise_host_api_v1 portableAdapter{};
static void StopCallbackHost(){
    auto host=g->adapter;
    pendingStop=false;
    callbackActive=false;
    g_pluginsRun=false;
    if(host->unregister_tick(host->ctx,g->tick)!=VISE_OK)
        SHVI_LOG("VISE tick removal unconfirmed, retiring registration without retry");
    for(auto i=g->plugins.rbegin();i!=g->plugins.rend();++i){
        if(i->module && !UnloadPlugin(*i)){
            // A consumer is still draining. Keep its providers and Core
            // resident without repeating shutdown or calling the old host.
            g->adapterNatives=false;
            callbackBlocked=true;
            g->guard.Latch("VISE plugin unload incomplete");
            return;
        }
    }
    WithdrawServices();
    vice_config::shutdown();
    vice_control::reset();
    vice_state::reset();
    vice_hud::reset();
    resources::Stop();
    mount::Stop();
    portableThread=0;
    delete std::exchange(g,nullptr);
    draw::FinishTick(false);staging={};
}
static void VISE_CALL HostStep(void* registration,double){
    if(busyTick||!callbackActive)return;
    std::unique_lock guard(adapterLock,std::try_to_lock);
    if(!guard.owns_lock()||!callbackActive||!g)return;
    // Only PortableTick calls this directly with a null context.
    if(g->portable ? registration!=nullptr : reinterpret_cast<uintptr_t>(registration)!=callbackGeneration)return;
    if(!g->adapter||g->guard.Latched())return;
    for(auto m:g->antiCheat)if(GetModuleHandleW(m.data())){g->guard.Latch("protected session");callbackBlocked=true;g_pluginsRun=false;return;}
    const bool fiber=IsThreadAFiber()!=FALSE;
    busyTick=true;
    ++g->frameNo;g->scriptTid=GetCurrentThreadId();
    t_inTickCallback=true;
    g->messages.Drain(ResetDispatch);
    g->menus.Drain(ResetDispatch);
    DrainGuestEvents();
    g->tickCallbacks.RunAfter(ResetDispatch);
    t_inTickCallback=false;
    if(!pendingStop)g->scheduler.Tick();
    if(!pendingStop)ClosePluginFrame();
    draw::FinishTick(true);
    if(!fiber && IsThreadAFiber())ConvertFiberToThread();
    busyTick=false;
    if(pendingStop)StopCallbackHost();
}
static vise_status_t StartCallbackHost(const vise_host_api_v1* host,vise_plugin_info_v1* info, uint32_t target){
    if(!host||!info)return VISE_ERR_INVALID_ARG;
    if(!vise_host_compatible(host))return VISE_ERR_ABI_MISMATCH;
    if(!host->register_tick||!host->unregister_tick||!host->query_capability||!host->invoke_native)return VISE_ERR_UNAVAILABLE;
    std::unique_lock guard(adapterLock,std::try_to_lock);
    if(!guard.owns_lock()||autoStartScheduled||g_startClaimed.load()||g)return VISE_ERR_ALREADY_REGISTERED;
    if(callbackBlocked)return VISE_ERR_UNAVAILABLE;
    auto core=std::make_unique<Core>();
    core->portable=host==&portableAdapter;
    core->profile=std::make_unique<CallbackProfile>(target);
    core->gameName=core->profile->Name();
    core->antiCheat=core->profile->AntiCheatModules();
    auto flags=core->profile->OnlineCommandLineFlags();
    if(!OnlineGuard::Check(core->antiCheat,flags,GetCommandLineW(),
        [](std::wstring_view n){return GetModuleHandleW(n.data())!=nullptr;}).ok)return VISE_ERR_UNAVAILABLE;
    int32_t cap=0;
    if(host->query_capability(host->ctx,{"script_tick",11},&cap)!=VISE_OK||!cap)return VISE_ERR_UNAVAILABLE;
    cap=0;
    core->adapterNatives=host->query_capability(host->ctx,{"natives",7},&cap)==VISE_OK&&cap;
    const auto& catalog=db::Embedded();
    if(!catalog.Valid())return VISE_ERR_INTERNAL;
    if (!core->portable) core->nativeIds=NativeIdIndex(catalog.table);
    core->boundCount=core->adapterNatives?static_cast<int>(catalog.toName.size()):0;
    core->adapter=host;
    core->scheduler.SetBoundary(ResetDispatch);
    core->host.shviDir=ModsShviDir();
    if(core->host.shviDir.empty() || SafeMode(core->host.shviDir))return VISE_ERR_UNAVAILABLE;
    core->pluginDir=core->host.shviDir+L"\\plugins";
    *info = {sizeof(*info), VISE_ABI_MAJOR, VISE_ABI_MINOR,
             {"ScriptHookVI", sizeof("ScriptHookVI") - 1},
             {build::version, sizeof(build::version) - 1}, {"SHVI", 4}};
    // Consume a generation even if registration returns an ambiguous error.
    if(callbackGeneration==UINTPTR_MAX)return VISE_ERR_UNAVAILABLE;
    auto rc=host->register_tick(host->ctx,HostStep,reinterpret_cast<void*>(++callbackGeneration),&core->tick);
    if(rc!=VISE_OK)return rc;
    g=core.release();
    try { LoadPlugins(); RecordCount(); }
    catch (...) { StopCallbackHost(); return VISE_ERR_INTERNAL; }
    g_pluginsRun=!g->portable;
    callbackActive=true;
    return VISE_OK;
}
VISE_PLUGIN_ENTRY(const vise_host_api_v1* host,vise_plugin_info_v1* info){
    try { return StartCallbackHost(host,info,profiles::scarlett.build); }
    catch (...) { return VISE_ERR_INTERNAL; }
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host){
    if(!callbackActive)return;
    std::lock_guard lock(adapterLock);
    if(!callbackActive||!g||!host||g->adapter!=host)return;
    callbackActive=false;g_pluginsRun=false;
    if(busyTick){pendingStop=true;g->scheduler.KillAll();return;}
    StopCallbackHost();
}

