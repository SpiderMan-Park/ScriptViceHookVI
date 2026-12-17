// Common offline test for the two SDK bridges. No game, host DLL or test framework required.
#include <windows.h>
#include <shvi/shvi.h>
#include <cstdio>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace {
bool blocked{}, reject{};
int unregisters{};
void* owner{};
shvi_tick_fn callback{};
void* argument{};
std::vector<std::string> log_lines;
#ifdef TEST_MANAGED
const char* language = "C#";
#else
const char* language = "Lua";
#endif

int attach(void* module, shvi_tick_fn fn, void* user) {
    if (reject) return SHVI_E_NOT_READY;
    if (!module || !fn || owner) return SHVI_E_INVALID_ARG;
    owner = module;
    callback = fn;
    argument = user;
    return SHVI_OK;
}
void detach(void* module) {
    if (!owner || module != owner) return;
    ++unregisters;
    owner = nullptr;
    callback = nullptr;
    argument = nullptr;
}
shvi_api make_api() {
    shvi_api api{};
    api.size = sizeof(api);
    api.abi_major = SHVI_ABI_MAJOR;
    api.abi_minor = SHVI_ABI_MINOR;
    api.game_build = []() -> uint32_t { return 1794606036; };
    api.is_blocked = []() -> int { return blocked; };
    api.log = [](const char* s) { log_lines.emplace_back(s); };
    api.tick_register = attach;
    api.module_unregister = detach;
    return api;
}
int failure(int line, const char* expression) {
    std::fprintf(stderr, "offline.cpp:%d failed: %s\n", line, expression);
    for (const auto& line : log_lines) std::fprintf(stderr, "%s\n", line.c_str());
    return 1;
}
#define REQUIRE(expr) do { if (!(expr)) return failure(__LINE__, #expr); } while (0)

std::array<int, 3> queries{};
std::vector<std::string> notices;
bool bad_request{};
int query_pool(uint32_t kind, shvi_entity_ref* refs, int capacity) {
    if (blocked || kind >= queries.size() || refs || capacity) {
        bad_request = true;
        return SHVI_E_INVALID_ARG;
    }
    ++queries[kind];
    if (kind == SHVI_ENTITY_PED) return 0;
    return kind == SHVI_ENTITY_VEHICLE ? 7 : SHVI_E_UNSUPPORTED;
}
int post_notice(const char* text, int32_t ms) {
    if (blocked || !text || ms != 1250) {
        bad_request = true;
        return SHVI_E_INVALID_ARG;
    }
    notices.emplace_back(text);
    return SHVI_OK;
}
int matches(const char* fragment) {
    return static_cast<int>(std::count_if(log_lines.begin(), log_lines.end(),
        [&](const auto& message) { return message.find(fragment) != std::string::npos; }));
}
bool logged(const std::string& line) {
    return std::count(log_lines.begin(), log_lines.end(), line) == 1;
}

