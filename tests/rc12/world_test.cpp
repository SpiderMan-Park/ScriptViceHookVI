// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone C++20 tests for the direct exports and the VI profile adapter.
// Compile with Hook/sdk/include in the include path. No plugin or game is loaded.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <shvi/vice_world.h>
#include "../../src/core/plugin_motion_fx.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #c); std::exit(1); } } while (0)

namespace shvi {
using Cell = std::uint64_t;
using Point = shvi_position_v1;
using Handle = shvi_entity_ref;
using Key = std::string_view;
struct Item {
    unsigned kind;
    Handle ref;
    Point pos;
    unsigned thread;
    bool mission;
};
static Item items[]{
    {0, {2,22}, {0,0,4,0}, 17, true},
    {0, {1,11}, {0,0,0,0}, 17, true},  // player, nominally "owned"
    {0, {3,33}, {0,0,-4,0}, 18, true},
    {0, {}, {}, 0, false},             // no engine script reference
    {1, {4,44}, {2,0,0,0}, 17, true},
    {1, {5,55}, {}, 17, false},
    {2, {6,66}, {}, 18, true}
};
static Item* resolve(Handle h) {
    for (auto& item : items)
        if (h.lo && item.ref.lo == h.lo && item.ref.hi == h.hi) return &item;
    return nullptr;
}
struct GameProfile {
    virtual ~GameProfile() = default;
#include "../../src/core/vice_world_profile.inc"
};
namespace gta6::ecs { constexpr unsigned kNoIndex = 0x1FFFF; }
static bool brokenPool{}, brokenLookup{}, brokenIdentity{}, countMismatch{};
struct Pool { unsigned used, capacity; bool ok; };
static Pool SehRefPool(std::uintptr_t pool) {
    unsigned count{};
    for (auto& item : items) if (item.kind + 1u == pool) ++count;
    return {count, 100, !brokenPool};
}
static std::size_t SehLiveItems(std::uintptr_t pool, std::uintptr_t* out, std::size_t cap, bool* ok) {
    *ok = true;
    std::size_t count{};
    for (auto& item : items) if (item.kind + 1u == pool) {
        if (count < cap) out[count] = reinterpret_cast<std::uintptr_t>(&item);
        ++count;
    }
    return count + (countMismatch ? 1 : 0);
}
static bool SehMakeRef(bool available, std::uintptr_t addr, Cell* ref, int mode) {
    CHECK(available && mode == 0);
    auto item = reinterpret_cast<Item*>(addr);
    ref[0] = item->ref.lo;
    ref[1] = item->ref.hi;
    return !brokenLookup;
}
static void* SehResolve(bool available, const Cell* ref) {
    CHECK(available);
    return brokenIdentity ? nullptr : resolve({ref[0], ref[1]});
}
struct Profile final : GameProfile {
    unsigned build_ = 1794606036u;
    std::uintptr_t poolPeds_{1}, poolVehicles_{2}, poolObjects_{3};
    bool entityMakeRef_{true}, entityResolve_{true};
#include "../../src/games/gta6/vice_world_gta6.inc"
};
static Profile profile;
static bool servicesVisible = true;
static std::mutex serviceMutex;
static std::atomic<bool> g_pluginsRun{true};
static Key missing{};
struct Core {
    bool adapter{}, portable{};
    struct Guard { bool latched{}; bool Latched() const { return latched; } } guard;
    GameProfile* profile;
};
static Core core{false, false, {}, &profile};
static auto* g = &core;
static bool HasCapability(Key name) { return name == "entities"; }
static unsigned ApiGameBuild() { return profile.build_; }
static int ApiNativeExists(Key name) { return name != missing; }
static Key EngineHash(Key key) { return key; }
struct Staging { Cell result[4]{}; bool pending{}; };
static Staging staging;
namespace motion_sample {
static bool reading{};
struct Clock { Cell epoch{7}; };
static Clock clockState;
struct Saved {
    Staging previous = staging;
    Saved() { CHECK(!reading); reading = true; }
    ~Saved() { staging = previous; reading = false; }
};
static void* identityOf(Handle h) { return resolve(h); }
}
namespace motion_fx {
static bool worldReady = true, onTick = true;
static bool ready() { return onTick && g_pluginsRun.load() && !core.guard.Latched() && !staging.pending; }
}
namespace toolkit {
static bool script = true, changeEpoch{}, invalidCoord{}, offscreen{};
static int started{}, read{}, state = 2, struck = 1;
static Handle hitRef{4,44};
static bool allowed() { return script; }
static bool call(Key key, std::initializer_list<Cell> args, Cell& value) {
    CHECK(motion_sample::reading);
    if (!ApiNativeExists(key)) return false;
    const auto a = args.begin();
    staging.result[1] = 0;
    if (key == "GET_SCREEN_COORD_FROM_WORLD_COORD") {
        CHECK(args.size() == 4 && shvi_u2f(a[0]) == 1 && shvi_u2f(a[0] >> 32) == -2 && shvi_u2f(a[1]) == 3);
        reinterpret_cast<float*>(a[2])[0] = offscreen ? 1.5f : .25f;
        reinterpret_cast<float*>(a[3])[0] = .75f;
        value = 1;
    } else if (key == "START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE") {
        CHECK(args.size() == 8 && shvi_u2f(a[0]) == 1 && shvi_u2f(a[0] >> 32) == -2 && shvi_u2f(a[1]) == 3);
        CHECK(shvi_u2f(a[2]) == 4 && shvi_u2f(a[2] >> 32) == 5 && shvi_u2f(a[3]) == 6);
        CHECK(a[4] == UINT32_MAX && a[5] == 1 && a[6] == 11 && a[7] == 7);
        value = 9;
        ++started;
    } else if (key == "GET_SHAPE_TEST_RESULT") {
        CHECK(args.size() == 6 && a[0] == 9 && a[5] == 1);
        for (unsigned j = 1; j <= 4; ++j) CHECK((a[j] & 15u) == 0);
        ++read;
        value = static_cast<Cell>(state);
        if (state == 2 && struck >= 0) {
            *reinterpret_cast<Cell*>(a[1]) = static_cast<Cell>(struck);
            if (struck == 1) {
                reinterpret_cast<float*>(a[2])[0] = 2.5f;
                reinterpret_cast<float*>(a[3])[2] = 1;
                *reinterpret_cast<Handle*>(a[4]) = hitRef;
            }
        }
    } else if (key == "PLAYER_PED_ID") {
        value = 1;
        staging.result[1] = 11;
    } else if (key == "GET_ID_OF_THIS_THREAD") value = 17;
    else if (key == "_GET_HASH_OF_THREAD") value = a[0] == 17 ? 27 : 0;
    else {
        CHECK(args.size() >= 2);
        const auto item = resolve({a[0], a[1]});
        CHECK(item);
        if (key == "GET_ENTITY_COORDS") {
            CHECK(args.size() == 3 && a[2] == 1);
            value = shvi_f2u(item->pos.x) | (shvi_f2u(item->pos.y) << 32);
            staging.result[1] = shvi_f2u(invalidCoord ? std::numeric_limits<float>::quiet_NaN() : item->pos.z);
            if (changeEpoch) ++motion_sample::clockState.epoch;
        } else if (key == "IS_ENTITY_A_PED") value = item->kind == 0;
        else if (key == "IS_ENTITY_A_VEHICLE") value = item->kind == 1;
        else if (key == "IS_ENTITY_AN_OBJECT") value = item->kind == 2;
        else if (key == "IS_ENTITY_A_MISSION_ENTITY") value = item->mission;
        else if (key == "GET_ENTITY_SCRIPT") value = item->thread;
        else CHECK(false);
    }
    return true;
}
}
#define SHVIX extern "C"
#include "../../src/core/vice_world.inc"
#undef SHVIX
static_assert(std::is_same_v<decltype(&raycast), shvi_vice_raycast_fn>);
static_assert(std::is_same_v<decltype(&worldToScreen), shvi_vice_project_fn>);
static_assert(std::is_same_v<decltype(&shviViceWorldGetAll), shvi_vice_all_fn>);
static_assert(std::is_same_v<decltype(&worldGetNear), shvi_vice_near_fn>);
static_assert(std::is_same_v<decltype(&poolCapacity), shvi_vice_capacity_fn>);
static_assert(std::is_same_v<decltype(&scriptSpawnCount), shvi_vice_spawn_count_fn>);
static_assert(std::is_same_v<decltype(&scriptSpawnCounts), shvi_vice_spawn_counts_fn>);

static void lists() {
    Point origin{};
    Handle out[4]{};
    int used{}, cap{};
    CHECK(ViceWorldFeature("unused") == -1 && ViceWorldFeature("worldGetAll") == 1);
    CHECK(poolCapacity(0, &used, &cap) && used == 4 && cap == 100);
    CHECK(!poolCapacity(3, &used, &cap) && used == 4 && cap == 100);
    CHECK(shviViceWorldGetAll(0, nullptr, 0) == 3);
    CHECK(shviViceWorldGetAll(0, out, 1) == 3 && out[0].lo == 2 && !out[1].lo);
    CHECK(worldGetNear(0, &origin, 4, out, 3) == 3 && out[0].lo == 1 && out[1].lo == 2 && out[2].lo == 3);
    CHECK(worldGetNear(0, &origin, 3.99f, out, 1) == 1 && out[0].lo == 1);
    CHECK(worldGetNear(0, &origin, 4, nullptr, 0) == 3);
    CHECK(worldGetNear(0, &origin, 0, out, 3) == -1 && worldGetNear(0, nullptr, 4, out, 3) == -1);
    CHECK(worldGetNear(3, &origin, 4, out, 3) == -1 && shviViceWorldGetAll(0, nullptr, 1) == -1);
    CHECK(worldGetNear(0, &origin, 4, out, -1) == -1);
    out[0] = {123,456};
    for (bool* fault : {&brokenPool, &brokenLookup, &brokenIdentity, &countMismatch,
                        &toolkit::changeEpoch, &toolkit::invalidCoord, &staging.pending, &core.guard.latched}) {
        *fault = true;
        CHECK(worldGetNear(0, &origin, 4, out, 3) == -1 && out[0].lo == 123 && out[0].hi == 456);
        *fault = false;
    }
    profile.entityMakeRef_ = false;
    CHECK(!ViceWorldFeature("worldGetNear") && ViceWorldFeature("poolCapacity"));
    profile.entityMakeRef_ = true;
    core.adapter = true;
    CHECK(!ViceWorldFeature("worldGetNear") && !poolCapacity(0, &used, &cap));
    core.adapter = false;
    servicesVisible = false;
    CHECK(!ViceWorldFeature("worldGetNear") && !poolCapacity(0, &used, &cap));
    servicesVisible = true;
}
static void probes() {
    Point a{1,-2,3,0}, b{4,5,6,0};
    float x{}, y{};
    CHECK(worldToScreen(&a, &x, &y) && x == .25f && y == .75f);
    toolkit::offscreen = true;
    CHECK(!worldToScreen(&a, &x, &y) && x == -1 && y == -1);
    toolkit::offscreen = false;
    shvi_vice_ray_hit hit{};
    auto ray = [&]() { return raycast(&a, &b, -1, {1,11}, 7, &hit); };
    CHECK(ray() == 1 && hit.entity.hi == 44 && hit.normal.z == 1 && hit.pos.x == 2.5f);
    toolkit::hitRef = {};
    CHECK(ray() == 1 && !hit.entity.lo);
    toolkit::struck = 0;
    CHECK(ray() == 0 && hit.normal.z == 0 && hit.pos.x == 0);
    toolkit::state = 1;
    CHECK(ray() == -1);
    toolkit::state = 2;
    toolkit::struck = -1;
    CHECK(ray() == -1);
    toolkit::struck = 1;
    toolkit::hitRef = {4,99};
    CHECK(ray() == -1 && !hit.entity.lo);
    const auto n = toolkit::started;
    missing = "GET_SHAPE_TEST_RESULT";
    CHECK(!ViceWorldFeature("raycast") && ray() == -1);
    missing = {};
    CHECK(raycast(&a, &b, -1, {1,99}, 7, &hit) == -1);
    motion_fx::onTick = false;
    CHECK(ray() == -1 && !worldToScreen(&a, &x, &y) && poolCapacity(1, nullptr, nullptr));
    motion_fx::onTick = true;
    a.z = std::numeric_limits<float>::infinity();
    CHECK(ray() == -1 && toolkit::started == n && toolkit::read == n);
}
static void ownership() {
    int count{}, limit{};
    CHECK(scriptSpawnCount(0, &count, &limit) && count == 1 && limit == 120);
    CHECK(scriptSpawnCount(1, &count, &limit) && count == 1 && limit == 98);
    CHECK(scriptSpawnCount(2, &count, &limit) && count == 0 && limit == 0);
    CHECK(!scriptSpawnCount(3, &count, &limit));
    shvi_vice_script_spawns out[2]{};
    CHECK(scriptSpawnCounts(nullptr, 0) == 2 && scriptSpawnCounts(out, 1) == 2 && !out[1].thread);
    CHECK(out[0].thread == 17 && out[0].script == 27 && out[0].peds == 1 && out[0].vehicles == 1);
    CHECK(scriptSpawnCounts(out, 2) == 2 && out[1].thread == 18 && !out[1].script && out[1].objects == 1);
    missing = "GET_ENTITY_SCRIPT";
    CHECK(!ViceWorldFeature("scriptSpawnCounts") && scriptSpawnCounts(out, 2) == -1);
    missing = {};
    toolkit::script = false;
    CHECK(!scriptSpawnCount(0, &count, &limit) && scriptSpawnCounts(nullptr, 0) == -1);
}
} // namespace shvi

int main() {
    shvi::staging.result[1] = 777;
    shvi::lists();
    shvi::probes();
    shvi::ownership();
    CHECK(!shvi::motion_sample::reading && shvi::staging.result[1] == 777);
    std::puts("world: 7 ABI signatures, guarded pool reads, handle-only lists, ray/projection and owner cases passed");
}
