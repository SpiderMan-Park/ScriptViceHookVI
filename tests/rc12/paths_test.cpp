// SPDX-License-Identifier: GPL-3.0-or-later
// Direct-call ABI regressions. Record the cells crossing the native boundary.
#include <shvi/vice_world.h>
#include "../../src/core/plugin_motion_fx.h"
#include <algorithm>
#include <cstdio>
#include <limits>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace shvi {
using Word = std::uint64_t;
using Key = std::string_view;
static int failures{};
#define CHECK(expr) do { if (!(expr)) { ++failures; std::fprintf(stderr, "%d: %s\n", __LINE__, #expr); } } while (0)

struct GameProfile {
    virtual ~GameProfile() = default;
#include "../../src/core/vice_world_profile.inc"
};
static GameProfile profile;
struct Core {
    bool adapter{}, portable{};
    struct Guard { bool Latched() const { return false; } } guard;
    GameProfile* profile{};
};
static Core core{false, false, {}, &profile};
static auto* g = &core;
static bool servicesVisible = true;
static std::mutex serviceMutex;
static std::atomic<bool> g_pluginsRun{true};
static unsigned ApiGameBuild() { return 1794606036u; }
static bool HasCapability(Key) { return false; }
static Key EngineHash(Key name) { return name; }
static int ApiNativeExists(Key name) {
    return name == "GET_SCREEN_COORD_FROM_WORLD_COORD" || name == "GET_SHAPE_TEST_RESULT" ||
           name == "START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE";
}
static struct { Word result[2]{}; } staging;
namespace motion_sample {
static bool reading{};
static struct { Word epoch{1}; } clockState;
struct Saved {
    Saved() { CHECK(!reading); reading = true; }
    ~Saved() { reading = false; }
};
static void* identityOf(shvi_entity_ref) { return nullptr; }
}
namespace motion_fx {
static bool worldReady = true;
static bool ready() { return true; }
}
namespace toolkit {
static bool allowed() { return false; }
static int calls{};
static bool call(Key key, std::initializer_list<Word> args, Word& value) {
    ++calls;
    const auto a = args.begin();
    if (key == "GET_SCREEN_COORD_FROM_WORLD_COORD" && args.size() == 4) {
        CHECK(shvi_u2f(a[0]) == 1 && shvi_u2f(a[0] >> 32) == -2 && shvi_u2f(a[1]) == 3);
        *reinterpret_cast<float*>(a[2]) = .2f;
        *reinterpret_cast<float*>(a[3]) = .8f;
        value = 1;
    } else if (key == "START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE" && args.size() == 8) {
        CHECK(shvi_u2f(a[0]) == 1 && shvi_u2f(a[0] >> 32) == -2 && shvi_u2f(a[1]) == 3);
        CHECK(shvi_u2f(a[2]) == 4 && shvi_u2f(a[2] >> 32) == 5 && shvi_u2f(a[3]) == -6);
        value = 23;
    } else if (key == "GET_SHAPE_TEST_RESULT" && args.size() == 6 && a[0] == 23) {
        *reinterpret_cast<Word*>(a[1]) = 0;
        value = 2;
    } else { CHECK(false); return false; }
    return true;
}
}
#define SHVIX extern "C"
#include "../../src/core/vice_world.inc"
#undef SHVIX

static void checkPaths() {
    CHECK(ViceWorldFeature("raycast") && ViceWorldFeature("worldToScreen"));
    shvi_position_v1 at{1,-2,3,0};
    CHECK(worldToScreen(&at, &at.x, &at.y) == 1 && at.x == .2f && at.y == .8f);
    shvi_vice_ray_hit hit{{1,-2,3,0},{4,5,-6,0},{1,2}};
    CHECK(raycast(&hit.pos, &hit.normal, -1, {}, 7, &hit) == 0);
    CHECK(!hit.pos.x && !hit.normal.z && !hit.entity.lo && !hit.entity.hi);
    CHECK(toolkit::calls == 3);

    // Writing the failure sentinels must never turn a bad point into a valid one.
    at.x = std::numeric_limits<float>::quiet_NaN();
    CHECK(!worldToScreen(&at, &at.x, &at.y) && at.x == -1 && at.y == -1);
    hit.pos.z = std::numeric_limits<float>::infinity();
    CHECK(raycast(&hit.pos, &at, -1, {}, 7, &hit) == -1 && hit.pos.z == 0);
    hit.normal.y = std::numeric_limits<float>::quiet_NaN();
    CHECK(raycast(&at, &hit.normal, -1, {}, 7, &hit) == -1 && hit.normal.y == 0);
    CHECK(toolkit::calls == 3 && !motion_sample::reading);
}
}

int main() {
    shvi::checkPaths();
    if (shvi::failures) return 1;
    std::puts("paths: shared position buffers, invalid points, ray clearing and native calls passed");
    return 0;
}
