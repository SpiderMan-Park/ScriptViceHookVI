// Exercise both paths through shutdown while a mock native callback is running.
#include <windows.h>
#include <vise.h>
#include "build_version.h"
#include <string_view>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

extern "C" __declspec(dllexport) void shvi_mixed_shutdown_test_host() {}

#define REQUIRE(expr) do { \
    if (!(expr)) { \
        std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); \
        std::exit(1); \
    } \
} while (false)

namespace {
template <typename Ready>
void waitUntil(Ready ready) {
    const auto start = GetTickCount64();
    while (!ready()) {
        REQUIRE(GetTickCount64() - start < 5000);
        Sleep(1);
    }
}

struct Trial {
    vise_tick_fn tick = nullptr;
    vise_host_api_v1 host{};
    vise_plugin_shutdown_fn shutdown = nullptr;
    std::atomic<int> visits{0}, unregistered{0};
    std::atomic<bool> closing{false};
    bool reentry = false;

    void setup() {
        host.size = sizeof host;
        host.abi_major = 1;
        host.abi_minor = 1;
        host.ctx = this;
        host.register_tick = [](void* p, vise_tick_fn fn, void*, vise_handle_t* id) {
            static_cast<Trial*>(p)->tick = fn;
            *id = {4, 7};
            return VISE_OK;
        };
        host.unregister_tick = [](void* p, vise_handle_t id) {
            REQUIRE(id.id == 4 && id.generation == 7);
            ++static_cast<Trial*>(p)->unregistered;
            return VISE_OK;
        };
        host.query_capability = [](void*, vise_str_view_t, int32_t* available) {
            *available = 1;
            return VISE_OK;
        };
        host.invoke_native = [](void* p, uint64_t id, vise_native_ctx_v1* call) {
            auto& t = *static_cast<Trial*>(p);
            REQUIRE(id == 0x582C0998B0981713ull);
            REQUIRE(call && call->size == sizeof(*call) && call->arg_count == 0);
            ++t.visits;
            if (t.reentry) {
                t.shutdown(&t.host);
            } else {
                waitUntil([&] { return t.closing.load(); });
                Sleep(8);
            }
            REQUIRE(!t.unregistered);
            call->return_count = 1;
            call->returns[0] = 14;
            return VISE_OK;
        };
    }
};
} // namespace

int wmain(int argc, wchar_t** argv) {
    REQUIRE(argc == 2 || argc == 3);
    auto dll = LoadLibraryExW(argv[1], nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
    REQUIRE(dll);
    auto init = reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(dll, "vise_plugin_init"));
    auto count = reinterpret_cast<int (*)()>(GetProcAddress(dll, "getPluginCount"));
    auto quit = reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(dll, "vise_plugin_shutdown"));
    REQUIRE(init && count && quit);
    if (argc==3) {
        REQUIRE(std::wstring_view(argv[2])==L"plain");
        for (int round=0;round<2;++round) {
            Trial t;
            t.setup();
            vise_plugin_info_v1 info{};
            REQUIRE(init(&t.host,&info)==VISE_OK && count()==1 && t.tick);
            auto asi=GetModuleHandleW(L"plain.asi");
            REQUIRE(asi && !GetProcAddress(asi,"shvi_plugin_load") && !GetProcAddress(asi,"vise_plugin_init"));
            REQUIRE(!GetModuleHandleW(L"vise_core.dll") && !GetModuleHandleW(L"vise-vfs.asi"));
            auto runs=reinterpret_cast<unsigned (*)()>(GetProcAddress(asi,"sample_runs"));
            REQUIRE(runs && runs()==0);
            for (unsigned i=1;i<=300;++i) {
                t.tick(nullptr,.016);
                REQUIRE(runs()==i);
            }
            quit(&t.host);
            REQUIRE(t.unregistered==1 && count()==0 && !GetModuleHandleW(L"plain.asi"));
        }
        REQUIRE(FreeLibrary(dll));
        std::puts("PASS plain.asi: direct imports, 2 x 300 ticks, clean unload, no companion files or external VISE modules");
        return 0;
    }
    for (int i = 0; i < 16; ++i) {
        Trial t;
        t.shutdown = quit;
        t.reentry = (i % 2) == 0;
        t.setup();
        vise_plugin_info_v1 info{};
        REQUIRE(init(&t.host, &info) == VISE_OK && count() == 1 && t.tick);
        REQUIRE(info.name.data && std::string_view(info.name.data, info.name.len) == "ScriptHookVI");
        REQUIRE(info.version.data && std::string_view(info.version.data, info.version.len) == shvi::build::version);
        if (t.reentry) {
            t.tick(nullptr, .02);
        } else {
            std::thread worker([&] { t.tick(nullptr, .02); });
            waitUntil([&] { return t.visits.load() != 0; });
            t.closing = true;
            quit(&t.host);
            worker.join();
        }
        REQUIRE(t.unregistered == 1 && t.visits == 1 && count() == 0);
        REQUIRE(!GetModuleHandleW(L"mixed.asi"));
        t.tick(nullptr, .02); // A late callback must do nothing.
        quit(&t.host);
        REQUIRE(t.visits == 1 && t.unregistered == 1);
    }
    REQUIRE(FreeLibrary(dll));
    REQUIRE(!GetModuleHandleW(argv[1]));
    std::puts("PASS: 16 mixed-ABI lifetimes with reentrant and concurrent shutdown");
    return 0;
}
