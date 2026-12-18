// Opt-in integration test. The external loader can also be paired with a
// verified host-check function built separately from the editor sources.
// The test supplies an isolated plugin directory, a synthetic profile and a stub core.
#include "core/core_main.cpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string_view>

using namespace shvi;
namespace fs = std::filesystem;

#ifdef SHVI_DUET_CHECK_CORE
extern "C" int core_host_check(const vise_host_api_v1*);
extern const uint64_t duetNativeIds[26];
#endif

namespace {
#define CHECK(...) do { \
    if (!(__VA_ARGS__)) { \
        std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
        std::exit(1); \
    } \
} while (false)

struct FixtureState {
    fs::path directory;
    unsigned checks{}, starts{}, updates{}, stops{}, timers{};
    bool failed{};
} events;

struct OfflineProfile final : GameProfile {
    Readiness readiness = Readiness::Ready;
    GameMode mode = GameMode::Offline;
    const char* Name() const override { return "duet-fixture"; }
    bool Matches(const HostInfo&) const override { return false; }
    std::uint32_t Build() const override { return 1794606036u; }
    std::vector<std::wstring_view> AntiCheatModules() const override { return {}; }
    std::vector<std::wstring_view> OnlineCommandLineFlags() const override { return {}; }
    ResolveResult Resolve(const HostInfo&, const pe::Module&, std::string*) override {
        return ResolveResult::Unsupported;
    }
    bool InstallTick(TickFn) override { return false; }
    void RemoveTick() override {}
    Readiness GameReady() override { return readiness; }
    GameMode QueryMode(Invoker&) override { return mode; }
    NativeTarget FindTarget(std::uint64_t key) override {
        if (key != EngineHash("GET_GAME_TIMER")) return {};
        return NativeTarget{[](rage::NativeCallContext* context) {
            *reinterpret_cast<std::uint64_t*>(context->ret) = 10000u + ++events.timers;
        }};
    }
};

void writeFile(const fs::path& file, const char* contents) {
    CHECK(!fs::exists(file));
    std::ofstream out(file, std::ios::binary);
    out << contents;
    out.close();
    CHECK(out.good());
}

std::string readFile(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    CHECK(in.good());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void stageLibrary(const fs::path& library) {
    const auto npc = library / "Characters" / "demo";
    const auto kit = library / "Characters" / "sample";
    CHECK(fs::create_directories(npc));
    CHECK(fs::create_directories(kit / "content/stream"));
    CHECK(fs::create_directories(kit / "content/platform"));
    writeFile(npc / "manifest.json", R"({
        "schema":1,"id":"demo","title":"Sample NPC","author":"Fixture","version":"1.0.0",
        "type":"npc","sex":"female","model":"offline_npc","targets":["lucia"]
    })");
    writeFile(kit / "manifest.json", R"({
        "schema":1,"id":"sample","title":"Sample Kit","author":"Fixture","version":"1.0.0",
        "type":"kit","sex":"male","model":"offline_kit","targets":["jason"],
        "files":{
            "stream/offline_kit.zkit":"27876f165da6e98cfd481acf3e385c1fffed064bd169ecfdedf660086828b026",
            "platform/sample.zmt":"a34635ff69a053211ed0093ddfc8b064ae7899ce34cbfa82f70c375bda05d815"
        }
    })");
    writeFile(kit / "kit.json", "{}");
    // These are short text payloads, never game assets.
    writeFile(kit / "content/stream/offline_kit.zkit", "stream fixture bytes");
    writeFile(kit / "content/platform/sample.zmt", "platform fixture bytes");
}

void verifyLibrary(const fs::path& library) {
    const auto index = readFile(library / "active.tsv");
    CHECK(index.starts_with("DUET-MOUNT-1\t") && index.find("\nsample\t") != std::string::npos);
    CHECK(index.find("\n!\t") == std::string::npos);
    CHECK(readFile(library / "Mount/stream/offline_kit.zkit") == "stream fixture bytes");
    CHECK(readFile(library / "Mount/platform/sample.zmt") == "platform fixture bytes");
}

