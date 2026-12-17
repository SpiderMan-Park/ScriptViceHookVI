// Test replacement for the editor core. It requires the private test host.
#include <vise.h>
#include <windows.h>
#include <cstdint>
#include <cmath>

namespace {
using Event = int (*)(const char*, const wchar_t*, std::uint64_t);
Event record{};
const vise_host_api_v1* checked{};
const vise_host_api_v1* host{};
std::uint64_t timer{};

bool has(const vise_host_api_v1* h, vise_str_view_t name) {
    int32_t enabled = 0;
    return h->query_capability(h->ctx, name, &enabled) == VISE_OK && enabled;
}
} // namespace

extern "C" __declspec(dllexport) int core_host_check(const vise_host_api_v1* candidate) {
    record = reinterpret_cast<Event>(GetProcAddress(GetModuleHandleW(nullptr), "shvi_duet_test_event"));
    if (!record || !candidate || !vise_host_compatible(candidate) ||
        !candidate->query_capability || !candidate->invoke_native ||
        !candidate->register_tick || !candidate->unregister_tick ||
        !candidate->resolve_native_name || !has(candidate, {"script_tick", 11}) ||
        !has(candidate, {"natives", 7})) return VISE_ERR_NOT_SUPPORTED;
    if (candidate->resolve_native_name(candidate->ctx, {"GET_GAME_TIMER", 14}, &timer) != VISE_OK ||
        timer != 0x582C0998B0981713ull) return VISE_ERR_NOT_FOUND;
    checked = candidate;
    return record("check", nullptr, 0);
}

extern "C" __declspec(dllexport) int core_init(const vise_host_api_v1* candidate, const wchar_t* dir) {
    if (!record || !dir || !candidate || candidate != checked || host) return VISE_ERR_INVALID_ARG;
    host = candidate;
    return record("init", dir, 0);
}

extern "C" __declspec(dllexport) void core_tick(double dt) {
    if (!host || !record) return;
    vise_native_ctx_v1 packet{};
    packet.size = sizeof(packet);
    if (!std::isfinite(dt) || dt < 0 ||
        host->invoke_native(host->ctx, timer, &packet) != VISE_OK ||
        !packet.return_count || packet.return_count > VISE_NATIVE_MAX_RETURNS) {
        record("error", nullptr, 0);
        return;
    }
    record("tick", nullptr, packet.returns[0]);
}

extern "C" __declspec(dllexport) void core_shutdown() {
    if (record) record("shutdown", nullptr, 0);
    host = checked = nullptr;
    record = nullptr;
    timer = 0;
}
