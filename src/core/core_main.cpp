// Single-file offline story runtime for Windows. Adapted 2026-12-17 from ScriptHook VI 0.8.1.
// Loads one private directory only. No proxy, out-of-process helper, console or trainer.
#include "builtin.h"
#include "build_version.h"
#include "plugin_plan.h"
#include "plugin_capabilities.h"
#include "profiles.h"
#include "runner_layout.h"
#include "resource_service.h"
#include "mount_service.h"
#include "game_mount.h"
#include "vise_events.h"
#include <shvi/services.h>
#include <shvi/vice.h>
#include <shvi/host.h>
#include <vise.h>
#include <shvi/vise_guest.h>
#include <shvi/vise_runtime.h>
#include <intrin.h>
#include <dwrite_3.h>
#include <wrl/client.h>
// rpcndr.h defines small as char, which collides with callback snapshots.
#ifdef small
#undef small
#endif
#include "callbacks.h"
#include "crossmap.h"
#include "denylist.h"
#include "engine_call.h"
#include "optional_natives.h"
#include "fiber_scheduler.h"
#include "frame_admission.h"
#include "vice_input.h"
#include "../../compat/vice_client.h"
#include "vice_transport.h"
#include "vice_unload.h"
#include "vice_values.h"
#include "vice_requirements.h"
#include "json.h"
#include "../script/hash.h"
#include "game_profile.h"
#include "host_info.h"
#include "hot_reload.h"
#include "input_block.h"
#include <shvi/toolkit.h>
#include "plugin_messages.h"
#include "plugin_menu.h"
#include "plugin_sound.h"
#include "plugin_motion_fx.h"
#include "mouse_history.h"
#include <shvi/motion_fx.h>
#include <shvi/motion_sample.h>
#include <shvi/motion_control.h>
#include <shvi/entity_update.h>
#include <shvi/entity_link.h>
#include <shvi/ped_group.h>
#include <shvi/segment_visibility.h>
#include <shvi/segment_targets.h>
#include <shvi/segment_budget.h>
#include <chrono>
static_assert(sizeof(shvi_motion_sample_v1)==112);
static_assert(sizeof(shvi_move_receipt_v1)==32);
static_assert(offsetof(shvi_motion_control_v1,size)==0);
static_assert(offsetof(shvi_motion_control_v1,abi_major)==4);
static_assert(offsetof(shvi_motion_control_v1,abi_minor)==6);
static_assert(offsetof(shvi_motion_control_v1,capabilities)==8);
static_assert(offsetof(shvi_motion_control_v1,velocity)==16);
static_assert(offsetof(shvi_motion_control_v1,observe)==24);
static_assert(offsetof(shvi_motion_control_v1,stop)==32);
static_assert(offsetof(shvi_motion_control_v1,impulse)==40);
static_assert(offsetof(shvi_motion_control_v1,entity_impulse)==48);
static_assert(offsetof(shvi_motion_control_v1,measure)==56 && sizeof(shvi_motion_control_v1)==64);
static_assert(offsetof(shvi_entity_link_v1,begin_release)==40 && sizeof(shvi_entity_link_v1)==72);
static_assert(offsetof(shvi_motion_samples_v1,generation)==16&&sizeof(shvi_motion_samples_v1)==24);
#include <shvi/motion_blur.h>
#include <shvi/sound.h>
#include <shvi/controls.h>
#include <shvi/camera_lease.h>
#include <shvi/camera_view.h>
#include <shvi/vehicle_damage.hpp>
#include <shvi/motion_query.hpp>
static_assert(offsetof(shvi_camera_lease_v1,release)==24);
static_assert(offsetof(shvi_camera_lease_v1,owns)==32);
static_assert(offsetof(shvi_camera_lease_v1,begin)==40&&offsetof(shvi_camera_lease_v1,pending)==48);
static_assert(offsetof(shvi_camera_lease_v1,status)==56&&offsetof(shvi_camera_lease_v1,begin_timed)==64);
static_assert(offsetof(shvi_camera_lease_v1,timing)==72&&offsetof(shvi_camera_lease_v1,renew_checked)==80&&
              offsetof(shvi_camera_lease_v1,settling)==88&&sizeof(shvi_camera_lease_v1)==96);
#include <shvi/canvas.h>
#include <Xinput.h>
#include "invoker.h"
#include "log.h"
#include "native_table.h"
#include "online_guard.h"
#include "ped_create.h"
#include "title_finder.h"
#include "trace.h"
#include "overlay_d3d12.h"
#include "canvas_polygon.h"
#include "engine/draw.h"
#include "engine/game_code.h"
#include "engine/notify.h"
#include "engine/ui_texture.h"
#include "shvi/shvi.h"

#include <MinHook.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <unordered_set>
#include <vector>

#include <charconv>
#include <map>
#include <deque>
#include <condition_variable>
#include <limits>
#include <string_view>
#include <climits>
#include <bit>
namespace shvi {
namespace game_sound { static void tick(); }
namespace vice_config { static void shutdown(); }
namespace vice_present { static void removeOwner(void*); static bool finishAttach(HMODULE); }
namespace vice_events {
    static void tick() noexcept;
    static void reset(bool);
    static void removeOwner(void*);
    static bool finishAttach(HMODULE) noexcept;
}
namespace vice_state { static void tick(); static void reset(); }
namespace client { static bool startChildren(); static void refuse(const char*); }
namespace vice_vehicle { static void prepare(); }
namespace vice_backend_input {
    using KeyEvent=void(*)(DWORD,WORD,BYTE,BOOL,BOOL,BOOL,BOOL);
    static bool attach(HMODULE,HMODULE,KeyEvent);
    static bool active();
    static void onKey(DWORD,WORD,BYTE,BOOL,BOOL,BOOL,BOOL);
    static int block(uint32_t);
    static int blockKey(int);
    static void tick();
    static void publish();
    static void reset();
    static void removeOwner(void*);
    static void detach();
}
#include "vice_backend_draw.inc"
// Both paths accept the same local texture IDs. Only the selected renderer
// may interpret them. Neither path probes another renderer for missing IDs.
namespace image_route {
#define SHVI_DRAW_ROUTE(name) template<class... A> static auto name(A&&... args) { \
    if(vice_backend_draw::active())return vice_backend_draw::name(std::forward<A>(args)...); \
    return overlay::name(std::forward<A>(args)...); }
SHVI_DRAW_ROUTE(TextureAdd)
SHVI_DRAW_ROUTE(TextureExists)
SHVI_DRAW_ROUTE(TextureFreeOwner)
SHVI_DRAW_ROUTE(Pixels)
SHVI_DRAW_ROUTE(ImageSize)
SHVI_DRAW_ROUTE(Preload)
SHVI_DRAW_ROUTE(FreeImage)
SHVI_DRAW_ROUTE(WarmRegisteredImages)
#undef SHVI_DRAW_ROUTE
}
namespace vice_map { static void reap(); static void removeOwner(void*); static void reset(); }
namespace vice_styles {
    static void removeOwner(void*) noexcept;
    static void reset(bool) noexcept;
    static void flush() noexcept;
}
namespace vice_layers {
    static void finish() noexcept;
    static void removeOwner(void*);
    static void reset(bool latch);
    template<class View> static uint64_t viewKey(const View& view);
    static bool publish(uint64_t) noexcept;
}
namespace vice_cards { static void setOverlay(bool); static void tick() noexcept; static void reset(); static void removeOwner(void*); }
namespace vice_hud { static void drawFrame(); static void removeOwner(void*); static void reset(); }
namespace vice_control { static void reset(); static void removeOwner(void*); static void publish(); static bool muted(void*); static bool obscured(void*); }
namespace toolkit { static void reap(); }
namespace ped_group { static void removeOwner(void*); }
namespace entity_link { static void invalidate(); static void reap(); static void removeOwner(void*); }
namespace segment_visibility { static void reap(); static void removeOwner(void*); static void reset(); }
namespace motion_control { static void removeOwner(void*); }
namespace motion_sample { static void worldEnded(); static void tick(bool); static void fence(); static bool advancedFrame(); }
namespace motion_sample { static bool duplicateTurn(bool); static frame_admission::Stamp completeTurn(); }
namespace motion_fx {
    static void reap();
    static void observeWorld(Readiness);
    static void abandonSession();
    static thread_local bool inGameTick{};
}
namespace camera_lease {
    static void reap();
    static void sessionClosed();
    static void removeOwner(void*);
}
void RunBenchmarkPostPhysicsCallback();
namespace {

// A plugin file in shvi\plugins and the module loaded for it.
struct ViseGuest;
struct PluginRecord {
    std::wstring name;          // file name, e.g. trainer.asi
    DWORD loaderError{};         // Keep the Win32 error separate from shvi_result.
    std::wstring copy;          // the copy it was loaded from (hot reload), else empty
    HMODULE module = nullptr;   // null: not loaded (failed, or skipped)
    int rc = SHVI_E_NOT_READY;  // shvi_plugin_load's result
    std::string id, version, reason;
    std::shared_ptr<ViseGuest> guest;
    cost::Ticket costTicket;
    bool planRejected{};
};

// shvi\hot_reload.on: plugins load from copies and reload when their file changes (ReloadChangedPlugins).
struct HotReload {
    bool on = false;
    std::unique_ptr<reload::ShadowStore> store;
    reload::Watcher watcher;
    bool awaitingOwner = false;
    // Published on the first ready native tick. A service query can come
    // from a different thread and must never request an owner tick.
    std::atomic<bool> cleanupAvailable{false};
    std::uint64_t nextScanMs = 0;
    static constexpr std::uint64_t kScanEveryMs = 500;
};

struct Core {
    struct PendingTask {
        uint64_t task{},pin{},serial{};
        bool suspended{};
    } toolkitTask;
    uint32_t subtitleSequence{};

    HostInfo host;
    runner::Family family = runner::Family::None;
    std::optional<int> earlyStage;
    std::unique_ptr<GameProfile> profile;
    std::unique_ptr<Invoker> invoker;
    FiberScheduler scheduler;
    OnlineGuard guard;
    Crossmap crossmap;
    Denylist denylist;
    NativeIdIndex nativeIds;                   // ABI 1.16 native_hash_from_id; built before plugins load, then read-only
    CallbackList<> tickCallbacks;              // ABI 1.1 tick_register
    GuestEvents events;
    PluginMessages messages;
    PluginMenu menus;
    PluginSound sounds;
    PluginMotionFx motionFx;
    std::atomic<int32_t> wheelTotal{};
    MouseHistory mouseHistory;
    std::atomic<bool> wantsWindowInput{false};
    ReadyGate ready;                           // T2.6: game in play + guard
    CallbackList<std::uint32_t, int> keys;     // keyboard_register
    std::atomic<uint32_t> keyEpoch{};
    uitex::Registry uiTextures;                // ABI 1.18 ui_texture_*; pumped by OnTick
    std::atomic<HWND> window{nullptr};
    std::atomic<LONG_PTR> origWndProc{0};
    bool windowAnsi = false;
    std::vector<std::wstring_view> antiCheat;
    std::vector<PluginRecord> plugins;
    std::mutex publicationMu;
    std::vector<PluginRecord> published;
    std::atomic<HMODULE> retiring{nullptr};
    std::unordered_set<uint64_t> bound;
    HotReload hot;
    client::CheckedCalls viceCalls;
    int (*viceWorld)(int,shvi_entity_ref*,int){};
    bool vicePlugins{};
    const vise_host_api_v1* viceHost{};  // optional single-host mode, no second platform hooks
    vice_unload::Handlers unloadHandlers;
    std::wstring pluginDir;
    std::vector<std::string> capabilities;
    std::mutex claimMu;
    std::unordered_map<std::string, HMODULE> claims;
    std::string profileId;
    bool overlayAvailable=false, portable=false, freezeReload=false;
    std::vector<pe::Region> titleCode;
    const vise_host_api_v1* adapter=nullptr;
    vise_handle_t tick{};
    bool adapterNatives=false;
    int boundCount=0;
    std::atomic<int> accepted{0};
    std::atomic<unsigned> rejected{0}, frameNo{0}, scriptTid{0};
    std::uint64_t waitHash = 0;
    std::string gameName;
    std::uint32_t ticks = 0;
    std::atomic<bool> warnedOffThread{false};
    bool notesShown = false;  // the last frame published with the gate closed held notifications
};
Core* g = nullptr;
static std::atomic<bool> autoStartScheduled{false};
// Set once before creating the startup thread. Never infer a runner from a plugin.
static runner::Placement autoPlacement{};
thread_local bool t_inTickCallback = false;  // natives allowed, WAIT not
// Plugin code runs one piece at a time (shvi.h): the tick (fibers, tick callbacks, the console) and each script
// point hold this while they run. Script points run on whichever thread runs the game script that called their
// native, so they can come at the same time as the tick: whoever finds it held skips its turn.
std::atomic_flag g_pluginCode = ATOMIC_FLAG_INIT;
struct PluginCodeTurn {
    bool held = !g_pluginCode.test_and_set(std::memory_order_acquire);
    ~PluginCodeTurn() {
        if (held) g_pluginCode.clear(std::memory_order_release);
    }
};
std::atomic<bool>& g_pluginsRun = g_scriptTurnsLive;  // also consulted by script points
using BenchmarkPostPhysicsCallback = void (*)();
std::atomic<BenchmarkPostPhysicsCallback> benchmarkPostPhysics{};
std::atomic<void*> benchmarkPostPhysicsOwner{};  // module that holds the callback, cleared when it unregisters

// ------------------------------------------------------------------ keyboard
LRESULT CALLBACK HookedWndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto orig = reinterpret_cast<WNDPROC>(g->origWndProc.load());
    if(hwnd==g->window.load()&&!g->guard.Latched())
        g->mouseHistory.observe(hwnd,msg,w,l);
    if (msg==WM_MOUSEWHEEL)g->wheelTotal.fetch_add(GET_WHEEL_DELTA_WPARAM(w));
    if (msg==WM_KILLFOCUS || (msg==WM_ACTIVATEAPP && !w)) ++g->keyEpoch;
    if (auto ev = TranslateKeyMessage(msg, w, l); ev && !g->guard.Latched())
        g->keys.Run(ev->vk, ev->down ? 1 : 0);
    return g->windowAnsi ? CallWindowProcA(orig, hwnd, msg, w, l) : CallWindowProcW(orig, hwnd, msg, w, l);
}

