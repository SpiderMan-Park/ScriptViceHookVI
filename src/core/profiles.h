#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace shvi::profiles {
struct Profile {
    const char* id;
    const char* version;
    std::uint32_t build, bytes, machine, catalogResource, nativeCount;
};
// Only accept compiled profiles. A title update needs its own verified
// executable identity, matching catalog and implementation of GameProfile.
inline constexpr Profile scarlett{"scarlett-1.0.2.1", "1.0.2.1", 1794606036u,
                                 184995840u, 0x8664u, 102u, 6829u};
inline constexpr std::array supported{scarlett};

inline const Profile* Match(std::uint32_t build, std::size_t bytes, std::uint32_t machine,
                            std::span<const Profile> available = supported) noexcept {
    const Profile* match = nullptr;
    for (const auto& p : available) {
        if (p.build != build || p.bytes != bytes || p.machine != machine) continue;
        if (match) return nullptr;
        match = &p;
    }
    return match;
}
} // namespace shvi::profiles
