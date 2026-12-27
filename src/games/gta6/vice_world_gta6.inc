    // SPDX-License-Identifier: GPL-3.0-or-later
    // Only the three pools discovered by the existing VI profile. This build
    // supplies no independently verified script pickup pool.
    std::uintptr_t VicePool(unsigned kind) const noexcept {
        if (build_ != 1794606036u) return 0;
        switch (kind) {
        case 0: return poolPeds_;
        case 1: return poolVehicles_;
        case 2: return poolObjects_;
        default: return 0;
        }
    }
    bool HasVicePool(unsigned kind, bool refs) const noexcept override {
        return VicePool(kind) != 0 && (!refs || (entityMakeRef_ && entityResolve_));
    }
    bool WorldPoolUsage(unsigned kind, unsigned& used, unsigned& capacity) const noexcept override {
        const auto global = VicePool(kind);
        if (!global) return false;
        const auto h = SehRefPool(global);
        if (!h.ok || h.capacity > gta6::ecs::kNoIndex) return false;
        used = h.used;
        capacity = h.capacity;
        return true;
    }
    bool ExistingWorldRefs(unsigned kind, std::vector<ExistingRef>& out) const override {
        unsigned used{}, capacity{};
        if (!HasVicePool(kind, true) || !WorldPoolUsage(kind, used, capacity)) return false;
        std::vector<std::uintptr_t> objects(used);
        bool ok{};
        const auto count = SehLiveItems(VicePool(kind), objects.data(), objects.size(), &ok);
        if (!ok || count != used) return false;
        std::vector<ExistingRef> refs;
        refs.reserve(count);
        for (const auto obj : objects) {
            alignas(16) std::uint64_t ref[2]{};
            // Mode zero only looks up a pre-existing handle. Do not switch
            // to mode two on a miss, even if the reference pool has space.
            if (!obj || !SehMakeRef(entityMakeRef_, obj, ref, 0)) return false;
            if (!ref[0] && !ref[1]) continue;
            if (!ref[0] || SehResolve(entityResolve_, ref) != reinterpret_cast<void*>(obj)) return false;
            refs.push_back({ref[0], ref[1]});
        }
        unsigned endUsed{}, endCapacity{};
        if (!WorldPoolUsage(kind, endUsed, endCapacity) || used != endUsed || capacity != endCapacity)
            return false;
        out.swap(refs);
        return true;
    }
