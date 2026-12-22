// SPDX-License-Identifier: GPL-3.0-or-later
// Derived from Chiev VI 0.7.6, Copyright (C) 2026 the Chiev VI contributors.
// Offline story APIs for build 1794606036. See third_party/story/NOTICE.txt.
// Z-ROX / KLVS via Chiev VI. Optional opening-speed control and skippable scenes.
namespace story_scene {
bool SehBytesMatch(std::uintptr_t at, const std::uint8_t* sig, std::size_t n) {
    __try {
        return std::memcmp(reinterpret_cast<const void*>(at), sig, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

std::uintptr_t Site(const pe::Region& image, std::uint32_t rva, const std::uint8_t* sig, std::size_t n) {
    const std::uintptr_t at = image.begin + rva;
    if (image.Contains(at, n) && SehBytesMatch(at, sig, n)) return at;
    return 0;
}
namespace weapons {
struct SiteSig {
    std::uint32_t rva;
    std::uint8_t sig[24];
    std::size_t n;
};
// Z-ROX engine::plausible.
bool Plausible(std::uintptr_t p) { return p >= 0x10000 && p < 0x7FFFFFFF0000ull && (p & 7) == 0; }
template <class T>
T Rd(std::uintptr_t at) {
    T v;
    std::memcpy(&v, reinterpret_cast<const void*>(at), sizeof(T));
    return v;
}
template <class Fn>
bool At(const pe::Region& image, const SiteSig& s, Fn*& fn) {
    const std::uintptr_t at = Site(image, s.rva, s.sig, s.n);
    fn = at ? reinterpret_cast<Fn*>(at) : nullptr;
    return at != 0;
}
bool Global(const pe::Region& image, const SiteSig& s, std::size_t movAt, std::uintptr_t* global) {
    const std::uintptr_t at = Site(image, s.rva, s.sig, s.n);
    if (!at) return false;
    std::int32_t disp = 0;
    std::memcpy(&disp, reinterpret_cast<const void*>(at + movAt + 3), sizeof(disp));
    const std::uintptr_t g = at + movAt + 7 + static_cast<std::intptr_t>(disp);
    if (!image.Contains(g, sizeof(std::uintptr_t))) return false;
    *global = g;
    return true;
}
}
namespace scenes {
using weapons::SiteSig;
constexpr SiteSig kManagerRead{0x03156012, {0x48, 0x8B, 0x0D, 0xAF, 0x6A, 0x89, 0x07}, 7};      // ANIM_SCENE_MANAGER_READ
constexpr SiteSig kManagerLockRead{0x03156001, {0x48, 0x8D, 0x15, 0x10, 0xD0, 0xEA, 0x04}, 7};  // ANIM_SCENE_MANAGER_LOCK_READ
constexpr SiteSig kReadLockEnter{0x00347FD0, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48,
                                              0x83, 0xEC, 0x30, 0x48, 0x89, 0x11, 0x48, 0x89, 0xD7, 0x48, 0x89, 0xCE}, 24};
constexpr SiteSig kReadLockLeave{0x002C59F0, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28,
                                              0x48, 0x8B, 0x79, 0x18, 0x65, 0x48, 0x8B, 0x04, 0x25, 0x58, 0x00, 0x00}, 24};
constexpr SiteSig kCanSkip{0x03160340, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x83, 0x79, 0x08, 0x00, 0x74,
                                        0x5E, 0x8B, 0x51, 0x08, 0x48, 0x8D, 0x74, 0x24, 0x28, 0x41, 0xB0, 0x01}, 24};
constexpr SiteSig kSkip{0x031602A0, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x08, 0x00, 0x0F, 0x84,
                                     0x86, 0x00, 0x00, 0x00, 0x8B, 0x51, 0x08, 0x48, 0x8D, 0x74, 0x24, 0x20}, 24};
constexpr SiteSig kOpeningRead1{0x02348F72, {0x80, 0x3D, 0xBF, 0x32, 0x1B, 0x05, 0x01, 0x75, 0x16, 0xF6, 0x46, 0x7C, 0x01, 0x74, 0x10}, 15};
constexpr SiteSig kOpeningRead2{0x02348FD2, {0x80, 0x3D, 0x5F, 0x32, 0x1B, 0x05, 0x01, 0x75, 0x16, 0xF6, 0x46, 0x7C, 0x01, 0x74, 0x10}, 15};
// anim_scene offsets.
constexpr std::size_t kMgrGroupCount = 0x08, kMgrGroups = 0x10, kMgrGroupSize = 272;
constexpr std::size_t kDefinition = 0x08, kState = 0x43C, kFlags496 = 0x496, kDefFlags = 0x158;
constexpr std::uint8_t kWasSkipped = 0x40, kDefSkippable = 4, kDefCutscene = 0x40;
constexpr std::uint32_t kStateStarting = 6, kStatePlaying = 8;

struct Fns {
    std::uintptr_t manager = 0;  // global holding the anim scene manager
    std::uintptr_t lock = 0;     // its reader lock
    std::uintptr_t opening = 0;  // the skip-to-opening byte
    void (*readLockEnter)(std::uintptr_t*, std::uintptr_t) = nullptr;
    void (*readLockLeave)(std::uintptr_t) = nullptr;
    std::uint8_t (*canSkip)(const std::uint32_t*) = nullptr;
    void (*skip)(const std::uint32_t*) = nullptr;
};
Fns g_fn;

constexpr int kMaxScenes = 64;
struct Scene {
    std::uint32_t id, state;
    std::uint8_t defFlags, flags;
};
bool IsCutscene(const Scene& s) {  // engine::is_cutscene
    return (s.defFlags & (kDefCutscene | kDefSkippable)) != 0 && s.state >= kStateStarting && s.state <= kStatePlaying;
}

int SehWalk(std::uintptr_t mgr, Scene* out) {
    __try {
        const std::uint32_t groups = weapons::Rd<std::uint32_t>(mgr + kMgrGroupCount);
        const auto base = weapons::Rd<std::uintptr_t>(mgr + kMgrGroups);
        if (!groups) return 0;
        if (!weapons::Plausible(base) || groups > 64) return -1;
        int n = 0;
        for (std::uint32_t gi = 0; gi < groups; ++gi) {
            const std::uintptr_t grp = base + kMgrGroupSize * gi;
            for (std::uintptr_t j = 0; j < 16; ++j) {
                if (weapons::Rd<std::uint8_t>(grp + j) >= 0x80) continue;
                if (n == kMaxScenes) return -1;
                const std::uintptr_t e = grp + 16 + 16 * j;
                const auto scene = weapons::Rd<std::uintptr_t>(e + 8);
                if (!weapons::Plausible(scene)) return -1;
                const auto def = weapons::Rd<std::uintptr_t>(scene + kDefinition);
                out[n].id = weapons::Rd<std::uint32_t>(e);
                out[n].state = weapons::Rd<std::uint32_t>(scene + kState);
                out[n].flags = weapons::Rd<std::uint8_t>(scene + kFlags496);
                out[n].defFlags = weapons::Plausible(def) ? weapons::Rd<std::uint8_t>(def + kDefFlags) : 0;
                ++n;
            }
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
bool SehEnter(std::uintptr_t* guard) {
    __try {
        g_fn.readLockEnter(guard, g_fn.lock);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SehLeave() {
    __try {
        g_fn.readLockLeave(g_fn.lock);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// engine::read_scenes: the scene map is read under the manager's reader lock, which is always left again.
int ReadScenes(Scene* out) {
    if (!g_fn.manager || !g_fn.lock || !g_fn.readLockEnter || !g_fn.readLockLeave) return -1;
    std::uintptr_t guard = 0;
    if (!SehEnter(&guard)) return -1;
    int n = -1;
    __try {
        const auto mgr = weapons::Rd<std::uintptr_t>(g_fn.manager);
        if (weapons::Plausible(mgr)) n = SehWalk(mgr, out);
    } __except (EXCEPTION_EXECUTE_HANDLER) { n = -1; }
    return SehLeave() ? n : -1;
}
int SehSkipOne(std::uint32_t id) {  // the game's can-skip and skip script commands (they lock by themselves)
    __try {
        const std::uint32_t ref[4] = {0, 0, id, 0};  // a script scene reference: the id at +8
        if (!g_fn.canSkip(ref)) return 0;
        g_fn.skip(ref);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// int VI_CUTSCENES_PLAYING(): how many cutscenes are starting or playing (-1 when unreadable).
std::int32_t Playing() {
    Scene s[kMaxScenes];
    const int n = ReadScenes(s);
    if (n < 0) return -1;
    int k = 0;
    for (int i = 0; i < n; ++i) k += IsCutscene(s[i]) ? 1 : 0;
    return k;
}
// int VI_SKIP_CUTSCENES(): engine::skip_cutscenes(false): every cutscene the game lets the player skip now
// is skipped the way holding the skip button does. Returns how many were skipped.
std::int32_t SkipAll() {
    Scene s[kMaxScenes];
    const int n = ReadScenes(s);
    if (n < 0) return -1;
    int k = 0;
    for (int i = 0; i < n; ++i) {
        if (!IsCutscene(s[i]) || (s[i].flags & kWasSkipped)) continue;
        const int sent = SehSkipOne(s[i].id);
        if (sent < 0) return -1;
        k += sent;
    }
    if (k) SHVI_LOG("gta6: skipped %d cutscene(s) (Z-ROX)", k);
    return k;
}
// `cmp byte [rip+X], 1` at the site: X.
std::int32_t SehOpening(std::int32_t set) {
    __try {
        auto* b = reinterpret_cast<volatile std::uint8_t*>(g_fn.opening);
        if (set >= 0) *b = set ? 1 : 0;
        return *b ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
std::int32_t Opening(std::int32_t set) { return SehOpening(set); }

bool CmpByteGlobal(const pe::Region& image, const SiteSig& s, std::uintptr_t* global) {
    const std::uintptr_t at = Site(image, s.rva, s.sig, s.n);
    if (!at) return false;
    std::int32_t disp = 0;
    std::memcpy(&disp, reinterpret_cast<const void*>(at + 2), sizeof(disp));
    const std::uintptr_t g = at + 7 + static_cast<std::intptr_t>(disp);
    if (!image.Contains(g, 1)) return false;
    *global = g;
    return true;
}


bool InstallScenes(const pe::Region& image) {
    g_fn={};
    Fns f;
    std::uintptr_t opening2 = 0;
    int missing = 0;
    missing += !weapons::Global(image, kManagerRead, 0, &f.manager);
    missing += !weapons::Global(image, kManagerLockRead, 0, &f.lock);
    missing += !weapons::At(image, kReadLockEnter, f.readLockEnter);
    missing += !weapons::At(image, kReadLockLeave, f.readLockLeave);
    missing += !weapons::At(image, kCanSkip, f.canSkip);
    missing += !weapons::At(image, kSkip, f.skip);
    missing += !CmpByteGlobal(image, kOpeningRead1, &f.opening);
    missing += !CmpByteGlobal(image, kOpeningRead2, &opening2);

    if (missing || f.opening != opening2) return false;
    g_fn=f;
    return true;
}
}
}
