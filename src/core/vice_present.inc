// SPDX-License-Identifier: GPL-3.0-or-later
// The overlay retains its command list, queue, back buffer and descriptors.
// Only the current frame's borrowed objects are exposed to the callback.
namespace vice_present {
struct Info {
    std::uint32_t size;
    void* swapChain;
    void* queue;
    void* device;
    void* commandList;
    void* backBuffer;
    std::uint64_t rtv;
    int width, height;
    std::uint32_t format;
};
static_assert(sizeof(Info) == 72 && offsetof(Info, swapChain) == 8 &&
    offsetof(Info, queue) == 16 && offsetof(Info, device) == 24 &&
    offsetof(Info, commandList) == 32 && offsetof(Info, backBuffer) == 40 &&
    offsetof(Info, rtv) == 48 && offsetof(Info, width) == 56 && offsetof(Info, format) == 64);
using Fn = void (*)(const Info*, void*);

enum class State { staged, installing, active, retired };
struct Binding {
    Fn fn{};
    void* ctx{};
    HMODULE module{};
    State state{};
    DWORD loader{};
    bool executing{};
};
static std::mutex registry;
static std::map<int, Binding> entries;
static int serial{};

// The overlay snapshots callbacks for a frame. Never put a Binding* in
// that snapshot. A stale token cannot resolve to a new plugin, even if
// the module base or the original context pointer has since been reused.
static void* token(int id) { return reinterpret_cast<void*>(static_cast<std::uintptr_t>(id)); }
static void dispatch(const overlay::PresentContext&, void*);
static bool installed() {
    // LoadPlugin holds the host alive for this entire attach. Never wait
    // on service, publication or render locks from the loader callback.
    if (loadingBatch) return g && !g->adapter && !g->portable && !g->viceHost && g->overlayAvailable && !g->guard.Latched();
    if (releasing) return false;
    std::lock_guard lock(serviceMutex);
    return servicesVisible && g && !g->adapter && !g->portable && !g->viceHost && g->overlayAvailable && !g->guard.Latched();
}

// Unregistering under registry would invert the overlay's recursive render
// lock with this one. Retain the disabled record until an executing callback
// leaves, so plugin unload can still drain a callback that removed itself.
static bool detach(int id, bool unloading) {
    if (id <= 0) return false;
    {
        std::lock_guard lock(registry);
        auto it = entries.find(id);
        if (it == entries.end()) return false;
        auto& binding = it->second;
        if (binding.state == State::staged) {
            entries.erase(it);
            return true;
        }
        if ((binding.state == State::retired && !unloading) || loadingBatch || releasing) return false;
        binding.state = State::retired;
    }
    // This call drains an external present even if another callback in the
    // current snapshot already unregistered this id.
    overlay::UnregisterPresent(&dispatch, token(id));
    std::lock_guard lock(registry);
    const auto it = entries.find(id);
    if (it != entries.end() && !it->second.executing) entries.erase(it);
    return true;
}

static void removeOwner(void* owner) {
    if (!owner) return;
    int cursor{};
    for (;;) {
        int id{};
        {
            std::lock_guard lock(registry);
            for (auto it = entries.upper_bound(cursor); it != entries.end(); ++it) {
                if (it->second.module == owner) { id = it->first; break; }
            }
        }
        if (!id) return;
        detach(id, true);
        cursor = id;
    }
}

static bool invokeCpp(Fn fn, const Info* frame, void* user) {
    try { fn(frame, user); return true; }
    catch (...) { return false; }
}
static bool invoke(Fn fn, const Info* frame, void* user) {
    __try { return invokeCpp(fn, frame, user); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void dispatch(const overlay::PresentContext& c, void* key) {
    const auto id = static_cast<int>(reinterpret_cast<std::uintptr_t>(key));
    if (!g || !g_pluginsRun.load() || g->guard.Latched() || !c.swapChain || !c.queue ||
        !c.device || !c.list || !c.backBuffer || !c.rtv || !c.format ||
        !c.width || !c.height || c.width > INT_MAX || c.height > INT_MAX) return;
    Binding call;
    {
        std::lock_guard lock(registry);
        auto it = entries.find(id);
        if (it == entries.end() || it->second.state != State::active || it->second.executing) return;
        it->second.executing = true;
        call = it->second;
    }
    bool ok = true;
    if (KnownPlugin(call.module) && g_pluginsRun.load() && !g->guard.Latched()) {
        const Info frame{sizeof(Info), c.swapChain, c.queue, c.device, c.list, c.backBuffer,
            c.rtv, static_cast<int>(c.width), static_cast<int>(c.height), c.format};
        ok = invoke(call.fn, &frame, call.ctx);
    }
    {
        std::lock_guard lock(registry);
        auto it = entries.find(id);
        if (it != entries.end()) {
            it->second.executing = false;
            if (it->second.state == State::retired || !ok) entries.erase(it);
        }
    }
    if (!ok) {
        overlay::UnregisterPresent(&dispatch, key);
        SHVI_LOG("vice: present callback %d faulted and was removed", id);
    }
}

static bool activate(int id, HMODULE accepted) {
    Binding call;
    {
        std::lock_guard lock(registry);
        auto it = entries.find(id);
        if (it == entries.end()) return false;
        if (!accepted || it->second.module != accepted || it->second.state != State::staged) {
            entries.erase(it);
            return false;
        }
        it->second.state = State::installing;
        call = it->second;
    }
    bool registered{};
    try {
        if (installed() && g->retiring.load() != accepted &&
            ModuleOf(reinterpret_cast<const void*>(call.fn)) == accepted && !overlay::GetStatus().disabled)
            registered = overlay::RegisterPresent(&dispatch, token(id)) == SHVI_OK;
    } catch (...) { registered = false; }
    {
        std::lock_guard lock(registry);
        auto it = entries.find(id);
        if (it != entries.end() && it->second.state == State::installing) {
            if (registered && g && g->retiring.load() != accepted && !g->guard.Latched()) {
                it->second.state = State::active;
                return true;
            }
            entries.erase(it);
        }
    }
    // The module could have retired while registration waited for a frame.
    if (registered) overlay::UnregisterPresent(&dispatch, token(id));
    return false;
}

// A direct-import DllMain can register before LoadLibraryExW returns.
// Publish only this loader thread's entries for the successfully loaded
// module. A rejected batch must not keep a pointer to a failed image.
static bool finishAttach(HMODULE module) {
    const auto saved = GetLastError();
    const auto tid = GetCurrentThreadId();
    bool any{};
    for (;;) {
        int id{};
        {
            std::lock_guard lock(registry);
            for (const auto& [candidate, entry] : entries)
                if (entry.state == State::staged && entry.loader == tid) { id = candidate; break; }
        }
        if (!id) break;
        if (activate(id, module)) any = true;
    }
    SetLastError(saved);
    return any;
}
static int bind(Fn fn, void* ctx) {
    if (!fn || releasing || !installed()) return 0;
    const auto module = ModuleOf(reinterpret_cast<const void*>(fn));
    if (!module || (!loadingBatch && !KnownPlugin(module))) return 0;
    const DWORD loader = loadingBatch ? GetCurrentThreadId() : 0;
    int id{};
    {
        std::lock_guard lock(registry);
        if (g->retiring.load() == module || g->guard.Latched() || serial == INT_MAX) return 0;
        id = ++serial;
        entries.emplace(id, Binding{fn, ctx, module, State::staged, loader, false});
    }
    if (loader) return id;
    return activate(id, module) ? id : 0;
}
} // namespace vice_present

static int VicePresentFeature(std::string_view key) {
    if (key != "presentRegister" && key != "presentUnregister" && key != "presentSeen") return -1;
    return vice_present::installed();
}
SHVIX int presentRegister(vice_present::Fn fn, void* ctx) try {
    return vice_present::bind(fn, ctx);
} catch (...) { return 0; }
SHVIX int presentUnregister(int id) try {
    return vice_present::detach(id, false);
} catch (...) { return 0; }
SHVIX int presentSeen() try {
    return vice_present::installed() && overlay::PresentSeen();
} catch (...) { return 0; }
