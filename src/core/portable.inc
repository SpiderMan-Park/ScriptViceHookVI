// A host-owned offline tick transport. No game discovery, address binding,
// native calls or hooks. Registration is explicit on both sides.
static int StartPortable(uint32_t buildKey) {
    if(!buildKey)return SHVI_E_INVALID_ARG;
    std::lock_guard lock(adapterLock);
    if (callbackBlocked) return SHVI_E_BLOCKED;
    if (g || callbackActive || autoStartScheduled || g_startClaimed.load()) return SHVI_E_NOT_READY;
    auto& a=portableAdapter;
    a.size=sizeof(a); a.abi_major=VISE_ABI_MAJOR; a.abi_minor=VISE_ABI_MINOR;
    a.register_tick=[](void*,vise_tick_fn,void*,vise_handle_t* h){*h={1,1};return VISE_OK;};
    a.unregister_tick=[](void*,vise_handle_t){return VISE_OK;};
    a.query_capability=[](void*,vise_str_view_t name,int32_t* enabled){
        *enabled=std::string_view(name.data,name.len)=="script_tick";
        return VISE_OK;
    };
    a.invoke_native=[](void*,uint64_t,vise_native_ctx_v1*){return VISE_ERR_UNAVAILABLE;};
    vise_plugin_info_v1 info{};
    try {
        auto rc=StartCallbackHost(&a,&info,buildKey);
        if(rc!=VISE_OK)return rc==VISE_ERR_UNAVAILABLE?SHVI_E_BLOCKED:SHVI_E_FAILED;
        portableThread=GetCurrentThreadId();
        return SHVI_OK;
    } catch (...) { return SHVI_E_FAILED; }
}

static int PortableTick(uint32_t mode, int ready) {
    std::unique_lock lock(adapterLock,std::try_to_lock);
    if (!lock.owns_lock() || !callbackActive || !g || !g->portable ||
        busyTick || GetCurrentThreadId()!=portableThread) return SHVI_E_NOT_READY;
    GameMode state=GameMode::Unknown;
    if(mode==SHVI_HOST_OFFLINE)state=GameMode::Offline;
    if(mode==SHVI_HOST_TRANSITION)state=GameMode::Transition;
    if(mode==SHVI_HOST_ONLINE)state=GameMode::Online;
    g->guard.Report(state);
    g_pluginsRun=ready==1 && g->guard.Allowed();
    if(g->guard.Latched()){callbackBlocked=true;return SHVI_E_BLOCKED;}
    if(!g_pluginsRun)return SHVI_E_NOT_READY;
    HostStep(nullptr,0);
    return callbackBlocked ? SHVI_E_BLOCKED : SHVI_OK;
}

static int StopPortable() {
    std::unique_lock lock(adapterLock,std::try_to_lock);
    if (!lock.owns_lock() || !callbackActive || !g || !g->portable ||
        busyTick || GetCurrentThreadId()!=portableThread) return SHVI_E_NOT_READY;
    vise_plugin_shutdown(&portableAdapter);
    return SHVI_OK;
}
static const shvi_host_v1 hostService{sizeof(shvi_host_v1),1,0,StartPortable,PortableTick,StopPortable};

extern "C" __declspec(dllexport) const void* shvi_query_service(const char* name,uint32_t major) {
    if (!name || major!=1 || strnlen_s(name,128)>=128) return nullptr;
    const std::string_view service(name);
    if (service==SHVI_RUNTIME_SERVICE) return &runtimeServices;
    if (service==SHVI_RESOURCES_SERVICE) return resources::Api();
    if (service==SHVI_MOUNT_SERVICE) return mount::Api();
    if (service==SHVI_GAME_MOUNT_SERVICE) return game_mount::Api();
    if (service==SHVI_TOOLKIT_SERVICE) return &toolkitApi;
    if (service==SHVI_SOUND_SERVICE) return &soundApi;
    if (service==SHVI_CANVAS_SERVICE) return &canvasApi;
    if (service==SHVI_MENU_SERVICE) return &menuApi;
    if (service==SHVI_CONTROLS_SERVICE) return &controlsApi;
    if (service==SHVI_HOST_SERVICE) return &hostService;
    return nullptr;
}
