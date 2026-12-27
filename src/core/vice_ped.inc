// SPDX-License-Identifier: GPL-3.0-or-later
// ViceHook 0.35 SDK main.h:1122-1127. The modifier is global until an
// explicit clear. It is separate from the unsupported per-variable overrides.
namespace vice_timecycle {
constexpr char transition[] = "SET_TRANSITION_TIMECYCLE_MODIFIER";
constexpr char strengthKey[] = "SET_TIMECYCLE_MODIFIER_STRENGTH";
constexpr char current[] = "GET_TIMECYCLE_MODIFIER_INDEX";
constexpr char clearKey[] = "CLEAR_TIMECYCLE_MODIFIER";
using U = std::uint64_t;

// Serialized script turns only. A later set/clear while a fiber sleeps must
// not let the waiting setter claim the other request's nonnegative index.
static U revision{};
static bool supported(bool set) {
    return vice_world::bound(clearKey) && vice_world::bound(strengthKey) &&
           (!set || (vice_world::bound(transition) && vice_world::bound(current)));
}

static bool apply(std::uint32_t modifier, float strength) {
    if (!std::isfinite(strength) || !vice_world::ready() || !supported(true)) return false;
    U epoch{}, ticket{}, result{};
    {
        vice_world::Turn turn;
        epoch = turn.epoch;
        if (!turn.live() || !toolkit::call(transition, {modifier, shvi_f2u(0.f)}, result)) return false;
        ticket = ++revision;
        if (!turn.live() || !toolkit::call(strengthKey, {shvi_f2u(strength)}, result) || !turn.live())
            return false;
    }
    // A non-yielding tick can confirm submission only. The normal native
    // context guard above still refuses calls on a background thread.
    if (!FiberScheduler::InScript() || guestNoYield) return true;
    auto* const owner = FiberScheduler::Owner();
    for (int frame = 0; frame < 10; ++frame) {
        // Never carry the native staging backup, read flag or a lock over a yield.
        if (!WaitInScript(0) || !vice_world::ready() || !FiberScheduler::InScript() ||
            FiberScheduler::Owner() != owner || guestNoYield || ticket != revision) return false;
        vice_world::Turn turn;
        if (turn.epoch != epoch || !turn.live() || !toolkit::call(current, {}, result) || !turn.live())
            return false;
        if (static_cast<std::int32_t>(result) >= 0) return true;
    }
    return false;
}

static bool clear() {
    if (!vice_world::ready() || !supported(false)) return false;
    vice_world::Turn turn;
    U result{};
    if (!turn.live() || !toolkit::call(clearKey, {}, result)) return false;
    ++revision;
    return turn.live() && toolkit::call(strengthKey, {shvi_f2u(1.f)}, result) && turn.live();
}
} // namespace vice_timecycle

static int VicePedFeature(std::string_view key) try {
    if (key != "timecycleSet" && key != "timecycleClear") return -1;
    std::lock_guard lock(serviceMutex);
    return vice_world::published() && vice_timecycle::supported(key == "timecycleSet");
} catch (...) { return 0; }

SHVIX BOOL timecycleSet(std::uint32_t modifier, float strength) try {
    return vice_timecycle::apply(modifier, strength) ? TRUE : FALSE;
} catch (...) { return FALSE; }

SHVIX void timecycleClear() try {
    (void)vice_timecycle::clear();
} catch (...) {}
