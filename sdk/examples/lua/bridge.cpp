// Optional Windows x64 ASI. The main hook has no Lua dependency.
#include <windows.h>
#include "tick_host.h"

extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <algorithm>
#include <cstdio>
#include <vector>
#include <string>

namespace {
constexpr size_t kMaxHeap = 4 * 1024 * 1024;
constexpr size_t kMaxSource = 64 * 1024;
constexpr int kInstructionLimit = 50000;
namespace fs = std::filesystem;
struct Script {
    lua_State* vm{};
    size_t used{};
    std::string name;
    uint64_t due{1};
    bool enabled{};
    bool notified{};
};
struct State {
    const shvi_api* host{};
    bridge::TickHost tickHost{};
    // Allocator data points inside these records. Keep addresses stable.
    std::array<Script, bridge::maxScripts> scripts{};
    size_t count{};
    Script* active{};
    uint64_t ticks{};
    bool enabled{};
} state;

void* allocate(void* data, void* block, size_t previous, size_t next) {
    auto& used = *static_cast<size_t*>(data);
    // For a new block Lua may pass a type tag instead of its old size.
    const size_t remaining = used - (block ? previous : 0);
    if (next == 0) {
        std::free(block);
        used = remaining;
        return nullptr;
    }
    if (next > kMaxHeap - remaining) return nullptr;
    void* result = std::realloc(block, next);
    if (result) used = remaining + next;
    return result;
}

int count_pool(lua_State* vm) {
    if (!state.active) return luaL_error(vm, "count requires a tick");
    static const char* const kinds[] = {"ped", "vehicle", "object", nullptr};
    const int kind = luaL_checkoption(vm, 1, nullptr, kinds);
    const int count = state.tickHost.count(kind);
    if (count < 0) lua_pushnil(vm);
    else lua_pushinteger(vm, count);
    return 1;
}

int notify(lua_State* vm) {
    if (!state.active) return luaL_error(vm, "notify requires a tick");
    size_t length{};
    const char* text = luaL_checklstring(vm, 1, &length);
    const auto ms = luaL_optinteger(vm, 2, 2000);
    const bool sent = !state.active->notified && ms > 0 && ms <= bridge::maxDuration &&
                      state.tickHost.notify(text, length, static_cast<int>(ms));
    if (sent) state.active->notified = true;
    lua_pushboolean(vm, sent);
    return 1;
}

int after_ticks(lua_State* vm) {
    if (!state.active) return luaL_error(vm, "after_ticks requires a tick");
    auto delay = luaL_checkinteger(vm, 1);
    if (delay < 1 || delay > bridge::maxDelay) return luaL_error(vm, "delay out of range");
    state.active->due = state.ticks + static_cast<uint64_t>(delay);
    return 0;
}

int libraries(lua_State* vm) {
    const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base}, {LUA_STRLIBNAME, luaopen_string},
                             {LUA_TABLIBNAME, luaopen_table}, {LUA_MATHLIBNAME, luaopen_math},
                             {LUA_UTF8LIBNAME, luaopen_utf8}};
    for (const auto& lib : libs) {
        luaL_requiref(vm, lib.name, lib.func, 1);
        lua_pop(vm, 1);
    }
    // No nested loaders, user finalizers or handlers that catch the count hook.
    const char* remove[] = {"load", "loadfile", "dofile", "collectgarbage", "print", "warn",
                            "pcall", "xpcall", "setmetatable"};
    for (const char* name : remove) {
        lua_pushnil(vm);
        lua_setglobal(vm, name);
    }
    const luaL_Reg api[] = {{"count", count_pool}, {"notify", notify},
                            {"after_ticks", after_ticks}, {nullptr, nullptr}};
    luaL_newlib(vm, api);
    lua_setglobal(vm, "shvi");
    return 0;
}

void limit(lua_State* vm, lua_Debug*) {
    luaL_error(vm, "instruction limit exceeded");
}

int call(lua_State* vm, int args) {
    lua_sethook(vm, limit, LUA_MASKCOUNT, kInstructionLimit);
    const int status = lua_pcall(vm, args, 1, 0);
    lua_sethook(vm, nullptr, 0, 0);
    return status;
}

fs::path plugin_directory() {
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(SHVI_THIS_MODULE), &module)) return {};
    std::wstring path(32768, L'\0');
    const DWORD n = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!n || n >= path.size()) return {};
    path.resize(n);
    return fs::path(path).parent_path();
}