BOOL CALLBACK FindMainWindow(HWND hwnd, LPARAM out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER)) return TRUE;
    *reinterpret_cast<HWND*>(out) = hwnd;
    return FALSE;
}

// Subclass the game window once it exists (it may appear after we start).
void TryInstallKeyboardHook() {
    if (g->window.load() || (!g->wantsWindowInput.load() && g->keys.Size() == 0)) return;
    HWND hwnd = nullptr;
    EnumWindows(FindMainWindow, reinterpret_cast<LPARAM>(&hwnd));
    if (!hwnd) return;
    g->windowAnsi = !IsWindowUnicode(hwnd);  // keep an ANSI window ANSI
    // Publish the original proc BEFORE swapping it in: the window thread may
    // deliver a message to HookedWndProc as soon as the swap happens.
    LONG_PTR orig = g->windowAnsi ? GetWindowLongPtrA(hwnd, GWLP_WNDPROC) : GetWindowLongPtrW(hwnd, GWLP_WNDPROC);
    if (!orig) return;
    g->origWndProc = orig;
    auto hook = reinterpret_cast<LONG_PTR>(&HookedWndProc);
    LONG_PTR prev = g->windowAnsi ? SetWindowLongPtrA(hwnd, GWLP_WNDPROC, hook)
                                  : SetWindowLongPtrW(hwnd, GWLP_WNDPROC, hook);
    if (prev != orig) {  // changed under us (or failed): put back what was there, try later
        if (prev) {
            if (g->windowAnsi) SetWindowLongPtrA(hwnd, GWLP_WNDPROC, prev);
            else SetWindowLongPtrW(hwnd, GWLP_WNDPROC, prev);
        }
        return;
    }
    g->mouseHistory.reset();
    g->window = hwnd;
    SHVI_LOG("keyboard: subclassed window %p (%s)", static_cast<void*>(hwnd), g->windowAnsi ? "ANSI" : "Unicode");
}

// ------------------------------------------------------------------ tick
// Logged from the tick (every 300 ticks) only when something but the frame count changed.
void LogOverlayStatusIfChanged() {
    static overlay::Status last{};
    static bool logged = false;
    overlay::Status s = overlay::GetStatus();
    if (logged && s.attached == last.attached && s.source == last.source && s.width == last.width &&
        s.height == last.height && s.format == last.format && s.disabled == last.disabled)
        return;
    logged = true;
    last = s;
    const char* src = s.source == overlay::QueueSource::Creation          ? "creation hook"
                      : s.source == overlay::QueueSource::ExecuteFallback ? "ExecuteCommandLists"
                                                                          : "none";
    SHVI_LOG("overlay status: %s, queue via %s, %ux%u format %u, %llu frames drawn%s",
             s.attached ? "attached" : "not attached", src, s.width, s.height, s.format,
             static_cast<unsigned long long>(s.frames), s.disabled ? ", DISABLED" : "");
}

// The guard latched: drop the menu and stop all overlay GPU work (the core is inert from here on).
// Any input block ends with it.
void OverlayOffForLatch() {
    if (g) g->sounds.StopAll();
    vice_map::reset();
    vice_events::reset(true);
    vice_layers::reset(true);
    vice_styles::reset(true);
    vice_cards::reset();
    vice_hud::reset();
    vice_backend_input::reset();
    vice_control::reset();
    vice_state::reset();
    motion_fx::abandonSession();
    draw::FinishTick(false);
    overlay::SetEnabled(false);
    input::State().Clear();
}

void RecordCount();
static void ClosePluginFrame(frame_admission::Stamp proof={}){
    const auto ms=cost::microseconds()/1000;
    for(const auto& r:g->plugins){
        if(!r.costTicket||!r.module||r.rc!=SHVI_OK)continue;
        const auto duration=r.costTicket->close(ms,proof.epoch,proof.frame);
        if(r.costTicket->firstSlow() || (timing::active()&&duration>=8000))
            SHVI_LOG("[perf plugin] t=%llu module=%ls tick=%u callbacks=%llu us",timing::stamp(),r.name.c_str(),
                g->frameNo.load(),static_cast<unsigned long long>(duration));
    }
}
void ResetDispatch();
void DrainGuestEvents();
void ReloadChangedPlugins(bool open);  // hot reload, below

void OnTick() {  // game script thread, once per frame
    if (!g || g->guard.Latched()) {
        if (g && g->earlyStage) game_mount::Block("Offline guard latched.");
        g_pluginsRun.store(false, std::memory_order_release);
        return;
    }
    PluginCodeTurn turn;
    if (!turn.held) return;  // a script point runs on another thread: tick on the next call
    timing::Turn clockSpan;
    trace::OursScope ours;  // every native call from here on is the hook's or a plugin's: not traced

    // Cheap periodic re-check: an anti-cheat client that shows up later latches us.
    if (!g->viceHost && (g->ticks % 60 == 0 || (!g->window.load() && g->wantsWindowInput.load())))
        TryInstallKeyboardHook();
    if (++g->ticks % 300 == 0) {
        for (auto m : g->antiCheat)
            if (GetModuleHandleW(std::wstring(m).c_str()))
                g->guard.Latch("anti-cheat client module appeared at runtime");
        LogOverlayStatusIfChanged();
    }
    if (!g->guard.Latched()) g->guard.Report(g->profile->QueryMode(*g->invoker));
    if (g->guard.Latched()) {
        if (g->earlyStage) game_mount::Block("Offline guard latched.");
        g_pluginsRun.store(false, std::memory_order_release);
        g->scheduler.KillAll();
        g->scheduler.Tick();  // reaps the fibers
        OverlayOffForLatch();  // the guard just latched: the menu vanishes, the overlay goes inert
        return;
    }
    const auto readiness = g->profile->GameReady();
    motion_fx::observeWorld(readiness);
    // A recheck must not publish a worker, drain messages, reload a DLL,
    // touch the mount queue or advance the plugin clock on an old frame.
    if(t_scriptFrame.probe && (readiness!=Readiness::Ready || !motion_sample::advancedFrame()))return;
    bool open = g->ready.Update(readiness, g->guard.Allowed());
    if(t_scriptFrame.probe&&!open)return;
    motion_sample::tick(open);
    if(motion_sample::duplicateTurn(open))return;
    // Publish both owners under PluginCodeTurn, never on a skipped worker.
    if(open && g->viceHost && !g->vicePlugins){
        if(!client::startChildren()){client::refuse("R12: required host services unavailable");return;}
    }
    if(open && t_scriptFrame.fenceOwner){
        auto expected=t_scriptFrame.prior;
        if(!t_scriptFrame.fenceOwner->compare_exchange_strong(expected,t_scriptFrame.candidate,
                std::memory_order_acq_rel))return;
        g->scriptTid.store(t_scriptFrame.candidate,std::memory_order_release);
    }
    if(!open&&g->ready.Changed())segment_visibility::reset();
    // The owner tick requested by a previous scan may arrive before the
    // normal watcher interval. Re-read the settled file, never cache a DLL
    // pointer or a stale change across ticks.
    if (open) {
        if(!t_scriptFrame.fenceOwner)g->scriptTid=GetCurrentThreadId();
        if (g->hot.on && !g->freezeReload && !g->adapter && !g->portable &&
            g->invoker && g->boundCount>0 && !g->hot.cleanupAvailable.load() &&
            g->profile->SupportsScriptCleanup())
            g->hot.cleanupAvailable.store(true);
    }
    if (g->hot.on && (GetTickCount64()>=g->hot.nextScanMs ||
        (open && g->hot.awaitingOwner && g->profile->ScriptCleanupTick()==SHVI_OK))) {
        ReloadChangedPlugins(open);
        RecordCount();
        if (g->guard.Latched()) { OverlayOffForLatch(); return; }
    }
    if (g->earlyStage && g->guard.Allowed()) game_mount::Tick(open);
    g_pluginsRun.store(open, std::memory_order_release);
    if (g->ready.Changed())
        SHVI_LOG("game-ready gate %s", open ? "open: plugins run" : "closed: plugins paused");
    if (!open) {
        g->sounds.StopAll();
        vice_events::reset(false);
        vice_layers::reset(false);
        vice_styles::reset(false);
        vice_cards::reset();
        vice_hud::reset();
        vice_backend_input::reset();
        vice_control::reset();
        vice_state::reset();
        camera_lease::sessionClosed();
        entity_link::invalidate();
        const bool notes = toast::Default().Draw(draw::List());
        if (notes) {
            draw::FinishTick(true);
            if (g->viceHost && g->guard.Allowed() && vice_backend_draw::active())
                vice_backend_draw::submit();
        }
        else if (g->ready.Changed() || g->notesShown) draw::FinishTick(false);
        g->notesShown=notes;
        input::State().Clear();
        return;
    }
    if(frame_admission::current.prepare && t_scriptFrame.epoch && g->guard.Allowed())
        frame_admission::current.prepare();
    struct EffectTick {
        EffectTick(){motion_fx::inGameTick=true;}
        ~EffectTick(){motion_fx::inGameTick=false;}
    } effectTick;
    t_inTickCallback = true;
    const auto frame = ++g->frameNo;
    clockSpan.frame=frame;
    clockSpan.mark("context");
    g->notesShown=false;
    clockSpan.mark("camera");
    camera_lease::reap();
    clockSpan.mark("links");
    entity_link::reap();
    segment_visibility::reap();
    toolkit::reap();
    vice_map::reap();
    clockSpan.mark("particles");
    motion_fx::reap();
    clockSpan.mark("audio");
    game_sound::tick();
    clockSpan.mark("state");
    if(g->viceHost)vice_backend_input::tick();
    vice_state::tick();
    clockSpan.mark("queues");
    vice_events::tick();
    g->messages.Drain(ResetDispatch);
    g->menus.Drain(ResetDispatch);
    DrainGuestEvents();
    clockSpan.mark("plugins");
    g->tickCallbacks.RunAfter(ResetDispatch);
    clockSpan.mark("fibers");
    t_inTickCallback = false;
    if (g->guard.Latched()) {
        OverlayOffForLatch();
        return;
    }
    g->scheduler.Tick();
    if (g->guard.Latched()) {
        OverlayOffForLatch();
        return;
    }
    // After every plugin ran: pictures added this frame go to the game now, removed ones are let go.
    clockSpan.mark("textures");
    g->uiTextures.Pump(GetTickCount64());
    clockSpan.mark("draw");
    vice_styles::flush();
    vice_hud::drawFrame();
    vice_cards::tick();
    vice_control::publish();
    toast::Default().Draw(draw::List());  // after every plugin's items: notifications sit on top
    if(g->viceHost||!vice_layers::publish(vice_layers::viewKey(overlay::GetDrawSize())))draw::FinishTick(true);
    if(g->viceHost){
        vice_backend_draw::submit();
        vice_backend_input::publish();
    }
    input::State().Publish(GetTickCount64());  // what plugins asked this tick holds until the next one
    ClosePluginFrame(motion_sample::completeTurn());
    // A successful registration says nothing about active story ticks. Report
    // only completed ticks, without treating overlay availability as drawing.
    if (frame == 1 || frame == 120) {
        const auto status = overlay::GetStatus();
        SHVI_LOG("story tick completed: host=%s profile=%s build=%u ticks=%u accepted=%d rejected=%u natives=%d drawn=%llu",
                 runner::Name(g->family), g->profileId.c_str(), g->profile->Build(), frame,
                 g->accepted.load(), g->rejected.load(), g->boundCount,
                 static_cast<unsigned long long>(status.frames));
    }
}

