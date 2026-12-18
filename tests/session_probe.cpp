// Synthetic public tables only. The mock wait dispatches one tick before resuming the script.
#include "../sdk/examples/native/SessionProbe.cpp"
#include <cstdlib>
#include <string>
#include <vector>

namespace {
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL at %d: %s\n", __LINE__, #test); \
    std::exit(1); } } while (false)

struct Mock {
    shvi_api api{};
    shvi_runtime_v1 runtime{};
    shvi_session_v1 session{};
    shvi_tick_fn tick{};
    shvi_script_fn script{};
    std::vector<std::string> log;
    uint64_t timer = 100;
    unsigned calls{}, unregisters{};
    bool integrated = true, blocked{}, immediate{}, rejectScript{}, missingTimer{}, inTick{};
};
Mock host;

void Frame() {
    ++host.session.ticks;
    host.inTick = true;
    host.tick(nullptr);
    host.inTick = false;
}

void Setup() {
    host = {};
    auto& session = host.session;
    session.size = sizeof session;
    session.state = SHVI_SESSION_ACTIVE;
    session.build = 1794606036;
    session.ticks = 30;
    session.natives = session.accepted = 1;
    strcpy_s(session.host, "larp");
    strcpy_s(session.profile, "scarlett-1.0.2.1");
    strcpy_s(session.runtime, SHVI_SDK_VERSION_STRING);

    auto& api = host.api;
    api.size = sizeof api;
    api.abi_major = SHVI_ABI_MAJOR;
    api.abi_minor = SHVI_ABI_MINOR;
    api.game_build = [] { return host.session.build; };
    api.is_blocked = [] { return int(host.blocked); };
    api.log = [](const char* message) { host.log.emplace_back(message); };
    api.tick_register = [](void* owner, shvi_tick_fn fn, void*) {
        CHECK(owner == SHVI_THIS_MODULE);
        host.tick = fn;
        return SHVI_OK;
    };
    api.script_register = [](void* owner, shvi_script_fn fn, void*) {
        CHECK(owner == SHVI_THIS_MODULE);
        if (host.rejectScript) return SHVI_E_FAILED;
        host.script = fn;
        return SHVI_OK;
    };
    api.module_unregister = [](void* owner) {
        CHECK(owner == SHVI_THIS_MODULE);
        ++host.unregisters;
        host.tick = host.script = nullptr;
    };
    api.script_wait = [](uint32_t ms) {
        CHECK(!host.inTick && ms == 0);
        if (!host.immediate) Frame();
    };
    api.native_exists = [](uint64_t hash) {
        CHECK(host.inTick && hash == shvi_engine_hash("GET_GAME_TIMER"));
        return int(!host.missingTimer);
    };
    api.native_init = [](uint64_t hash) {
        CHECK(host.inTick && hash == shvi_engine_hash("GET_GAME_TIMER"));
    };
    api.native_call = [] {
        CHECK(host.inTick && !host.blocked && host.session.state == SHVI_SESSION_ACTIVE);
        ++host.calls;
        return &host.timer;
    };
    host.runtime.size = sizeof host.runtime;
    host.runtime.abi_major = SHVI_RUNTIME_ABI_MAJOR;
    host.runtime.session = [](shvi_session_v1* out) { *out = host.session; return SHVI_OK; };
    host.runtime.has = [](const char* name) {
        if (!std::strcmp(name, "host.integrated")) return int(host.integrated);
        return int(!std::strcmp(name, "host.larp") || !std::strcmp(name, "host.vodka") ||
            !std::strcmp(name, "script_tick") || !std::strcmp(name, "diagnostics") ||
            !std::strcmp(name, "natives"));
    };
}

void Start() {
    CHECK(StartProbe(&host.api, &host.runtime) == SHVI_OK);
    CHECK(host.tick && host.script && !host.calls);
    CHECK(host.log.size() == 1 && host.log.front().starts_with("SessionProbe PENDING"));
}

void End(const char* expected) {
    shvi_plugin_unload();
    shvi_plugin_unload();
    CHECK(!host.tick && !host.script && host.unregisters == 1);
    CHECK(host.log.size() == 2 && host.log.back().starts_with(expected));
}
} // namespace

int main() {
    Setup();
    CHECK(StartProbe(nullptr, &host.runtime) == SHVI_E_ABI_MISMATCH);
    --host.api.abi_minor;
    CHECK(StartProbe(&host.api, &host.runtime) == SHVI_E_ABI_MISMATCH);
    Setup();
    --host.runtime.size;
    CHECK(StartProbe(&host.api, &host.runtime) == SHVI_E_UNSUPPORTED);
    Setup();
    host.integrated = false;
    CHECK(StartProbe(&host.api, &host.runtime) == SHVI_E_UNSUPPORTED);
    CHECK(!host.tick && !host.script);
    Setup();
    host.rejectScript = true;
    CHECK(StartProbe(&host.api, &host.runtime) == SHVI_E_FAILED);
    CHECK(!host.tick && !host.script && host.unregisters == 1);

    Setup();
    Start();
    Frame();
    host.script(nullptr);
    host.timer = 200;
    for (int i = 3; i < 120; ++i) Frame();
    CHECK(host.log.size() == 1 && host.calls == 1);
    Frame();
    CHECK(host.log.size() == 2 && host.log.back().find("ticks=120 resumed=1 timer=100..200") != std::string::npos);
    Frame();
    CHECK(host.calls == 2);
    End("SessionProbe PASS host=larp profile=scarlett-1.0.2.1 build=1794606036");

    Setup();
    strcpy_s(host.session.host, "vodka");
    host.timer = 0xfffffff0;
    Start();
    Frame();
    host.script(nullptr);
    host.timer = 200;
    for (int j = 3; j <= 120; ++j) Frame();
    End("SessionProbe PASS host=vodka");

    Setup();
    strcpy_s(host.session.host, "unknown");
    Start();
    Frame();
    CHECK(host.calls == 0);
    End("SessionProbe FAIL");

    for (int i = 0; i < 4; ++i) {
        Setup();
        Start();
        Frame();
        host.script(nullptr);
        if (i == 1) host.timer = 99;
        if (i == 2) host.timer = 0;
        if (i == 3) host.missingTimer = true;
        for (int j = 3; j <= 120; ++j) Frame();
        End("SessionProbe INCOMPLETE");
    }

    Setup();
    Start();
    End("SessionProbe INCOMPLETE");

    Setup();
    Start();
    for (int j = 0; j < 120; ++j) Frame();
    End("SessionProbe FAIL");
    Setup();
    host.immediate = true;
    Start();
    Frame();
    host.script(nullptr);
    End("SessionProbe FAIL");

    for (int i = 0; i < 5; ++i) {
        Setup();
        Start();
        Frame();
        host.script(nullptr);
        if (i == 0) host.blocked = true;
        if (i == 1) host.session.state = SHVI_SESSION_PAUSED;
        if (i == 2) ++host.session.ticks;
        if (i == 3) ++host.session.build;
        if (i == 4) host.session.profile[0] = 0;
        Frame();
        CHECK(host.calls == 1);
        End("SessionProbe FAIL");
    }
    std::puts("PASS: SessionProbe mock lifecycle, active ticks, script resumption and timer checks");
}
