// VISE 1.1 guest subset. Only a sidecar with api="vise" selects this path.
// The external-host adapter in adapter.inc works in the opposite direction.
struct ViseGuest {
    struct Slot {
        vise_tick_fn callback{};
        void* user{};
        std::atomic<bool> active{};
        ULONGLONG last{};
    };
    HMODULE owner{};
    vise_host_api_v1 api{};
    vise_plugin_info_v1 info{};
    std::array<Slot, 32> slots{};
    std::atomic<uint32_t> used{};
    uint32_t generation{};
    inline static std::atomic<uint32_t> nextGeneration{1};
    inline static thread_local ViseGuest* activeGuest=nullptr;

    static void VISE_CALL Log(void*, vise_log_level_t, vise_str_view_t message) {
        if (message.data) SHVI_LOG("[vise] %.*s", static_cast<int>(std::min<size_t>(message.len, 1024)),message.data);
    }
    static vise_status_t VISE_CALL Register(void* p, vise_tick_fn fn, void* user, vise_handle_t* out) {
        auto& v=*static_cast<ViseGuest*>(p);
        if (!fn || !out || initializingModule!=v.owner || ModuleOf(reinterpret_cast<void*>(fn))!=v.owner)
            return VISE_ERR_INVALID_ARG;
        const uint32_t i=v.used.load();
        if (i>=v.slots.size()) return VISE_ERR_UNAVAILABLE;
        auto& slot=v.slots[i];
        slot.callback=fn; slot.user=user; slot.active=true;
        *out={i+1,v.generation};
        v.used=i+1;
        return VISE_OK;
    }
    static vise_status_t VISE_CALL Unregister(void* p, vise_handle_t h) {
        auto& v=*static_cast<ViseGuest*>(p);
        if (!h.id || h.generation!=v.generation || h.id>v.used) return VISE_ERR_NOT_FOUND;
        return v.slots[h.id-1].active.exchange(false) ? VISE_OK : VISE_ERR_NOT_FOUND;
    }
    static vise_status_t VISE_CALL Capability(void*, vise_str_view_t name, int32_t* out) {
        if (!out || !name.data || name.len>100) return VISE_ERR_INVALID_ARG;
        const std::string_view n(name.data,name.len);
        *out=n=="script_tick" || (n=="natives" && HasCapability("natives"));
        return VISE_OK;
    }
    static vise_status_t VISE_CALL Resolve(void*, vise_str_view_t name, uint64_t* out) {
        if (!name.data || !name.len || name.len>255 || !out) return VISE_ERR_INVALID_ARG;
        *out=0;
        if (!HasCapability("natives")) return VISE_ERR_UNAVAILABLE;
        std::string_view text(name.data,name.len);
        if (text.find('\0')!=text.npos) return VISE_ERR_INVALID_ARG;
        const auto& cat=db::Embedded();
        auto id=cat.Id(EngineHash(text));
        if (!id || Conflict(cat.Normalize(id)) || !ApiNativeExists(id)) return VISE_ERR_NOT_FOUND;
        *out=id;
        return VISE_OK;
    }
    static vise_status_t VISE_CALL Invoke(void* p, uint64_t id, vise_native_ctx_v1* ctx) {
        if (!ctx || ctx->size<sizeof(*ctx) || ctx->flags || ctx->arg_count>VISE_NATIVE_MAX_ARGS)
            return VISE_ERR_INVALID_ARG;
        ctx->return_count=0;
        if (activeGuest!=p || !CanDispatch() || !HasCapability("natives")) return VISE_ERR_UNAVAILABLE;
        const auto& cat=db::Embedded();
        if (!id || cat.Id(id)!=id || Conflict(cat.Normalize(id)) || !ApiNativeExists(id))
            return VISE_ERR_NOT_FOUND;
        ApiNativeInit(id);
        for (uint32_t j=0;j<ctx->arg_count;j++) ApiNativePush64(ctx->args[j]);
        const auto* result=ApiNativeCall();
        if (staging.error!=SHVI_OK) return VISE_ERR_UNAVAILABLE;
        static_assert(sizeof(ctx->returns)==sizeof(staging.result));
        std::memcpy(ctx->returns,result,sizeof(ctx->returns));
        ctx->return_count=VISE_NATIVE_MAX_RETURNS;
        return VISE_OK;
    }
    static bool TryTick(vise_tick_fn fn, void* user, double dt) {
        __try { fn(user,dt); return true; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    static void Run(void* p) {
        auto& v=*static_cast<ViseGuest*>(p);
        auto now=GetTickCount64();
        for (uint32_t i=0; i<v.used && g_pluginsRun && !g->guard.Latched(); ++i) {
            auto& slot=v.slots[i];
            if (!slot.active) continue;
            const double dt=slot.last ? static_cast<double>(now-slot.last)/1000.0 : 0.0;
            slot.last=now;
            activeGuest=&v;
            if (!TryTick(slot.callback,slot.user,dt)) {
                slot.active=false;
                SHVI_LOG("VISE guest: stopped a faulting callback");
            }
            activeGuest=nullptr;
            ResetDispatch();
        }
    }
    explicit ViseGuest(HMODULE m):owner(m),generation(nextGeneration++) {
        api.size=sizeof(api); api.abi_major=1; api.abi_minor=1; api.ctx=this;
        api.log=Log; api.register_tick=Register; api.unregister_tick=Unregister;
        api.query_capability=Capability; api.invoke_native=Invoke; api.resolve_native_name=Resolve;
        api.register_ui=[](void*,vise_str_view_t,vise_ui_fn,void*,vise_handle_t*) { return VISE_ERR_NOT_SUPPORTED; };
        api.unregister_ui=[](void*,vise_handle_t) { return VISE_ERR_NOT_SUPPORTED; };
        api.invoke_interface=[](void*,uint32_t,uint32_t,vise_native_ctx_v1*) { return VISE_ERR_NOT_SUPPORTED; };
        info.size=sizeof(info);
    }
    int Start(vise_plugin_entry_fn init) {
        __try {
            if (init(&api,&info)!=VISE_OK) return SHVI_E_FAILED;
            if (info.size<sizeof(info) || info.abi_major!=1 || info.abi_minor>1) {
                Stop();
                return SHVI_E_ABI_MISMATCH;
            }
            if (used && !g->tickCallbacks.Add(owner,Run,this)) {
                Stop();
                return SHVI_E_FAILED;
            }
            return SHVI_OK;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return SHVI_E_FAILED; }
    }
    void Stop() {
        auto quit=reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(owner,"vise_plugin_shutdown"));
        if (quit) {
            __try { quit(&api); }
            __except(EXCEPTION_EXECUTE_HANDLER) { SHVI_LOG("VISE guest shutdown fault"); }
        }
    }
};
