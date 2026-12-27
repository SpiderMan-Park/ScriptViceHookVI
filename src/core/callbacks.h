// Modified for the single-file offline Larp build, 2026-12-17.
// GENERIC. Owner-tagged C callback lists for the C ABI:
//   * CallbackList<>                    ABI 1.1 tick_register: plain per-frame
//                                       callbacks on the game thread, outside fibers
//   * CallbackList<std::uint32_t, int>  keyboard_register: (vk, is_down) from the
//                                       game window's WndProc thread
//
// Thread-safe: Add/RemoveOwner/Run may come from different threads. Run calls a
// snapshot without holding the lock, so a callback may register more callbacks;
// so after RemoveOwner a Run that took its snapshot earlier may still be calling
// into the owner. WaitIdle waits that out (before the owner's image is unloaded).
// Each call is SEH-guarded; a callback that faults is dropped (the same crash
// isolation the fiber scheduler gives scripts) instead of taking the game down.
#pragma once
#include "plugin_cost.h"
#include <windows.h>

#include <atomic>
#include <algorithm>
#include <array>
#include <span>
#include <cstdint>
#include <mutex>
#include <optional>
#include "frame_timing.h"
#include <vector>

namespace shvi {

template <class... A>
class CallbackList {
public:
    using Fn = void (*)(A..., void* user);

    bool Add(void* owner, Fn fn, void* user) {
        if (!fn) return false;
        std::lock_guard lock(mu_);
        entries_.push_back({owner, fn, user, next_++, cost::bind(owner)});
        return true;
    }

    void RemoveOwner(void* owner) {
        std::lock_guard lock(mu_);
        std::erase_if(entries_, [owner](const Entry& e) { return e.owner == owner; });
    }

    void Run(A... a) { RunAfter(nullptr,a...); }
    void RunAfter(void(*after)(),A... a) { Dispatch(after,nullptr,a...); }
    void RunFiltered(bool(*allow)(void*),A... a) { Dispatch(nullptr,allow,a...); }
private:
    void Dispatch(void(*after)(),bool(*allow)(void*),A... a) {
        struct InFlight {
            std::atomic<int>& n;
            explicit InFlight(std::atomic<int>& c) : n(c) { n.fetch_add(1); }
            ~InFlight() { n.fetch_sub(1); }
        } inFlight(running_);  // counted before the snapshot is taken: see WaitIdle
        // Most sessions have only a few callbacks. Keep the snapshot stable
        // through self-removal and nested delivery without allocating every tick.
        std::array<Entry,8> small{};
        std::vector<Entry> large;
        std::span<const Entry> snapshot;
        {
            std::lock_guard lock(mu_);
            if(entries_.size()<=small.size()){
                std::copy(entries_.begin(),entries_.end(),small.begin());
                snapshot={small.data(),entries_.size()};
            }else{
                large=entries_;
                snapshot=large;
            }
        }
        std::vector<std::uint64_t> failed;
        for (const Entry& e : snapshot) {
            if (allow && !allow(e.owner)) continue;
            cost::Slice visit(e.meter);
            const bool ok=Guarded(e.fn, a..., e.user);
            const auto us=visit.finish();
            if (!ok) failed.push_back(e.id);
            if (sizeof...(A)==0 && timing::active()) {
                const auto t=visit.start();
                if (us>=8000) SHVI_LOG("[perf callback] t=%llu id=%llu us=%llu",
                    t,static_cast<unsigned long long>(e.id),us);
            }
            if(after)after();
        }
        if (failed.empty()) return;
        faults_ += failed.size();
        std::lock_guard lock(mu_);
        std::erase_if(entries_, [&](const Entry& e) {
            for (auto id : failed)
                if (id == e.id) return true;
            return false;
        });
    }

public:
    void RemoveMatching(Fn fn, void* user) {
        std::lock_guard lock(mu_);
        std::erase_if(entries_,[=](const Entry& e){return e.fn==fn && e.user==user;});
    }
    std::size_t Size() const {
        std::lock_guard lock(mu_);
        return entries_.size();
    }
    std::size_t FaultCount() const { return faults_; }

    // After RemoveOwner: true once no Run is in progress, so none still holds a snapshot with the
    // removed entries (a Run that starts later takes its snapshot after the removal). Call it from a
    // thread that is not itself inside Run. False after timeoutMs (a callback is stuck).
    bool WaitIdle(DWORD timeoutMs) const {
        ULONGLONG until = GetTickCount64() + timeoutMs;
        while (running_.load() != 0) {
            if (GetTickCount64() >= until) return false;
            Sleep(1);
        }
        return true;
    }

private:
    struct Entry {
        void* owner;
        Fn fn;
        void* user;
        std::uint64_t id;
        cost::Ticket meter;
    };

    // No C++ objects in here: __try can't coexist with unwinding in one frame.
    static bool Guarded(Fn fn, A... a, void* user) {
        __try {
            fn(a..., user);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    mutable std::mutex mu_;
    std::vector<Entry> entries_;
    std::uint64_t next_ = 1;
    std::atomic<std::size_t> faults_{0};
    std::atomic<int> running_{0};
};

struct KeyEvent {
    std::uint32_t vk;
    bool down;
};

// WM_KEYDOWN / WM_KEYUP / WM_SYSKEYDOWN / WM_SYSKEYUP -> (vk, down). Auto-repeat
// arrives as further "down" events, as classic script-hook keyboard handlers expect.
inline std::optional<KeyEvent> TranslateKeyMessage(UINT msg, WPARAM w, LPARAM /*l*/) {
    bool down;
    switch (msg) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: down = true; break;
    case WM_KEYUP:
    case WM_SYSKEYUP: down = false; break;
    default: return std::nullopt;
    }
    auto vk = static_cast<std::uint32_t>(w & 0xFF);
    if (vk == 0) return std::nullopt;
    return KeyEvent{vk, down};
}

}  // namespace shvi
