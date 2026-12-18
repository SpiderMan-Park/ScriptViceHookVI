// Optional, read-only story-mode diagnostic. The host serializes ticks and fibers.
#include <shvi/shvi.h>
#include <shvi/services.h>
#include <cstdio>
#include <cstring>

namespace {
constexpr uint32_t targetBuild = 1794606036;
constexpr uint32_t targetTicks = 120;

struct Probe {
    const shvi_api* api;
    const shvi_runtime_v1* runtime;
    shvi_session_v1 first;
    uint32_t ticks, initialTime, lastTime;
    bool resumed, finished;
};
Probe probe{};

void Finish(const char* result, const char* reason) {
    if (probe.finished) return;
    probe.finished = true;
    const auto& first = probe.first;
    char message[384]{};
    std::snprintf(message, sizeof message,
        "SessionProbe %s host=%s profile=%s build=%u runtime=%s abi=%u.%u ticks=%u resumed=%u "
        "timer=%u..%u reason=%s",
        result, first.host, first.profile, first.build, first.runtime,
        unsigned(probe.api->abi_major), unsigned(probe.api->abi_minor),
        probe.ticks, unsigned(probe.resumed), probe.initialTime, probe.lastTime, reason);
    probe.api->log(message);
}

void Script(void*) {
    if (probe.finished) return;
    if (probe.ticks != 1) return Finish("FAIL", "script-order");
    probe.api->script_wait(0);
    if (probe.finished) return;
    if (probe.ticks != 2) return Finish("FAIL", "script-resume");
    probe.resumed = true;
}

uint32_t ReadTimer() {
    const auto hash = shvi_engine_hash("GET_GAME_TIMER");
    if (probe.api->native_exists(hash) != 1) return 0;
    probe.api->native_init(hash);
    const auto* value = probe.api->native_call();
    return value ? static_cast<uint32_t>(*value) : 0;
}

void Tick(void*) {
    if (probe.finished) return;
    shvi_session_v1 current{};
    if (probe.api->is_blocked() || probe.runtime->session(&current) != SHVI_OK ||
        current.size < sizeof current || current.state != SHVI_SESSION_ACTIVE)
        return Finish("FAIL", "inactive-session");
    if (current.build != targetBuild || current.build != probe.api->game_build() ||
        std::strncmp(current.profile, "scarlett-1.0.2.1", sizeof current.profile) ||
        !current.host[0] || !std::memchr(current.host, 0, sizeof current.host) ||
        !current.runtime[0] || !std::memchr(current.runtime, 0, sizeof current.runtime) ||
        !current.accepted || !current.natives)
        return Finish("FAIL", "session-metadata");

    if (probe.ticks == 0) {
        probe.first = current;
        char capability[sizeof current.host + 5]{};
        std::snprintf(capability, sizeof capability, "host.%s", current.host);
        if (!current.ticks || !probe.runtime->has(capability))
            return Finish("FAIL", "host-mismatch");
    }
    if (current.ticks != probe.first.ticks + probe.ticks ||
        std::strcmp(current.host, probe.first.host) || std::strcmp(current.runtime, probe.first.runtime))
        return Finish("FAIL", "session-discontinuity");

    if (++probe.ticks == 1) probe.initialTime = ReadTimer();
    if (probe.ticks != targetTicks) return;
    if (!probe.resumed) return Finish("FAIL", "script-missing");
    probe.lastTime = ReadTimer();
    // Failed native calls can return zero. A paused clock is inconclusive too.
    const auto delta = probe.lastTime - probe.initialTime;
    if (!probe.initialTime || !probe.lastTime || !delta || delta >= 0x80000000u)
        return Finish("INCOMPLETE", "timer-not-advancing");
    Finish("PASS", "timer-advanced");
}

int StartProbe(const shvi_api* api, const shvi_runtime_v1* runtime) {
    if (!shvi_api_compatible(api) || api->abi_minor < 18 || !api->log || !api->game_build ||
        !api->is_blocked || !api->native_exists || !api->native_init || !api->native_call ||
        !api->tick_register || !api->script_register || !api->script_wait || !api->module_unregister)
        return SHVI_E_ABI_MISMATCH;
    if (probe.api) return SHVI_E_FAILED;
    if (!runtime || runtime->size < sizeof *runtime || runtime->abi_major != SHVI_RUNTIME_ABI_MAJOR ||
        !runtime->session || !runtime->has || !runtime->has("host.integrated") ||
        !runtime->has("script_tick") || !runtime->has("natives") || !runtime->has("diagnostics") ||
        api->game_build() != targetBuild || api->is_blocked()) {
        api->log("SessionProbe FAIL reason=incompatible-host");
        return SHVI_E_UNSUPPORTED;
    }
    probe.api = api;
    probe.runtime = runtime;
    auto rc = api->tick_register(SHVI_THIS_MODULE, Tick, nullptr);
    if (rc == SHVI_OK) rc = api->script_register(SHVI_THIS_MODULE, Script, nullptr);
    if (rc != SHVI_OK) {
        Finish("FAIL", "registration");
        api->module_unregister(SHVI_THIS_MODULE);
        probe = {};
    } else {
        api->log("SessionProbe PENDING waiting for 120 active story ticks");
    }
    return rc;
}
} // namespace

extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    return StartProbe(api, static_cast<const shvi_runtime_v1*>(
        shvi_find_service(SHVI_RUNTIME_SERVICE, SHVI_RUNTIME_ABI_MAJOR)));
}

extern "C" SHVI_PLUGIN_EXPORT void shvi_plugin_unload() {
    if (!probe.api) return;
    Finish("INCOMPLETE", "unloaded");
    probe.api->module_unregister(SHVI_THIS_MODULE);
    probe = {};
}
