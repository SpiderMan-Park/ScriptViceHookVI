// Test double for shutdown.cpp. Reject every host except the test harness.
#include <windows.h>
#include <shvi/shvi.h>

extern "C" __declspec(dllimport) void scriptRegister(HMODULE, void (*)());
extern "C" __declspec(dllimport) int shviModFolder(HMODULE, wchar_t*, int);

namespace {
HMODULE self = nullptr;
const shvi_api* api = nullptr;

void run() {
    // The mock host intercepts this call to trigger shutdown during a tick.
    api->native_init(shvi_engine_hash("GET_GAME_TIMER"));
    api->native_call();
    api->script_wait(0);
}

void tick(void*) {}
} // namespace

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) self = module;
    return TRUE;
}

extern "C" __declspec(dllexport) int shvi_plugin_load(const shvi_api* table) {
    const auto host = GetModuleHandleW(nullptr);
    if (!GetProcAddress(host, "shvi_mixed_shutdown_test_host")) return SHVI_E_UNSUPPORTED;
    if (!shvi_api_compatible(table)) return SHVI_E_ABI_MISMATCH;
    api = table;
    wchar_t folder[1024]{};
    if (!shviModFolder(self, folder, 1024)) return SHVI_E_FAILED;

    // A null owner and a module other than the callback's owner are invalid.
    if (api->script_register(nullptr, tick, nullptr) != SHVI_E_INVALID_ARG) return SHVI_E_FAILED;
    if (api->tick_register(host, tick, nullptr) != SHVI_E_INVALID_ARG) return SHVI_E_FAILED;

    // Register through a direct import while the C ABI entry is in progress.
    scriptRegister(self, run);
    return SHVI_OK;
}