// ------------------------------------------------------------------ C ABI
void RemovePresentOwner(HMODULE owner);  // ABI 1.4, below
int RemoveGameHooks(void* target, void* owner);  // ABI 1.14, below
void RemoveScriptPoints(void* owner);             // ABI 1.17, below
HMODULE ModuleOf(const void* address);    // below
// Plugins pass SHVI_THIS_MODULE: &__ImageBase, or (SDK >= the multi-platform SDK) a per-module
// anchor inside the image. Both name the same owner once mapped to the containing module.
void* OwnerOf(void* module) {
    HMODULE m = module ? ModuleOf(module) : nullptr;
    return m ? static_cast<void*>(m) : module;
}
void ApiLog(const char* m) { SHVI_LOG("[plugin] %s", m ? m : "(null)"); }
const char* ApiGameName() { return g ? g->gameName.c_str() : ""; }
std::uint32_t ApiGameBuild() { return g && g->profile ? g->profile->Build() : 0; }
int ApiIsBlocked() { return g && g->guard.Latched() ? 1 : 0; }

static HMODULE CallbackModule(void* module, const void* fn) {
    if(!g || !module || !fn)return nullptr;
    auto m=ModuleOf(module);
    return m && m!=g->retiring.load() && ModuleOf(fn)==m ? m : nullptr;
}
int ApiScriptRegister(void* module, shvi_script_fn fn, void* user) {
    if (!g || !fn) return SHVI_E_INVALID_ARG;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    auto m=CallbackModule(module,reinterpret_cast<const void*>(fn));
    if(!m)return SHVI_E_INVALID_ARG;
    g->scheduler.Add(m, fn, user);
    return SHVI_OK;
}
void ApiModuleUnregister(void* module) {
    if (!g) return;
    module = OwnerOf(module);
    {
        std::lock_guard lock(g->claimMu);
        std::erase_if(g->claims,[module](const auto& item){return item.second==module;});
    }
    g->messages.RemoveOwner(module);
    g->menus.RemoveOwner(module);
    g->sounds.RemoveOwner(module);
    vice_events::removeOwner(module);
    vice_layers::removeOwner(module);
    vice_styles::removeOwner(module);
    vice_cards::removeOwner(module);
    vice_hud::removeOwner(module);
    vice_backend_input::removeOwner(module);
    vice_control::removeOwner(module);
    vice_map::removeOwner(module);
    camera_lease::removeOwner(module);
    ped_group::removeOwner(module);
    entity_link::removeOwner(module);
    segment_visibility::removeOwner(module);
    motion_control::removeOwner(module);
    g->motionFx.RemoveOwner(module);
    g->scheduler.RemoveOwner(module);
    g->tickCallbacks.RemoveOwner(module);
    g->mouseHistory.removeOwner(module);
    g->keys.RemoveOwner(module);
    RemovePresentOwner(static_cast<HMODULE>(module));
    if (module) RemoveGameHooks(nullptr, module);  // before the plugin's detours go away
    if (module) RemoveScriptPoints(module);
    image_route::TextureFreeOwner(module);  // GPU memory goes once the frames that may draw them are done
    g->uiTextures.RemoveOwner(module);  // the game lets go of its pictures at the next tick
    // The post-physics callback is a raw pointer into the plugin: drop it before the plugin goes away.
    if (module && benchmarkPostPhysicsOwner.load(std::memory_order_acquire) == module) {
        benchmarkPostPhysics.store(nullptr, std::memory_order_release);
        benchmarkPostPhysicsOwner.store(nullptr, std::memory_order_release);
    }
}
// A plugin script ends its open script contexts before it yields (shvi.h script_context_enter).
thread_local bool guestNoYield=false;
bool YieldGuestScript(uint32_t ms);
bool WaitInScript(std::uint32_t ms) {
    if (!FiberScheduler::InScript() || guestNoYield) return false;
    if (g && g->profile) g->profile->EndScriptContexts();
    if (!YieldGuestScript(ms)) FiberScheduler::Wait(ms);
    return true;
}
// The two legacy naming sources disagree on these twelve names. The direct name
// shortcut refuses them. A pinned SHVI SDK can still use its own versioned constants.
bool Conflict(std::uint64_t key){
    switch(key){
        case EngineHash("GET_PLAYER_RADIO_STATION_GENRE"):
        case EngineHash("IS_AUDIO_SCENE_ACTIVE"):
        case EngineHash("SET_ENTITY_LIGHTS"):
        case EngineHash("SET_MISSION_FLAG"):
        case EngineHash("SHOULD_USE_METRIC_MEASUREMENTS"):
        case EngineHash("HIDE_PORTABLE_PICKUP_WHEN_DETACHED"):
        case EngineHash("GET_PED_TO_PLAYER_WEAPON_DAMAGE_MODIFIER"):
        case EngineHash("IS_PED_DUCKING"):
        case EngineHash("SET_WANTED_LEVEL_DIFFICULTY"):
        case EngineHash("NEW_LOAD_SCENE_STOP"):
        case EngineHash("SET_VEHICLE_ACTIVE_FOR_PED_NAVIGATION"):
        case EngineHash("SET_VEHICLE_BURNOUT"):
            return true;
        default:return false;
    }
}
#include "dispatch.inc"
std::uint64_t ApiNativeHashFromId(std::uint64_t id){return g?g->nativeIds.EngineHashOf(id):0;}
HMODULE ModuleOf(const void* address) {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       static_cast<LPCWSTR>(address), &m);
    return m;
}
int ApiKeyboardRegister(shvi_keyboard_fn fn, void* user) {
    if (!g || !fn) return SHVI_E_INVALID_ARG;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    // ABI 1.0 passes no module: the owner is the module that contains fn.
    auto m=ModuleOf(reinterpret_cast<const void*>(fn));
    if(!m||m==g->retiring.load())return SHVI_E_INVALID_ARG;
    g->keys.Add(m, fn, user);
    return SHVI_OK;
}
int ApiTickRegister(void* module, shvi_tick_fn fn, void* user) {
    if (!g || !fn) return SHVI_E_INVALID_ARG;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    auto m=CallbackModule(module,reinterpret_cast<const void*>(fn));
    if(!m)return SHVI_E_INVALID_ARG;
    g->tickCallbacks.Add(m, fn, user);
    return SHVI_OK;
}

bool InGameCallback(const char* what) {
    if (FiberScheduler::InScript() || t_inTickCallback) return true;
    if (!g->warnedOffThread.exchange(true))
        SHVI_LOG("%s outside a script callback refused (it needs the game's script thread)", what);
    return false;
}
int ApiWorldGetAll(std::uint32_t kind, shvi_entity_ref* out, int max) {
    if (!g || !g->profile || max < 0 || max > 1048576 || (max > 0 && !out)) return SHVI_E_INVALID_ARG;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    // A VISE 1.1 host exposes no entity pools, including during plugin negotiation.
    if (g->adapter) return SHVI_E_UNSUPPORTED;
    if (!InGameCallback("world_get_all")) return SHVI_E_NOT_READY;
    static_assert(sizeof(shvi_entity_ref) == 2 * sizeof(std::uint64_t));
    if(g->viceHost){
        if(kind>SHVI_ENTITY_PICKUP||!g->viceWorld||!g->guard.Allowed())return SHVI_E_UNSUPPORTED;
        const int n=g->viceWorld(int(kind),out,max);
        return n>=0?n:SHVI_E_NOT_READY;
    }
    return g->profile->WorldGetAll(kind, reinterpret_cast<std::uint64_t*>(out), max);
}
void* ApiEntityPtr(const shvi_entity_ref* ref) {
    if (!g || !g->profile || !ref || g->guard.Latched()) return nullptr;
    if (!InGameCallback("entity_ptr")) return nullptr;
    return g->profile->EntityPtr(reinterpret_cast<const std::uint64_t*>(ref));
}

void* ApiStaticPtr(std::uint32_t program, std::uint32_t module, std::uint32_t field) {
    if (!g || !g->profile || g->guard.Latched()) return nullptr;
    if (!InGameCallback("static_ptr")) return nullptr;
    return g->profile->StaticPtr(program, module, field);
}

int ApiScriptFunctionCall(std::uint32_t program, std::uint32_t offset, const std::uint64_t* args, std::uint32_t argc,
                          std::uint64_t* ret, std::uint32_t retc) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if ((argc && !args) || (retc && !ret) || argc > 64 || retc > 64) return SHVI_E_INVALID_ARG;
    if (!InGameCallback("script_function_call")) return SHVI_E_NOT_READY;
    return g->profile->CallScriptFunction(program, offset, args, argc, ret, retc);
}

int ApiScriptObjectPin(std::uint64_t object, std::uint64_t* pin) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!object || !pin) return SHVI_E_INVALID_ARG;
    if (!InGameCallback("script_object_pin")) return SHVI_E_NOT_READY;
    return g->profile->PinScriptObject(object, pin);
}
int ApiScriptObjectUnpin(std::uint64_t pin) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (!pin) return SHVI_E_INVALID_ARG;
    if (!InGameCallback("script_object_unpin")) return SHVI_E_NOT_READY;
    return g->profile->UnpinScriptObject(pin);
}

int ApiHudSubtitleShow(const char* text, std::int32_t durationMs) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!text) return SHVI_E_INVALID_ARG;
    if (!InGameCallback("hud_subtitle_show")) return SHVI_E_NOT_READY;
    return g->profile->ShowSubtitle(text, durationMs);
}
int ApiHudSubtitleClear() {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!InGameCallback("hud_subtitle_clear")) return SHVI_E_NOT_READY;
    return g->profile->ClearSubtitle();
}
int ApiHudHelpShow(const char* text, std::int32_t durationMs, std::uint64_t* id) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!text || !id) return SHVI_E_INVALID_ARG;
    if (!InGameCallback("hud_help_show")) return SHVI_E_NOT_READY;
    return g->profile->ShowHelp(text, durationMs, id);
}
int ApiHudHelpClear(std::uint64_t id) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!InGameCallback("hud_help_clear")) return SHVI_E_NOT_READY;
    return g->profile->ClearHelp(id);
}
int ApiScriptOwnerTick() {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!InGameCallback("script_owner_tick")) return SHVI_E_NOT_READY;
    return g->profile->OwnerTick();
}

int ApiScriptContextEnter(std::uint32_t program) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!program) return SHVI_E_INVALID_ARG;
    if (!InGameCallback("script_context_enter")) return SHVI_E_NOT_READY;
    return g->profile->EnterScriptContext(program);
}
int ApiScriptNativeTask(std::uint64_t native, std::uint64_t taskType, const std::uint64_t* args, std::uint32_t argc,
                        std::uint64_t* task) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!args || !task || argc == 0 || argc > 15 || !taskType) return SHVI_E_INVALID_ARG;
    *task = 0;
    if (!InGameCallback("script_native_task")) return SHVI_E_NOT_READY;
    return g->profile->CallNativeTask(db::Embedded().Normalize(native), taskType, args, argc, task);
}
int ApiScriptTaskIsCompleted(std::uint64_t task, std::int32_t* done) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!task || !done) return SHVI_E_INVALID_ARG;
    *done = 0;
    if (!InGameCallback("script_task_is_completed")) return SHVI_E_NOT_READY;
    return g->profile->TaskIsCompleted(task, done);
}
int ApiScriptContextLeave() {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (!InGameCallback("script_context_leave")) return SHVI_E_NOT_READY;
    return g->profile->LeaveScriptContext();
}

// ABI 1.11.
// Collected during the tick, published at its end (OnTick); the game thread owns the pending flags.
int ApiInputBlock(std::uint32_t flags) {
    static_assert(SHVI_INPUT_BLOCK_KEYBOARD == input::kBlockKeyboard && SHVI_INPUT_BLOCK_PAD_NAV == input::kBlockPadNav);
    if (!g) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (flags & ~input::kBlockAll) return SHVI_E_INVALID_ARG;
    if (!InGameCallback("input_block")) return SHVI_E_NOT_READY;
    if (vice_backend_input::active())return vice_backend_input::block(flags);
    if (flags && !(flags & input::Supported())) return SHVI_E_UNSUPPORTED;
    input::State().Request(flags);
    return SHVI_OK;
}

// Any thread: queued, drawn by the tick (OnTick), also while the ready gate is closed.
int ApiNotify(const char* utf8, std::int32_t durationMs) {
    if (!g) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!utf8) return SHVI_E_INVALID_ARG;
    toast::Default().Push(utf8, durationMs);
    return SHVI_OK;
}

std::wstring Widen(const char* utf8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w.data(), n);
    return w;
}

