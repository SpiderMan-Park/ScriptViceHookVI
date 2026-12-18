// Load the compiled ASI through its public entry points in a test-only DLL.
// Use the production planner, scheduler and guard with a synthetic clock.
void CheckRunnerSession(Profile& profile, std::string_view expected, const wchar_t* directory) {
    namespace fs = std::filesystem;
    using runner::Family;
    const struct {
        Family family;
        const char* name;
        const wchar_t* image;
    } cases[] = {
        {Family::Larp, "larp", L"larp-image-test.dll"},
        {Family::Vodka, "vodka", L"vodka-image-test.dll"},
        {Family::Darner, "darner", L"darner-image-test.dll"},
        {Family::Victory, "victory", L"victory-image-test.dll"},
    };
    for (const auto& item : cases) if (expected == item.name) g->family = item.family;
    EXPECT(g->family != Family::None);
    const auto rule = ModsFolderImageRule(g->family);
    for (const auto& item : cases) {
        const bool allowed = g->family == item.family ||
            (g->family == Family::Vodka && item.family == Family::Larp);
        EXPECT(title::PickGameImage({{123, profiles::scarlett.bytes, item.image, ""}}, rule).has_value() == allowed);
        EXPECT(!title::PickGameImage({{123, 100, item.image, ""}}, rule));
    }
    EXPECT(title::PickGameImage({{123, profiles::scarlett.bytes, L"test.dll", "game_scarlett_master.pdb"}}, rule));
    EXPECT(!title::PickGameImage({{123, profiles::scarlett.bytes, L"other.dll", ""}}, rule));

    const fs::path root(directory);
    const auto path = root / "fixture.log";
    shvi::log::Init(path.wstring());
    SHVI_LOG("SYNTHETIC PROFILE TEST. No gameplay data.");
    g->host.shviDir = root.wstring();
    g->profileId = profiles::scarlett.id;
    g->pluginDir = (root / L"plugins").wstring();
    g->boundCount = 1;
    LoadPlugins();
    RecordCount();
    EXPECT(g->accepted == 1 && !g->rejected && g->plugins.size() == 1);
    EXPECT(g->plugins.front().id == "example.session-probe" && g->freezeReload);
    const auto* service = static_cast<const shvi_runtime_v1*>(
        shvi_query_service(SHVI_RUNTIME_SERVICE, SHVI_RUNTIME_ABI_MAJOR));
    EXPECT(service && service->has("host.integrated"));
    EXPECT(!service->has("host.vise") && !service->has("host.portable"));
    for (const auto& item : cases)
        EXPECT((service->has((std::string("host.") + item.name).c_str()) != 0) == (expected == item.name));
    shvi_session_v1 session{};
    EXPECT(service->session(&session) == SHVI_OK && session.state == SHVI_SESSION_LOADING);
    EXPECT(expected == session.host);
    EXPECT(g->tickCallbacks.Size() == 1);
    const bool wasFiber = IsThreadAFiber() != FALSE;
    for (int i = 0; i < OnlineGuard::kArmTicks - 1; ++i) OnTick();
    EXPECT(!Profile::timerReads && !g->frameNo);
    OnTick();
    EXPECT(g->frameNo == 1 && Profile::timerReads == 1 && g->scheduler.Live() == 1);
    profile.state = GameMode::Unknown;
    OnTick();
    EXPECT(service->session(&session) == SHVI_OK && session.state == SHVI_SESSION_PAUSED);
    profile.state = GameMode::Offline;
    for (int i = 0; i < OnlineGuard::kArmTicks - 1; ++i) OnTick();
    EXPECT(g->frameNo == 1 && g->scheduler.Live() == 1);
    OnTick();
    EXPECT(g->frameNo == 2 && !g->scheduler.Live());
    for (int i = 2; i < 119; ++i) OnTick();
    EXPECT(g->frameNo == 119 && Profile::timerReads == 1);
    Profile::timer += 2000;
    OnTick();
    EXPECT(g->frameNo == 120 && Profile::timerReads == 2);
    profile.state = GameMode::Transition;
    OnTick();
    EXPECT(service->session(&session) == SHVI_OK && session.state == SHVI_SESSION_BLOCKED);
    EXPECT(!session.natives && session.ticks == 120);
    EXPECT(UnloadPlugin(g->plugins.front()));
    EXPECT(!GetModuleHandleW(L"SessionProbe.asi") && !g->tickCallbacks.Size() && !g->scheduler.Live());
    if (!wasFiber && IsThreadAFiber()) EXPECT(ConvertFiberToThread());
    WithdrawServices();
    resources::Stop();
    mount::Stop();
    shvi::log::Init({});
    std::ifstream log(path);
    const std::string text((std::istreambuf_iterator<char>(log)), {});
    const auto first = text.find("story tick completed:");
    const auto pass = text.find("[plugin] SessionProbe PASS host=" + std::string(expected));
    const auto last = text.rfind("story tick completed:");
    EXPECT(first < pass && pass < last && last != std::string::npos);
    EXPECT(text.find("ticks=1 accepted=1", first) < pass);
    EXPECT(text.find("ticks=120 accepted=1", last) != std::string::npos);
    EXPECT(text.find("SessionProbe FAIL") == std::string::npos);
    EXPECT(text.find("ticks=120 resumed=1 timer=3421..5421 reason=timer-advanced") != std::string::npos);
    std::printf("PASS: %d checks for synthetic session on %s\n", checks, session.host);
}
