// In-process log history for VISE 1.7. No file reads, plugin state or VISE SDK dependency.
#pragma once
#include "log.h"

#include <cstring>
#include <memory>
#include <mutex>
#include <new>

namespace shvi::log::history {
inline constexpr std::size_t kLines = 512;
inline constexpr std::size_t kBytes = 2048;
inline constexpr std::uint32_t kInfo = 2, kWarn = 3;

struct Text {
    char bytes[kBytes + 1];
    std::size_t size;
};

// Cut only between code points. Replace invalid bytes (including embedded NUL)
// and drop a partial character at the end of the bounded printf buffer.
inline void normalize(Text& out, const char* data, std::size_t size) noexcept {
    const auto* src = reinterpret_cast<const unsigned char*>(data);
    std::size_t n = 0;
    while (size && n < kBytes) {
        const unsigned c = *src;
        if (c && c < 0x80) {
            out.bytes[n++] = static_cast<char>(c);
            ++src;
            --size;
            continue;
        }
        const unsigned width = c < 0xc2 ? 0 : c <= 0xdf ? 2 : c <= 0xef ? 3 : c <= 0xf4 ? 4 : 0;
        bool valid = width != 0;
        for (unsigned j = 1; j < width && j < size; ++j)
            valid &= (src[j] & 0xc0) == 0x80;
        if (valid && size >= 2) {
            valid = !(c == 0xe0 && src[1] < 0xa0) && !(c == 0xed && src[1] > 0x9f) &&
                    !(c == 0xf0 && src[1] < 0x90) && !(c == 0xf4 && src[1] > 0x8f);
        }
        if (!valid) {
            if (kBytes - n < 3) break;
            std::memcpy(out.bytes + n, "\xef\xbf\xbd", 3);
            n += 3;
            ++src;
            --size;
            continue;
        }
        if (size < width || kBytes - n < width) break;
        std::memcpy(out.bytes + n, src, width);
        n += width;
        src += width;
        size -= width;
    }
    out.bytes[n] = '\0';
    out.size = n;
}

class Ring {
    struct Entry {
        std::uint32_t level;
        std::uint32_t size;
        char bytes[kBytes];
    };
    Entry entries_[kLines]{};
    std::uint64_t newest_{};
    std::mutex mutex_;

    std::size_t pending(std::uint64_t after) const noexcept {
        if (after >= newest_) return 0;
        const auto delta = newest_ - after;
        return delta < kLines ? static_cast<std::size_t>(delta) : kLines;
    }
public:
    // No allocation, time formatting or I/O while holding the history lock.
    void append(std::uint32_t level, const Text& text) noexcept {
        std::lock_guard lock(mutex_);
        if (newest_ == UINT64_MAX) return;  // never reissue an old cursor
        auto& to = entries_[newest_++ % kLines];
        to.level = level;
        to.size = static_cast<std::uint32_t>(text.size);
        std::memcpy(to.bytes, text.bytes, text.size);
    }

    bool read(std::uint64_t after, HistorySink fn, void* user, std::uint64_t* last) noexcept {
        if (!last) return false;
        *last = after;
        if (!fn) return false;
        // Most polling calls see zero or one new line. Larger snapshots live
        // on the reader's heap so a nested read cannot exhaust a script stack.
        Entry one;
        std::unique_ptr<Entry[]> storage;
        Entry* snapshot = &one;
        std::unique_lock lock(mutex_);
        auto count = pending(after);
        if (!count) return true;
        std::size_t capacity = 1;
        while (count > capacity) {
            lock.unlock();
            // Allocate and touch pages off-lock. A writer racing a small
            // allocation can trigger at most one retry at the fixed maximum.
            capacity = capacity == 1 && count < kLines / 2 ? count * 2 : kLines;
            storage.reset(new (std::nothrow) Entry[capacity]{});
            if (!storage) return false;
            snapshot = storage.get();
            lock.lock();
            count = pending(after);
        }
        const auto begin = newest_ - count;
        for (std::size_t i = 0; i < count; ++i) {
            const auto& from = entries_[(begin + i) % kLines];
            snapshot[i].level = from.level;
            snapshot[i].size = from.size;
            std::memcpy(snapshot[i].bytes, from.bytes, from.size);
        }
        lock.unlock();

        try {
            for (std::size_t i = 0; i < count; ++i) {
                const auto& e = snapshot[i];
                const auto seq = begin + i + 1;
                if (!fn(user, seq, e.level, e.bytes, e.size)) return false;
                *last = seq;
            }
        } catch (...) { return false; }
        return true;
    }
};
}  // namespace shvi::log::history
