// GENERIC (Windows). Keeps keyboard and pad input from the game while a plugin asks (ABI 1.11
// input_block), e.g. while its menu is open.
//
// The game reads input through the host in this process: a host such as VIctory or larp polls
// GetAsyncKeyState for the keyboard and XInputGetState for Xbox pads, and turns that into the
// title's pad and keyboard. Hooks there answer "not pressed" (every key; the pad's d-pad, A and B)
// while a block is on. Window messages are untouched, so the core's keyboard callbacks (a WndProc
// subclass) still see every key; the core reads input no other way.
//
// Per tick: plugins Request() during the tick, the core Publish()es the flags at its end. A block
// lapses kLapseMs after the last Publish, so a game that stops ticking (pause, loading, a hang)
// never strands the player.
#pragma once
#include <atomic>
#include <bit>
#include <cstdint>

namespace shvi::input {

constexpr std::uint32_t kBlockKeyboard = 0x1;  // SHVI_INPUT_BLOCK_KEYBOARD
constexpr std::uint32_t kBlockPadNav = 0x2;    // SHVI_INPUT_BLOCK_PAD_NAV
constexpr std::uint32_t kBlockAll = kBlockKeyboard | kBlockPadNav;

// The block itself, without hooks or clock (tests drive it with their own times).
class BlockState {
public:
    static constexpr std::uint64_t kLapseMs = 500;

    // Game thread, during a tick.
    bool RequestKey(int vk) {
        if (vk<1 || vk>255) return false;
        keys_[vk/64] |= std::uint64_t{1} << (vk%64);
        return true;
    }
    void Request(std::uint32_t flags) { next_ |= flags & kBlockAll; }
    void RequestPad(std::uint32_t mask) noexcept { padPending_=mask; }
    std::uint32_t MaskedPad(std::uint64_t now, bool* live=nullptr) const noexcept {
        const auto p=padPublished_.load(std::memory_order_acquire);
        const bool active=p!=0 && now-(p>>20)<kLapseMs;
        if(live)*live=active;
        return active?static_cast<std::uint32_t>(p&0xfffffu):0;
    }
    // Game thread, at the end of a tick: what was asked this tick holds until the next one.
    void Publish(std::uint64_t nowMs) {
        for (int i=0;i<4;++i) {
            active_[i].store(keys_[i],std::memory_order_relaxed);
            keys_[i]=0;
        }
        padPublished_.store((nowMs<<20)|(padPending_&0xfffffu),std::memory_order_release);
        padPending_=0;
        published_.store((nowMs << 8) | next_, std::memory_order_release);
        next_ = 0;
    }
    // Gate closed or guard latched: nothing blocked from now on.
    void Clear() {
        next_ = 0;
        for (int i=0;i<4;++i) {
            keys_[i]=0;
            active_[i].store(0,std::memory_order_relaxed);
        }
        padPending_=0;
        padPublished_.store(0, std::memory_order_release);
        published_.store(0, std::memory_order_relaxed);
    }
    // Any thread (the hooks). One atomic word holds both flags and time, so they always match.
    bool Blocks(std::uint32_t flag, std::uint64_t nowMs) const {
        std::uint64_t p = published_.load(std::memory_order_relaxed);
        return (p & flag) != 0 && nowMs - (p >> 8) < kLapseMs;  // a time ahead of now wraps: not blocked
    }
    bool BlocksKey(int vk, std::uint64_t nowMs) const {
        if(vk<1 || vk>255)return false;
        auto p=published_.load(std::memory_order_acquire);
        if(nowMs-(p>>8)>=kLapseMs)return false;
        return (p&kBlockKeyboard)!=0 ||
               (active_[vk/64].load(std::memory_order_relaxed)&(std::uint64_t{1}<<(vk%64)))!=0;
    }
    std::uint32_t Pending() const { return next_; }
    // Read only on the publishing script thread, before Publish clears the
    // frame's requests. The host handles its own key and pad release latches.
    template<class Send> void ForEachPendingKey(Send send) const {
        for(int i=0;i<4;++i)
            for(auto remaining=keys_[i];remaining;remaining&=remaining-1)
                send(i*64+std::countr_zero(remaining));
    }

private:
    std::uint32_t padPending_{};
    std::atomic<std::uint64_t> padPublished_{};
    std::uint64_t keys_[4]{};
    std::atomic<std::uint64_t> active_[4]{};
    std::uint32_t next_ = 0;                 // asked during the current tick
    std::atomic<std::uint64_t> published_{0};  // (tick time ms << 8) | flags
};

// The process-wide block the hooks read.
BlockState& State();
using HostKey=bool(*)(int);
void ExternalReader(HostKey read);
std::uint32_t PollPad(std::uint32_t index, void* state);

// Hooks GetAsyncKeyState (user32) and XInputGetState (xinput1_4 from System32, and xinput1_3 /
// xinput9_1_0 when loaded). Returns the flags that can be blocked (0: none). Logs what it hooked.
std::uint32_t Install();
// What Install could hook.
std::uint32_t Supported();
// Caller must check the foreground game window before and after reading.
bool PhysicalKeyDown(int vk);

}  // namespace shvi::input