// Any thread. A relative path is relative to the plugin's folder: GetModuleFileName answers with the
// plugin's path in shvi\plugins even for a hot-reload copy (hot_reload.h).
int ApiTextureLoad(void* module, const char* utf8Path, std::uint32_t* id) {
    if (id) *id = 0;
    if (!g) return SHVI_E_NOT_READY;
    if (!utf8Path || !*utf8Path || !id) return SHVI_E_INVALID_ARG;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    std::wstring moduleFile;
    if (HMODULE m = module ? ModuleOf(module) : nullptr) {
        wchar_t buf[MAX_PATH * 2];
        DWORD n = GetModuleFileNameW(m, buf, static_cast<DWORD>(std::size(buf)));
        if (n > 0 && n < std::size(buf)) moduleFile.assign(buf, n);
    }
    std::uint32_t got = image_route::TextureAdd(overlay::ImagePath(moduleFile, Widen(utf8Path)), OwnerOf(module));
    if (!got) {
        SHVI_LOG("texture_load: %s not loaded (no such file next to the plugin, or too many images)", utf8Path);
        return SHVI_E_INVALID_ARG;
    }
    *id = got;
    return SHVI_OK;
}

// Script and tick callbacks only, like UI_DRAW_RECT: the draw list's producer side is the game thread.
int ApiDrawImage(std::uint32_t id, float x, float y, float w, float h, std::uint32_t rgba) {
    if (!g) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!id || !(w > 0) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h))
        return SHVI_E_INVALID_ARG;
    if (!InGameCallback("draw_image")) return SHVI_E_NOT_READY;
    if (!image_route::TextureExists(id)) return SHVI_E_INVALID_ARG;
    if(vice_backend_draw::active()&&!vice_backend_draw::supportsTint(id,rgba))return SHVI_E_UNSUPPORTED;
    draw::List().AddImage(id, x, y, w, h, rgba);
    return SHVI_OK;
}

// ABI 1.18 ui_texture_*: the registry (engine/ui_texture.h) keeps a copy of the bytes and hands them to the game on
// the script thread (OnTick); these only check and queue, from any thread.
int ApiUiTextureAdd(void* module, const char* name, const void* data, std::uint32_t size, std::uint64_t* key) {
    if (key) *key = 0;
    if (!g) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if(g->viceHost && !g->profile->UiTextures())return SHVI_E_UNSUPPORTED;
    const int rc = g->uiTextures.Add(OwnerOf(module), name, data, size, key);
    if (rc == SHVI_E_INVALID_ARG)
        SHVI_LOG("ui_texture_add: %s refused (a name of a-z 0-9 _ up to 63 bytes, not in use; 16 B to 16 MiB of data)",
                 name && uitex::ValidName(name) ? name : "(bad name)");
    return rc;
}
int ApiUiTextureStatus(const char* name) {
    if (!g) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if(g->viceHost && !g->profile->UiTextures())return SHVI_E_UNSUPPORTED;
    return g->uiTextures.Status(name);
}
int ApiUiTextureRemove(const char* name) {
    if (!g) return SHVI_E_NOT_READY;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if(g->viceHost && !g->profile->UiTextures())return SHVI_E_UNSUPPORTED;
    return g->uiTextures.Remove(name);
}

// ABI 1.12: the request itself is src/core/ped_create.h; this supplies its operations from the profile and core.
int ApiPedCreate(std::uint64_t model, float x, float y, float z, float heading, std::uint32_t timeoutMs,
                 shvi_entity_ref* out) {
    if (!out || !model) return SHVI_E_INVALID_ARG;
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    GameProfile& p = *g->profile;
    pedcreate::Ops ops;
    ops.blocked = [] { return g->guard.Latched(); };
    ops.inFiber = [] { return FiberScheduler::InScript() && !guestNoYield; };
    ops.supported = [&p] { return p.SupportsPedCreate(); };
    ops.ownerTick = [&p] { return p.OwnerTick(); };
    ops.start = [&p](std::uint64_t m, float px, float py, float pz, float h, std::uint64_t* task) {
        return p.PedCreateStart(m, px, py, pz, h, task);
    };
    ops.pin = [&p](std::uint64_t task, std::uint64_t* pin) { return p.PinScriptObject(task, pin); };
    ops.unpin = [&p](std::uint64_t pin) { return p.UnpinScriptObject(pin); };
    ops.isCompleted = [&p](std::uint64_t task, std::int32_t* done) { return p.TaskIsCompleted(task, done); };
    ops.readTask = [&p](std::uint64_t task, std::int32_t* status, std::uint64_t ref[2]) {
        return p.ReadCreationTask(task, status, ref);
    };
    ops.setVisible = [](const std::uint64_t ref[2]) {
        if (!g->invoker) return;
        g->invoker->Begin(shvi_engine_hash("SET_ENTITY_VISIBLE"));
        g->invoker->Push64(ref[0]);
        g->invoker->Push64(ref[1]);
        g->invoker->Push64(1);
        g->invoker->Call();
    };
    ops.wait = [](std::uint32_t ms) { WaitInScript(ms); };
    ops.nowMs = [] { return static_cast<std::uint64_t>(GetTickCount64()); };
    ops.log = [](const std::string& m) { SHVI_LOG("%s", m.c_str()); };
    return pedcreate::Run(ops, model, x, y, z, heading, timeoutMs, out);
}

// ABI 1.13: the title image the core started on (host.exe), with SizeOfImage from its own PE header.
void* ApiGameImage(std::size_t* size) {
    if (size) *size = 0;
    if (!g || !g->host.exe || g->guard.Latched()) return nullptr;
    static const std::size_t imageSize = [] {
        auto exe = pe::Module::FromLoaded(g->host.exe);
        return exe ? exe->image.size : std::size_t{0};
    }();
    if (size) *size = imageSize;
    return g->host.exe;
}

// ABI 1.14 game_find: the pattern in the title's executable sections. Exactly one match, or none.
void* ApiGameFind(const char* pattern, std::uint32_t* matches) {
    if (matches) *matches = 0;
    if (!g || !g->host.exe || !pattern || g->guard.Latched()) return nullptr;
    gamecode::Pattern p;
    if (!gamecode::Parse(pattern, &p)) return nullptr;
    static const std::vector<pe::Region> code = [] {
        auto exe = pe::Module::FromLoaded(g->host.exe);
        return exe ? exe->ExecutableRegions() : std::vector<pe::Region>{};
    }();
    std::uint32_t count = 0;
    const std::uint8_t* first = nullptr;
    for (const pe::Region& r : code)
        gamecode::Scan(p, reinterpret_cast<const std::uint8_t*>(r.begin), r.size, gamecode::kMatchLimit, &count, &first);
    if (matches) *matches = count;
    return count == 1 ? const_cast<std::uint8_t*>(first) : nullptr;
}

