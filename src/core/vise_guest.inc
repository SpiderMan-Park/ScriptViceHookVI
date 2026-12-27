// VISE 1.10 guest table. Individual services are capability gated.
// The external-host adapter in adapter.inc works in the opposite direction.
struct ViseGuest {
    struct Slot {
        vise_tick_fn callback{};
        void* user{};
        std::atomic<bool> active{};
        ULONGLONG last{};
    };
    HMODULE owner{};
    // A guest can request the existing SDK only on its own init stack.
    // Access through a named service avoids changing the VISE 1.4 prefix.
    inline static thread_local ViseGuest* opening=nullptr;
    bool usesRuntime{};
    static const shvi_api* Bind(const void* tableAddress,void* caller) noexcept {
        auto* v=opening;
        // SHVI_THIS_MODULE is usually a module-local anchor, not an HMODULE.
        if(!v||!v->owner||!caller||initializingModule!=v->owner||!v->accepting||
           ModuleOf(caller)!=v->owner||
           tableAddress!=&v->api||!g||g->guard.Latched()||!HasCapability(SHVI_VISE_RUNTIME_SERVICE))
            return nullptr;
        v->usesRuntime=true;
        return &g_api;
    }
    cost::Ticket costTicket;
    shvi_vise_host_v110 host{};
    shvi_vise_host_v14& table=host.v14;
    shvi_vise_host_v12& extension=table.v13.v12;
    vise_host_api_v1& api=extension.base;
    struct UiSlot {
        vise_ui_fn callback{};
        void* user{};
        std::atomic<bool> active{};
    };
    std::array<UiSlot,32> ui{};
    std::atomic<uint32_t> uiUsed{};
    std::recursive_mutex uiLock, tickLock;
    bool attached{}, initialized{}, accepting{};
    static constexpr uint32_t uiOffset=32;
    using PresentBinding=int (*)(overlay::PresentFn,void*);
    PresentBinding detach=overlay::UnregisterPresent;
    vise_plugin_info_v1 info{};
    std::array<Slot, 32> slots{};
    std::atomic<uint32_t> used{};
    uint32_t generation{};
    inline static std::atomic<uint32_t> nextGeneration{1};
    inline static thread_local ViseGuest* activeGuest=nullptr;
    GuestEvents::Owner events{};
    static vise_status_t VISE_CALL Subscribe(void* p,vise_str_view_t name,shvi_vise_event_fn fn,
                                              void* user,vise_handle_t* out) {
        if (out) *out={};
        if (!p || !out || !fn || !GuestEvents::Text(name,128)) return VISE_ERR_INVALID_ARG;
        auto& v=*static_cast<ViseGuest*>(p);
        if (ModuleOf(reinterpret_cast<void*>(fn))!=v.owner) return VISE_ERR_INVALID_ARG;
        try { return g->events.Add(v.events,p,name,fn,user,*out); }
        catch (...) { return VISE_ERR_OUT_OF_MEMORY; }
    }
    static vise_status_t VISE_CALL Unsubscribe(void* p,vise_handle_t h) {
        if (!p) return VISE_ERR_INVALID_ARG;
        return g->events.Remove(static_cast<ViseGuest*>(p)->events,h);
    }
    static bool TryEvent(const GuestEvents::Handler& h,const GuestEvents::Message& m) {
        __try {
            h.fn(h.user,{m.name.data(),m.name.size()},{m.payload.data(),m.payload.size()});
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    static bool NotifyGuest(const GuestEvents::Handler& h,const GuestEvents::Message& m) {
        if (!g_pluginsRun || g->guard.Latched()) return true;
        auto previous=std::exchange(activeGuest,static_cast<ViseGuest*>(h.guest));
        auto fiber=std::exchange(activeScript,nullptr);
        const auto saved=staging;
        staging={};
        const bool blocked=std::exchange(guestNoYield,true);
        cost::Slice visit(static_cast<ViseGuest*>(h.guest)->costTicket);
        const bool ok=TryEvent(h,m);
        visit.finish();
        guestNoYield=blocked;
        ResetDispatch();
        staging=saved;
        activeScript=fiber;
        activeGuest=previous;
        if (!ok) SHVI_LOG("VISE guest: stopped a faulting event callback");
        return ok;
    }
    static vise_status_t VISE_CALL Emit(void* p,vise_str_view_t name,vise_str_view_t payload,uint32_t flags) {
        if (!p || flags>3 || !GuestEvents::Text(name,128) || (name.len==1 && name.data[0]=='*'))
            return VISE_ERR_INVALID_ARG;
        if (g->guard.Latched()) return VISE_ERR_UNAVAILABLE;
        auto& v=*static_cast<ViseGuest*>(p);
        try {
            if (!GuestEvents::Payload(payload)) return VISE_ERR_INVALID_ARG;
            GuestEvents::Message m{v.generation,(flags&SHVI_VISE_EXCLUDE_SELF)!=0,
                {name.data,name.len},{payload.len ? payload.data : "",payload.len}};
            if (activeGuest==p && g_pluginsRun && !(flags&SHVI_VISE_DEFERRED))
                return g->events.Deliver(m,NotifyGuest);
            return g->events.Queue(v.events,std::move(m));
        } catch (...) { return VISE_ERR_OUT_OF_MEMORY; }
    }
#include "vise_tasks.inc"

    static void VISE_CALL Log(void*, vise_log_level_t level, vise_str_view_t message) {
        if(message.data)log::WriteMessage(static_cast<uint32_t>(level),message.data,message.len);
    }
    struct Reader { shvi_vise_log_line_fn deliver; void* user; };
    static bool HistoryLine(void* user,uint64_t seq,uint32_t level,const char* data,size_t len) {
        const auto* reader=static_cast<Reader*>(user);
        __try {
            reader->deliver(reader->user,seq,static_cast<vise_log_level_t>(level),{data,len});
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    static vise_status_t VISE_CALL ReadLog(void* ctx,uint64_t after,shvi_vise_log_line_fn fn,
                                          void* user,uint64_t* last) {
        if(last)*last=after;
        if(!ctx||!last||!fn)return VISE_ERR_INVALID_ARG;
        Reader reader{fn,user};
        return log::ReadHistory(after,HistoryLine,&reader,last)?VISE_OK:VISE_ERR_UNAVAILABLE;
    }
    static vise_status_t VISE_CALL NoHandle(void*,vise_handle_t) {
        return VISE_ERR_NOT_SUPPORTED;
    }
    template<class Descriptor>
    static vise_status_t VISE_CALL NoService(void*,const Descriptor*,vise_handle_t* out) {
        if(out)*out={};
        return VISE_ERR_NOT_SUPPORTED;
    }
    static vise_status_t VISE_CALL Register(void* p, vise_tick_fn fn, void* user, vise_handle_t* out) {
        if (out) *out={};
        if (!p) return VISE_ERR_INVALID_ARG;
        auto& v=*static_cast<ViseGuest*>(p);
        if (!fn || !out || initializingModule!=v.owner || !v.accepting || ModuleOf(reinterpret_cast<void*>(fn))!=v.owner)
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
        if (!p) return VISE_ERR_INVALID_ARG;
        auto& v=*static_cast<ViseGuest*>(p);
        if (!h.id || h.generation!=v.generation || h.id>v.used) return VISE_ERR_NOT_FOUND;
        // Never wait on another plugin callback. Success means the user data
        // will not be used in a later dispatch. Self-removal is supported.
        std::unique_lock lock(v.tickLock,std::try_to_lock);
        if (!lock.owns_lock()) return VISE_ERR_UNAVAILABLE;
        return v.slots[h.id-1].active.exchange(false) ? VISE_OK : VISE_ERR_NOT_FOUND;
    }
    static vise_status_t VISE_CALL RegisterUi(void* p, vise_str_view_t tab, vise_ui_fn fn, void* user,
                                                vise_handle_t* out) {
        if (out) *out={};
        if (!p) return VISE_ERR_INVALID_ARG;
        if (!HasCapability("present")) return VISE_ERR_NOT_SUPPORTED;
        auto& v=*static_cast<ViseGuest*>(p);
        if (!fn || !out || !tab.data || !tab.len || tab.len>255 || std::memchr(tab.data,0,tab.len) ||
            initializingModule!=v.owner || !v.accepting || ModuleOf(reinterpret_cast<void*>(fn))!=v.owner)
            return VISE_ERR_INVALID_ARG;
        const uint32_t i=v.uiUsed.load();
        if (i>=v.ui.size()) return VISE_ERR_UNAVAILABLE;
        auto& slot=v.ui[i];
        slot.callback=fn;
        slot.user=user;
        slot.active=true;
        *out={uiOffset+i+1,v.generation};
        v.uiUsed=i+1;
        return VISE_OK;
    }
    static vise_status_t VISE_CALL UnregisterUi(void* p, vise_handle_t h) {
        if (!p) return VISE_ERR_INVALID_ARG;
        if (!HasCapability("present")) return VISE_ERR_NOT_SUPPORTED;
        auto& v=*static_cast<ViseGuest*>(p);
        if (h.id<=uiOffset || h.generation!=v.generation || h.id-uiOffset>v.uiUsed)
            return VISE_ERR_NOT_FOUND;
        std::unique_lock lock(v.uiLock,std::try_to_lock);
        if (!lock.owns_lock()) return VISE_ERR_UNAVAILABLE;
        return v.ui[h.id-uiOffset-1].active.exchange(false) ? VISE_OK : VISE_ERR_NOT_FOUND;
    }
    static bool TryUi(vise_ui_fn fn, void* user) {
        __try { fn(user); return true; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    static void Present(const overlay::PresentContext&, void* p) {
        auto& v=*static_cast<ViseGuest*>(p);
        std::lock_guard lock(v.uiLock);
        for (uint32_t i=0; i<v.uiUsed && g_pluginsRun && !g->guard.Latched(); ++i) {
            auto& slot=v.ui[i];
            if (!slot.active) continue;
            auto previous=std::exchange(activeGuest,nullptr);
            const bool blocked=std::exchange(guestNoYield,true);
            if (!TryUi(slot.callback,slot.user)) {
                slot.active=false;
                SHVI_LOG("VISE guest: stopped a faulting overlay callback");
            }
            guestNoYield=blocked;
            activeGuest=previous;
        }
    }
    static vise_status_t VISE_CALL MenuOpen(void* p,int32_t* open) {
        if (!p || !open) return VISE_ERR_INVALID_ARG;
        *open=g && g_pluginsRun && !g->guard.Latched() &&
              input::State().Blocks(input::kBlockAll,GetTickCount64());
        return VISE_OK;
    }
    static vise_status_t VISE_CALL Image(void* p,shvi_vise_image_v1* out) {
        if (!p || !out || out->size<sizeof(*out)) return VISE_ERR_INVALID_ARG;
        *out={};
        out->size=sizeof(*out);
        if (!g || g->adapter || g->guard.Latched() || !g->host.exe) return VISE_ERR_UNAVAILABLE;
        size_t bytes{};
        auto* image=ApiGameImage(&bytes);
        auto* profile=profiles::Match(ApiGameBuild(),bytes,IMAGE_FILE_MACHINE_AMD64);
        if (!image || !profile || g->profileId!=profile->id) return VISE_ERR_UNAVAILABLE;
        out->coff_timestamp=profile->build;
        out->base_address=reinterpret_cast<uintptr_t>(image);
        out->image_size=bytes;
        out->build={profile->version,std::strlen(profile->version)};
        return VISE_OK;
    }
    static vise_status_t VISE_CALL Capability(void* p, vise_str_view_t name, int32_t* out) {
        if (!p || !out || !name.data || name.len>100) return VISE_ERR_INVALID_ARG;
        const std::string_view n(name.data,name.len);
        if (n=="target_image") {
            shvi_vise_image_v1 image{};
            image.size=sizeof(image);
            *out=Image(p,&image)==VISE_OK;
            return VISE_OK;
        }
        *out=n=="script_tick" || n=="events" || n=="fibers" || n=="log_read" ||
             (n==SHVI_VISE_RUNTIME_SERVICE && HasCapability(n) && !g->guard.Latched()) ||
             (n=="keyboard" && HasCapability("keyboard")) ||
             (n=="natives" && HasCapability("natives") && !g->guard.Latched()) ||
             ((n=="overlay" || n=="overlay_draw") && HasCapability("present"));
        return VISE_OK;
    }
    static vise_status_t VISE_CALL Resolve(void* p, vise_str_view_t name, uint64_t* out) {
        if (!p || !name.data || !name.len || name.len>255 || !out) return VISE_ERR_INVALID_ARG;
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
        if (!p || !id || !ctx || ctx->size<sizeof(*ctx) || ctx->flags || ctx->arg_count>VISE_NATIVE_MAX_ARGS)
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
        std::lock_guard lock(v.tickLock);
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
    explicit ViseGuest(HMODULE m):owner(m),costTicket(cost::bind(m)),generation(nextGeneration++) {
        api.size=sizeof(host); api.abi_major=1; api.abi_minor=10; api.ctx=this;
        api.log=Log; api.register_tick=Register; api.unregister_tick=Unregister;
        api.query_capability=Capability; api.invoke_native=Invoke; api.resolve_native_name=Resolve;
        api.register_ui=RegisterUi; api.unregister_ui=UnregisterUi;
        extension.is_menu_open=MenuOpen;
        extension.target_image=Image;
        table.v13.subscribe_event=Subscribe;
        table.v13.unsubscribe_event=Unsubscribe;
        table.v13.emit_event=Emit;
        table.register_script=RegisterScript;
        table.unregister_script=UnregisterScript;
        table.script_wait=ScriptWait;
        table.register_hud=RegisterHud;
        table.unregister_hud=UnregisterHud;
        table.register_key=RegisterKey;
        table.unregister_key=UnregisterKey;
        host.register_pause_entry=NoService<vise_pause_entry_desc_v1>;
        host.unregister_pause_entry=NoHandle;
        host.set_pause_page_active=[](void*,vise_handle_t,int32_t){return VISE_ERR_NOT_SUPPORTED;};
        host.return_to_pause_entry=NoHandle;
        host.register_hook=NoService<vise_hook_desc_v1>;
        host.unregister_hook=NoHandle;
        host.read_log=ReadLog;
        api.invoke_interface=[](void*,uint32_t,uint32_t,vise_native_ctx_v1*) { return VISE_ERR_NOT_SUPPORTED; };
        info.size=sizeof(info);
    }
    static bool ValidView(vise_str_view_t field) {
        return field.len<=4096 && (!field.len || field.data);
    }
    int Start(vise_plugin_entry_fn init, PresentBinding attach=overlay::RegisterPresent,
              PresentBinding remove=overlay::UnregisterPresent) {
        // Reject nested and duplicate initialization before opening an event
        // owner. Cleanup on a failed reentry must never tear down a live guest.
        if(!init || opening || accepting || initialized) return SHVI_E_NOT_READY;
        __try {
            g->events.Open(events,generation);
            accepting=true;
            opening=this;
            const auto result=init(&api,&info);
            opening=nullptr;
            accepting=false;
            if (result!=VISE_OK) {
                Stop();
                return SHVI_E_FAILED;
            }
            initialized=true;
            if (info.size<sizeof(info) || info.abi_major!=1 || info.abi_minor>api.abi_minor ||
                !ValidView(info.name) || !ValidView(info.version) || !ValidView(info.author)) {
                Stop();
                return SHVI_E_ABI_MISMATCH;
            }
            if (uiUsed) {
                detach=remove;
                if (attach(Present,this)!=SHVI_OK) {
                    Stop();
                    return SHVI_E_FAILED;
                }
                attached=true;
            }
            if (used && !g->tickCallbacks.Add(owner,Run,this)) {
                Stop();
                return SHVI_E_FAILED;
            }
            if (!StartTasks()) {
                Stop();
                return SHVI_E_FAILED;
            }
            return SHVI_OK;
        } __except(EXCEPTION_EXECUTE_HANDLER) {
            if(opening==this)opening=nullptr;
            accepting=false;
            Stop();
            return SHVI_E_FAILED;
        }
    }
    void Stop() {
        if (!std::exchange(initialized,false)) {
            g->events.Close(events);
            return;
        }
        // The overlay lock drains an in-flight frame before guest state is released.
        g->events.Retire(events);
        if (std::exchange(attached,false)) detach(Present,this);
        StopTasks();
        g->tickCallbacks.RemoveMatching(Run,this);
        auto quit=reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(owner,"vise_plugin_shutdown"));
        if (quit) {
            __try { quit(&api); }
            __except(EXCEPTION_EXECUTE_HANDLER) { SHVI_LOG("VISE guest shutdown fault"); }
        }
        g->events.Close(events);
    }
};

void DrainGuestEvents() {
    g->events.Drain(ViseGuest::NotifyGuest);
}

bool YieldGuestScript(uint32_t ms) {
    if (!ViseGuest::activeScript) return false;
    ViseGuest::Suspend(*ViseGuest::activeScript,ms);
    return true;
}
