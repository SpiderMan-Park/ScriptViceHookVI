// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the public time-cycle modifier entry points with synthetic native
// responses and a cooperative scheduler. No game or external module is loaded.
#include <windows.h>
#include <shvi/shvi.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <string_view>
#include <type_traits>
#include <vector>

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "ped_test:%d %s\n", __LINE__, #c); \
    std::exit(1); } } while (false)

namespace shvi {
using U64 = std::uint64_t;
using Key = std::string_view;
constexpr Key change = "SET_TRANSITION_TIMECYCLE_MODIFIER";
constexpr Key weightKey = "SET_TIMECYCLE_MODIFIER_STRENGTH";
constexpr Key indexKey = "GET_TIMECYCLE_MODIFIER_INDEX";
constexpr Key resetKey = "CLEAR_TIMECYCLE_MODIFIER";
struct Invocation { Key name; std::vector<U64> args; };
struct State {
    bool available{true}, scriptTurn{true}, fiber{true}, reading{}, allowWait{true};
    int waits{}, loadedAfter{2}, owner{1};
    U64 epoch{3}, staging{0xabcdef};
    Key missing, fail;
    void (*onWait)(){};
    std::vector<Invocation> calls;
};
static State state;
static bool guestNoYield{};
static std::mutex serviceMutex;
struct FiberScheduler {
    static bool InScript() { return state.fiber; }
    static void* Owner() { return state.owner == 1 ? &state.owner : &state.waits; }
};
namespace vice_world {
static bool published() { return state.available; }
static bool bound(Key k) {
    return k != state.missing && (k == change || k == weightKey || k == indexKey || k == resetKey);
}
static bool ready() { return published() && state.scriptTurn && !state.reading && state.epoch; }
struct Turn {
    U64 epoch{state.epoch}, backup{state.staging};
    Turn() { CHECK(ready()); state.reading = true; }
    bool live() const { return state.reading && state.scriptTurn && state.epoch == epoch; }
    ~Turn() { state.staging = backup; state.reading = false; }
};
}
namespace toolkit {
static bool call(Key k, std::initializer_list<U64> args, U64& result) {
    CHECK(state.reading && state.scriptTurn && vice_world::bound(k));
    state.staging = 99;
    state.calls.push_back({k, args});
    result = 0;
    if (k == indexKey) result = state.waits < state.loadedAfter ? 0xffffffffu : 0;
    return k != state.fail;
}
}
static bool WaitInScript(std::uint32_t ms) {
    CHECK(!state.reading && state.staging == 0xabcdef && !guestNoYield && state.fiber && ms == 0);
    ++state.waits;
    if (state.onWait) state.onWait();
    return state.allowWait;
}
#define SHVIX extern "C"
#include "../../src/core/vice_ped.inc"
#undef SHVIX
static_assert(std::is_same_v<decltype(&timecycleSet), BOOL(*)(std::uint32_t, float)>);
static_assert(std::is_same_v<decltype(&timecycleClear), void(*)()>);

static void supports() {
    CHECK(VicePedFeature("timecycleSet") == 1 && VicePedFeature("timecycleClear") == 1);
    CHECK(VicePedFeature("timecycleVarSet") == -1 && VicePedFeature("pedAmmo") == -1);
    for (const auto k : {weightKey, resetKey, indexKey, change}) {
        state = {};
        state.missing = k;
        CHECK(VicePedFeature("timecycleSet") == 0);
        CHECK(VicePedFeature("timecycleClear") == (k == indexKey || k == change));
        CHECK(!timecycleSet(1, 0.5f) && state.calls.empty());
    }
    state = {};
    state.available = false;
    CHECK(VicePedFeature("timecycleSet") == 0 && VicePedFeature("timecycleClear") == 0);
    state = {};
    state.scriptTurn = false;
    timecycleClear();
    CHECK(!timecycleSet(1, 0.5f) && state.calls.empty());
    state = {};
    for (auto bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                     -std::numeric_limits<float>::infinity()}) CHECK(!timecycleSet(8, bad));
    CHECK(state.calls.empty());
}
static void normal() {
    state = {};
    CHECK(timecycleSet(0xfabc1234u, 0.375f));
    CHECK(!state.reading && state.waits == 2 && state.calls.size() == 4);
    const auto& a = state.calls;
    CHECK(a[0].name == change && a[0].args.size() == 2 &&
          a[0].args[0] == 0xfabc1234u && a[0].args[1] == 0);
    CHECK(a[1].name == weightKey && a[1].args.size() == 1 && a[1].args[0] == shvi_f2u(0.375f));
    CHECK(a[2].name == indexKey && a[3].name == indexKey && a[3].args.empty());
    timecycleClear();
    CHECK(a.size() == 6 && a[4].name == resetKey && a[4].args.empty());
    CHECK(a[5].name == weightKey && a[5].args.size() == 1 && a[5].args[0] == shvi_f2u(1.f));
    CHECK(state.waits == 2 && !state.reading && state.staging == 0xabcdef);
    state = {};
    state.fiber = false;
    CHECK(timecycleSet(4, 1.25f) && state.waits == 0 && state.calls.size() == 2);
    CHECK(state.calls[1].args.front() == shvi_f2u(1.25f));
    state = {};
    guestNoYield = true;
    CHECK(timecycleSet(13, 0.f) && !state.waits && state.calls.size() == 2);
    guestNoYield = false;
}
static void failures() {
    for (const auto k : {change, weightKey, indexKey}) {
        state = {};
        state.fail = k;
        CHECK(!timecycleSet(2, 0.4f) && state.calls.back().name == k && !state.reading);
    }
    state = {};
    state.loadedAfter = 11;
    CHECK(!timecycleSet(2, 1.f) && state.waits == 10 && state.calls.size() == 12);
    state = {};
    state.loadedAfter = 10;
    CHECK(timecycleSet(2, 1.f) && state.waits == 10);
    state = {};
    state.allowWait = false;
    CHECK(!timecycleSet(2, 1.f) && state.calls.size() == 2);
    state = {};
    state.onWait = [] { ++state.epoch; };
    CHECK(!timecycleSet(2, 1.f) && state.calls.size() == 2);
    state = {};
    state.onWait = [] { ++state.owner; };
    CHECK(!timecycleSet(2, 1.f) && state.calls.size() == 2);
    state = {};
    state.onWait = [] { state.scriptTurn = false; };
    CHECK(!timecycleSet(2, 1.f) && state.calls.size() == 2);
    state = {};
    state.onWait = [] { timecycleClear(); };
    CHECK(!timecycleSet(2, 1.f) && state.calls.size() == 4 && state.calls[2].name == resetKey);
    state = {};
    state.fail = resetKey;
    timecycleClear();
    CHECK(state.calls.size() == 1 && !state.reading);
}
}
int main() {
    shvi::supports();
    shvi::normal();
    shvi::failures();
    std::puts("ped_test: PASS (timecycleSet / timecycleClear, capability, waits, identity and failures)");
}