// ABI 1.14 game_call: on the script thread, with a fault turned into a status.
// Raw engine functions are confined to the already-validated title.
bool InTitle(const void* p) {
    if(!g||!p||!g->host.exe||g->adapter)return false;
    for(const auto& r:g->titleCode)if(r.Contains(reinterpret_cast<uintptr_t>(p)))return true;
    return false;
}
struct GameCallJob {
    void* fn;
    const std::uint64_t* args;
    std::uint32_t argc;
    std::uint64_t result;
};
void RunGameCall(void* p) {
    auto* j = static_cast<GameCallJob*>(p);
    j->result = gamecode::Call(j->fn, j->args, j->argc);
}
bool SehRunGameCall(GameCallJob* job) {
    __try {
        RunGameCall(job);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int ApiGameCall(void* function, std::uint32_t flags, const std::uint64_t* args, std::uint32_t argc, std::uint64_t* ret) {
    if (!g || !g->profile) return SHVI_E_NOT_READY;
    if (!function || (argc && !args) || argc > SHVI_CALL_MAX_ARGS || (flags & ~SHVI_CALL_SCRIPT_HEAP))
        return SHVI_E_INVALID_ARG;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if (!InGameCallback("game_call")) return SHVI_E_NOT_READY;
    if (!InTitle(function)) return SHVI_E_INVALID_ARG;
    GameCallJob job{function, args, argc, 0};
    if (flags & SHVI_CALL_SCRIPT_HEAP) {
        const int rc = g->profile->RunInScriptHeap(RunGameCall, &job);
        if (rc != SHVI_OK) return rc;
    } else if (!SehRunGameCall(&job)) {
        SHVI_LOG("game_call %p faulted", function);
        return SHVI_E_FAILED;
    }
    if (ret) *ret = job.result;
    return SHVI_OK;
}

// ABI 1.15 game_tls: the profile's answer, guarded: a layer's thunk on a thread the title never ran on may fault.
void* SehGameTls() {
    __try {
        return g->profile->GameTls();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
void* ApiGameTls() {
    if (!g || !g->profile || g->guard.Latched()) return nullptr;
    return SehGameTls();
}

// ABI 1.14 game_hook: MinHook detours owned by the plugin that asked. Entries stay in the list until removed.
struct GameHook {
    void* target;
    void* owner;
};
std::mutex g_hooksMu;
std::vector<GameHook> g_hooks;

int ApiGameHook(void* module, void* target, void* detour, void** original) {
    if (!g || !target || !detour || !original) return SHVI_E_INVALID_ARG;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    *original = nullptr;
    if(!module || !InTitle(target) || ModuleOf(detour)!=OwnerOf(module))return SHVI_E_INVALID_ARG;
    std::lock_guard<std::mutex> lock(g_hooksMu);
    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) return SHVI_E_UNSUPPORTED;
    MH_STATUS st = MH_CreateHook(target, detour, original);
    if (st == MH_OK) {
        st = MH_EnableHook(target);
        if (st != MH_OK) MH_RemoveHook(target);
    }
    if (st != MH_OK) {
        *original = nullptr;
        SHVI_LOG("game_hook %p: %s", target, MH_StatusToString(st));
        return SHVI_E_FAILED;
    }
    g_hooks.push_back({target, OwnerOf(module)});
    return SHVI_OK;
}
int RemoveGameHooks(void* target, void* owner) {  // by target, or every hook of an owner
    std::lock_guard<std::mutex> lock(g_hooksMu);
    int removed = 0;
    for (auto it = g_hooks.begin(); it != g_hooks.end();) {
        if ((target && it->target == target) || (owner && it->owner == owner)) {
            MH_DisableHook(it->target);
            MH_RemoveHook(it->target);
            it = g_hooks.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}
int ApiGameUnhook(void* target) {
    if (!g || !target) return SHVI_E_INVALID_ARG;
    return RemoveGameHooks(target, nullptr) ? SHVI_OK : SHVI_E_INVALID_ARG;
}

// ABI 1.17 script points. A native's handler gets a MinHook detour (one per handler, kMaxPointNatives at most) that
// calls the game's handler, then the plugin callbacks registered for that native, when a game script made the call.
// Slots are never freed and a hook is only disabled when its last callback goes: a game thread may still be inside
// the detour or the trampoline. Slot fields change under g_hooksMu (with game_hook's MinHook calls); the callback
// lists also under g_pointsMu, which the detours take to copy them.
using PointHandler = void (*)(void*);
struct PointEntry {
    void* owner;
    shvi_script_point_fn fn;
    void* user;
};
struct PointSlot {
    void* handler = nullptr;               // the hooked handler; null: free slot
    PointHandler original = nullptr;       // MinHook's trampoline, set before the hook is enabled
    bool enabled = false;
    std::atomic<std::size_t> count{0};     // callbacks registered: the detour's fast path
    std::vector<PointEntry> entries;
};
constexpr int kMaxPointNatives = 16;
PointSlot g_points[kMaxPointNatives];
std::mutex g_pointsMu;

bool SehRunPoint(shvi_script_point_fn fn, void* user, DWORD* code) {
    __try {
        fn(user);
        return true;
    } __except ((*code = GetExceptionCode()), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool DropPoint(PointSlot& s, const PointEntry& e) {  // under g_pointsMu; false when it was not there
    for (auto it = s.entries.begin(); it != s.entries.end(); ++it)
        if (it->fn == e.fn && it->user == e.user && it->owner == e.owner) {
            s.entries.erase(it);
            s.count.store(s.entries.size(), std::memory_order_release);
            return true;
        }
    return false;
}

void RunScriptPoints(PointSlot& s) {
    // A game script's call only: the plugin's own calls come while it holds the turn (tick, other points).
    if (!g || !g_pluginsRun.load(std::memory_order_acquire) || g->guard.Latched()) return;
    if (t_inTickCallback || FiberScheduler::InScript() || trace::Ours()) return;
    PluginCodeTurn turn;
    if (!turn.held) return;  // other plugin code runs now: this call is skipped, not queued
    std::vector<PointEntry> run;
    {
        std::lock_guard<std::mutex> lock(g_pointsMu);
        run = s.entries;
    }
    trace::OursScope ours;
    t_inTickCallback = true;  // natives and game_call allowed, WAIT ignored, as in a tick callback
    for (const PointEntry& e : run) {
        {
            std::lock_guard<std::mutex> lock(g_pointsMu);  // an earlier callback may have removed this one
            bool still = false;
            for (const PointEntry& x : s.entries) still |= x.fn == e.fn && x.user == e.user && x.owner == e.owner;
            if (!still) continue;
        }
        DWORD code = 0;
        if (!SehRunPoint(e.fn, e.user, &code)) {
            SHVI_LOG("script point %p faulted (0x%08lX): unregistered", reinterpret_cast<void*>(e.fn),
                     static_cast<unsigned long>(code));
            std::lock_guard<std::mutex> lock(g_pointsMu);
            DropPoint(s, e);  // the hook stays enabled; the detour passes calls straight through
        }
        if (g->guard.Latched()) break;
    }
    t_inTickCallback = false;
    if (g->profile) g->profile->EndScriptContexts();  // contexts a callback left open
}

template <int I>
void PointDetour(void* context) {
    PointSlot& s = g_points[I];
    s.original(context);
    if (s.count.load(std::memory_order_acquire)) RunScriptPoints(s);
}
template <int... I>
constexpr std::array<PointHandler, sizeof...(I)> PointDetours(std::integer_sequence<int, I...>) {
    return {&PointDetour<I>...};
}
constexpr auto kPointDetours = PointDetours(std::make_integer_sequence<int, kMaxPointNatives>{});

void* PointHandlerOf(std::uint64_t native) {  // VI script natives only: their handler takes the native context
    NativeTarget t = g->profile->FindTarget(db::Embedded().Normalize(native));
    return t.thunk == &detail::ViNativeThunk ? t.fn : nullptr;
}

int ApiScriptPointRegister(void* module, std::uint64_t native, shvi_script_point_fn fn, void* user) {
    if (!g || !g->profile || !fn) return SHVI_E_INVALID_ARG;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    void* handler = PointHandlerOf(native);
    if (!handler) {
        SHVI_LOG("script_point_register 0x%016llX: not a script native of this build", static_cast<unsigned long long>(native));
        return SHVI_E_UNSUPPORTED;
    }
    auto m=CallbackModule(module,reinterpret_cast<const void*>(fn));
    if(!m)return SHVI_E_INVALID_ARG;
    const PointEntry entry{m, fn, user};
    std::lock_guard<std::mutex> hooks(g_hooksMu);
    PointSlot* slot = nullptr;
    int unused = -1;  // the first free slot
    for (int i = 0; i < kMaxPointNatives; ++i) {
        if (g_points[i].handler == handler) slot = &g_points[i];
        else if (!g_points[i].handler && unused < 0) unused = i;
    }
    if (slot) {
        std::lock_guard<std::mutex> lock(g_pointsMu);
        for (const PointEntry& x : slot->entries)
            if (x.fn == fn && x.user == user) return SHVI_E_INVALID_ARG;
    } else {
        if (unused < 0) {
            SHVI_LOG("script_point_register: script points on %d natives already", kMaxPointNatives);
            return SHVI_E_FAILED;
        }
        const MH_STATUS init = MH_Initialize();
        if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) return SHVI_E_UNSUPPORTED;
        void* original = nullptr;
        const MH_STATUS st = MH_CreateHook(handler, reinterpret_cast<void*>(kPointDetours[unused]), &original);
        if (st != MH_OK) {  // a game_hook on it already, or a prologue MinHook cannot move
            SHVI_LOG("script_point_register 0x%016llX: handler %p: %s", static_cast<unsigned long long>(native), handler,
                     MH_StatusToString(st));
            return SHVI_E_FAILED;
        }
        slot = &g_points[unused];
        slot->original = reinterpret_cast<PointHandler>(original);
        slot->handler = handler;
    }
    {
        std::lock_guard<std::mutex> lock(g_pointsMu);
        slot->entries.push_back(entry);
        slot->count.store(slot->entries.size(), std::memory_order_release);
    }
    if (!slot->enabled) {
        const MH_STATUS st = MH_EnableHook(slot->handler);
        if (st != MH_OK) {
            SHVI_LOG("script_point_register 0x%016llX: enabling the hook: %s", static_cast<unsigned long long>(native),
                     MH_StatusToString(st));
            std::lock_guard<std::mutex> lock(g_pointsMu);
            DropPoint(*slot, entry);
            return SHVI_E_FAILED;
        }
        slot->enabled = true;
        SHVI_LOG("script point on 0x%016llX (handler %p)", static_cast<unsigned long long>(native), slot->handler);
    }
    return SHVI_OK;
}

// Under g_hooksMu: a slot whose last callback went stops calling the detour's checks.
void DisableIdlePoints() {
    for (PointSlot& s : g_points)
        if (s.handler && s.enabled && s.count.load(std::memory_order_acquire) == 0) {
            MH_DisableHook(s.handler);
            s.enabled = false;
        }
}

int ApiScriptPointUnregister(std::uint64_t native, shvi_script_point_fn fn, void* user) {
    if (!g || !g->profile || !fn) return SHVI_E_INVALID_ARG;
    void* handler = PointHandlerOf(native);
    if (!handler) return SHVI_E_INVALID_ARG;
    std::lock_guard<std::mutex> hooks(g_hooksMu);
    bool removed = false;
    for (PointSlot& s : g_points) {
        if (s.handler != handler) continue;
        std::lock_guard<std::mutex> lock(g_pointsMu);
        for (auto it = s.entries.begin(); it != s.entries.end(); ++it)
            if (it->fn == fn && it->user == user) {
                s.entries.erase(it);
                s.count.store(s.entries.size(), std::memory_order_release);
                removed = true;
                break;
            }
    }
    if (!removed) return SHVI_E_INVALID_ARG;
    DisableIdlePoints();
    return SHVI_OK;
}

void RemoveScriptPoints(void* owner) {
    std::lock_guard<std::mutex> hooks(g_hooksMu);
    {
        std::lock_guard<std::mutex> lock(g_pointsMu);
        for (PointSlot& s : g_points) {
            const auto end = std::remove_if(s.entries.begin(), s.entries.end(),
                                            [owner](const PointEntry& e) { return e.owner == owner; });
            s.entries.erase(end, s.entries.end());
            s.count.store(s.entries.size(), std::memory_order_release);
        }
    }
    DisableIdlePoints();
}

// ABI 1.4: each plugin registration is its own overlay callback (a trampoline with
// {fn, user} as its user pointer), so a faulting plugin is dropped alone. Entries
// are never freed: a present in flight on this thread may still hold one.
struct PresentEntry {
    shvi_present_fn fn;
    void* user;
    HMODULE owner;
    bool active;
};
std::mutex g_presentMu;
std::vector<PresentEntry*> g_presents;

void PresentTrampoline(const overlay::PresentContext& c, void* p) {
    auto* e = static_cast<PresentEntry*>(p);
    if (!g || !g_pluginsRun.load() || g->guard.Latched()) return;
    shvi_present_info info{};
    info.struct_size = sizeof(info);
    info.width = c.width;
    info.height = c.height;
    info.format = c.format;
    info.swap_chain = c.swapChain;
    info.device = c.device;
    info.queue = c.queue;
    info.command_list = c.list;
    info.back_buffer_index = c.backBufferIndex;
    e->fn(&info, e->user);
}

int ApiPresentRegister(shvi_present_fn fn, void* user) {
    if (!g || !fn) return SHVI_E_INVALID_ARG;
    if (g->guard.Latched()) return SHVI_E_BLOCKED;
    if(g->viceHost)return SHVI_E_UNSUPPORTED; // host callbacks precede the overlay
    // The overlay's lock is taken outside g_presentMu: a present callback may call us.
    auto owner=ModuleOf(reinterpret_cast<const void*>(fn));
    if(!owner||owner==g->retiring.load())return SHVI_E_INVALID_ARG;
    auto* e = new PresentEntry{fn, user, owner, true};
    {
        std::lock_guard<std::mutex> lock(g_presentMu);
        for (PresentEntry* o : g_presents)
            if (o->active && o->fn == fn && o->user == user) {
                delete e;
                return SHVI_E_INVALID_ARG;
            }
        g_presents.push_back(e);
    }
    int rc = overlay::RegisterPresent(&PresentTrampoline, e);
    if (rc != SHVI_OK) {
        std::lock_guard<std::mutex> lock(g_presentMu);
        e->active = false;
    }
    return rc;
}

// Marks matching entries inactive, then drops them from the overlay (outside g_presentMu).
template <class Match>
int DropPresents(Match match) {
    std::vector<PresentEntry*> drop;
    {
        std::lock_guard<std::mutex> lock(g_presentMu);
        for (PresentEntry* e : g_presents)
            if (e->active && match(*e)) {
                e->active = false;
                drop.push_back(e);
            }
    }
    for (PresentEntry* e : drop) overlay::UnregisterPresent(&PresentTrampoline, e);  // may be gone (faulted)
    return static_cast<int>(drop.size());
}

int ApiPresentUnregister(shvi_present_fn fn, void* user) {
    if (!g || !fn) return SHVI_E_INVALID_ARG;
    return DropPresents([&](const PresentEntry& e) { return e.fn == fn && e.user == user; }) ? SHVI_OK
                                                                                            : SHVI_E_INVALID_ARG;
}

void RemovePresentOwner(HMODULE owner) {
    vice_present::removeOwner(owner);
    DropPresents([&](const PresentEntry& e) { return e.owner == owner; });
}

const shvi_api g_api = {
    sizeof(shvi_api), SHVI_ABI_MAJOR, SHVI_ABI_MINOR,
    ApiLog, ApiGameName, ApiGameBuild, ApiIsBlocked,
    ApiScriptRegister, ApiModuleUnregister, ApiScriptWait,
    ApiNativeInit, ApiNativePush64, ApiNativeCall,
    ApiGlobalPtr, ApiKeyboardRegister,
    ApiTickRegister,  // 1.1
    ApiWorldGetAll, ApiEntityPtr,  // 1.2
    ApiStaticPtr,                  // 1.3
    ApiPresentRegister, ApiPresentUnregister,  // 1.4
    ApiNativeExists,                           // 1.5
    ApiScriptFunctionCall,                     // 1.6
    ApiScriptObjectPin, ApiScriptObjectUnpin,  // 1.7
    ApiHudSubtitleShow, ApiHudSubtitleClear, ApiHudHelpShow, ApiHudHelpClear,  // 1.8
    ApiScriptContextEnter, ApiScriptContextLeave,                              // 1.9
    ApiScriptNativeTask, ApiScriptTaskIsCompleted,                             // 1.9
    ApiScriptOwnerTick,                                                        // 1.10
    ApiInputBlock, ApiNotify, ApiTextureLoad, ApiDrawImage,                    // 1.11
    ApiPedCreate,                                                              // 1.12
    ApiGameImage,                                                              // 1.13
    ApiGameFind, ApiGameCall, ApiGameHook, ApiGameUnhook,                      // 1.14
    ApiGameTls,                                                                // 1.15
    ApiNativeHashFromId,                                                       // 1.16
    ApiScriptPointRegister, ApiScriptPointUnregister,                          // 1.17
    ApiUiTextureAdd, ApiUiTextureStatus, ApiUiTextureRemove,                   // 1.18
};

// ------------------------------------------------------------------ startup
std::string Narrow(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring PluginsDir() {return g->pluginDir;}
#include "registration.inc"
#include "services.inc"
#include "vise_guest.inc"

// No C++ objects in these two: __try can't coexist with unwinding in one frame.
bool SehPluginLoad(shvi_plugin_load_fn load, int* rc, DWORD* code) {
    __try {
        *rc = load(&g_api);
        return true;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool SehPluginUnload(shvi_plugin_unload_fn unload, DWORD* code) {
    __try {
        unload();
        return true;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Hot reload: a fresh copy of shvi\plugins\<name>, or empty when the copy could not be made (the
// file is probably still being written: try again later).
std::wstring CopyPlugin(const std::wstring& name) {
    std::string error;
    std::wstring copy = g->hot.store->Copy(PluginsDir() + L"\\" + name, &error);
    if (copy.empty()) SHVI_LOG("plugin %s: %s; not loaded yet", Narrow(name).c_str(), error.c_str());
    return copy;
}

// Loads shvi\plugins\<name>, or the copy made of it by CopyPlugin, and calls its shvi_plugin_load.
PluginRecord LoadPlugin(const std::wstring& name, const std::wstring& copy, std::string_view api="auto") {
    PluginRecord r;
    r.name = name;
    r.copy = copy;
    const std::string n = Narrow(name);
    std::wstring path = PluginsDir() + L"\\" + name;
    const auto attr=GetFileAttributesW(path.c_str());
    if(attr==INVALID_FILE_ATTRIBUTES || (attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_DEVICE))
       || !ValidDir(PluginsDir()) || !ValidDir(g->host.shviDir) || GetModuleHandleW(name.c_str())){
        SHVI_LOG("plugin %s skipped (unavailable, linked or duplicate)",n.c_str());
        r.reason="Unavailable, linked or already loaded";
        return r;
    }
    // Official ViceHook handles its own manifest format in the mods root.
    // Here check the independent import provider before any ASI entry runs.
    if(!g->viceHost && !g->adapter && !g->portable){
        auto why=vice_requirements::check(PluginsDir(),name);
        if(!why.empty()){
            SHVI_LOG("plugin %s: requirements rejected: %s",n.c_str(),why.c_str());
            r.planRejected=true;r.reason=std::move(why);r.rc=SHVI_E_UNSUPPORTED;
            return r;
        }
    }
    DWORD flags = LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32;
    if (!copy.empty()) {
        path = copy;
        // DLLs the plugin depends on still come from shvi\plugins (AddDllDirectory in StartHotReload).
        flags = LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
    }
    AttachBatch batch;
    loadingBatch=&batch;
    HMODULE m = LoadLibraryExW(path.c_str(), nullptr, flags);
    loadingBatch=nullptr;
    const bool stagedEvents=vice_events::finishAttach(api=="auto" ? m : nullptr);
    const bool stagedPresent=vice_present::finishAttach(api=="auto" ? m : nullptr);
    if (!m) {
        const DWORD error=GetLastError();
        r.loaderError=error;
        r.reason="Windows loader error "+std::to_string(error);
        if (error==126) r.reason+=" (check required DLLs)";
        if (error==193) r.reason+=" (expected a Windows x64 plugin)";
        SHVI_LOG("plugin %s: %s", n.c_str(),r.reason.c_str());
        if (!r.copy.empty()) g->hot.store->Discard(r.copy);
        r.copy.clear();
        return r;
    }
    auto load = reinterpret_cast<shvi_plugin_load_fn>(GetProcAddress(m, "shvi_plugin_load"));
    auto viseInit = reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(m, "vise_plugin_init"));
    const bool guest=api=="vise";
    bool direct=stagedPresent||stagedEvents;
    for(const auto& item:batch.pending)
        if(api=="auto" && item.owner==m && PublishRegistration(item)) direct=true;
    if(!load && direct){
        r.module=m;r.rc=SHVI_OK;
        SHVI_LOG("plugin %s: registered via direct imports",n.c_str());
        return r;
    }
    if (guest ? !viseInit : !load) {
        r.reason=guest ? "Missing vise_plugin_init" : viseInit ?
            "VISE entry requires an explicit api=vise manifest" : "No matching SHVI entry point";
        r.rc=SHVI_E_UNSUPPORTED;
        SHVI_LOG("plugin %s: %s, skipped", n.c_str(),r.reason.c_str());
        ReleaseMod(m);
        if (!r.copy.empty()) g->hot.store->Discard(r.copy);
        r.copy.clear();
        return r;
    }
    r.module = m;
    DWORD code = 0;
    initializingModule=m;
    bool initialized=true;
    if (guest) {
        r.guest=std::make_shared<ViseGuest>(m);
        r.rc=r.guest->Start(viseInit);
    } else initialized=SehPluginLoad(load,&r.rc,&code);
    initializingModule=nullptr;
    if (!initialized) {
        SHVI_LOG("plugin %s: shvi_plugin_load faulted (0x%08lX)", n.c_str(), static_cast<unsigned long>(code));
        r.rc = SHVI_E_INVALID_ARG;
        r.reason="Plugin initialization fault";
    } else {
        SHVI_LOG("plugin %s: load returned %d%s", n.c_str(), r.rc, r.copy.empty() ? "" : " (from a copy)");
    }
    // A plugin that failed stays loaded (it may have started threads), with nothing registered.
    if (r.rc != SHVI_OK) {
        if(r.reason.empty()) r.reason="Initialization returned "+std::to_string(r.rc);
        Retire retire(m);
        (void)g->unloadHandlers.take(m);
        ApiModuleUnregister(m);
        g->scheduler.DropOwnerNow(m);
        // A callback adapter has a finite lifetime. Never retain its rejected modules.
        if(g->adapter && g->keys.WaitIdle(1000)){ReleaseMod(m);r.module=nullptr;}
    }
    return r;
}

// Only ReloadChangedPlugins can supply this optional function. A normal
// adapter shutdown never enters a script context or invokes this export.
static shvi_plugin_script_cleanup_fn CleanupExport(const PluginRecord* r){
    if(!r||!r->module||(r->guest&&!r->guest->usesRuntime)||r->rc!=SHVI_OK)return nullptr;
    auto fn=GetProcAddress(r->module,"shvi_plugin_script_cleanup");
    if(!fn||!CallbackModule(r->module,reinterpret_cast<const void*>(fn)))return nullptr;
    return reinterpret_cast<shvi_plugin_script_cleanup_fn>(fn);
}

static void RunScriptCleanup(shvi_plugin_script_cleanup_fn fn,const std::string& name){
    if(!fn||!g||g->adapter||!g->invoker||!g->guard.Allowed()||
       g->scriptTid.load()!=GetCurrentThreadId()||t_inTickCallback||
       FiberScheduler::InScript()||g->profile->ScriptCleanupTick()!=SHVI_OK)return;
    ResetDispatch();
    DWORD code=0;
    t_inTickCallback=true;
    const bool ok=SehPluginUnload(fn,&code);
    t_inTickCallback=false;
    ResetDispatch();
    if(!ok)SHVI_LOG("plugin %s: script cleanup faulted (0x%08lX)",name.c_str(),static_cast<unsigned long>(code));
}

// Game thread, between ticks (no plugin code runs on it). Stops everything the plugin registered,
// then unloads it. false: the module was kept loaded (a keyboard callback did not return).
bool UnloadPlugin(PluginRecord& r, shvi_plugin_script_cleanup_fn cleanup=nullptr, bool hotCleanup=false) {
    const std::string n = Narrow(r.name);
    if (!r.module) return true;
    Retire retire(r.module);
    // Stop consumers and drain snapshots before the plugin frees its state.
    vice_map::removeOwner(r.module);
    vice_events::removeOwner(r.module);
    vice_layers::removeOwner(r.module);
    vice_styles::removeOwner(r.module);
    vice_cards::removeOwner(r.module);
    vice_hud::removeOwner(r.module);
    vice_backend_input::removeOwner(r.module);
    vice_control::removeOwner(r.module);
    camera_lease::removeOwner(r.module);
    ped_group::removeOwner(r.module);
    entity_link::removeOwner(r.module);
    segment_visibility::removeOwner(r.module);
    motion_control::removeOwner(r.module);
    g->mouseHistory.removeOwner(r.module);
    g->keys.RemoveOwner(r.module);
    g->tickCallbacks.RemoveOwner(r.module);
    RemovePresentOwner(r.module);
    RemoveScriptPoints(r.module);
    if(!g->keys.WaitIdle(1000)){
        SHVI_LOG("plugin %s: callback still active, keeping module and state resident",n.c_str());
        return false;
    }
    // Once all non-script entry points have drained, the ASI still owns
    // its sleeping fibers. Reload handlers need that state to undo changes.
    const auto handlers=g->unloadHandlers.take(r.module);
    if(hotCleanup && r.rc==SHVI_OK) {
        for(size_t j=0;j<handlers.count;++j){
            const auto fn=handlers.calls[j];
            if(ModuleOf(reinterpret_cast<const void*>(fn))==r.module)RunScriptCleanup(fn,n);
        }
    }
    const auto stopped=g->scheduler.DropOwnerNow(r.module);
    if (r.rc == SHVI_OK) {
        // No new window callbacks can start during plugin shutdown.
        // Native dispatch closes before any general shutdown code runs.
        if(cleanup) RunScriptCleanup(cleanup,n);
        if (r.guest) r.guest->Stop();
        else if (auto unload = reinterpret_cast<shvi_plugin_unload_fn>(GetProcAddress(r.module, "shvi_plugin_unload"))) {
            DWORD code = 0;
            if (!SehPluginUnload(unload, &code))
                SHVI_LOG("plugin %s: shvi_plugin_unload faulted (0x%08lX)", n.c_str(), static_cast<unsigned long>(code));
        }
    }
    ApiModuleUnregister(r.module);  // tick, keyboard and present callbacks (presents wait for a frame in flight)
    std::size_t fibers = stopped+g->scheduler.DropOwnerNow(r.module);
    if (!g->keys.WaitIdle(1000)) {
        // A keyboard callback is still running on the window thread: unloading now could pull its code away.
        SHVI_LOG("plugin %s: a keyboard callback did not return; the old module stays loaded", n.c_str());
        r.module = nullptr;
        return false;
    }
    ReleaseMod(r.module);
    // A plugin that loaded itself again (LoadLibrary on its own path) is not gone yet: say so.
    HMODULE still = nullptr;
    if (!r.copy.empty() && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, r.copy.c_str(), &still))
        SHVI_LOG("plugin %s: still loaded after FreeLibrary (it holds a reference to itself)", n.c_str());
    else if (g->hot.on)
        g->hot.store->Discard(r.copy);
    SHVI_LOG("plugin %s: unloaded (%zu script%s stopped)", n.c_str(), fibers, fibers == 1 ? "" : "s");
    r.module = nullptr;
    r.copy.clear();
    return true;
}

void LoadPlugins() {
    PrepareServices();
    vice_vehicle::prepare();
    if (!ValidDir(g->host.shviDir)||!ValidDir(PluginsDir())) return;
    auto files = reload::ListDir(PluginsDir(), L".asi");
    if (files.empty()) {
        SHVI_LOG("no plugins in %s", Narrow(PluginsDir()).c_str());
        if (g->hot.on) g->hot.watcher.Prime(files);
        return;
    }
    // Normal native plugins need only their ASI. Keep descriptor handling
    // for opt-in dependencies and the restricted portable test transport.
    if (!g->portable && !plugins::HasManifests(PluginsDir())) {
        std::vector<reload::DirEntry> watched;
        for (size_t i=0;i<files.size();++i) {
            const auto& file=files[i];
            auto id=plugins::LegacyId(file.name);
            const auto duplicate=[&](size_t index){return !_wcsicmp(file.name.c_str(),files[index].name.c_str());};
            if (id.empty() || (i && duplicate(i-1)) || (i+1<files.size() && duplicate(i+1))) {
                Reject(file.name,id,"0.0.0","Unsafe or ambiguous ASI name");
                continue;
            }
            std::wstring copy;
            if (g->hot.on && (copy=CopyPlugin(file.name)).empty()) continue;
            auto record=LoadPlugin(file.name,copy);
            record.id=std::move(id);
            record.version="0.0.0";
            g->plugins.push_back(std::move(record));
            if (g->hot.on) watched.push_back(file);
        }
        if (g->hot.on) g->hot.watcher.Prime(watched);
        return;
    }
    std::vector<std::wstring> names;
    for (const auto& f: files) names.push_back(f.name);
    const bool allowVise=!g->viceHost && !GetModuleHandleW(L"vise_core.dll") && (!g->adapter || g->portable);
    auto plan=plugins::BuildPlan(PluginsDir(), names,
        {SHVI_ABI_MAJOR,SHVI_ABI_MINOR,ApiGameBuild(),g->capabilities,allowVise});
    if (plan.hasManifests) g->freezeReload=true;
    std::unordered_set<std::string> ready;
    std::vector<reload::DirEntry> loaded;
    for (const auto& f: plan.rejected) Reject(f.name,f.id,f.version,f.reason);
    for (const auto& f : plan.load) {
        if (f.api=="vise" && (g->viceHost || GetModuleHandleW(L"vise_core.dll"))) {
            Reject(f.name,f.id,f.version,"VISE already owns this guest API");
            continue;
        }
        const auto missing=std::find_if(f.dependencies.begin(), f.dependencies.end(),
            [&](const std::string& id){return !ready.contains(id);});
        if (missing!=f.dependencies.end()) {
            Reject(f.name,f.id,f.version,"Dependency did not start: "+*missing);
            continue;
        }
        std::wstring copy;
        if (g->hot.on && (copy = CopyPlugin(f.name)).empty()) continue;
        auto record=LoadPlugin(f.name, copy, f.api);
        record.id=f.id;
        record.version=f.version;
        if (record.module && record.rc==SHVI_OK) ready.insert(f.id);
        g->plugins.push_back(std::move(record));
        if(g->hot.on) {
            auto original=std::find_if(files.begin(),files.end(),[&](const auto& file){return file.name==f.name;});
            if(original!=files.end())loaded.push_back(*original);
        }
    }
    if (g->hot.on) g->hot.watcher.Prime(loaded);
}

PluginRecord* FindPlugin(const std::wstring& name) {
    for (auto& p : g->plugins)
        if (_wcsicmp(p.name.c_str(), name.c_str()) == 0) return &p;
    return nullptr;
}

// Hot reload (game thread, once per tick; scans the folder every kScanEveryMs): a plugin whose file
// was rebuilt is unloaded and loaded again from a fresh copy, a new file is loaded, a deleted one is
// unloaded. Only after the file has stayed the same for the watcher's settle time.
void ReloadChangedPlugins(bool open) {
    std::uint64_t now = GetTickCount64();
    g->hot.awaitingOwner=false;
    g->hot.nextScanMs = now + HotReload::kScanEveryMs;
    if (g->freezeReload) return;
    if (plugins::HasManifests(PluginsDir())) {
        g->hot.cleanupAvailable.store(false);
        g->freezeReload=true;
        SHVI_LOG("hot reload suspended: plugin manifests require a restart");
        return;
    }
    for (const auto& c : g->hot.watcher.Update(reload::ListDir(PluginsDir(), L".asi"), now)) {
        const std::string n = Narrow(c.name);
        if(g->guard.Latched())return;
        PluginRecord* old = FindPlugin(c.name);
        auto cleanup=CleanupExport(old);
        bool hotCleanup=old && old->module && old->rc==SHVI_OK && g->unloadHandlers.any(old->module);
        if(cleanup || hotCleanup){
            // Leave the watcher's baseline unchanged while waiting. No
            // consumers are retired and no shadow copy has been created.
            const int status=open&&g->guard.Allowed()&&g->invoker&&!g->adapter
                ?g->profile->ScriptCleanupTick():SHVI_E_NOT_READY;
            if(status==SHVI_E_UNSUPPORTED){cleanup=nullptr; hotCleanup=false;}
            else if(status!=SHVI_OK){
                g->hot.awaitingOwner=true;
                continue;
            }
        }
        if (c.kind == reload::Watcher::Kind::Removed) {
            SHVI_LOG("hot reload: %s was deleted", n.c_str());
            if (old) {
                const bool loaded=old->module!=nullptr;
                if(!UnloadPlugin(*old,cleanup,hotCleanup))continue;
                std::erase_if(g->plugins, [&](const PluginRecord& p) { return &p == old; });
                if(loaded)toast::Default().Push(n + " unloaded",0);
            }
            g->hot.watcher.Commit(c.name, std::nullopt);
            continue;
        }
        // Copy first: while the new file can't be read yet, the old plugin keeps running.
        std::wstring copy = CopyPlugin(c.name);
        if (copy.empty()) continue;  // the next scan tries again
        SHVI_LOG("hot reload: %s %s", n.c_str(), c.kind == reload::Watcher::Kind::Added ? "is new" : "changed");
        const bool wasLoaded = old && old->module;
        if (wasLoaded && !UnloadPlugin(*old,cleanup,hotCleanup)) {
            if(!cleanup && !hotCleanup)g->hot.watcher.Commit(c.name,c.stamp);
            g->hot.store->Discard(copy);
            toast::Default().Push(n + " stopped, not reloaded (a key callback did not return)", 0);
            continue;
        }
        g->hot.watcher.Commit(c.name,c.stamp);
        if(g->guard.Latched()){g->hot.store->Discard(copy);return;}
        PluginRecord fresh = LoadPlugin(c.name, copy);
        fresh.id=plugins::LegacyId(c.name);
        fresh.version="0.0.0";
        const bool ok = fresh.module && fresh.rc == SHVI_OK;
        toast::Default().Push(n + (wasLoaded ? (ok ? " reloaded" : " failed to reload") : (ok ? " loaded" : " failed to load")),
                               0);
        if (old) *old = std::move(fresh);
        else g->plugins.push_back(std::move(fresh));
    }
}

// Before LoadPlugins. Off unless shvi\hot_reload.on exists.
void StartHotReload() {
    if (plugins::HasManifests(PluginsDir())) {
        SHVI_LOG("manifest mode: restart after changing plugins or their dependencies");
        return;
    }
    if (GetFileAttributesW((g->host.shviDir + L"\\hot_reload.on").c_str()) == INVALID_FILE_ATTRIBUTES) return;
    wchar_t temp[MAX_PATH + 1];
    DWORD n = GetTempPathW(static_cast<DWORD>(std::size(temp)), temp);
    if (n == 0 || n > MAX_PATH) {
        SHVI_LOG("hot reload: no temp folder; off");
        return;
    }
    wchar_t longTemp[MAX_PATH * 2];
    DWORD ln = GetLongPathNameW(temp, longTemp, static_cast<DWORD>(std::size(longTemp)));
    std::wstring root = (ln && ln < std::size(longTemp) ? std::wstring(longTemp, ln) : std::wstring(temp, n));
    if (!root.empty() && (root.back() == L'\\' || root.back() == L'/')) root.pop_back();
    root += L"\\shvi-plugins";
    std::string error;
    if (!reload::InstallModuleNameHook(root, PluginsDir(), &error)) {
        // Without it a plugin would see its copy's path and miss the files beside its .asi.
        SHVI_LOG("hot reload: GetModuleFileName not hooked (%s); off", error.c_str());
        return;
    }
    g->hot.store = std::make_unique<reload::ShadowStore>(root);
    AddDllDirectory(PluginsDir().c_str());
    g->hot.on = true;
    SHVI_LOG("hot reload: on; plugins load from copies in %s and reload when their file changes",
             Narrow(root).c_str());
}

// Everything after the first Resolve: more tries while the code is still packed, then the
// invoker, plugins and the tick hook. Runs on the caller's thread, or on a background thread
// for a hosted start whose first Resolve asked for a retry.
int FinishStart(std::unique_ptr<Core> core, pe::Module exe, ResolveResult rr, std::string scanLog) {
    HostInfo& host = core->host;
    for (int attempt = 1; attempt < 240 && rr == ResolveResult::Retry; ++attempt) {  // ~2 min: packed code
        Sleep(500);
        rr = core->profile->Resolve(host, exe, &scanLog);
    }
    SHVI_LOG("signature scan:\n%s", scanLog.c_str());
    if (rr != ResolveResult::Ok) {
        if (core->earlyStage) game_mount::Block("Game profile could not start.");
        SHVI_LOG("required signatures missing for %s build %u; staying inert", core->gameName.c_str(),
                 core->profile->Build());
        overlay::SetEnabled(false);
        return SHVI_E_UNSUPPORTED;
    }

    GameProfile* prof = core->profile.get();
    core->invoker = std::make_unique<Invoker>([prof](std::uint64_t h) { return prof->FindTarget(h); },
                                              prof->VectorFixup());
    Core* raw = core.get();
    core->invoker->SetGate([raw] { return raw->guard.Allowed(); });
    core->invoker->SetFaultRecovery(prof->NativeFaultRecovery());
    std::wstring cm = host.shviDir + L"\\crossmap\\" + std::to_wstring(prof->Build()) + L".txt";
    if (core->crossmap.LoadFile(cm)) {
        core->invoker->SetCrossmap(&core->crossmap);
        SHVI_LOG("crossmap: %zu entries", core->crossmap.size());
    }
    std::size_t badDeny = 0;
    if (core->denylist.LoadFile(host.shviDir + L"\\denylist.txt", &badDeny)) {
        core->invoker->SetDenylist(&core->denylist);
        SHVI_LOG("denylist: %zu natives denied (%zu bad lines)", core->denylist.size(), badDeny);
    }
    core->waitHash = prof->WaitNativeHash();
    if (const NativeTable* t = prof->LoadedNatives()) core->nativeIds = NativeIdIndex(*t);

    if (uitex::Backend* b = core->profile->UiTextures()) {
        core->uiTextures.SetLog([](const std::string& m) { SHVI_LOG("%s", m.c_str()); });
        core->uiTextures.SetBackend(b);
    }
    ResolveCatalog(*core);
    core->scheduler.SetBoundary(ResetDispatch);
    g = core.release();  // lives for the process
    SHVI_LOG("profile %s: %d natives resolved, ABI %u.%u",g->profileId.c_str(),g->boundCount,SHVI_ABI_MAJOR,SHVI_ABI_MINOR);
    StartHotReload();
    LoadPlugins();
    image_route::WarmRegisteredImages();
    RecordCount();
    g_postPhysicsHook.store(&RunBenchmarkPostPhysicsCallback, std::memory_order_release);
    if (!g->profile->InstallTick(&OnTick)) {
        SHVI_LOG("tick hook failed; staying inert");
        overlay::SetEnabled(false);
        g->guard.Latch("tick hook failed");
        if (g->earlyStage) game_mount::Block("Title tick unavailable.");
        return SHVI_E_UNSUPPORTED;
    }
    input::Install();  // ABI 1.11 input_block; the hooks pass everything through until a plugin asks
    std::size_t running = 0;
    for (auto& p : g->plugins) running += p.module && p.rc == SHVI_OK;
    SHVI_LOG("ready: %zu plugin(s); scripts start after %d offline ticks", running, OnlineGuard::kArmTicks);
    return SHVI_OK;
}

// Proxy: the process image is the game. Hosted: the host (VIctory) calls us before title code
// runs, so Resolve runs once here and a Retry finishes on a background thread instead of
// blocking the host. Runner: a runner (larp) mapped the title itself and the log is open.
// ModsFolder: a layer loaded us from its mods folder; like Runner, on our own thread, the log
// open, and title code may already run.
enum class StartKind { Proxy, Hosted, Runner, ModsFolder };

const char* StartKindName(StartKind kind) {
    switch (kind) {
    case StartKind::Hosted: return "hosted";
    case StartKind::Runner: return "runner";
    case StartKind::ModsFolder: return "mods-folder";
    default: return "proxy";
    }
}

std::wstring ParentDir(const std::wstring& path) {
    auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

static bool ForeignViceRuntime(){
    HMODULE other=nullptr;
    if(!GetModuleHandleExW(0,L"ViceHook.dll",&other))return false;
    const auto script=GetProcAddress(other,"scriptRegister");
    const auto self=ModuleOf(reinterpret_cast<const void*>(&ForeignViceRuntime));
    const bool foreign=!script||!self||ModuleOf(reinterpret_cast<const void*>(script))!=self;
    FreeLibrary(other);
    return foreign;
}

int Start(HostInfo hostIn, StartKind kind) {
    const bool hosted = kind == StartKind::Hosted;
    auto core = std::make_unique<Core>();
    if (kind == StartKind::ModsFolder) core->family = autoPlacement.family;
    core->host = std::move(hostIn);
    HostInfo& host = core->host;

    CreateDirectoryW(host.shviDir.c_str(), nullptr);
    if (kind == StartKind::Proxy || kind == StartKind::Hosted) log::Init(host.shviDir + L"\\shvi.log");
    SHVI_LOG("ScriptHook VI core, ABI %d.%d. Host %s %s (%s start)", SHVI_ABI_MAJOR, SHVI_ABI_MINOR,
             Narrow(host.exeName).c_str(), host.version.ToString().c_str(), StartKindName(kind));
    if(ForeignViceRuntime()){
        SHVI_LOG("A separate ViceHook host is active. Not starting a second runtime.");
        return SHVI_E_UNSUPPORTED;
    }
    auto title=pe::Module::FromLoaded(host.exe);
    if (!title || !db::Embedded().Valid()){
        SHVI_LOG("Unrecognized title or missing built-in catalog. No plugins started.");
        return SHVI_E_UNSUPPORTED;
    }
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(host.exe);
    const auto* peh=reinterpret_cast<const IMAGE_NT_HEADERS64*>(title->image.begin+dos->e_lfanew);
    const auto selected=profiles::Match(peh->FileHeader.TimeDateStamp,title->image.size,peh->FileHeader.Machine);
    if (!selected || selected->build!=db::Embedded().table.peTimestamp) {
        SHVI_LOG("Unsupported build %lu, image %zu. No profiles matched. No plugins started.",
                 peh->FileHeader.TimeDateStamp,title->image.size);
        return SHVI_E_UNSUPPORTED;
    }
    core->profileId=selected->id;
    core->titleCode=title->ExecutableRegions();
    core->pluginDir=host.shviDir+L"\\plugins";
    if(!ValidDir(host.shviDir)||!ValidDir(core->pluginDir))return SHVI_E_UNSUPPORTED;

    std::vector<std::unique_ptr<GameProfile>> profiles = CreateGta6Profiles();
    for (auto& p : profiles)
        if (p->Matches(host)) { core->profile = std::move(p); break; }
    if (!core->profile) {
        SHVI_LOG("unsupported host executable; staying inert");
        return SHVI_E_UNSUPPORTED;
    }
    core->gameName = "gta6";

    // Preflight guard: before touching any game code.
    core->antiCheat = core->profile->AntiCheatModules();
    auto flags = core->profile->OnlineCommandLineFlags();
    auto pre = OnlineGuard::Check(core->antiCheat, flags, GetCommandLineW(),
                                  [](std::wstring_view m) { return GetModuleHandleW(std::wstring(m).c_str()) != nullptr; });
    if (!pre.ok) {
        SHVI_LOG("preflight refused: %s", pre.reason.c_str());
        return SHVI_E_BLOCKED;
    }

    // Start only after the exact title and offline preflight pass, before
    // graphics setup can delay the first platform request. No plugin runs here.
    if (kind == StartKind::ModsFolder && runner::SupportsGameMount(core->family)) {
        core->earlyStage = game_mount::Start(host.shviDir,selected->build,reinterpret_cast<uintptr_t>(host.exe));
        if (core->earlyStage && *core->earlyStage!=SHVI_OK &&
            reload::ListDir(core->pluginDir,L".asi").empty() &&
            GetFileAttributesW((host.shviDir+L"\\hot_reload.on").c_str())==INVALID_FILE_ATTRIBUTES) {
            SHVI_LOG("No ASI plugins or usable loose mods, no game hooks installed.");
            return SHVI_E_NOT_READY;
        }
    }

    // T7.1 overlay: generic DXGI hooks, in before the host creates its swap chain when we can.
    // A failure is logged and the hook runs on without drawing.
    // shvi\overlay.off: no DXGI hooks at all (to tell the overlay's effects apart from the host's).
    if (GetFileAttributesW((host.shviDir + L"\\overlay.off").c_str()) != INVALID_FILE_ATTRIBUTES) {
        SHVI_LOG("overlay: off (shvi\\overlay.off)");
    } else if (overlay::Install(&draw::List())) {
        core->overlayAvailable=true;
        wchar_t cardMode[2]{};
        vice_cards::setOverlay(GetEnvironmentVariableW(L"SHVI_HUD_TEXT_CARD_OVERLAY",cardMode,2)==1 && cardMode[0]==L'1');
        SHVI_LOG("overlay: installed");
    } else {
        SHVI_LOG("overlay: not installed; plugins run without drawing");
    }

    auto exe = pe::Module::FromLoaded(host.exe);
    if (!exe) {
        if (core->earlyStage) game_mount::Block("Title unavailable.");
        overlay::SetEnabled(false);
        return SHVI_E_UNSUPPORTED;
    }
    std::string scanLog;
    ResolveResult rr = core->profile->Resolve(host, *exe, &scanLog);
    if (hosted && rr == ResolveResult::Retry) {
        SHVI_LOG("hosted start: signatures need runtime data; resolving on a background thread");
        std::thread(FinishStart, std::move(core), std::move(*exe), rr, std::move(scanLog)).detach();
        return SHVI_OK;
    }
    return FinishStart(std::move(core), std::move(*exe), rr, std::move(scanLog));
}

bool AnyProfileMatches(const std::wstring& exePath) {
    HostInfo probe;
    probe.exePath = exePath;
    auto slash = exePath.find_last_of(L"\\/");
    probe.exeName = slash == std::wstring::npos ? exePath : exePath.substr(slash + 1);
    for (auto& p : CreateGta6Profiles())
        if (p->Matches(probe)) return true;
    return false;
}

std::wstring CoreDir() {
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&CoreDir), &self)) return {};
    wchar_t buf[runner::kPathCapacity];
    DWORD n = GetModuleFileNameW(self, buf, runner::kPathCapacity);
    if (!n || n >= runner::kPathCapacity) return {};
    return std::wstring(runner::Parent({buf, n}));
}

// The automatic worker shares session ownership with explicit callback hosts.
std::atomic<bool> g_startClaimed{false};

// Keep the title discovery wait outside the once-only initialization section.
int StartOnce(int (*start)(const void*), const void* arg) {
    static std::once_flag once;
    static int rc = SHVI_E_NOT_READY;
    std::call_once(once, [&] {
        g_startClaimed.store(true, std::memory_order_release);
        rc = start(arg);
    });
    return rc;
}

title::GameImageRule ModsFolderImageRule(runner::Family family) {
    title::GameImageRule rule{{"game_scarlett_master.pdb"}, {}, 64u << 20};
    switch (family) {
    case runner::Family::Larp: rule.namePrefixes = {L"larp-image-"}; break;
    case runner::Family::Vodka: rule.namePrefixes = {L"larp-image-", L"vodka-image-"}; break;
    case runner::Family::Darner: rule.namePrefixes = {L"darner-image-"}; break;
    case runner::Family::Victory: rule.namePrefixes = {L"victory-image-"}; break;
    default: rule.pdbNames.clear(); break;
    }
    return rule;
}

static bool SafeMode(const std::wstring& path) {
    const auto attr=GetFileAttributesW((path+L"\\safe_mode.on").c_str());
    if (attr!=INVALID_FILE_ATTRIBUTES) return true;
    const auto e=GetLastError();
    return e!=ERROR_FILE_NOT_FOUND && e!=ERROR_PATH_NOT_FOUND;
}
// A safety flag in the primary directory takes precedence over legacy plugins.
std::wstring ModsShviDir() {
    const auto root=CoreDir();
    if(root.empty() || !ValidDir(root)) return {};
    auto own=root+L"\\ScriptHookVI", upstream=root+L"\\shvi";
    if(SafeMode(own))return own;
    auto hasFiles=[](const std::wstring& dir){
        auto p=dir+L"\\plugins";
        return ValidDir(dir)&&ValidDir(p)&&!reload::ListDir(p,L".asi").empty();
    };
    return !hasFiles(own)&&hasFiles(upstream)?upstream:own;
}

// Waits until the layer has the title in memory. Runs outside StartOnce on our own thread, and
// stops waiting once another start has claimed the process.
int FindTitleInModsFolder(HostInfo* out) {
    constexpr DWORD kPollMs = 100;
    constexpr DWORD kSettleMs = 1000;
    constexpr DWORD kTimeoutMs = 10 * 60 * 1000;
    if (g_startClaimed.load(std::memory_order_acquire)) return SHVI_E_NOT_READY;
    std::wstring shviDir = ModsShviDir();
    if (shviDir.empty()) return SHVI_E_BLOCKED;
    CreateDirectoryW(shviDir.c_str(), nullptr);
    if(!ValidDir(shviDir))return SHVI_E_BLOCKED;
    auto plugins=shviDir+L"\\plugins";
    CreateDirectoryW(plugins.c_str(), nullptr);
    if(!ValidDir(plugins))return SHVI_E_BLOCKED;
    // The two native loaders can share a mods directory. Keep each log independent.
    log::Init(shviDir + (autoPlacement.family == runner::Family::Vodka ?
                          L"\\shvi-vodka.log" : L"\\shvi.log"));
    SHVI_LOG("ScriptViceHookVI %s",build::version);
    SHVI_LOG("motion: revision=R12 entry=transport step=checked receipt=focus");
    SHVI_LOG("runner: host=%s layout=%s", runner::Name(autoPlacement.family), runner::Name(autoPlacement.location));
    SHVI_LOG("runner: resource routing=dual-092.1 eligible=%u", unsigned(runner::SupportsGameMount(autoPlacement.family)));
    if(SafeMode(shviDir)) {
        SHVI_LOG("Safe mode: remove safe_mode.on and restart to enable plugins. No game hooks installed.");
        return SHVI_E_BLOCKED;
    }
    if(reload::ListDir(plugins,L".asi").empty() &&
       !(runner::SupportsGameMount(autoPlacement.family) && mount::HasAssets(shviDir)) &&
       GetFileAttributesW((shviDir+L"\\hot_reload.on").c_str())==INVALID_FILE_ATTRIBUTES) {
        SHVI_LOG("No ASI plugins or loose mods, no game hooks installed.");
        return SHVI_E_NOT_READY;
    }
    // A runner such as larp maps the title without the Windows loader, so no module shows it; it
    // names the title on its command line, as for the runner start.
    std::optional<title::TitleFile> file;
    for (const auto& arg : title::ExeArguments(GetCommandLineW())) {
        if (!AnyProfileMatches(arg)) continue;
        if ((file = title::ReadTitleFile(arg))) break;
    }
    SHVI_LOG("ScriptHook VI core, ABI %d.%d. Waiting for the title image", SHVI_ABI_MAJOR, SHVI_ABI_MINOR);
    const title::GameImageRule rule = ModsFolderImageRule(autoPlacement.family);
    std::uintptr_t base = 0, seen = 0;
    std::wstring path;
    DWORD waited = 0, seenAt = 0;
    for (; waited < kTimeoutMs; waited += kPollMs) {
        if (g_startClaimed.load(std::memory_order_acquire)) {
            SHVI_LOG("another start took over; no longer waiting for the title");
            return SHVI_E_NOT_READY;
        }
        if (auto img = title::PickGameImage(title::LoadedImages(), rule)) {
            // The loader lists a module while it still maps it: take the image once it stayed put.
            if (img->base != seen) {
                seen = img->base;
                seenAt = waited;
            } else if (waited - seenAt >= kSettleMs) {
                base = seen;
                // The rule recognizes only Scarlett candidates. Start still
                // checks the exact machine, build, image size and catalog.
                path = file ? file->path : L"game_scarlett_master.exe";
                SHVI_LOG("title image: module %s at %p, %u MB, PDB %s", Narrow(img->name).c_str(),
                         reinterpret_cast<void*>(base), img->sizeOfImage >> 20,
                         img->pdbPath.empty() ? "(none)" : img->pdbPath.c_str());
                break;
            }
        } else {
            seen = 0;  // A reappearing module must settle again, even at the same base.
            base = file ? title::FindRunningTitle(*file) : 0;
            if (base) {
                path = file->path;
                SHVI_LOG("title %s mapped by the runner at %p with imports bound", Narrow(path).c_str(),
                         reinterpret_cast<void*>(base));
                break;
            }
        }
        Sleep(kPollMs);
    }
    if (!base) {
        SHVI_LOG("no title image for %s after %lu s; staying inert", runner::Name(autoPlacement.family), waited / 1000);
        return SHVI_E_UNSUPPORTED;
    }
    SHVI_LOG("title found after %lu ms; starting as %s", waited, Narrow(path).c_str());
    *out = HostInfoFromTitle(reinterpret_cast<HMODULE>(base), path);
    out->shviDir = shviDir;
    return SHVI_OK;
}

// Claim the first eligible DLL in loader order, before any workers can race.
// No waits. Kernel objects are local to the session and keyed by process ID.
HANDLE ClaimAutomaticStart() noexcept {
    wchar_t key[80]{};
    swprintf_s(key, L"Local\\ScriptViceHookVI.Auto.%lu", GetCurrentProcessId());
    SetLastError(ERROR_SUCCESS);
    HANDLE session = CreateMutexW(nullptr, FALSE, key);
    if (session && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(session);
        return nullptr;
    }
    return session;
}

int StartFromModsFolder() {
    // The winning image stays loaded even in safe mode. A later copy must
    // never override that decision.
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&StartFromModsFolder), &self)) {
        return SHVI_E_FAILED;
    }
    HostInfo host;
    const int status = FindTitleInModsFolder(&host);
    if (status != SHVI_OK) return status;
    // On a lost race StartOnce hands back the winner's result.
    return StartOnce(
        [](const void* p) { return Start(*static_cast<const HostInfo*>(p), StartKind::ModsFolder); }, &host);
}

DWORD WINAPI StartPinned(LPVOID arg) {
    DWORD rc=static_cast<DWORD>(SHVI_E_FAILED);
    try{rc=static_cast<DWORD>(StartFromModsFolder());}catch(...){SHVI_LOG("Runner startup failed");}
    if (rc != SHVI_OK) game_mount::Block("Runner startup failed.");
    else log::EnablePinnedQueue();
    FreeLibraryAndExitThread(static_cast<HMODULE>(arg),rc);
}

}  // namespace
// Called by the profile on the game's script tick thread, never while a tick callback or a
// script fiber runs on it (the invoker's Begin/Push/Call state is not reentrant).
void RunBenchmarkPostPhysicsCallback() {
    if (t_inTickCallback || FiberScheduler::InScript()) return;
    PluginCodeTurn turn;  // serialize the shared world clock as well as the callback
    if (!turn.held || !g || !g->ready.Open() || !g->guard.Allowed()) return;
    motion_sample::fence();
    const auto callback = benchmarkPostPhysics.load(std::memory_order_acquire);
    if (!callback) return;
    struct CallbackGuard {
        CallbackGuard() { t_inTickCallback = true; }
        ~CallbackGuard() { t_inTickCallback = false; }
    } guard;
    trace::OursScope ours;
    callback();
}

#include "exports.inc"
#include "adapter.inc"
#include "vice_directory.inc"
#include "portable.inc"
#include "vice_client.inc"
}  // namespace shvi

extern "C" __declspec(dllexport) const shvi_api* shvi_get_api(std::uint32_t abiMajor) {
    return abiMajor == SHVI_ABI_MAJOR ? &shvi::g_api : nullptr;
}

// Mods-folder start: a layer that loads every DLL in its mods folder calls nothing of ours, so
// a thread waits for the title. Never wait here, under the loader lock.
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        shvi::autoPlacement = shvi::runner::Detect(inst);
        if (!shvi::autoPlacement) return TRUE;
        shvi::autoStartScheduled=true;
        // An extra copy may neither start a worker nor accept a callback host.
        // Keep one process-lifetime marker with the pinned automatic runtime.
        HANDLE session = shvi::ClaimAutomaticStart();
        if (!session) return TRUE;
        HMODULE hold=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(inst),&hold)) {
            CloseHandle(session);
            return FALSE;
        }
        HANDLE thread=CreateThread(nullptr,0,&shvi::StartPinned,hold,0,nullptr);
        if(!thread) {
            CloseHandle(session);
            return FALSE;
        }
        CloseHandle(thread);
    }
    return TRUE;
}
