// Use the production dispatch routines and an in-process fixture profile.
// The test runs entirely on synthetic world data. No game image is needed.
#include "core/core_main.cpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string_view>

using namespace shvi;

namespace {
int checks = 0;
#define EXPECT(...) do { \
    ++checks; \
    if (!(__VA_ARGS__)) { \
        std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
        std::exit(1); \
    } \
} while (false)

const shvi_api* api = nullptr;
constexpr uint64_t timerId = 0x582C0998B0981713ull;
constexpr uint64_t entityHigh = 0x1122334455667788ull;
constexpr char subtitle[] = "Caf\xc3\xa9";
constexpr char helpText[] = "R\xc3\xa9sum\xc3\xa9";
constexpr char drawLabel[] = "Overlay \xe2\x80\x94 60 fps";

struct Profile final : GameProfile {
    static inline uint32_t timer = 3421;
    static inline unsigned timerReads = 0;
    uint64_t memory[4]{}, pin = 0, counter = 0;
    uint32_t context = 0;
    bool sub = false, help = false, completed = false;
    Readiness ready = Readiness::Ready;
    GameMode state = GameMode::Offline;

    const char* Name() const override { return "fixture"; }
    bool Matches(const HostInfo&) const override { return false; }
    uint32_t Build() const override { return 1794606036; }
    std::vector<std::wstring_view> AntiCheatModules() const override { return {}; }
    std::vector<std::wstring_view> OnlineCommandLineFlags() const override { return {}; }
    ResolveResult Resolve(const HostInfo&, const pe::Module&, std::string*) override {
        return ResolveResult::Unsupported;
    }
    bool InstallTick(TickFn) override { return false; }
    void RemoveTick() override {}
    Readiness GameReady() override { return ready; }
    GameMode QueryMode(Invoker&) override { return state; }
    NativeTarget FindTarget(uint64_t h) override {
        if (h != EngineHash("GET_GAME_TIMER")) return {};
        return NativeTarget{[](rage::NativeCallContext* ctx) {
            ++timerReads;
            *reinterpret_cast<uint64_t*>(ctx->ret) = timer;
        }};
    }
    int WorldGetAll(uint32_t kind, uint64_t* refs, int max) override {
        if (kind > 2) return SHVI_E_UNSUPPORTED;
        if (max) {
            refs[0] = 0x55 + kind;
            refs[1] = entityHigh;
        }
        return 3;
    }
    void* EntityPtr(const uint64_t* ref) override {
        return ref[0] == 0x55 && ref[1] == entityHigh ? &counter : nullptr;
    }
    void* StaticPtr(uint32_t program, uint32_t module, uint32_t offset) override {
        if (program != 211 || module != 321 || offset >= sizeof memory) return nullptr;
        return reinterpret_cast<unsigned char*>(memory) + offset;
    }
    int CallScriptFunction(uint32_t program, uint32_t offset, const uint64_t* args, uint32_t count,
                           uint64_t* result, uint32_t returnCount) override {
        if (context != program || offset != 123 || count != 2 || returnCount != 1) return SHVI_E_INVALID_ARG;
        *result = args[0] + args[1];
        return SHVI_OK;
    }
    int PinScriptObject(uint64_t object, uint64_t* out) override {
        if (object != 1234) return SHVI_E_INVALID_ARG;
        *out = pin = 4312;
        return SHVI_OK;
    }
    int UnpinScriptObject(uint64_t id) override {
        if (id != pin) return SHVI_E_INVALID_ARG;
        pin = 0;
        return SHVI_OK;
    }
    int EnterScriptContext(uint32_t program) override {
        context = program;
        return SHVI_OK;
    }
    int LeaveScriptContext() override {
        if (!context) return SHVI_E_INVALID_ARG;
        context = 0;
        return SHVI_OK;
    }
    size_t EndScriptContexts() override {
        const bool wasOpen = context != 0;
        context = 0;
        return wasOpen;
    }
    int CallNativeTask(uint64_t hash, uint64_t type, const uint64_t* args, uint32_t count,
                       uint64_t* task) override {
        if (!context || type != 25 || count != 2 || args[0] != 40 || hash != EngineHash("GET_GAME_TIMER"))
            return SHVI_E_INVALID_ARG;
        *task = 1234;
        return SHVI_OK;
    }
    int TaskIsCompleted(uint64_t job, int32_t* done) override {
        if (job != 1234 || !pin) return SHVI_E_INVALID_ARG;
        *done = completed;
        return SHVI_OK;
    }
    int ShowSubtitle(const char* text, int32_t duration) override {
        sub = std::string_view(text) == subtitle && duration == 100;
        return sub ? SHVI_OK : SHVI_E_INVALID_ARG;
    }
    int ClearSubtitle() override {
        sub = false;
        return SHVI_OK;
    }
    int ShowHelp(const char* text, int32_t duration, uint64_t* id) override {
        *id = 811;
        help = duration == -1 && std::string_view(text) == helpText;
        return help ? SHVI_OK : SHVI_E_INVALID_ARG;
    }
    int ClearHelp(uint64_t id) override {
        if (id != 811) return SHVI_E_INVALID_ARG;
        help = false;
        return SHVI_OK;
    }
};

