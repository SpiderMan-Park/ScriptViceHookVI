// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace shvi::frame_admission {
// A frame number is only meaningful inside its live world. Worker identity
// is deliberately absent: the game's script jobs migrate between workers.
struct Stamp {
    std::uint64_t epoch{};
    std::uint32_t frame{}, focus{};
};

class Gate {
public:
    // Keep the last published drawing and input mask on short repeats. If
    // the engine clock stops, let UI, expiring leases and waiting fibers run
    // a maintenance turn well before the 500 ms input-mask timeout.
    static constexpr std::uint64_t refreshUs = 50000;
    constexpr bool skip(Stamp s, std::uint64_t now, bool required) const noexcept {
        return !required && s.epoch && s.epoch == last_.epoch && s.frame == last_.frame &&
               s.focus == last_.focus && now >= delivered_ && now - delivered_ < refreshUs;
    }
    constexpr void complete(Stamp s, std::uint64_t now) noexcept {
        last_ = s;
        delivered_ = now;
    }
    constexpr void reset() noexcept { *this = {}; }
private:
    Stamp last_{};
    std::uint64_t delivered_{};
};

// The 15 ms gate still drives startup, fallback, and stopped-frame service.
// Between turns, allow only a bounded *read* of the engine clock. A normal
// turn late in an old frame must not exclude the beginning of the next one.
class Probes {
public:
    constexpr bool due(std::uint64_t now) const noexcept { return armed_ && now >= next_; }
    constexpr void advance(std::uint64_t now) noexcept { arm(now, 4000); }
    constexpr void repeat(std::uint64_t now, bool regular) noexcept {
        // A recheck that also found the old frame gets one close follow-up.
        if (regular) { arm(now, 500); close_ = true; }
        else if (close_) arm(now, 1000);
        else arm(now, 4000);
    }
    constexpr void reset() noexcept { *this = {}; }
private:
    constexpr void arm(std::uint64_t now, std::uint64_t delay) noexcept {
        next_ = now + delay;
        armed_ = true;
        close_ = false;
    }
    std::uint64_t next_{};
    bool armed_{}, close_{};
};

// Borrowed only inside the profile's serialized call into OnTick. No native
// or plugin dispatch is possible from the clock policy itself.
struct Turn {
    void (*prepare)(){};
    bool required{}, skipped{}, dispatched{};
};
inline thread_local Turn current{};
} // namespace shvi::frame_admission