enum class Case { NoNatives, Normal, Conflict };

void run(const fs::path& binaries, const fs::path& testRoot, Case mode) {
    const bool denied = mode == Case::NoNatives;
    const auto folder = testRoot / (denied ? "deny" : mode == Case::Normal ? "ok" : "late");
    const auto plugins = folder / "plugins";
    const auto cores = plugins / "duet_core";
    CHECK(!fs::exists(folder));
    CHECK(fs::create_directories(cores));
    CHECK(fs::copy_file(binaries / SHVI_DUET_TEST_ASI, plugins / "duet.asi"));
    CHECK(fs::copy_file(binaries / SHVI_DUET_TEST_STUB, cores / "duet_core.dll"));
    writeFile(plugins / "duet.shvi.json", R"({
        "id":"fixture.duet","api":"vise","capabilities":["host.larp","script_tick"],
        "gameBuild":1794606036
    })");
    stageLibrary(plugins / "DUET");

    events = {};
    events.directory = plugins;
    auto core = std::make_unique<Core>();
    g = core.get();
    g_pluginsRun = false;
    g->host.shviDir = folder.wstring();
    g->family = runner::Family::Larp;
    g->pluginDir = plugins.wstring();
    auto profile = std::make_unique<OfflineProfile>();
    auto* model = profile.get();
    g->profile = std::move(profile);
    g->invoker = std::make_unique<Invoker>([model](std::uint64_t key) { return model->FindTarget(key); });
    g->invoker->SetGate([] { return g->guard.Allowed(); });
    g->scheduler.SetBoundary(ResetDispatch);
    if (!denied) {
        g->bound.insert(EngineHash("GET_GAME_TIMER"));
        g->boundCount = 1;
    }

    LoadPlugins();
    RecordCount();
    CHECK(g->plugins.size() == 1 && g->freezeReload && !g->hot.on);
    auto& guest = g->plugins.front();
    CHECK(guest.module && guest.guest && guest.id == "fixture.duet");
#ifdef SHVI_DUET_CHECK_CORE
    const int check=core_host_check(&guest.guest->api);
    CHECK(check==(denied ? VISE_ERR_NOT_SUPPORTED : VISE_OK));
    const auto& db=shvi::db::Embedded();
    for (const auto id:duetNativeIds) {
        CHECK(db.Id(id)==id && db.Normalize(id) && !Conflict(db.Normalize(id)));
    }
    std::printf("Original DUET core_host_check returned %d. Verified 26 declared native IDs.\n",check);
