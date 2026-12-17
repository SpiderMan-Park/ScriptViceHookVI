// Common offline test for the two SDK bridges. No game, host DLL or test framework required.
#include <windows.h>
#include <shvi/shvi.h>
#include <cstdio>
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
} // namespace

int wmain(int argc, wchar_t** argv) {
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
