// Optional Windows x64 probe for independently built, reviewed VISE SDK samples.
// See docs/THIRD_PARTY_TESTS.md. Never run it on unknown modules.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shvi/host.h>
#include <shvi/services.h>
#include <shvi/shvi.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace fs = std::filesystem;
namespace {
enum Message { SelfTest, HelloInit, HelloTick, CInit, CTick, CStop, CppInit, CppTick, CppStop, End };
constexpr std::array<std::string_view, End> suffixes{
    "public_plugin log test\n",
    " [vise] hello-asi loaded\n", " [vise] hello-asi tick\n",
    " [vise] SDK C init\n", " [vise] SDK C tick\n", " [vise] SDK C shutdown\n",
    " [vise] SDK C++ init\n", " [vise] SDK C++ tick\n", " [vise] SDK C++ shutdown\n"
};
thread_local std::array<unsigned, End> seen{};

// The portable host emits OutputDebugStringA records. Count only these known
// lines on the calling thread in this process. Never consume the exception.
LONG CALLBACK Observe(EXCEPTION_POINTERS* data) {
    const auto& record = *data->ExceptionRecord;
    if (record.ExceptionCode == DBG_PRINTEXCEPTION_C && record.NumberParameters == 2) {
        const auto n = record.ExceptionInformation[0];
        const auto bytes = reinterpret_cast<const char*>(record.ExceptionInformation[1]);
        if (bytes && n > 1 && n <= 2112) {
            const std::string_view line(bytes, n - 1);
            for (size_t i = 0; i < suffixes.size(); ++i) {
                if (line.ends_with(suffixes[i])) ++seen[i];
            }
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void Check(bool ok, int line, const char* condition) {
    if (ok) return;
    std::fprintf(stderr, "FAIL %d: %s\nMessage counts:", line, condition);
    for (const auto n : seen) std::fprintf(stderr, " %u", n);
    std::fputc('\n', stderr);
    std::exit(1);
}
#define CHECK(x) Check(!!(x), __LINE__, #x)

void Stage(const fs::path& from, const fs::path& plugins, const char* stem) {
    const std::string id(stem);
    const auto name = id + ".asi";
    CHECK(!GetModuleHandleA(name.c_str()));
    CHECK(fs::copy_file(from / name, plugins / name));
    std::ofstream manifest(plugins / (id + ".shvi.json"));
    manifest << "{\"id\":\"" << id
             << "\",\"api\":\"vise\",\"capabilities\":[\"host.portable\",\"script_tick\"]}";
    manifest.close();
    CHECK(manifest.good());
}

void WarmUp(const shvi_host_v1& host) {
    const auto before = seen;
    for (unsigned i = 0; i < 29; ++i) CHECK(host.tick(SHVI_HOST_OFFLINE, 1) == SHVI_E_NOT_READY);
    CHECK(host.tick(SHVI_HOST_OFFLINE, 0) == SHVI_E_NOT_READY);
    CHECK(seen == before);
}

void CheckModules(bool loaded, bool consumers) {
    CHECK((GetModuleHandleW(L"hello.asi") != nullptr) == loaded);
    CHECK((GetModuleHandleW(L"client-c.asi") != nullptr) == (loaded && consumers));
    CHECK((GetModuleHandleW(L"client-cpp.asi") != nullptr) == (loaded && consumers));
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 4) {
        std::fputs("Usage: public_plugin <runtime DLL> <built sample directory> legacy|suite|reject\n", stderr);
        return 2;
    }
    const std::wstring_view mode(argv[3]);
    const bool consumers = mode != L"legacy";
    const bool rejected = mode == L"reject";
    CHECK(!consumers || rejected || mode == L"suite");
    const unsigned expected = consumers ? 3u : 1u;
    const auto root = fs::current_path() /
        ("probe-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    CHECK(fs::create_directory(root));
    const auto target = root / "ScriptHookVI.dll";
    const auto plugins = root / "ScriptHookVI" / "plugins";
    CHECK(fs::create_directories(plugins));
    CHECK(fs::copy_file(argv[1], target));
    Stage(argv[2], plugins, "hello");
    if (consumers) {
        Stage(argv[2], plugins, "client-c");
        Stage(argv[2], plugins, "client-cpp");
    }

    CHECK(!GetModuleHandleW(L"ScriptHookVI.dll"));
    CHECK(!IsDebuggerPresent());
    auto observer = AddVectoredExceptionHandler(0, Observe);
    CHECK(observer);
    OutputDebugStringA("public_plugin log test\n");
    CHECK(seen[SelfTest] == 1);
    auto dll = LoadLibraryExW(target.c_str(), nullptr,
                              LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(dll);
    const auto* host = static_cast<const shvi_host_v1*>(shvi_find_service(SHVI_HOST_SERVICE, 1));
    const auto* runtime = static_cast<const shvi_runtime_v1*>(shvi_find_service(SHVI_RUNTIME_SERVICE, 1));
    CHECK(host && host->abi_major == 1 && host->size >= sizeof(*host));
    CHECK(runtime && runtime->abi_major == 1 && runtime->size >= sizeof(*runtime));
    for (unsigned pass = 1; pass <= 2; ++pass) {
        seen.fill(0);
        CHECK(host->start(700u + pass) == SHVI_OK);
        shvi_session_v1 session{};
        CHECK(runtime->session(&session) == SHVI_OK);
        CHECK(session.build == 700u + pass && session.natives == 0);
        CHECK(runtime->has("host.portable") && !runtime->has("host.larp") && !runtime->has("present"));
        CHECK(session.accepted + session.rejected == expected);
        for (unsigned index = 0; index < expected; ++index) {
            shvi_plugin_v1 record{};
            CHECK(runtime->plugin(index, &record) == SHVI_OK);
            std::printf("%s pass=%u %s result=%d %s\n",
                        session.runtime, pass, record.file, record.result, record.reason);
            CHECK((record.result == SHVI_OK) == !rejected);
        }
        CHECK(session.accepted == (rejected ? 0u : expected));
        CheckModules(!rejected, consumers);
        CHECK(seen[HelloInit] == (rejected ? 0u : 1u));
        CHECK(seen[CInit] == (consumers && !rejected ? 1u : 0u));
        CHECK(seen[CppInit] == seen[CInit]);
        CHECK(!seen[HelloTick] && !seen[CTick] && !seen[CppTick]);
        WarmUp(*host);
        const unsigned ticks = rejected ? 1u : 600u;
        for (unsigned n = 1; n <= ticks; ++n) {
            if (n == 301) {
                CHECK(host->tick(SHVI_HOST_UNKNOWN, 1) == SHVI_E_NOT_READY);
                WarmUp(*host);
            }
            if (consumers && n > 1) {
                // Both SDK consumers log only for strictly positive delta time.
                const auto previous = GetTickCount64();
                while (GetTickCount64() == previous) Sleep(1);
            }
            CHECK(host->tick(SHVI_HOST_OFFLINE, 1) == SHVI_OK);
            unsigned hello = n;
            if (consumers && n > 3) hello = 3 + n / 600;
            CHECK(seen[HelloTick] == (rejected ? 0 : hello));
            CHECK(seen[CTick] == (consumers ? n - 1 : 0));
            CHECK(seen[CppTick] == seen[CTick]);
        }
        CHECK(runtime->session(&session) == SHVI_OK && session.ticks == ticks);
        CHECK(!seen[CStop] && !seen[CppStop]);
        if (pass == 2) {
            const auto before = seen;
            CHECK(host->tick(SHVI_HOST_TRANSITION, 0) == SHVI_E_BLOCKED);
            CHECK(host->tick(SHVI_HOST_OFFLINE, 1) == SHVI_E_BLOCKED);
            CHECK(seen == before);
        }
        CHECK(host->stop() == SHVI_OK);
        CHECK(seen[CStop] == (consumers && !rejected ? 1u : 0u));
        CHECK(seen[CppStop] == seen[CStop]);
        CheckModules(false, consumers);
        CHECK(runtime->session(&session) == SHVI_OK && session.state == SHVI_SESSION_IDLE);
        std::printf("pass=%u host_ticks=%u hello_logs=%u C_logs=%u C++_logs=%u shutdown_logs=%u\n",
                    pass, ticks, seen[HelloTick], seen[CTick], seen[CppTick], seen[CStop] + seen[CppStop]);
    }
    CHECK(FreeLibrary(dll));
    CHECK(RemoveVectoredExceptionHandler(observer));
    std::puts(rejected ? "PASS: rejected all three samples without callbacks"
                       : "PASS: registration, callback cadence, pause, shutdown and module release");
    return 0;
}
