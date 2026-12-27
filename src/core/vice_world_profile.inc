    // SPDX-License-Identifier: GPL-3.0-or-later
    // Optional, non-allocating (in the engine) enumeration. Keep WorldGetAll's
    // reserve/allocation semantics untouched for native SHVI callers.
    struct ExistingRef { std::uint64_t lo, hi; };
    virtual bool HasVicePool(unsigned, bool) const noexcept { return false; }
    virtual bool WorldPoolUsage(unsigned, unsigned&, unsigned&) const noexcept { return false; }
    virtual bool ExistingWorldRefs(unsigned, std::vector<ExistingRef>&) const { return false; }
