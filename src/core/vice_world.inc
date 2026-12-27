// SPDX-License-Identifier: GPL-3.0-or-later
// VI world ABI. Uses SHVI's dispatch, identity resolver and published services.
// The compatibility DLL forwards worldGetAll to shviViceWorldGetAll.
#include <shvi/vice_world.h>

namespace vice_world {
using Pos = shvi_position_v1;
using Ref = shvi_entity_ref;
using Owner = shvi_vice_script_spawns;
using U = std::uint64_t;
static_assert(sizeof(Pos) == 16 && sizeof(Ref) == 16 && sizeof(shvi_vice_ray_hit) == 48);
static_assert(sizeof(Owner) == 20 && sizeof(int) == 4);

constexpr const char* typeQuery[]{"IS_ENTITY_A_PED", "IS_ENTITY_A_VEHICLE", "IS_ENTITY_AN_OBJECT"};
constexpr const char* startProbe = "START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE";
constexpr const char* readProbe = "GET_SHAPE_TEST_RESULT";
constexpr const char* project = "GET_SCREEN_COORD_FROM_WORLD_COORD";

static bool bound(const char* name) { return ApiNativeExists(EngineHash(name)) == 1; }
static bool published() {  // caller holds serviceMutex
    return servicesVisible && g && !g->portable && !g->adapter && !g->guard.Latched() &&
        g->profile && ApiGameBuild() == 1794606036u;
}
static bool ready() {
    return !motion_sample::reading && motion_fx::ready() && motion_fx::worldReady &&
        motion_sample::clockState.epoch != 0;
}
// No game-owned handle or native return buffer escapes its script turn.
// Saved restores the caller's staging on every exit, including allocation failures.
struct Turn {
    motion_sample::Saved saved;
    U epoch = motion_sample::clockState.epoch;
    bool live() const {
        return motion_fx::ready() && motion_fx::worldReady && motion_sample::clockState.epoch == epoch;
    }
};
static bool valid(const Pos& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
static U xy(const Pos& p) { return shvi_f2u(p.x) | (shvi_f2u(p.y) << 32); }
// Capture both native cells before clearing outputs. Callers can project
// in place or start a new ray at the previous hit's position.
struct PackedPoint { U xy, z; };
static PackedPoint packPoint(const Pos& p) {
    return {xy(p), shvi_f2u(p.z)};
}
static bool kindOk(int kind) { return kind >= 0 && kind <= 2; }
static bool outputOk(const void* out, int cap) { return cap == 0 || (cap > 0 && out); }
static bool empty(Ref ref) { return !ref.lo && !ref.hi; }
static bool same(Ref a, Ref b) { return a.lo == b.lo && a.hi == b.hi; }

template<class Visitor>
static bool visit(const Turn& turn, unsigned kind, Visitor&& visitRef) {
    std::vector<GameProfile::ExistingRef> refs;
    if (!turn.live() || !bound(typeQuery[kind]) || !g->profile->ExistingWorldRefs(kind, refs))
        return false;
    for (const auto& pair : refs) {
        const Ref ref{pair.lo, pair.hi};
        if (!turn.live()) return false;
        const auto id = motion_sample::identityOf(ref);
        U type{};
        if (!id || !toolkit::call(typeQuery[kind], {ref.lo, ref.hi}, type)) return false;
        const int match = motionFxFlag(type);
        if (match < 0 || (match && !visitRef(ref)) || !turn.live() ||
            motion_sample::identityOf(ref) != id) return false;
    }
    return turn.live();
}

static int enumerate(int kind, const Pos* origin, float radius, Ref* out, int cap) {
    if (!kindOk(kind) || !outputOk(out, cap) || !ready()) return -1;
    if (origin && (!valid(*origin) || !(radius > 0) || !std::isfinite(radius) ||
                   !bound("GET_ENTITY_COORDS"))) return -1;
    Turn turn;
    struct Entry { Ref ref; double distance2; };
    std::vector<Entry> entries;
    const double range2 = static_cast<double>(radius) * radius;
    const bool ok = visit(turn, static_cast<unsigned>(kind), [&](Ref ref) {
        double d2{};
        if (origin) {
            U result{};
            if (!toolkit::call("GET_ENTITY_COORDS", {ref.lo, ref.hi, 1}, result)) return false;
            const Pos p{shvi_u2f(result), shvi_u2f(result >> 32), shvi_u2f(staging.result[1]), 0};
            if (!valid(p)) return false;
            const double x = static_cast<double>(p.x) - origin->x;
            const double y = static_cast<double>(p.y) - origin->y;
            const double z = static_cast<double>(p.z) - origin->z;
            d2 = x*x + y*y + z*z;
            if (d2 > range2) return true;
        }
        entries.push_back({ref, d2});
        return true;
    });
    if (!ok) return -1;
    // A tie keeps the original pool order. Count-only calls need no sort.
    if (origin && cap) std::stable_sort(entries.begin(), entries.end(),
        [](const Entry& a, const Entry& b) { return a.distance2 < b.distance2; });
    if (!turn.live()) return -1;
    const int total = static_cast<int>(entries.size());
    for (int i = 0; i < total && i < cap; ++i) out[i] = entries[static_cast<std::size_t>(i)].ref;
    return total;
}

// The owner is a thread id, not the script-name hash. Several threads can
// run the same program. Never merge them or count the player's own ped.
static bool tally(const Turn& turn, int only, std::vector<Owner>& owners) {
    Ref player{};
    void* playerId{};
    if (only <= 0) {
        if (!toolkit::call("PLAYER_PED_ID", {}, player.lo)) return false;
        player.hi = staging.result[1];
        playerId = motion_sample::identityOf(player);
        if (!playerId) return false;
    }
    std::unordered_map<std::uint32_t, std::size_t> slots;
    for (int kind = 0; kind < 3; ++kind) {
        if (only >= 0 && kind != only) continue;
        if (!visit(turn, static_cast<unsigned>(kind), [&](Ref ref) {
            if (kind == 0 && same(player, ref)) return true;
            U mission{}, owner{};
            if (!toolkit::call("IS_ENTITY_A_MISSION_ENTITY", {ref.lo, ref.hi}, mission)) return false;
            const int isMission = motionFxFlag(mission);
            if (isMission != 1) return isMission == 0;
            if (!toolkit::call("GET_ENTITY_SCRIPT", {ref.lo, ref.hi}, owner)) return false;
            const auto thread = static_cast<std::uint32_t>(owner);
            if (!thread) return true;
            auto [it, inserted] = slots.try_emplace(thread, owners.size());
            if (inserted) owners.push_back({thread, 0, 0, 0, 0});
            auto& row = owners[it->second];
            if (kind == 0) ++row.peds;
            else if (kind == 1) ++row.vehicles;
            else ++row.objects;
            return true;
        })) return false;
    }
    if (only < 0) for (auto& row : owners) {
        U hash{};
        if (!turn.live() || !toolkit::call("_GET_HASH_OF_THREAD", {row.thread}, hash)) return false;
        row.script = static_cast<std::uint32_t>(hash);
    }
    return turn.live() && (!playerId || motion_sample::identityOf(player) == playerId);
}
} // namespace vice_world

static int ViceWorldFeature(std::string_view key) {
    using namespace vice_world;
    const bool all = key == "worldGetAll" || key == "shviViceWorldGetAll";
    const bool nearList = key == "worldGetNear";
    const bool count = key == "scriptSpawnCount" || key == "scriptSpawnCounts";
    if (!all && !nearList && !count && key != "poolCapacity" && key != "worldToScreen" &&
        key != "raycast") return -1;
    std::lock_guard lock(serviceMutex);
    if (!published()) return 0;
    if (key == "worldToScreen") return bound(project);
    if (key == "raycast") return bound(startProbe) && bound(readProbe);
    if (!HasCapability("entities")) return 0;
    for (unsigned k = 0; k < 3; ++k) {
        if (!g->profile->HasVicePool(k, key != "poolCapacity")) return 0;
        if (key != "poolCapacity" && !bound(typeQuery[k])) return 0;
    }
    if (nearList) return bound("GET_ENTITY_COORDS");
    if (count) return bound("IS_ENTITY_A_MISSION_ENTITY") && bound("GET_ENTITY_SCRIPT") &&
        bound("PLAYER_PED_ID") && bound(key == "scriptSpawnCount" ? "GET_ID_OF_THIS_THREAD" : "_GET_HASH_OF_THREAD");
    return 1;
}

SHVIX int poolCapacity(int kind, int* used, int* capacity) try {
    if (!vice_world::kindOk(kind)) return 0;
    std::lock_guard lock(serviceMutex);
    unsigned n{}, total{};
    if (!vice_world::published() || !g_pluginsRun.load() || !HasCapability("entities") ||
        !g->profile->WorldPoolUsage(static_cast<unsigned>(kind), n, total) ||
        !g_pluginsRun.load() || g->guard.Latched()) return 0;
    if (used) *used = static_cast<int>(n);
    if (capacity) *capacity = static_cast<int>(total);
    return 1;
} catch (...) { return 0; }

SHVIX int shviViceWorldGetAll(int kind, shvi_entity_ref* out, int cap) try {
    return vice_world::enumerate(kind, nullptr, 0, out, cap);
} catch (...) { return -1; }

SHVIX int worldGetNear(int kind, const shvi_position_v1* pos, float radius, shvi_entity_ref* out, int cap) try {
    return pos ? vice_world::enumerate(kind, pos, radius, out, cap) : -1;
} catch (...) { return -1; }

SHVIX int worldToScreen(const shvi_position_v1* at, float* x, float* y) try {
    using namespace vice_world;
    const bool ok = at && valid(*at);
    const auto point = ok ? packPoint(*at) : PackedPoint{};
    if (x) *x = -1;
    if (y) *y = -1;
    if (!ok || !ready()) return 0;
    Turn turn;
    alignas(16) float sx[4]{-1}, sy[4]{-1};
    U result{};
    if (!toolkit::call(project, {point.xy, point.z, shvi_p2u(sx), shvi_p2u(sy)}, result) ||
        !turn.live() || motionFxFlag(result) != 1 ||
        !(sx[0] >= 0 && sx[0] <= 1 && sy[0] >= 0 && sy[0] <= 1)) return 0;
    if (x) *x = sx[0];
    if (y) *y = sy[0];
    return 1;
} catch (...) { return 0; }

SHVIX int raycast(const shvi_position_v1* from, const shvi_position_v1* to, int flags,
                  shvi_entity_ref ignore, int options, shvi_vice_ray_hit* hit) try {
    using namespace vice_world;
    const bool ok = from && to && valid(*from) && valid(*to);
    const auto start = ok ? packPoint(*from) : PackedPoint{};
    const auto endPoint = ok ? packPoint(*to) : PackedPoint{};
    if (hit) *hit = {};
    if (!ok || !ready() || !bound(readProbe)) return -1;
    Turn turn;
    const auto ignored = empty(ignore) ? nullptr : motion_sample::identityOf(ignore);
    if (!empty(ignore) && !ignored) return -1;
    U handle{};
    if (!toolkit::call(startProbe, {start.xy, start.z, endPoint.xy, endPoint.z,
        static_cast<std::uint32_t>(flags), ignore.lo, ignore.hi, static_cast<std::uint32_t>(options)}, handle) ||
        !static_cast<std::uint32_t>(handle)) return -1;
    // Consume this exact ticket immediately. Neither pending nor an untouched
    // result buffer is evidence of clear line of sight.
    alignas(16) U struck[2]{~U{0}};
    alignas(16) float end[4]{}, normal[4]{};
    alignas(16) Ref entity{};
    U state{};
    if (!toolkit::call(readProbe, {static_cast<std::uint32_t>(handle), shvi_p2u(struck), shvi_p2u(end),
        shvi_p2u(normal), shvi_p2u(&entity), 1}, state) || static_cast<std::uint32_t>(state) != 2 ||
        !turn.live() || (ignored && motion_sample::identityOf(ignore) != ignored)) return -1;
    const int contact = motionFxFlag(struck[0]);
    if (contact == 0 && empty(entity)) return 0;
    const Pos p{end[0], end[1], end[2], 0}, n{normal[0], normal[1], normal[2], 0};
    if (contact != 1 || !valid(p) || !valid(n) ||
        (!empty(entity) && (!motion_sample::identityOf(entity) || same(entity, ignore)))) return -1;
    if (hit) *hit = {p, n, entity};
    return 1;
} catch (...) { return -1; }

SHVIX int scriptSpawnCount(int kind, int* count, int* limit) try {
    using namespace vice_world;
    if (!kindOk(kind) || !ready() || !toolkit::allowed()) return 0;
    Turn turn;
    U id{};
    if (!toolkit::call("GET_ID_OF_THIS_THREAD", {}, id) || !static_cast<std::uint32_t>(id)) return 0;
    std::vector<Owner> rows;
    if (!tally(turn, kind, rows)) return 0;
    int n{};
    for (const auto& row : rows) if (row.thread == static_cast<std::uint32_t>(id)) {
        n = kind == 0 ? row.peds : kind == 1 ? row.vehicles : row.objects;
        break;
    }
    // Report the SDK's measured 1.0.2.1 thresholds, never a fabricated
    // remaining quota based on the unrelated global pool capacity.
    constexpr int observed[]{120, 98, 0};
    if (count) *count = n;
    if (limit) *limit = observed[kind];
    return 1;
} catch (...) { return 0; }

SHVIX int scriptSpawnCounts(shvi_vice_script_spawns* out, int cap) try {
    using namespace vice_world;
    if (!outputOk(out, cap) || !ready() || !toolkit::allowed()) return -1;
    Turn turn;
    std::vector<Owner> rows;
    if (!tally(turn, -1, rows)) return -1;
    const int total = static_cast<int>(rows.size());
    for (int i = 0; i < cap && i < total; ++i) out[i] = rows[static_cast<std::size_t>(i)];
    return total;
} catch (...) { return -1; }