#endif
    const auto log = readFile(plugins / "duet.log");
    std::printf("Loader output:\n%s", log.c_str());
    CHECK(!g->keys.Size() && !g->window.load());
    if (denied) {
        CHECK(guest.rc != SHVI_OK && g->accepted == 0 && g->rejected == 1);
        CHECK(!g->tickCallbacks.Size() && !events.checks);
        CHECK(log.find("no natives") != std::string::npos);
        CHECK(!fs::exists(plugins / "DUET/active.tsv"));
    } else {
        CHECK(guest.rc == SHVI_OK && g->accepted == 1 && g->rejected == 0);
        CHECK(g->tickCallbacks.Size() == 1);
        const auto& info = guest.guest->info;
        CHECK(std::string_view(info.version.data, info.version.len) == SHVI_DUET_TEST_VERSION);
        CHECK(log.find("DUET packs: 2 entries, 0 diagnostics, mount committed") != std::string::npos);
        verifyLibrary(plugins / "DUET");
        // Before the first permitted script tick, the loader cannot have started its core.
        for (int i = 0; i < OnlineGuard::kArmTicks - 1; ++i) OnTick();
        CHECK(!g->frameNo && !events.checks);
        model->readiness = Readiness::NotReady;
        OnTick();
        CHECK(!g->frameNo && !events.checks);
        model->readiness = Readiness::Ready;
        OnTick();
        CHECK(g->frameNo == 1 && !events.checks);
        // The real loader checks file stability against wall time, once per second.
        Sleep(1100);
        OnTick();
        CHECK(!events.failed && events.checks == 1 && events.starts == 1 && events.updates == 1);
        for (unsigned i = 1; i < 64; ++i) OnTick();
        CHECK(events.updates == 64 && events.timers == 64 && !events.stops);
        model->readiness = Readiness::Unknown;
        OnTick();
        CHECK(events.updates == 64 && !g_pluginsRun);
        model->readiness = Readiness::Ready;
        OnTick();
        CHECK(events.updates == 65 && events.timers == 65);
        if (mode == Case::Conflict) {
            // An inert marker added after discovery exercises DUET's own conflict policy.
            writeFile(plugins / "forma.asi", "test marker only");
            Sleep(1100);
            OnTick();
            CHECK(events.stops == 1 && events.updates == 65);
            CHECK(!GetModuleHandleW(L"forma.asi"));
            CHECK(readFile(plugins / "duet.log").find("Conflicting plugin") != std::string::npos);
            OnTick();
            CHECK(events.updates == 65);
        } else {
            model->mode = GameMode::Transition;
            OnTick();
            CHECK(g->guard.Latched() && events.updates == 65 && !events.stops);
            model->mode = GameMode::Offline;
            OnTick();
            CHECK(events.updates == 65);
        }
    }
    CHECK(UnloadPlugin(guest));
    CHECK(!GetModuleHandleW(L"duet.asi") && !g->tickCallbacks.Size() && !g->tickCallbacks.FaultCount());
    CHECK(!g->window.load() && !g->keys.Size());
    CHECK(!events.failed && events.checks == !denied && events.starts == !denied && events.stops == !denied);
    for (const auto& item : fs::directory_iterator(cores))
        CHECK(item.path().filename() == "duet_core.dll");
    std::printf("DUET %s: checks=%u init=%u stub_ticks=%u simulated_natives=%u shutdown=%u\n",
                denied ? "no natives" : mode == Case::Normal ? "normal" : "conflict",
                events.checks, events.starts, events.updates, events.timers, events.stops);
    WithdrawServices();
    resources::Stop();
    mount::Stop();
    g_pluginsRun = false;
    g = nullptr;
}
} // namespace

// The test core reports synchronously so unload and ordering remain observable.
extern "C" __declspec(dllexport) int shvi_duet_test_event(const char* event, const wchar_t* path,
                                                          std::uint64_t value) {
    using namespace std::literals;
    if (!event || !g || g->keys.Size() || g->window.load()) events.failed = true;
    else if (event == "check"sv) {
        if (++events.checks != 1 || events.starts || events.updates || events.stops) events.failed = true;
    } else if (event == "init"sv) {
        if (++events.starts != 1 || events.checks != 1 || !path || events.directory != path) events.failed = true;
    } else if (event == "tick"sv) {
        ++events.updates;
        if (events.starts != 1 || events.stops || value != 10000u + events.updates) events.failed = true;
    } else if (event == "shutdown"sv) {
        if (++events.stops != 1 || events.starts != 1 || !events.updates) events.failed = true;
    } else events.failed = true;
    return events.failed ? VISE_ERR_INTERNAL : VISE_OK;
}

int main() {
    CHECK(SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_APPLICATION_DIR));
    CHECK(!GetModuleHandleW(L"vise_core.dll") && !GetModuleHandleW(L"duet.asi"));
    wchar_t path[MAX_PATH]{};
    const auto length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    CHECK(length > 0 && length < MAX_PATH);
    const auto binaries = fs::path(path).parent_path();
    const auto testRoot = binaries / ("d-" + std::to_string(GetCurrentProcessId()) + "-" +
                                       std::to_string(GetTickCount64()));
    CHECK(testRoot.native().size() + 84 < MAX_PATH);
    CHECK(fs::create_directory(testRoot));
    CHECK(db::Embedded().Valid());
    run(binaries, testRoot, Case::NoNatives);
    run(binaries, testRoot, Case::Normal);
    run(binaries, testRoot, Case::Conflict);
    std::puts("PASS: source-built DUET loader, synthetic packs, guest callbacks and core teardown");
    return 0;
}
