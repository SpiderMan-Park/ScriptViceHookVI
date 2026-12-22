// SPDX-License-Identifier: GPL-3.0-or-later
// Derived from Chiev VI 0.7.6, Copyright (C) 2026 the Chiev VI contributors.
// Offline story APIs for build 1794606036. See third_party/story/NOTICE.txt.
// Only the four pause-menu actions and their original validation are retained.
#pragma once
#include "core/log.h"

#include <windows.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace shvi::gta6::menyoo {

inline constexpr std::int32_t kUnavailable = -1;    // not bound in this build
inline constexpr std::int32_t kNotThere = -2;       // the game object is not there (yet)
inline constexpr std::int32_t kBadArgument = -3;
inline constexpr std::int32_t kUnreadable = -4;     // a read faulted
inline constexpr std::int32_t kGameFault = -5;      // a game function faulted (caught)
inline constexpr std::int32_t kNotGameThread = -7;  // called outside a plugin tick

// ------------------------------------------------------------ checked code
inline constexpr std::uint32_t kDispatchRva = 0x01B96760;  // UI script event dispatcher (its prologue)
inline constexpr std::uint8_t kDispatchBytes[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                                  0x48, 0x81, 0xEC, 0x78, 0x01, 0x00, 0x00, 0xC5, 0x78, 0x29, 0x84, 0x24};
inline constexpr std::uint32_t kUiEventManagerRva = 0x074FC240;
inline constexpr std::uint32_t kPauseChannel = 0x01C46AD2u, kItemSelected = 0xB841988Cu;
inline constexpr std::uint32_t kMissionItems[4] = {0xB0D1F534u, 0x1BA4EF77u, 0x686063B4u, 0xC9738CD6u};
using DispatchFn = std::uint8_t (*)(std::uintptr_t mgr, std::uint32_t channel, const void* payload);

struct State {
    std::uintptr_t image{};
    DispatchFn dispatch{};
    int faulted{};
};
inline State g_state{};
inline constexpr int kCanMission=1;
inline bool PlausiblePtr(std::uintptr_t p) { return p >= 0x10000 && p < 0x7FFFFFFF0000ull && (p & 7) == 0; }
inline void Faulted(int part, const char* what) {
    g_state.faulted |= part;
    SHVI_LOG("gta6: %s faulted in the game's code (caught): turned off for this session", what);
}
inline bool SehMatch(std::uintptr_t at, const std::uint8_t* want, std::size_t n) {
    __try {
        return std::memcmp(reinterpret_cast<const void*>(at), want, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
inline bool SehRead64(std::uintptr_t at, std::uint64_t* out) {
    __try {
        *out = *reinterpret_cast<const volatile std::uint64_t*>(at);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
inline std::int32_t SehDispatch(DispatchFn fn, std::uintptr_t mgr, std::uint32_t item) {
    __try {
        alignas(16) std::uint32_t payload[6] = {kItemSelected, 0, item, 0, 0, 0};
        return fn(mgr, kPauseChannel, payload) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return kGameFault;
    }
}
inline std::int32_t MissionUiActionImpl(std::int32_t action) {
    const State& s = g_state;
    if (!s.dispatch) return kUnavailable;
    if (action < 0 || action > 3) return kBadArgument;
    std::uint64_t mgr = 0;
    if (!SehRead64(s.image + kUiEventManagerRva, &mgr)) return kUnreadable;
    if (!PlausiblePtr(mgr)) return kNotThere;
    static const char* const names[] = {"skip stage", "restart stage", "restart mission", "quit mission"};
    const std::int32_t r = SehDispatch(s.dispatch, mgr, kMissionItems[action]);
    SHVI_LOG("gta6: mission control: %s -> %d", names[action], r);
    return r;
}
// A part whose game function faulted (caught) is not called again this session: a fault may have left a lock of the
// game's held (the UI event dispatcher, for one, holds its manager's lock while it runs game code).
inline std::int32_t MissionUiAction(std::int32_t action) {
    if (g_state.faulted & kCanMission) return kUnavailable;
    const std::int32_t r = MissionUiActionImpl(action);
    if (r == kGameFault) Faulted(kCanMission, "MissionUiAction");
    return r;
}

inline bool InstallMission(std::uintptr_t image, std::size_t size) {
    g_state = {};
    if (!image || size < kUiEventManagerRva + sizeof(std::uint64_t) ||
        size < kDispatchRva + sizeof(kDispatchBytes)) return false;
    State& s=g_state;
    s.image=image;
    int can=0;
    if (SehMatch(image + kDispatchRva, kDispatchBytes, sizeof(kDispatchBytes))) {
        s.dispatch = reinterpret_cast<DispatchFn>(image + kDispatchRva);
        can |= kCanMission;
    }
    return (can & kCanMission) != 0;
}
} // namespace shvi::gta6::menyoo
