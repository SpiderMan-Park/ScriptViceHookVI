// Optional Windows x64 ASI. The SDK host and Lua sample do not require .NET.
#include <windows.h>
#include "../lua/tick_host.h"
#include <nethost.h>
#include <hostfxr.h>
#include <coreclr_delegates.h>

#include <filesystem>
#include <string>

namespace {
// Private ABI between this ASI and Entry.cs. The versioned dispatch name
// prevents a stale companion DLL from mistaking this frame for the old buffer.
struct Frame {
    uint32_t size, version;
    int (*count)(unsigned);
    int (*notify)(const char*, int, int);
    int (*log)(const char*, int);
    int (*blocked)();
};
static_assert(sizeof(Frame) == 40);
using Dispatch = int(CORECLR_DELEGATE_CALLTYPE*)(int, uint64_t, uint32_t, const Frame*);
enum Event { Start, Tick, Stop };
struct State {
    const shvi_api* host{};
    bridge::TickHost tickHost{};
    Dispatch dispatch{};
    uint64_t ticks{};
    bool started{};
    bool enabled{};
} state;

struct Library {
    HMODULE handle;
    ~Library() { if (handle) FreeLibrary(handle); }
    template<class Fn> Fn symbol(const char* name) const {
        return reinterpret_cast<Fn>(GetProcAddress(handle, name));
    }
};

std::filesystem::path plugin_directory() {
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(SHVI_THIS_MODULE), &module)) return {};
    std::wstring path(32768, L'\0');
    const DWORD n = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!n || n >= path.size()) return {};
    path.resize(n);
    return std::filesystem::path(path).parent_path();
}

Dispatch bind() {
    const auto dir = plugin_directory();
    const auto config = dir / L"CSharpBridge.Managed.runtimeconfig.json";
    const auto assembly = dir / L"CSharpBridge.Managed.dll";
    if (dir.empty() || !std::filesystem::is_regular_file(config) ||
        !std::filesystem::is_regular_file(assembly)) {
        state.host->log("CSharpBridge: missing managed DLL or runtimeconfig.json next to the ASI");
        return nullptr;
    }
    std::wstring path(32768, L'\0');
    size_t size = path.size();
    if (get_hostfxr_path(path.data(), &size, nullptr) != 0) {
        state.host->log("CSharpBridge: x64 .NET hostfxr was not found");
        return nullptr;
    }
    Library lib{LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                                     LOAD_LIBRARY_SEARCH_SYSTEM32)};
    if (!lib.handle) {
        state.host->log("CSharpBridge: could not open hostfxr");
        return nullptr;
    }
    auto init = lib.symbol<hostfxr_initialize_for_runtime_config_fn>("hostfxr_initialize_for_runtime_config");
    auto get = lib.symbol<hostfxr_get_runtime_delegate_fn>("hostfxr_get_runtime_delegate");
    auto close = lib.symbol<hostfxr_close_fn>("hostfxr_close");
    if (!init || !get || !close) {
        state.host->log("CSharpBridge: incompatible hostfxr API");
        return nullptr;
    }
    hostfxr_handle context{};
    auto result = init(config.c_str(), nullptr, &context);
    void* loader{};
    // Non-negative hostfxr initialization codes also cover an existing runtime.
    if (result >= 0 && context)
        result = get(context, hdt_load_assembly_and_get_function_pointer, &loader);
    if (context) close(context);
    if (result < 0 || !loader) {
        state.host->log("CSharpBridge: could not start or reuse a compatible x64 .NET 10 runtime");
        return nullptr;
    }
    // hostfxr tracks the running CLR. Keep that process-wide module alive even
    // when the ASI is unloaded, or a subsequent initialization loses its state.
    HMODULE resident{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            reinterpret_cast<LPCWSTR>(lib.handle), &resident)) {
        state.host->log("CSharpBridge: unable to retain the runtime host");
        return nullptr;
    }
    FreeLibrary(resident); // Balance the reference. The pin lasts for the process.
    void* proc{};
    const auto load = reinterpret_cast<load_assembly_and_get_function_pointer_fn>(loader);
    if (load(assembly.c_str(), L"Sample.Entry, CSharpBridge.Managed", L"DispatchV2",
             UNMANAGEDCALLERSONLY_METHOD, nullptr, &proc) != 0 || !proc) {
        state.host->log("CSharpBridge: unable to resolve Sample.Entry.DispatchV2");
        return nullptr;
    }
    return reinterpret_cast<Dispatch>(proc);
}

// The frame and any text it references are borrowed for a synchronous call.
bool send(Event event) {
    const Frame frame{
        sizeof(Frame), 2,
        [](unsigned kind) { return state.tickHost.count(kind); },
        [](const char* text, int bytes, int ms) {
            return state.tickHost.notify(text, bytes, ms) ? 1 : 0;
        },
        [](const char* text, int bytes) {
            if (!bridge::validText(text, bytes, bridge::maxLog)) return 0;
            char message[bridge::maxLog + 1]{};
            std::memcpy(message, text, bytes);
            state.host->log(message);
            return 1;
        },
        [] { return state.host->is_blocked(); }
    };
    const uint32_t build = event == Tick ? state.host->game_build() : 0;
    if (state.dispatch(event, state.ticks, build, &frame) != 0) {
        state.host->log("CSharpBridge: managed dispatch failed");
        return false;
    }
    return true;
}

void tick(void*) {
    if (!state.enabled || state.host->is_blocked()) return;
    ++state.ticks;
    state.tickHost.begin();
    if (!send(Tick)) state.enabled = false;
}

void reset() {
    state.enabled = false;
    if (state.started) send(Stop);
    // The CLR and assembly remain resident. Discard this ASI's delegate and host.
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
        state.tickHost.bind(api);
        state.dispatch = bind();
        if (state.dispatch && send(Start)) {
            state.started = state.enabled = true;
            result = api->tick_register(SHVI_THIS_MODULE, tick, nullptr);
        }
    } catch (...) {
        api->log("CSharpBridge: could not initialize managed script");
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