int check_scripts(fs::path file) {
#ifndef TEST_MANAGED
    const auto root = fs::current_path() /
        ("scripts-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    const auto scripts = root / "LuaScripts";
    REQUIRE(fs::create_directories(scripts));
    REQUIRE(fs::copy_file(file, root / file.filename()));
    file = root / file.filename();
    auto write = [&](const char* name, const char* code) {
        std::ofstream out(scripts / name, std::ios::binary);
        out << code;
        out.close();
        return !!out;
    };
    REQUIRE(write("BrokenStart.lua", "shvi.count('ped')"));
    REQUIRE(write("BrokenTick.lua", "return function() while true do end end"));
    REQUIRE(write("BadMessage.lua", "return function() return string.rep('a',1025) end"));
    REQUIRE(write("BadDelay.lua", "return function() shvi.after_ticks(0) end"));
    REQUIRE(write("Observer.lua", R"(counter = 0
        return function(tick)
            counter = counter + 1
            assert(counter == tick)
            return string.format("Observer %d %d", tick, shvi.count("vehicle") or -1)
        end)"));
    REQUIRE(write("Pulse.lua", R"(return function(tick, build)
        assert(not counter and build == 1794606036)
        local count = shvi.count("vehicle")
        assert(shvi.count("object") == nil)
        assert(shvi.count("ped") == (count and 0 or nil))
        assert(not shvi.notify("bad\0text") and not shvi.notify("\255"))
        assert(not shvi.notify("bad duration", 0))
        assert(not shvi.notify(string.rep("a",257)))
        assert(shvi.notify("Pulse",1250) == (count ~= nil) and not shvi.notify("repeat"))
        shvi.after_ticks(3)
        return string.format("Pulse %d %d", tick, count or -1)
    end)"));
#endif
    HMODULE module = LoadLibraryW(file.c_str());
    REQUIRE(module);
    auto load = reinterpret_cast<shvi_plugin_load_fn>(GetProcAddress(module, "shvi_plugin_load"));
    auto unload = reinterpret_cast<shvi_plugin_unload_fn>(GetProcAddress(module, "shvi_plugin_unload"));
    REQUIRE(load && unload);
    for (int pass = 0; pass < 3; ++pass) {
        auto api = make_api();
        api.world_get_all = query_pool;
        api.notify = post_notice;
        // Leave trap functions in the missing tail. The bridges must honor both guards.
        if (pass == 1) api.size = offsetof(shvi_api, world_get_all);
        if (pass == 2) api.abi_minor = 1;
        notices.clear();
        log_lines.clear();
        queries = {};
        REQUIRE(load(&api) == SHVI_OK && callback && owner);
        REQUIRE(matches("BrokenStart") == 1 && notices.empty() && !queries[1]);
        for (int tick = 1; tick <= 7; ++tick) {
            blocked = true;
            size_t before = log_lines.size();
            callback(argument);
            REQUIRE(log_lines.size() == before);
            blocked = false;
            callback(argument);
            auto suffix = std::to_string(tick) + (pass == 0 ? " 7" : " -1");
            REQUIRE(logged("Observer " + suffix));
            REQUIRE(logged("Pulse " + suffix) == (tick % 3 == 1));
        }
        REQUIRE(!bad_request && matches("Observer ") == 7 && matches("Pulse ") == 3);
        REQUIRE(queries[0] == (pass == 0 ? 3 : 0));
        REQUIRE(queries[1] == (pass == 0 ? 7 : 0));
        REQUIRE(queries[2] == (pass == 0 ? 3 : 0));
        REQUIRE(notices.size() == (pass == 0 ? 3 : 0));
        for (const auto& text : notices) REQUIRE(text == "Pulse");
        REQUIRE(matches("BadDelay") == 1 && matches("BadMessage") == 1);
#ifdef TEST_MANAGED
        REQUIRE(matches("BrokenTick] tick failed") == 1 && matches("BrokenTick] dispose failed") == 1);
#else
        REQUIRE(matches("BrokenTick") == 1 && matches("instruction limit") == 1);
#endif
        unload();
        REQUIRE(!callback && !owner && unregisters == pass + 1);
    }
#ifndef TEST_MANAGED
    // Adding eleven files brings the total from six to seventeen.
    for (int i = 0; i < 11; ++i)
        REQUIRE(write((std::to_string(i) + ".lua").c_str(), "return function() end"));
    auto api = make_api();
    REQUIRE(load(&api) == SHVI_E_FAILED && !callback && !owner && matches("more than 16") == 1);
#endif
    REQUIRE(FreeLibrary(module));
    std::printf("PASS %s: isolated scripts, delayed ticks, pool snapshots, notices, ABI fallback\n", language);
    return 0;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 3 && std::wstring(argv[2]) == L"--features") return check_scripts(fs::absolute(argv[1]));
    REQUIRE(argc == 2);
    const fs::path file = fs::absolute(argv[1]);
    auto api = make_api();
    for (int pass = 1; pass <= 2; ++pass) {
        HMODULE m = LoadLibraryW(file.c_str());
        REQUIRE(m);
        const auto load = reinterpret_cast<shvi_plugin_load_fn>(GetProcAddress(m, "shvi_plugin_load"));
        const auto unload = reinterpret_cast<shvi_plugin_unload_fn>(GetProcAddress(m, "shvi_plugin_unload"));
        REQUIRE(load && unload);
        REQUIRE(load(nullptr) == SHVI_E_ABI_MISMATCH);
        auto bad = api;
        ++bad.abi_major;
        REQUIRE(load(&bad) == SHVI_E_ABI_MISMATCH);
        bad = api;
        bad.abi_minor = 0;
        REQUIRE(load(&bad) == SHVI_E_ABI_MISMATCH);
        bad = api;
        bad.size = offsetof(shvi_api, tick_register);
        REQUIRE(load(&bad) == SHVI_E_ABI_MISMATCH);
        bad = api;
        bad.game_build = nullptr;
        REQUIRE(load(&bad) == SHVI_E_INVALID_ARG);
        blocked = true;
        REQUIRE(load(&api) == SHVI_E_BLOCKED && !callback);
        blocked = false;
        reject = true;
        REQUIRE(load(&api) == SHVI_E_NOT_READY && !callback);
        reject = false;
        REQUIRE(load(&api) == SHVI_OK && callback && owner);
        REQUIRE(load(&api) == SHVI_E_INVALID_ARG);
        log_lines.clear();
        blocked = true;
        callback(argument);
        REQUIRE(log_lines.empty());
        blocked = false;
        for (int i = 0; i < 600; ++i) callback(argument);
        REQUIRE(log_lines.size() == 2);
        REQUIRE(log_lines[0] == std::string(language) + " tick 1 | build 1794606036 | calls 1");
        REQUIRE(log_lines[1] == std::string(language) + " tick 600 | build 1794606036 | calls 600");
        std::puts(log_lines[0].c_str());
        std::puts(log_lines[1].c_str());
        // Accelerated calls test state and cadence. No real-time clock is simulated.
        for (int batch = 2; batch <= 1000; ++batch) {
            blocked = true;
            callback(argument);
            blocked = false;
            for (int i = 0; i < 600; ++i) callback(argument);
            REQUIRE(log_lines.size() == static_cast<size_t>(batch + 1));
            const auto count = std::to_string(batch * 600);
            REQUIRE(log_lines.back() == std::string(language) + " tick " + count +
                    " | build 1794606036 | calls " + count);
        }
        std::puts(log_lines.back().c_str());
        unload();
        unload();
        REQUIRE(!callback && !owner && unregisters == pass);
        REQUIRE(FreeLibrary(m));
    }

    // A bare ASI must fail even when the original sidecars are in the working directory.
    {
        const auto folder = fs::current_path() / L"missing_sidecars";
        fs::create_directories(folder);
        const auto bare = folder / file.filename();
        fs::copy_file(file, bare, fs::copy_options::overwrite_existing);
        HMODULE m = LoadLibraryW(bare.c_str());
        REQUIRE(m);
        auto load = reinterpret_cast<shvi_plugin_load_fn>(GetProcAddress(m, "shvi_plugin_load"));
        log_lines.clear();
        REQUIRE(load && load(&api) == SHVI_E_FAILED && !callback && !owner && !log_lines.empty());
        REQUIRE(FreeLibrary(m));
    }

#ifndef TEST_MANAGED
    // Use a separate build folder, never edit the script supplied with the SDK.
    const auto fixture = fs::current_path() / L"lua_fixture";
    fs::create_directories(fixture);
    const auto copy = fixture / file.filename();
    fs::copy_file(file, copy, fs::copy_options::overwrite_existing);
    HMODULE m = LoadLibraryW(copy.c_str());
    REQUIRE(m);
    const auto load = reinterpret_cast<shvi_plugin_load_fn>(GetProcAddress(m, "shvi_plugin_load"));
    const auto unload = reinterpret_cast<shvi_plugin_unload_fn>(GetProcAddress(m, "shvi_plugin_unload"));
    REQUIRE(load && unload);
    auto write = [&](const std::string& source) {
        log_lines.clear();
        std::ofstream out(fixture / L"LuaBridge.lua", std::ios::binary);
        out << source;
        out.close();
        return !!out;
    };
    for (const char* source : {"return 17", "(", "while true do end",
                               "return string.rep('a', 8 * 1024 * 1024)"}) {
        REQUIRE(write(source));
        REQUIRE(load(&api) == SHVI_E_FAILED && !callback && !log_lines.empty());
    }
    REQUIRE(write(std::string(65537, ' ')));
    REQUIRE(load(&api) == SHVI_E_FAILED && !callback);
    REQUIRE(write("assert(not os and not io and not require and not debug and not load and not pcall)\n"
                  "return function() while true do end end"));
    REQUIRE(load(&api) == SHVI_OK && callback);
    callback(argument);
    callback(argument);
    REQUIRE(log_lines.size() == 1 && log_lines[0].find("instruction limit") != std::string::npos);
    unload();
    REQUIRE(!callback && !owner);
    REQUIRE(FreeLibrary(m));
#endif
    return 0;
}