#ifdef SHVI_SESSION_DRIVER
#include "session_pipeline.inc"
#else
void drive(void* data) {
    auto& p = *static_cast<Profile*>(data);
    ++p.counter;
    EXPECT(api->native_exists(timerId));
    EXPECT(api->native_exists(EngineHash("MISC::GET_GAME_TIMER")));
    EXPECT(!api->native_exists(EngineHash("UNKNOWN_FIXTURE_NATIVE")));
    api->native_init(timerId);
    EXPECT(api->native_call()[0] == 3421 && shviLastError() == SHVI_OK);
    api->native_init(EngineHash("MISC::GET_GAME_TIMER"));
    EXPECT(api->native_call()[0] == 3421);

    shvi_entity_ref refs[2]{{}, {11, 22}};
    EXPECT(worldGetAllPeds(refs, 1) == 3 && refs[0].hi == entityHigh && refs[0].lo == 0x55);
    EXPECT(refs[1].lo == 11 && refs[1].hi == 22);
    EXPECT(shviEntityPtr(refs) == &p.counter);
    EXPECT(worldGetAllVehicles(refs, 1) == 3 && refs[0].lo == 0x56 && !api->entity_ptr(refs));
    EXPECT(worldGetAllObjects(refs, 1) == 3 && refs[0].lo == 0x57);
    EXPECT(api->world_get_all(SHVI_ENTITY_PICKUP, nullptr, 0) == SHVI_E_UNSUPPORTED);
    EXPECT(api->world_get_all(SHVI_ENTITY_OBJECT, nullptr, 1) == SHVI_E_INVALID_ARG);
    EXPECT(api->static_ptr(211, 321, 8) == &p.memory[1]);
    const int handle = shviStaticSlot(211, 321, 8);
    EXPECT(handle > 0 && getGlobalPtr(handle) == &p.memory[1] && !api->global_ptr(0));
    EXPECT(shviStaticSlot(211, 321, 8) == handle && shviStaticSlot(211, 321, 3) == -1);
    EXPECT(!getGlobalPtr(shviStaticSlot(211, 321, 32)));

    uint64_t args[] = {40, 2}, value = 0, job = 0, pin = 0, help = 0;
    EXPECT(api->script_context_enter(211) == SHVI_OK);
    EXPECT(api->script_function_call(211, 123, args, 2, &value, 1) == SHVI_OK && value == 42);
    EXPECT(api->script_context_leave() == SHVI_OK);
    EXPECT(api->script_context_enter(211) == SHVI_OK);
    EXPECT(api->script_native_task(timerId, 25, args, 2, &job) == SHVI_OK && job == 1234);
    EXPECT(api->script_object_pin(job, &pin) == SHVI_OK && pin == 4312);
    int32_t done = -1;
    EXPECT(api->script_task_is_completed(job, &done) == SHVI_OK && !done);
    EXPECT(api->hud_help_show(helpText, -1, &help) == SHVI_OK && p.help && help == 811);
    EXPECT(api->hud_subtitle_show(subtitle, 100) == SHVI_OK && p.sub);
    drawRect(0, 0, .1f, .1f, 0xFF0000FF);
    drawText(drawLabel, .1f, .15f, .03f, 0xFFFFFFFF, 0);

    api->script_wait(0);
    EXPECT(p.context == 0);
    EXPECT(api->script_task_is_completed(job, &done) == SHVI_OK && done == 1);
    EXPECT(api->script_object_unpin(pin) == SHVI_OK && !p.pin);
    EXPECT(api->hud_help_clear(help) == SHVI_OK && !p.help);
    EXPECT(api->hud_subtitle_clear() == SHVI_OK && !p.sub);
    ++p.counter;
    api->script_wait(0);
    ++p.counter; // Reaching this line after the online transition is a failure.
}
#include "vise_pipeline.inc"
#include "vise_contract.inc"
#endif
} // namespace

