// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone C++20 simulation. Include path: Hook/sdk/include.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <shvi/vice_map.h>
#include "../../src/core/plugin_motion_fx.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <intrin.h>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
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
static std::mutex serviceMutex;
static Key missing{};
static bool visible = true, active = true, script = true;
static int modules[2]{}, objects[3]{};
static void* caller = &modules[0];
static void* canvasOwner(void*) { return caller; }
static bool HasCapability(Key name) { return name == "entities"; }
struct Staging { Cell result[4]{}; };
static Staging staging;
namespace motion_sample {
struct Clock { Cell epoch{5}; };
static Clock clockState;
struct Entity {
    void* identity;
    Cell generation;
    bool exists;
    Point pos;
};
static Entity world[]{
    {&objects[0], 1, true, {1,2,3,0}},
    {&objects[1], 2, true, {4,5,6,0}}
};
static Entity* find(Handle h) {
    return h.lo >= 1 && h.lo <= 2 && h.hi == h.lo * 11 ? &world[h.lo - 1] : nullptr;
}
static void* identityOf(Handle h) {
    const auto* item = find(h);
    return item ? item->identity : nullptr;
}
static bool point(Key k, Handle h, float& x, float& y, float& z) {
    CHECK(k == "GET_ENTITY_COORDS");
    const auto* item = find(h);
    if (!item || !item->exists || k == missing) return false;
    x = item->pos.x;
    y = item->pos.y;
    z = item->pos.z;
    return true;
}
}
namespace vice_world {
using U = Cell;
using Pos = Point;
using Ref = Handle;
static bool published() { return visible; }
static bool bound(Key key) { return key != missing; }
static bool ready() { return visible && active; }
struct Turn {
    U epoch = motion_sample::clockState.epoch;
    bool live() const { return ready() && epoch == motion_sample::clockState.epoch; }
};
static bool same(Ref a, Ref b) { return a.lo == b.lo && a.hi == b.hi; }
static bool valid(const Pos& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
static U xy(const Pos& p) { return shvi_f2u(p.x) | (shvi_f2u(p.y) << 32); }
}
namespace toolkit {
static bool allowed() { return script; }
static bool rejectRemove{}, rejectMove{}, rejectModifier{};
static unsigned created{}, removed{}, moved{}, changed{};
static unsigned style{}, nextId{100};
struct Blip { Point pos{}; unsigned label{}, sprite{}, colour{}; };
static std::unordered_map<unsigned, Blip> blips;
static bool call(Key key, std::initializer_list<Cell> args, Cell& value) {
    CHECK(active);
    if (key == missing) return false;
    const auto* a = args.begin();
    const auto decode = [&]() -> Point { return {shvi_u2f(a[1]), shvi_u2f(a[1] >> 32), shvi_u2f(a[2]), 0}; };
    value = 0;
    if (key == "DOES_ENTITY_EXIST") {
        const auto item = motion_sample::find({a[0], a[1]});
        value = item && item->exists;
    } else if (key == "BLIP_ADD_FOR_COORDS") {
        CHECK(args.size() == 3);
        style = static_cast<unsigned>(a[0]);
        blips[nextId].pos = decode();
        value = nextId++;
        ++created;
    } else if (key == "REMOVE_BLIP") {
        CHECK(args.size() == 1 && (a[0] & 15) == 0);
        auto* slot = reinterpret_cast<Cell*>(a[0]);
        if (!rejectRemove) {
            CHECK(blips.erase(static_cast<unsigned>(*slot)) == 1);
            *slot = 0;
            ++removed;
        }
    } else {
        const unsigned id = static_cast<unsigned>(a[0]);
        auto it = blips.find(id);
        if (key == "DOES_BLIP_EXIST") {
            value = it != blips.end();
            return true;
        }
        CHECK(it != blips.end());
        auto& m = it->second;
        if (key == "GET_BLIP_COORDS") {
            value = vice_world::xy(m.pos);
            staging.result[1] = shvi_f2u(m.pos.z);
        } else if (key == "SET_BLIP_COORDS") {
            if (!rejectMove) { ++moved; value = 1; m.pos = decode(); }
        } else if (key == "_SET_BLIP_LABEL_KEY") {
            ++changed;
            m.label = static_cast<unsigned>(a[1]);
        } else if (key == "SET_BLIP_SPRITE") {
            CHECK(args.size() == 3 && a[2] == 1);
            ++changed;
            m.sprite = static_cast<unsigned>(a[1]);
        } else if (key == "BLIP_ADD_MODIFIER" || key == "BLIP_REMOVE_MODIFIER") {
            if (!rejectModifier) {
                const bool add = key == "BLIP_ADD_MODIFIER";
                CHECK((add && !m.colour) || (!add && m.colour == a[1]));
                m.colour = add ? static_cast<unsigned>(a[1]) : 0;
                ++changed;
                value = 1;
            }
        } else CHECK(false);
    }
    return true;
}
}
#define SHVIX extern "C"
#include "../../src/core/vice_map.inc"
#undef SHVIX
static_assert(std::is_same_v<decltype(&mapMarkerAdd), shvi_vice_marker_add_fn>);
static_assert(std::is_same_v<decltype(&mapMarkerAddForEntity), shvi_vice_marker_follow_fn>);
static_assert(std::is_same_v<decltype(&mapMarkerMove), shvi_vice_marker_move_fn>);
static_assert(std::is_same_v<decltype(&mapMarkerRemove), shvi_vice_marker_remove_fn>);
static_assert(std::is_same_v<decltype(&mapMarkerName), shvi_vice_marker_hash_fn>);
static_assert(std::is_same_v<decltype(&mapMarkerSprite), shvi_vice_marker_hash_fn>);
static_assert(std::is_same_v<decltype(&mapMarkerColour), shvi_vice_marker_hash_fn>);
static_assert(std::is_same_v<decltype(&mapMarkerScale), shvi_vice_marker_scale_fn>);
static_assert(std::is_same_v<decltype(&mapMarkerInfo), shvi_vice_marker_info_fn>);
static_assert(std::is_same_v<decltype(&entityOwnerSet), shvi_vice_owner_set_fn>);
static_assert(std::is_same_v<decltype(&entityOwnerGet), shvi_vice_owner_get_fn>);
static_assert(std::is_same_v<decltype(&entitiesOwnedBy), shvi_vice_owned_by_fn>);

static constexpr Handle first{1,11}, second{2,22};
static void tags() {
    CHECK(ViceMapFeature("other") == -1 && ViceMapFeature("entityOwnerSet") == 1);
    CHECK(!entityOwnerSet({1,99}, "bad") && !entityOwnerSet(first, ""));
    CHECK(!entityOwnerSet(first, std::string(65,'x').c_str()));
    CHECK(entityOwnerSet(first, std::string(64,'x').c_str()));
    CHECK(entityOwnerGet(first, nullptr, 0) == 64);
    CHECK(entityOwnerSet(first, "owner") && entityOwnerSet(second, "owner"));
    char buf[4]{};
    CHECK(entityOwnerGet(first, buf, 4) == 5 && Key(buf) == "own");
    Handle out[2]{};
    CHECK(entitiesOwnedBy("owner", out, 1) == 2 && out[0].lo == 1 && out[1].lo == 0);
    CHECK(entitiesOwnedBy("", nullptr, 0) == 2 && entitiesOwnedBy("other", nullptr, 0) == 0);
    CHECK(entityOwnerSet(first, nullptr) && !entityOwnerGet(first, buf, 4) && !buf[0]);
    CHECK(entityOwnerSet(first, "owner"));
    ++motion_sample::world[0].generation;
    CHECK(!entityOwnerGet(first, buf, 4));
    motion_sample::world[1].identity = &objects[2];
    CHECK(!entitiesOwnedBy(nullptr, out, 2));
    CHECK(entityOwnerSet(first, "keep") && entityOwnerSet(second, "drop"));
    motion_sample::world[1].exists = false;
    vice_map::lastPrune = GetTickCount64() - 1001;
    vice_map::reap();
    motion_sample::world[1].exists = true;
    CHECK(!entityOwnerGet(second, nullptr, 0));
}
static void markers() {
    using namespace toolkit;
    CHECK(!ViceMapFeature("mapMarkerScale") && !ViceMapFeature("mapMarkerInfo"));
    CHECK(!mapMarkerScale(100, 2) && !mapMarkerInfo(100, nullptr));
    missing = "REMOVE_BLIP";
    CHECK(!ViceMapFeature("mapMarkerAdd") && !mapMarkerAdd({}, 1));
    missing = {};
    CHECK(ViceMapFeature("mapMarkerAddForEntity") && ViceMapFeature("mapMarkerColour"));
    script = false;
    CHECK(!mapMarkerAdd({}, 1) && !mapMarkerAddForEntity(first, 1));
    script = true;
    CHECK(!mapMarkerAdd({0, std::numeric_limits<float>::infinity(), 0, 0}, 1) && !created);
    const int id = mapMarkerAddForEntity(first, 0);
    CHECK(id == 100 && style == 0x85C4987Bu && created == 1);
    CHECK(!mapMarkerMove(42, {}) && !mapMarkerRemove(42));
    auto& m = blips.at(100);
    caller = &modules[1];
    CHECK(!mapMarkerName(id, 7) && !mapMarkerRemove(id) && !changed);
    caller = &modules[0];
    CHECK(mapMarkerName(id, 7) && m.label == 7);
    CHECK(mapMarkerSprite(id, 8) && m.sprite == 8);
    CHECK(mapMarkerColour(id, 9) && m.colour == 9);
    rejectModifier = true;
    CHECK(!mapMarkerColour(id, 11) && m.colour == 9);
    rejectModifier = false;
    CHECK(mapMarkerColour(id, 11) && m.colour == 11 && mapMarkerColour(id, 0) && !m.colour);
    motion_sample::world[0].pos.x = 9;
    vice_map::reap();
    CHECK(moved == 1 && m.pos.x == 9);
    rejectMove = true;
    CHECK(!mapMarkerMove(id, {}));
    rejectMove = false;
    motion_sample::world[0].pos.x = 10;
    vice_map::reap();
    CHECK(moved == 2 && m.pos.x == 10);
    CHECK(mapMarkerMove(id, {11,12,13,0}));
    motion_sample::world[0].pos.x = 15;
    vice_map::reap();
    CHECK(moved == 3 && m.pos.x == 11);
    rejectRemove = true;
    CHECK(!mapMarkerRemove(id));
    vice_map::removeOwner(caller);
    vice_map::reap();
    CHECK(!removed && !mapMarkerMove(id, {}));
    rejectRemove = false;
    vice_map::reap();
    CHECK(removed == 1 && !mapMarkerRemove(id) && entityOwnerGet(first, nullptr, 0) == 4);

    const int frozen = mapMarkerAddForEntity(first, 123);
    CHECK(frozen == 101 && style == 123);
    ++motion_sample::world[0].generation;
    motion_sample::world[0].pos.x = 20;
    vice_map::reap();
    CHECK(blips.at(101).pos.x == 15 && moved == 3);
    CHECK(mapMarkerRemove(frozen) && removed == 2);
    const int reused = mapMarkerAdd({}, 1);
    blips.at(102).pos.x = 26;
    CHECK(!mapMarkerRemove(reused) && removed == 2);
    CHECK(entityOwnerSet(second, "world"));
    const int stale = mapMarkerAdd({}, 7);
    ++motion_sample::clockState.epoch;
    vice_map::reap();
    CHECK(!mapMarkerRemove(stale) && !entitiesOwnedBy(nullptr, nullptr, 0) && removed == 2);
    CHECK(vice_map::markers.empty());
    visible = false;
    CHECK(!ViceMapFeature("mapMarkerName") && !entityOwnerSet(first, "stale"));
}
} // namespace shvi
int main() {
    shvi::tags();
    shvi::markers();
    std::puts("map: 12 ABI signatures, tag/identity, follow, owner isolation, cleanup and unsupported cases passed");
}
