// VISE 1.4 callbacks are owned by the guest. Bind transports only after
// successful plugin initialization. Owner generations reject old handles.
template<class F> struct Binding {
    F fn{};
    void* user{};
    std::atomic<bool> active{};
};
struct Script : Binding<shvi_vise_script_fn> {
    ViseGuest* guest{};
    std::atomic<bool> running{};
};
inline static thread_local Script* activeScript=nullptr;
std::array<Script,32> scripts{};
std::array<Binding<shvi_vise_hud_fn>,32> hud{};
std::array<Binding<shvi_vise_key_fn>,32> keys{};
std::array<bool,256> down{};
uint32_t keyEpoch{};
std::recursive_mutex keyLock,hudLock;
std::mutex scriptsLock;
uint32_t scriptCount{},hudCount{},keyCount{};
bool hudBound{},keysBound{};
static constexpr uint32_t scriptOffset=64, hudOffset=96, keyOffset=128;

template<class A,class F>
vise_status_t BindTask(A& slots,uint32_t& count,uint32_t offset,F fn,void* user,vise_handle_t* out) {
    if (!out || !fn || initializingModule!=owner || !accepting ||
        ModuleOf(reinterpret_cast<void*>(fn))!=owner) return VISE_ERR_INVALID_ARG;
    if (count>=slots.size()) return VISE_ERR_UNAVAILABLE;
    auto& item=slots[count++];
    item.fn=fn;
    item.user=user;
    item.active=true;
    *out={offset+count,generation};
    return VISE_OK;
}
template<class A>
vise_status_t DropTask(A& slots,uint32_t count,uint32_t offset,vise_handle_t h,std::recursive_mutex& lock) {
    if (h.generation!=generation || h.id<=offset || h.id-offset>count) return VISE_ERR_NOT_FOUND;
    std::unique_lock guard(lock,std::try_to_lock);
    if (!guard.owns_lock()) return VISE_ERR_UNAVAILABLE;
    return slots[h.id-offset-1].active.exchange(false) ? VISE_OK : VISE_ERR_NOT_FOUND;
}
static vise_status_t VISE_CALL RegisterScript(void* p,shvi_vise_script_fn fn,void* user,vise_handle_t* out) {
    if (out) *out={};
    if (!p) return VISE_ERR_INVALID_ARG;
    auto& v=*static_cast<ViseGuest*>(p);
    std::lock_guard guard(v.scriptsLock);
    return v.BindTask(v.scripts,v.scriptCount,scriptOffset,fn,user,out);
}
static vise_status_t VISE_CALL UnregisterScript(void* p,vise_handle_t h) {
    if (!p) return VISE_ERR_INVALID_ARG;
    auto& v=*static_cast<ViseGuest*>(p);
    std::lock_guard guard(v.scriptsLock);
    if (h.generation!=v.generation || h.id<=scriptOffset || h.id-scriptOffset>v.scriptCount)
        return VISE_ERR_NOT_FOUND;
    auto& s=v.scripts[h.id-scriptOffset-1];
    if (&s!=activeScript && s.running.exchange(true)) return VISE_ERR_UNAVAILABLE;
    bool removed=s.active.exchange(false);
    if (&s!=activeScript) s.running=false;
    if (!removed) return VISE_ERR_NOT_FOUND;
    if (s.guest) {
        try { g->scheduler.RemoveOwner(&s); }
        catch (...) { return VISE_ERR_OUT_OF_MEMORY; }
    }
    return VISE_OK;
}
static bool RunScriptBody(Script& script) {
    __try { script.fn(script.user); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void RunScript(void* data) {
    auto& s=*static_cast<Script*>(data);
    if (s.running.exchange(true)) return; // cancellation in progress
    if (s.active && g_pluginsRun && !g->guard.Latched()) {
        activeGuest=s.guest;
        activeScript=&s;
        if (!RunScriptBody(s)) SHVI_LOG("VISE guest: stopped a faulting script");
        activeGuest=nullptr;
        activeScript=nullptr;
    }
    s.active=false;
    s.running=false;
}
static vise_status_t VISE_CALL ScriptWait(void* p,double ms) {
    if (!p || !std::isfinite(ms) || ms<0 || ms>60000) return VISE_ERR_INVALID_ARG;
    auto* s=activeScript;
    if (!s || activeGuest!=p || FiberScheduler::Owner()!=s || guestNoYield) return VISE_ERR_UNAVAILABLE;
    return WaitInScript(static_cast<uint32_t>(std::ceil(ms))) ? VISE_OK : VISE_ERR_UNAVAILABLE;
}
static void Suspend(Script& script,uint32_t ms) {
    auto* s=&script;
    // Never leave thread-local identity attached to a suspended fiber.
    activeGuest=nullptr;
    activeScript=nullptr;
    s->running=false;
    FiberScheduler::Wait(ms);
    // Cancellation can race with the scheduler's ready list on this frame.
    // Do not return to guest code once unregistration has succeeded.
    while (s->running.exchange(true) || !s->active) FiberScheduler::Wait(0);
    activeGuest=s->guest;
    activeScript=s;
}
static vise_status_t VISE_CALL RegisterHud(void* p,shvi_vise_hud_fn fn,void* user,vise_handle_t* out) {
    if (out) *out={};
    if (!p) return VISE_ERR_INVALID_ARG;
    if (!HasCapability("present")) return VISE_ERR_NOT_SUPPORTED;
    auto& v=*static_cast<ViseGuest*>(p);
    return v.BindTask(v.hud,v.hudCount,hudOffset,fn,user,out);
}
static vise_status_t VISE_CALL UnregisterHud(void* p,vise_handle_t h) {
    if (!p) return VISE_ERR_INVALID_ARG;
    if (!HasCapability("present")) return VISE_ERR_NOT_SUPPORTED;
    auto& v=*static_cast<ViseGuest*>(p);
    return v.DropTask(v.hud,v.hudCount,hudOffset,h,v.hudLock);
}
static bool TryHud(shvi_vise_hud_fn fn,void* user,const shvi_vise_draw_v1* draw) {
    __try { fn(user,draw); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void VISE_CALL DrawHud(void* p,const shvi_vise_draw_v1* draw) {
    auto& v=*static_cast<ViseGuest*>(p);
    std::lock_guard lock(v.hudLock);
    for (uint32_t i=0;i<v.hudCount && g_pluginsRun && !g->guard.Latched();++i) {
        auto& item=v.hud[i];
        if (!item.active) continue;
        auto previous=std::exchange(activeGuest,nullptr);
        const bool blocked=std::exchange(guestNoYield,true);
        const bool delivered=TryHud(item.fn,item.user,draw);
        overlay::EndHudCallback(draw);
        if (!delivered) {
            item.active=false;
            SHVI_LOG("VISE guest: stopped a faulting HUD callback");
        }
        guestNoYield=blocked;
        activeGuest=previous;
    }
}
static vise_status_t VISE_CALL RegisterKey(void* p,shvi_vise_key_fn fn,void* user,vise_handle_t* out) {
    if (out) *out={};
    if (!p) return VISE_ERR_INVALID_ARG;
    if (!HasCapability("keyboard")) return VISE_ERR_NOT_SUPPORTED;
    auto& v=*static_cast<ViseGuest*>(p);
    return v.BindTask(v.keys,v.keyCount,keyOffset,fn,user,out);
}
static vise_status_t VISE_CALL UnregisterKey(void* p,vise_handle_t h) {
    if (!p) return VISE_ERR_INVALID_ARG;
    if (!HasCapability("keyboard")) return VISE_ERR_NOT_SUPPORTED;
    auto& v=*static_cast<ViseGuest*>(p);
    return v.DropTask(v.keys,v.keyCount,keyOffset,h,v.keyLock);
}
static bool TryKey(shvi_vise_key_fn fn,void* user,uint32_t key,int pressed,uint32_t mods) {
    __try { fn(user,key,pressed,mods); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void Key(uint32_t key,int pressed,void* p) {
    auto& v=*static_cast<ViseGuest*>(p);
    if (key>=v.down.size()) return;
    std::lock_guard lock(v.keyLock);
    auto& d=v.down;
    const auto epoch=g->keyEpoch.load();
    if (v.keyEpoch!=epoch) {
        d.fill(false);
        v.keyEpoch=epoch;
    }
    uint32_t mods=pressed && d[key] ? SHVI_VISE_MOD_REPEAT : 0;
    d[key]=pressed!=0;
    if (d[VK_SHIFT] || d[VK_LSHIFT] || d[VK_RSHIFT]) mods|=SHVI_VISE_MOD_SHIFT;
    if (d[VK_CONTROL] || d[VK_LCONTROL] || d[VK_RCONTROL]) mods|=SHVI_VISE_MOD_CTRL;
    if (d[VK_MENU] || d[VK_LMENU] || d[VK_RMENU]) mods|=SHVI_VISE_MOD_ALT;
    for (uint32_t i=0;i<v.keyCount && g_pluginsRun && !g->guard.Latched();++i) {
        auto& item=v.keys[i];
        if (!item.active) continue;
        auto previous=std::exchange(activeGuest,nullptr);
        const bool blocked=std::exchange(guestNoYield,true);
        if (!TryKey(item.fn,item.user,key,pressed,mods)) {
            item.active=false;
            SHVI_LOG("VISE guest: stopped a faulting key callback");
        }
        guestNoYield=blocked;
        activeGuest=previous;
    }
}
bool StartTasks() {
    std::lock_guard guard(scriptsLock);
    for (uint32_t i=0;i<scriptCount;++i) {
        auto& script=scripts[i];
        if (!script.active) continue;
        script.guest=this;
        g->scheduler.Add(&script,RunScript,&script,0,costTicket);
    }
    if (hudCount) {
        if (overlay::RegisterHud(DrawHud,this)!=SHVI_OK) return false;
        hudBound=true;
    }
    if (keyCount) {
        if (!g->keys.Add(owner,Key,this)) return false;
        keysBound=true;
    }
    return true;
}
void StopTasks() {
    if (std::exchange(keysBound,false)) g->keys.RemoveMatching(Key,this);
    if (std::exchange(hudBound,false)) overlay::UnregisterHud(DrawHud,this);
    std::lock_guard guard(scriptsLock);
    for (uint32_t i=0;i<scriptCount;++i) {
        auto& s=scripts[i];
        if (std::exchange(s.guest,nullptr)) g->scheduler.DropOwnerNow(&s);
    }
}