#ifdef SHVI_SESSION_DRIVER
extern "C" __declspec(dllexport) void check_synthetic_session(const char* family, const wchar_t* path) {
#else
int main(int argc,char** argv) {
#endif
    api = shvi_get_api(1);
    EXPECT(api && shvi_api_compatible(api));
    auto core = std::make_unique<Core>();
    g = core.get();
    auto owner = std::make_unique<Profile>();
    auto* p = owner.get();
    g->profile = std::move(owner);
    g->invoker = std::make_unique<Invoker>([p](uint64_t h) { return p->FindTarget(h); });
    g->invoker->SetGate([] { return g->guard.Allowed(); });
    EXPECT(db::Embedded().Valid());
    g->scheduler.SetBoundary(ResetDispatch);
    g->bound.insert(EngineHash("GET_GAME_TIMER"));
#ifdef SHVI_SESSION_DRIVER
    CheckRunnerSession(*p, family, path);
    g = nullptr;
#else
    if (argc==2 && std::string_view(argv[1])=="guest") {
        const int result=contract::Test();
        g=nullptr;
        return result;
    }
    ViseGuest guest(GetModuleHandleW(nullptr));
    guest_test::Start(guest);
    EXPECT(api->script_register(GetModuleHandleW(nullptr), drive, p) == SHVI_OK);

    for (int i = 0; i < OnlineGuard::kArmTicks - 1; ++i) OnTick();
    EXPECT(!p->counter);
    guest_test::Frame(0,0,0);
    p->ready = Readiness::NotReady;
    OnTick();
    EXPECT(p->counter == 0);
    p->ready = Readiness::Ready;
    OnTick();
    EXPECT(p->counter == 1 && p->context == 0 && p->pin == 4312);
    guest_test::Frame(1,1,1);
    const auto list = draw::List().Front();
    EXPECT(list && list->size() == 2 && list->at(1).text == drawLabel);
    EXPECT(!api->entity_ptr(nullptr) && api->world_get_all(0, nullptr, 0) == SHVI_E_NOT_READY);
    p->ready = Readiness::Unknown;
    OnTick();
    EXPECT(p->counter == 1);
    guest_test::Frame(1,1,1);
    p->completed = true;
    p->ready = Readiness::Ready;
    OnTick();
    EXPECT(p->counter == 2);
    guest_test::Frame(2,2,1);
    guest_test::Frame(2,2,1);
    p->state = GameMode::Online;
    OnTick();
    EXPECT(api->is_blocked() && p->counter == 2);
    guest_test::Frame(2,2,1);
    guest_test::Stop(guest);
    p->state = GameMode::Offline;
    for (int i = 0; i < 60; ++i) OnTick();
    EXPECT(p->counter == 2 && api->world_get_all(1, nullptr, 0) == SHVI_E_BLOCKED);
    g = nullptr;
    std::printf("PASS: %d checks for dispatch, world data, tasks, UTF-8 drawing and session guards\n", checks);
    return 0;
#endif
}
