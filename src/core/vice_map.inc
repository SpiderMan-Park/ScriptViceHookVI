// SPDX-License-Identifier: GPL-3.0-or-later
// Included after vice_world.inc. Only the admitted script turn touches tags,
// follows entities or calls blip natives. Owner revocation may be off-thread.
#include <shvi/vice_map.h>

namespace vice_map {
using vice_world::Ref;
using vice_world::Pos;
using vice_world::Turn;
using vice_world::U;
static_assert(sizeof(shvi_vice_marker_info) == 16);

struct Tracked {
    Ref ref{};
    void* identity{};   // equality only, never dereferenced
    U generation{};
};
struct Tag {
    Tracked entity;
    std::string owner;
};
struct Marker {
    std::atomic<void*> owner{};
    std::uint32_t id{}, modifier{};
    Tracked follow{};
    Pos location{};
};
static std::vector<Tag> tags;
static std::vector<std::unique_ptr<Marker>> markers;
static std::mutex ownerLock;
static U session{}, lastPrune{};
static constexpr std::size_t tagLimit = 4096, nameLimit = 64;

// Unloading never dispatches a native. The next live turn removes orphan
// markers, leaving entity metadata available to other scripts.
static void removeOwner(void* module) {
    if (!module) return;
    std::lock_guard lock(ownerLock);
    for (auto& m : markers) {
        void* expected = module;
        m->owner.compare_exchange_strong(expected, nullptr);
    }
}
static void reset() {
    std::lock_guard lock(ownerLock);
    markers.clear();
    tags.clear();
    session = lastPrune = 0;
}
static bool begin() {
    if (!vice_world::ready()) return false;
    const auto epoch = motion_sample::clockState.epoch;
    if (session != epoch) {
        // The old world's ids may now belong to unrelated entities/blips.
        reset();
        session = epoch;
    }
    return true;
}

static bool sample(const Turn& turn, Tracked& key, Pos* at = nullptr) {
    if (!key.ref.lo || !turn.live()) return false;
    const auto id = motion_sample::identityOf(key.ref);
    if (!id || (key.identity && key.identity != id)) return false;
    U exists{};
    if (!toolkit::call("DOES_ENTITY_EXIST", {key.ref.lo, key.ref.hi}, exists) ||
        motionFxFlag(exists) != 1) return false;
    if (at && !motion_sample::point("GET_ENTITY_COORDS", key.ref, at->x, at->y, at->z)) return false;
    if (!turn.live() || motion_sample::identityOf(key.ref) != id) return false;
    // The observation cache covers only a subset of the world. Do not
    // manufacture a generation or overwrite a plugin's observation.
    if (const auto* seen = motion_sample::find(key.ref); seen && seen->identity == id) {
        if (key.generation && key.generation != seen->generation) return false;
        key.generation = seen->generation;
    }
    key.identity = id;
    return true;
}
static auto tagFor(Ref ref) {
    return std::find_if(tags.begin(), tags.end(),
        [&](const Tag& tag) { return vice_world::same(tag.entity.ref, ref); });
}
static void prune(const Turn& turn) {
    std::erase_if(tags, [&](Tag& tag) { return !sample(turn, tag.entity); });
    lastPrune = GetTickCount64();
}
static std::size_t ownerLength(const char* text) {
    return text ? strnlen_s(text, nameLimit + 1) : 0;
}

static bool supported(std::string_view key) {
    using vice_world::bound;
    if (key == "entityOwnerSet" || key == "entityOwnerGet" || key == "entitiesOwnedBy")
        return bound("DOES_ENTITY_EXIST");
    // Ownership must be checked before every edit, including host cleanup.
    if (!bound("BLIP_ADD_FOR_COORDS") || !bound("DOES_BLIP_EXIST") ||
        !bound("GET_BLIP_COORDS") || !bound("REMOVE_BLIP")) return false;
    if (key == "mapMarkerAddForEntity")
        return bound("GET_ENTITY_COORDS") && bound("DOES_ENTITY_EXIST") && bound("SET_BLIP_COORDS");
    if (key == "mapMarkerMove") return bound("SET_BLIP_COORDS");
    if (key == "mapMarkerName") return bound("_SET_BLIP_LABEL_KEY");
    if (key == "mapMarkerSprite") return bound("SET_BLIP_SPRITE");
    if (key == "mapMarkerColour") return bound("BLIP_ADD_MODIFIER") && bound("BLIP_REMOVE_MODIFIER");
    return key == "mapMarkerAdd" || key == "mapMarkerRemove";
}

static bool samePoint(const Pos& a, const Pos& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

// An id is never authority on its own. Also require this world's record
// and the last location written by this host. On a conflicting observation
// forget the id without writing to or deleting the foreign marker.
static bool current(const Turn& turn, Marker& m) {
    U bits{};
    if (!m.id || !turn.live() || !toolkit::call("DOES_BLIP_EXIST", {m.id}, bits)) return false;
    const int present = motionFxFlag(bits);
    if (!present) m.id = 0;
    if (present != 1 || !turn.live() || !toolkit::call("GET_BLIP_COORDS", {m.id}, bits)) return false;
    const Pos p{shvi_u2f(bits), shvi_u2f(bits >> 32), shvi_u2f(staging.result[1]), 0};
    if (!turn.live() || !vice_world::valid(p)) return false;
    if (!samePoint(p, m.location)) m.id = 0;
    return m.id != 0;
}
static Marker* owned(const Turn& turn, int id, void* module) {
    if (!id || !module) return nullptr;
    for (auto& entry : markers) {
        auto& m = *entry;
        if (m.id == static_cast<std::uint32_t>(id) && m.owner.load() == module &&
            current(turn, m) && m.owner.load() == module) return &m;
    }
    return nullptr;
}
static int create(const Turn& turn, void* module, Pos p, std::uint32_t style, Tracked follow) {
    if (!module || !vice_world::valid(p) || !turn.live()) return 0;
    // Reserve host bookkeeping before creating a marker. No registry mutex
    // is held across a game call, including the follow and cleanup paths.
    auto pending = std::make_unique<Marker>();
    pending->owner.store(module);
    pending->location = p;
    pending->follow = follow;
    auto& m = *pending;
    {
        std::lock_guard lock(ownerLock);
        markers.push_back(std::move(pending));
    }
    U result{};
    if (!m.owner.load() || !toolkit::call("BLIP_ADD_FOR_COORDS",
        {style ? style : 0x85C4987Bu, vice_world::xy(p), shvi_f2u(p.z)}, result)) return 0;
    m.id = static_cast<std::uint32_t>(result);
    if (!m.id) return 0;
    for (auto& other : markers) if (other.get() != &m && other->id == m.id) {
        // Never let a previous record for this id retain ownership.
        other->id = 0;
        m.owner.store(nullptr);
        return 0;
    }
    if (!current(turn, m) || m.owner.load() != module) {
        m.owner.store(nullptr);
        return 0;
    }
    return static_cast<int>(m.id);
}
static bool moveTo(const Turn& turn, Marker& m, const Pos& to) {
    U result{};
    if (!turn.live() || !m.owner.load() || !toolkit::call("SET_BLIP_COORDS",
        {m.id, vice_world::xy(to), shvi_f2u(to.z)}, result) || motionFxFlag(result) != 1) return false;
    m.location = to;
    return turn.live();
}
static bool destroy(const Turn& turn, Marker& m) {
    alignas(16) U slot[2]{m.id, 0};
    U ignored{};
    if (!turn.live() || !toolkit::call("REMOVE_BLIP", {shvi_p2u(slot)}, ignored) ||
        static_cast<std::uint32_t>(slot[0]) != 0) return false;
    m.id = 0;
    return true;
}

static void reap() {
    if (!begin()) return;
    if (tags.empty() && markers.empty()) return;
    Turn turn;
    const bool due = GetTickCount64() - lastPrune >= 1000;
    if (due) prune(turn);
    for (auto& entry : markers) {
        auto& m = *entry;
        if (!m.id || !turn.live()) continue;
        if (!m.owner.load()) {
            if (current(turn, m)) destroy(turn, m);
        } else if (m.follow.ref.lo) {
            Pos p{};
            if (!sample(turn, m.follow, &p)) m.follow = {};
            else if (!samePoint(p, m.location) && current(turn, m)) moveTo(turn, m, p);
        } else if (due) {
            current(turn, m);
        }
    }
    std::lock_guard lock(ownerLock);
    std::erase_if(markers, [](const auto& entry) { return !entry->id; });
}
} // namespace vice_map

static int ViceMapFeature(std::string_view key) {
    if (key == "mapMarkerScale" || key == "mapMarkerInfo") return 0;
    if (key != "entityOwnerSet" && key != "entityOwnerGet" && key != "entitiesOwnedBy" &&
        key != "mapMarkerAdd" && key != "mapMarkerAddForEntity" && key != "mapMarkerMove" &&
        key != "mapMarkerRemove" && key != "mapMarkerName" && key != "mapMarkerSprite" &&
        key != "mapMarkerColour") return -1;
    std::lock_guard lock(serviceMutex);
    return vice_world::published() && HasCapability("entities") && vice_map::supported(key);
}

SHVIX int entityOwnerSet(shvi_entity_ref entity, const char* owner) try {
    using namespace vice_map;
    if (!begin() || ownerLength(owner) > nameLimit) return 0;
    Turn turn;
    auto found = tagFor(entity);
    if (found != tags.end() && !sample(turn, found->entity)) {
        tags.erase(found);
        return 0;
    }
    if (!owner || !*owner) {
        if (found == tags.end()) return 0;
        tags.erase(found);
        return 1;
    }
    if (found != tags.end()) {
        found->owner = owner;
        return 1;
    }
    if (tags.size() >= tagLimit) prune(turn);
    Tracked key{entity};
    if (tags.size() >= tagLimit || !sample(turn, key)) return 0;
    tags.push_back({key, owner});
    return 1;
} catch (...) { return 0; }

SHVIX int entityOwnerGet(shvi_entity_ref entity, char* out, int cap) try {
    using namespace vice_map;
    if (out && cap > 0) *out = 0;
    if (!begin() || cap < 0) return 0;
    Turn turn;
    const auto found = tagFor(entity);
    if (found == tags.end()) return 0;
    if (!sample(turn, found->entity)) {
        tags.erase(found);
        return 0;
    }
    if (out && cap > 0) {
        const auto n = (std::min)(found->owner.size(), static_cast<std::size_t>(cap - 1));
        std::memcpy(out, found->owner.data(), n);
        out[n] = 0;
    }
    return static_cast<int>(found->owner.size());
} catch (...) { return 0; }

SHVIX int entitiesOwnedBy(const char* owner, shvi_entity_ref* out, int cap) try {
    using namespace vice_map;
    if (!begin() || cap < 0 || ownerLength(owner) > nameLimit) return 0;
    Turn turn;
    prune(turn);
    if (!turn.live()) return 0;
    int total{};
    for (const auto& tag : tags) {
        if (owner && *owner && tag.owner != owner) continue;
        if (out && total < cap) out[total] = tag.entity.ref;
        ++total;
    }
    return total;
} catch (...) { return 0; }

SHVIX int mapMarkerAdd(shvi_position_v1 pos, std::uint32_t style) try {
    using namespace vice_map;
    if (!begin() || !toolkit::allowed() || !supported("mapMarkerAdd")) return 0;
    Turn turn;
    return create(turn, canvasOwner(_ReturnAddress()), pos, style, {});
} catch (...) { return 0; }

SHVIX int mapMarkerAddForEntity(shvi_entity_ref entity, std::uint32_t style) try {
    using namespace vice_map;
    if (!begin() || !toolkit::allowed() || !supported("mapMarkerAddForEntity")) return 0;
    Turn turn;
    auto* module = canvasOwner(_ReturnAddress());
    Tracked key{entity};
    Pos at{};
    if (!module || !sample(turn, key, &at)) return 0;
    return create(turn, module, at, style, key);
} catch (...) { return 0; }

SHVIX int mapMarkerMove(int id, shvi_position_v1 pos) try {
    using namespace vice_map;
    if (!begin() || !toolkit::allowed() || !vice_world::valid(pos)) return 0;
    Turn turn;
    auto* m = owned(turn, id, canvasOwner(_ReturnAddress()));
    if (!m || !moveTo(turn, *m, pos)) return 0;
    m->follow = {};
    return 1;
} catch (...) { return 0; }

SHVIX int mapMarkerRemove(int id) try {
    using namespace vice_map;
    if (!begin() || !toolkit::allowed()) return 0;
    Turn turn;
    auto* m = owned(turn, id, canvasOwner(_ReturnAddress()));
    return m && destroy(turn, *m);
} catch (...) { return 0; }

SHVIX int mapMarkerName(int id, std::uint32_t label) try {
    using namespace vice_map;
    if (!begin() || !toolkit::allowed() || !label) return 0;
    Turn turn;
    auto* m = owned(turn, id, canvasOwner(_ReturnAddress()));
    U ignored{};
    return m && toolkit::call("_SET_BLIP_LABEL_KEY", {m->id, label}, ignored) && turn.live();
} catch (...) { return 0; }

SHVIX int mapMarkerSprite(int id, std::uint32_t sprite) try {
    using namespace vice_map;
    if (!begin() || !toolkit::allowed() || !sprite) return 0;
    Turn turn;
    auto* m = owned(turn, id, canvasOwner(_ReturnAddress()));
    U ignored{};
    return m && toolkit::call("SET_BLIP_SPRITE", {m->id, sprite, 1}, ignored) && turn.live();
} catch (...) { return 0; }

SHVIX int mapMarkerColour(int id, std::uint32_t colour) try {
    using namespace vice_map;
    if (!begin() || !toolkit::allowed() || !supported("mapMarkerColour")) return 0;
    Turn turn;
    auto* m = owned(turn, id, canvasOwner(_ReturnAddress()));
    if (!m) return 0;
    if (m->modifier == colour) return 1;
    U result{};
    if (m->modifier) {
        if (!toolkit::call("BLIP_REMOVE_MODIFIER", {m->id, m->modifier}, result) ||
            motionFxFlag(result) != 1) return 0;
        m->modifier = 0;
    }
    if (!colour) return turn.live();
    if (!turn.live() || !m->owner.load() ||
        !toolkit::call("BLIP_ADD_MODIFIER", {m->id, colour}, result) || motionFxFlag(result) != 1) return 0;
    m->modifier = colour;
    return turn.live();
} catch (...) { return 0; }

// The SDK requires the actual drawn scale and actual style/sprite/category.
// The verified native surface does not provide that readback. Do not return
// cached requests as observed values or write directly to the game's pool.
SHVIX int mapMarkerScale(int, float) { return 0; }
SHVIX int mapMarkerInfo(int, shvi_vice_marker_info*) { return 0; }
