// Optional Windows x64 ASI. The main hook has no Lua dependency.
#include <windows.h>
#include <shvi/shvi.h>

extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
constexpr size_t kMaxHeap = 4 * 1024 * 1024;
constexpr size_t kMaxSource = 64 * 1024;
constexpr int kInstructionLimit = 50000;
struct State {
    const shvi_api* host{};
    lua_State* vm{};
    size_t used{};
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

std::string read_script() {
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(SHVI_THIS_MODULE), &module)) return {};
    std::wstring path(32768, L'\0');
    const DWORD n = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!n || n >= path.size()) return {};
    path.resize(n);
    std::ifstream file(std::filesystem::path(path).parent_path() / L"LuaBridge.lua",
                       std::ios::binary | std::ios::ate);
    const std::streamoff len = file.tellg();
    if (len <= 0 || len > static_cast<std::streamoff>(kMaxSource)) return {};
    std::string source(static_cast<size_t>(len), '\0');
    if (!file.seekg(0).read(source.data(), len)) return {};
    return source;
}

void report(const char* fallback) {
    auto* vm = state.vm;
    size_t bytes{};
    const char* text = lua_type(vm, -1) == LUA_TSTRING ? lua_tolstring(vm, -1, &bytes) : nullptr;
    state.host->log(text && bytes && bytes <= 1024 && !std::memchr(text, 0, bytes) ? text : fallback);
}

bool initialize() {
    const auto source = read_script();
    if (source.empty()) {
        state.host->log("LuaBridge: LuaBridge.lua missing, empty or larger than 64 KiB");
        return false;
    }
    lua_State* vm = state.vm = lua_newstate(allocate, &state.used);
    if (!vm) {
        state.host->log("LuaBridge: could not create Lua state");
        return false;
    }
    lua_pushcfunction(vm, libraries);
    if (lua_pcall(vm, 0, 0, 0) != LUA_OK ||
        luaL_loadbufferx(vm, source.data(), source.size(), "@LuaBridge.lua", "t") != LUA_OK ||
        call(vm, 0) != LUA_OK) {
        report("LuaBridge: script initialization failed");
        return false;
    }
    // Keep the returned function at stack index 1 for this state's lifetime.
    if (!lua_isfunction(vm, 1)) {
        state.host->log("LuaBridge: the chunk must return a tick function");
        return false;
    }
    return true;
}

void tick(void*) {
    if (!state.enabled || state.host->is_blocked()) return;
    auto* vm = state.vm;
    lua_pushvalue(vm, 1);
    lua_pushinteger(vm, static_cast<lua_Integer>(++state.ticks));
    lua_pushinteger(vm, state.host->game_build());
    if (call(vm, 2) != LUA_OK) {
        state.enabled = false;
        report("LuaBridge: tick error");
    } else if (!lua_isnil(vm, -1)) {
        report("LuaBridge: return nil or a nonempty log string of at most 1024 bytes");
    }
    lua_pop(vm, 1);
}

void reset() {
    state.enabled = false;
    if (state.vm) lua_close(state.vm);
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