struct File {
    HANDLE value;
    ~File() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

std::string read_script(const fs::path& path) {
    File file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                          OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    BY_HANDLE_FILE_INFORMATION info{};
    if (file.value == INVALID_HANDLE_VALUE || GetFileType(file.value) != FILE_TYPE_DISK ||
        !GetFileInformationByHandle(file.value, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        info.nFileSizeHigh || !info.nFileSizeLow || info.nFileSizeLow > kMaxSource) return {};
    std::string source(info.nFileSizeLow, '\0');
    DWORD read{};
    if (!ReadFile(file.value, source.data(), info.nFileSizeLow, &read, nullptr) ||
        read != info.nFileSizeLow) return {};
    return source;
}

void diagnostic(const Script& script, const char* text) {
    char record[1500]{};
    std::snprintf(record, sizeof(record), "LuaBridge [%s]: %s", script.name.c_str(), text);
    state.host->log(record);
}

void report(Script& script, const char* fallback, bool error) {
    size_t bytes{};
    auto* vm = script.vm;
    const char* text = lua_type(vm, -1) == LUA_TSTRING ? lua_tolstring(vm, -1, &bytes) : nullptr;
    if (!bridge::validText(text, bytes, bridge::maxLog)) {
        diagnostic(script, fallback);
        script.enabled = false;
    } else if (error) diagnostic(script, text);
    else state.host->log(text);
}

bool initialize_script(Script& script, const fs::path& path) {
    const auto name = path.filename().u8string();
    script.name.assign(reinterpret_cast<const char*>(name.data()), name.size());
    const auto source = read_script(path);
    if (source.empty()) {
        diagnostic(script, "unavailable, linked, empty or larger than 64 KiB");
        return false;
    }
    lua_State* vm = script.vm = lua_newstate(allocate, &script.used);
    if (!vm) {
        diagnostic(script, "could not create Lua state");
        return false;
    }
    lua_pushcfunction(vm, libraries);
    if (lua_pcall(vm, 0, 0, 0) != LUA_OK ||
        luaL_loadbufferx(vm, source.data(), source.size(), script.name.c_str(), "t") != LUA_OK ||
        call(vm, 0) != LUA_OK) {
        report(script, "script initialization failed", true);
        return false;
    }
    if (!lua_isfunction(vm, 1)) {
        diagnostic(script, "the chunk must return a tick function");
        return false;
    }
    return true;
}

bool initialize() {
    const auto base = plugin_directory();
    if (base.empty()) return false;
    const auto primary = base / L"LuaBridge.lua";
    std::vector<fs::path> paths;
    if (GetFileAttributesW(primary.c_str()) != INVALID_FILE_ATTRIBUTES) paths.push_back(primary);
    const auto extras = base / L"LuaScripts";
    const auto flags = GetFileAttributesW(extras.c_str());
    if (flags != INVALID_FILE_ATTRIBUTES) {
        if (!(flags & FILE_ATTRIBUTE_DIRECTORY) || flags & FILE_ATTRIBUTE_REPARSE_POINT) {
            state.host->log("LuaBridge: skipping invalid or linked LuaScripts directory");
        } else {
            const auto firstExtra = paths.size();
            for (const auto& item : fs::directory_iterator(extras)) {
                if (_wcsicmp(item.path().extension().c_str(), L".lua") != 0) continue;
                if (paths.size() >= bridge::maxScripts) {
                    state.host->log("LuaBridge: more than 16 scripts, refusing an ambiguous subset");
                    return false;
                }
                paths.push_back(item.path());
            }
            std::sort(paths.begin() + firstExtra, paths.end());
        }
    }

    state.tickHost.bind(state.host);
    size_t loaded{};
    for (const auto& path : paths) {
        auto& script = state.scripts[state.count++];
        try {
            script.enabled = initialize_script(script, path);
        } catch (...) {
            diagnostic(script, "could not initialize this file");
        }
        if (script.enabled) ++loaded;
        else if (script.vm) {
            lua_close(script.vm);
            script.vm = nullptr;
        }
    }
    if (!loaded) state.host->log("LuaBridge: no runnable LuaBridge.lua or LuaScripts/*.lua");
    return loaded != 0;
}

void tick(void*) {
    if (!state.enabled || state.host->is_blocked()) return;
    ++state.ticks;
    state.tickHost.begin();
    const auto build = state.host->game_build();
    for (size_t i = 0; i < state.count; ++i) {
        auto& script = state.scripts[i];
        if (!script.enabled || state.ticks < script.due) continue;
        if (state.host->is_blocked()) return;
        auto* vm = script.vm;
        lua_pushvalue(vm, 1);
        lua_pushinteger(vm, static_cast<lua_Integer>(state.ticks));
        lua_pushinteger(vm, build);
        script.notified = false;
        state.active = &script;
        const int status = call(vm, 2);
        state.active = nullptr;
        if (status != LUA_OK) {
            script.enabled = false;
            report(script, "tick error", true);
        } else if (!lua_isnil(vm, -1)) {
            report(script, "return nil or a UTF-8 log string of 1 to 1024 bytes", false);
        }
        lua_pop(vm, 1);
    }
}

void reset() {
    state.enabled = false;
    for (auto& script : state.scripts)
        if (script.vm) lua_close(script.vm);
    state = {};
}
} // namespace

extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    if (state.host) return SHVI_E_INVALID_ARG;
    if (!api || !SHVI_API_HAS(api, tick_register) || api->abi_major != SHVI_ABI_MAJOR ||
        api->abi_minor < 1) return SHVI_E_ABI_MISMATCH;
    if (!api->tick_register || !api->module_unregister || !api->game_build ||
        !api->is_blocked || !api->log) return SHVI_E_INVALID_ARG;
    if (api->is_blocked()) return SHVI_E_BLOCKED;
    state.host = api;
    int result = SHVI_E_FAILED;
    try {
        if (initialize()) {
            state.enabled = true;
            result = api->tick_register(SHVI_THIS_MODULE, tick, nullptr);
        }
    } catch (...) {
        api->log("LuaBridge: could not initialize script");
    }
    if (result != SHVI_OK) reset();
    return result;
}

extern "C" SHVI_PLUGIN_EXPORT void shvi_plugin_unload() {
    if (!state.host) return;
    state.enabled = false;
    state.host->module_unregister(SHVI_THIS_MODULE);
    reset();
}
