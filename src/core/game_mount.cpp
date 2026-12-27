// Offline Larp and VODKA build. Static, game-specific MIT resource adapters.
// Only pinned sources from the validated loose mod folders reach this backend.
#include "game_mount.h"
#include "game_mount_session.h"
#include "mount_service.h"
#include "runner_layout.h"
#include <fidevice_hook.hpp>
#include <stream_hook.hpp>
#include <windows.h>
#include <thread>

namespace shvi::game_mount {
namespace {
namespace fs = std::filesystem;
namespace backend = vise_vfs;

bool ForeignOwner() noexcept {
    return GetModuleHandleW(L"vise_core.dll") || GetModuleHandleW(L"vise-vfs.asi");
}

bool Exclusive(const fs::path& root) {
    wchar_t path[runner::kPathCapacity]{};
    const auto n = GetModuleFileNameW(nullptr,path,runner::kPathCapacity);
    if (!n || n >= runner::kPathCapacity || ForeignOwner()) return false;
    const auto bin = fs::path(path).parent_path();
    return !fs::exists(bin / L"vise_core.dll") &&
           !fs::exists(bin / L"plugins" / L"vise-vfs.asi") &&
           !fs::exists(root / L"plugins" / L"vise-vfs.asi");
}

void StreamEvent(backend::StreamEventKind kind, const char* path, const char*, void* user) noexcept {
    using Kind = backend::StreamEventKind;
    if (kind == Kind::Bound) return;
    const auto leaf = path ? std::strrchr(path,'\\') : nullptr;
    SHVI_LOG("game_mount stream %s %s",backend::stream_event_kind_name(kind),
             leaf ? leaf+1 : (path ? path : ""));
    if (kind != Kind::RegisteredAddon)
        static_cast<Session*>(user)->Fail("Expected a new stream add-on. Check the stream event.");
}

struct Live {
    Session session;
    backend::FiDeviceHook platform;
    backend::StreamHook streaming;
    uintptr_t image = 0;
    std::atomic<bool> attached{false};
    uint32_t attempts = 0, storyTicks = 0;

    // Startup precedes title data requests. The two game facilities become
    // available at different times. Never wait inside the Windows loader.
    void Boot() noexcept {
        using File = backend::HookInstallResult;
        using Stream = backend::StreamHookInstallResult;
        const auto start = GetTickCount64();
        const auto needed=session.Status();
        while (!session.Failed() && GetTickCount64()-start < 120000) {
            if (ForeignOwner()) return session.Fail("Another resource owner appeared during startup.");
            if (needed.platform_count && !platform.installed()) {
                const auto r = platform.install(&session.files,Session::Redirected,&session);
                if (r == File::Installed) {
                    if (platform.game_image_base() != image) return session.Fail("Different platform image.");
                    SHVI_LOG("game_mount platform attached elapsed_ms=%llu",GetTickCount64()-start);
                } else if (r != File::LocalDeviceNotReady && r != File::GameImageNotFound) {
                    return session.Fail(backend::hook_result_name(r));
                }
            }
            if (session.Failed()) return;
            if (needed.stream_count && !streaming.installed()) {
                const auto r = streaming.install(&session.assets,StreamEvent,&session);
                if (r == Stream::Installed) {
                    if (streaming.game_image_base() != image) return session.Fail("Different streaming image.");
                    SHVI_LOG("game_mount stream attached elapsed_ms=%llu",GetTickCount64()-start);
                } else if (r != Stream::RawStreamerNotReady && r != Stream::GameImageNotFound) {
                    return session.Fail(backend::stream_hook_result_name(r));
                }
            }
            if ((!needed.platform_count || platform.installed()) && (!needed.stream_count || streaming.installed())) {
                attached.store(true,std::memory_order_release);
                return;
            }
            Sleep(GetTickCount64()-start < 30000 ? 1 : 10);
        }
        session.Fail("Resource initialization timed out.");
    }

    // SHVI dispatch serializes the title callbacks. Never issue stream
    // registration from the boot worker or from a plugin loading thread.
    void OnOfflineTick(bool storyReady) noexcept {
        if (session.Failed()) return;
        if (ForeignOwner()) return session.Fail("A second resource owner loaded. Restart in isolation.");
        if (!attached.load(std::memory_order_acquire)) return;
        const auto status = session.Status();
        if (status.state != SHVI_GAME_MOUNT_WAITING) return;
        if (storyReady && ++storyTicks > 1800)
            return session.Fail("Incomplete gameplay evidence. Check early platform requests and stream events.");
        if (status.stream_registered == status.stream_count || (attempts++ % 60u) != 0) return;
        session.Synced(streaming.sync_pending_on_main_thread(&session.assets,StreamEvent,&session));
    }
};

// The integrated runtime is pinned for the lifetime of the process. Retain
// all callback targets even after a partial failure. Never detach while the
// game might still be servicing a resource request.
std::atomic<Live*> active{};
std::atomic_flag claimed{};

int Status(Summary* out) noexcept {
    if (!out) return SHVI_E_INVALID_ARG;
    if (const auto* live = active.load(std::memory_order_acquire)) *out = live->session.Status();
    else *out = Summary{sizeof(Summary),SHVI_GAME_MOUNT_OFF};
    return SHVI_OK;
}
constexpr shvi_game_mount_v1 api{sizeof(shvi_game_mount_v1),1,0,Status};
}

std::optional<int> Start(const std::wstring& root, uint32_t build, uintptr_t image) noexcept {
    try {
        if (!mount::HasAssets(root)) return std::nullopt;
        // Backend objects own process-wide state, even on their destructor
        // path. A second attempt must never construct a temporary owner.
        if (claimed.test_and_set(std::memory_order_acq_rel)) return SHVI_E_NOT_READY;
        auto& live = *new Live;
        active.store(&live,std::memory_order_release);
        if (!image || build != profiles::scarlett.build || !Exclusive(root)) {
            live.session.Fail("Requires the supported Scarlett title and no VISE Core or VFS installation.");
            return SHVI_E_UNSUPPORTED;
        }
        const int rc = mount::StartAssets(root,build);
        if (rc == SHVI_MOUNT_E_NOT_FOUND) {
            SHVI_LOG("game_mount OFF: no eligible loose mods.");
            return rc;
        }
        if (rc != SHVI_OK) {
            shvi_mount_summary_v1 stage{};
            mount::Api()->summary(&stage);
            live.session.Fail(*stage.detail ? stage.detail : "Unable to verify the resource stage.");
            return rc;
        }
        if (!live.session.Index(mount::Api())) {
            live.session.Fail("Resource index does not match the pinned sources.");
            return SHVI_E_FAILED;
        }
        live.image = image;
        std::thread(&Live::Boot,&live).detach();
        return rc;
    } catch (...) {
        Block("Resource startup failed.");
        return SHVI_E_FAILED;
    }
}

void Tick(bool storyReady) noexcept {
    if (auto* live = active.load(std::memory_order_acquire)) live->OnOfflineTick(storyReady);
}
void Block(const char* reason) noexcept {
    if (auto* live = active.load(std::memory_order_acquire)) live->session.Fail(reason);
}
const shvi_game_mount_v1* Api() noexcept { return &api; }
}
