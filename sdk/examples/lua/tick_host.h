#pragma once
// Shared by the two ASI examples. Hosts may only provide the ABI 1.1 prefix.
#include <windows.h>
#include <shvi/shvi.h>
#include <shvi/services.h>
#include <array>
#include <cstring>

namespace bridge {
inline constexpr int maxScripts = 16;
inline constexpr int maxDelay = 36000;
inline constexpr int maxLog = 1024;
inline constexpr int maxNotice = 256;
inline constexpr int maxDuration = 10000;

inline bool validText(const char* text, size_t length, int limit) {
    return text && length && length <= static_cast<size_t>(limit) &&
           !std::memchr(text, 0, length) &&
           MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text,
                               static_cast<int>(length), nullptr, 0) > 0;
}

// At most one host query per pool per active tick, even with many scripts.
// Nothing is queried until a script asks. No entity references leave the host.
struct TickHost {
    const shvi_api* api{};
    bool presentation{};
    std::array<int, 3> counts{};
    std::array<bool, 3> known{};

    void bind(const shvi_api* host) {
        api = host;
        presentation = host->abi_minor >= 11 && SHVI_API_HAS(host, notify) && host->notify;
        const auto* service = static_cast<const shvi_runtime_v1*>(
            shvi_find_service(SHVI_RUNTIME_SERVICE, SHVI_RUNTIME_ABI_MAJOR));
        if (service && (service->abi_major != SHVI_RUNTIME_ABI_MAJOR ||
                        service->size < sizeof(*service) || !service->has || !service->has("present")))
            presentation = false;
    }
    void begin() { known.fill(false); }
    int count(unsigned kind) {
        if (kind >= counts.size() || api->abi_minor < 2 || !SHVI_API_HAS(api, world_get_all) ||
            !api->world_get_all || api->is_blocked()) return -1;
        if (!known[kind]) {
            counts[kind] = api->world_get_all(kind, nullptr, 0);
            known[kind] = true;
        }
        return counts[kind];
    }
    bool notify(const char* utf8, size_t length, int duration) {
        if (!presentation || api->is_blocked() || duration <= 0 || duration > maxDuration ||
            !validText(utf8, length, maxNotice)) return false;
        char message[maxNotice + 1]{};
        std::memcpy(message, utf8, length);
        return api->notify(message, duration) == SHVI_OK;
    }
};
} // namespace bridge
