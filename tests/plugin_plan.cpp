// Offline file fixtures only. No ASI is opened as a module.
#include "core/plugin_plan.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
namespace fs = std::filesystem;
using namespace shvi::plugins;

const Host host{1, 18, 1794606036, {"script_tick", "natives", "keyboard", "entities", "host.larp"}};
int checks = 0;

void Check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
    ++checks;
}

struct Fixture {
    fs::path dir;
    std::vector<std::wstring> names;

    Fixture() {
        static int serial{};
        dir = fs::current_path() / ("plan-test-" + std::to_string(GetCurrentProcessId()) + "-" +
                                    std::to_string(GetTickCount64()) + "-" + std::to_string(++serial));
        if (!fs::create_directory(dir)) throw std::runtime_error("test directory already exists");
    }

    ~Fixture() {
        std::error_code ec;
        // Only remove entries immediately inside this fixture, including links themselves.
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            fs::remove(it->path(), ec);
        fs::remove(dir, ec);
    }

    void Write(const std::wstring& name, std::string_view bytes) const {
        std::ofstream file(dir / name, std::ios::binary);
        file << bytes;
        file.close();
        if (!file) throw std::runtime_error("fixture write failed");
    }

    void Add(const std::wstring& stem, std::string_view json = {}) {
        names.push_back(stem + L".asi");
        Write(names.back(), "inert test file");
        if (!json.empty()) Write(stem + L".shvi.json", json);
    }

    Plan Run(const Host& h = host) const {
        auto result = BuildPlan(dir, names, h);
        Check(result.load.size() + result.rejected.size() == names.size(), "a candidate vanished");
        return result;
    }
};

std::vector<std::string> Loaded(const Plan& p) {
    std::vector<std::string> ids;
    for (const auto& item : p.load) {
        Check(item.reason.empty(), "a rejected entry was scheduled");
        ids.push_back(item.id);
    }
    return ids;
}

void Rejected(const Plan& plan, std::wstring_view file, std::string_view reason) {
    auto it = std::find_if(plan.rejected.begin(), plan.rejected.end(), [&](auto& e) { return e.name == file; });
    Check(it != plan.rejected.end(), "expected plugin was not rejected");
    Check(it->reason.find(reason) != std::string::npos, "unexpected rejection: " + it->reason);
}

void Legacy() {
    Fixture f;
    Check(!HasManifests(f.dir) && !f.Run().hasManifests, "empty plugin directory");
    f.Add(L"Zulu");
    f.Add(L"Alpha");
    f.Add(L"Morning Ride");
    f.Add(L"\u96ea");
    f.Write(L"unrelated.json", "{");
    auto p = f.Run();
    Check(!p.hasManifests && p.load.size() == 4, "legacy plugin was blocked");
    Check(p.load.front().id == "alpha" && p.load.front().version == "0.0.0" &&
          p.load.front().api == "auto" && !p.load.front().hasManifest, "legacy defaults");
    Check(p.load[1].id.starts_with('@') && p.load[3].id.starts_with('@'), "legacy private IDs");
    for (const auto& entry : p.load)
        Check(LegacyId(entry.name) == entry.id, "reload ID differs from initial discovery");
    Check(LegacyId(L"Multi.Stem.ASI") == "multi.stem" && LegacyId(L"..\\escape.asi").empty() &&
          LegacyId(L"x.dll").empty(), "hot reload file names");
    f.Write(L"unrelated.SHVI.JSON", "{");
    Check(HasManifests(f.dir) && f.Run().hasManifests, "an orphan did not suppress reload");
    Check(f.Run().load.size() == 4, "orphan sidecar affected unrelated files");
}

void DependencyOrder() {
    Fixture f;
    f.Add(L"Z.provider");
    f.Write(L"Z.provider.SHVI.JSON", "\xef\xbb\xbf" R"({"id":"Audio.Mix","version":"1.10.0","api":"shvi"})");
    f.Add(L"b", R"({"dependencies":{"A":"*","legacy":"*"}})");
    f.Add(L"a", R"({"id":"A","dependencies":{"audio.MIX":"1.9.20"},"api":"vise",
                      "minAbi":"1.18","gameBuild":1794606036,"capabilities":["NATIVES","host.larp"]})");
    f.Add(L"legacy");
    f.Add(L"zz");
    auto p = f.Run();
    const std::vector<std::string> expected{"legacy", "audio.mix", "a", "b", "zz"};
    Check(HasManifests(f.dir) && p.hasManifests && Loaded(p) == expected, "unstable dependency order");
    Check(p.load[1].hasManifest && p.load[1].api == "shvi" && p.load[1].version == "1.10.0", "provider metadata");
    Check(p.load[2].api == "vise" && p.load[2].capabilities == std::vector<std::string>{"host.larp", "natives"},
          "capability declaration not preserved");
    Check(p.load[3].dependencies == std::vector<std::string>{"a", "legacy"}, "runtime dependency IDs");
    std::reverse(f.names.begin(), f.names.end());
    Check(Loaded(f.Run()) == expected, "order changed with input enumeration");
}

void HostRequirements() {
    Fixture f;
    f.Add(L"base", R"({"version":"2.1.3","minAbi":"1.9","capabilities":["script_tick"]})");
    f.Add(L"old", R"({"dependencies":{"base":"2.1.4"}})");
    f.Add(L"consumer", R"({"dependencies":{"OLD":"*"}})");
    f.Add(L"badMajor", R"({"minAbi":"2.0"})");
    f.Add(L"badMinor", R"({"minAbi":"1.19"})");
    f.Add(L"badBuild", R"({"gameBuild":1794606037})");
    f.Add(L"portable", R"({"capabilities":["host.portable"]})");
    f.Add(L"new", R"({"dependencies":{"base":"2.1.3"}})");
    f.Add(L"wrong_cap", R"({"capabilities":["missing"]})");
    auto p = f.Run();
    Check(Loaded(p) == std::vector<std::string>{"base", "new"}, "incompatible plugin scheduled");
    Rejected(p, L"old.asi", "base >= 2.1.4");
    Rejected(p, L"consumer.asi", "dependency unavailable: old");
    Rejected(p, L"badMajor.asi", "ABI 2.0");
    Rejected(p, L"badMinor.asi", "ABI 1.19");
    Rejected(p, L"badBuild.asi", "game build 1794606037");
    Rejected(p, L"wrong_cap.asi", "missing host capability: missing");
    Rejected(p, L"portable.asi", "host.portable");
    Host portable{1, 18, 0, {"SCRIPT_TICK", "host.portable"}};
    auto other = f.Run(portable);
    Check(other.load.back().id == "portable" && other.load.back().capabilities.front() == "host.portable",
          "explicit portable opt-in missing");
}

void RunnerVariants() {
    Fixture variants;
    for (const auto* name : {"larp", "vodka", "darner", "victory", "vise", "portable"}) {
        const std::string family(name);
        variants.Add(std::wstring(family.begin(), family.end()),
            R"({"id":"shared","capabilities":["host.)" + family + R"("]})");
    }
    variants.Add(L"client", R"({"dependencies":{"shared":"*"},"capabilities":["host.integrated"]})");
    variants.Add(L"impossible", R"({"id":"shared","capabilities":["host.larp","host.darner"]})");
    for (const auto* name : {"larp", "vodka", "darner", "victory"}) {
        const std::string family(name);
        const Host selected{1, 18, 1794606036, {"host.integrated", "host." + family}};
        const auto plan = variants.Run(selected);
        Check(Loaded(plan) == std::vector<std::string>{"shared", "client"}, "runner variant selection");
        Check(plan.load[0].name == std::wstring(family.begin(), family.end()) + L".asi", "wrong runner");
        Rejected(plan, L"impossible.asi", "missing host capability");
    }
    variants.Add(L"both", R"({"id":"shared","capabilities":["host.integrated"]})");
    const auto ambiguous = variants.Run({1, 18, 1794606036, {"host.integrated", "host.larp"}});
    Check(ambiguous.load.empty(), "overlapping runner variants must not start");
    Rejected(ambiguous, L"larp.asi", "duplicate plugin ID");
    Rejected(ambiguous, L"both.asi", "duplicate plugin ID");
}

void BuildVariants() {
    Fixture f;
    f.Add(L"first", R"({"id":"map","gameBuilds":[732,733]})");
    f.Add(L"second", R"({"id":"map","gameBuild":734})");
    f.Add(L"consumer", R"({"dependencies":{"map":"*"}})");
    Host local = host;
    for (auto key : {732u, 733u, 734u}) {
        local.gameBuild = key;
        const auto p = f.Run(local);
        Check(Loaded(p) == std::vector<std::string>{"map","consumer"}, "variant not selected");
        Check(p.load[0].name == (key == 734 ? L"second.asi" : L"first.asi"), "wrong build selected");
    }
    local.gameBuild = 735;
    Check(f.Run(local).load.empty(), "unknown build selected a variant");
    f.Add(L"overlap", R"({"id":"map","gameBuilds":[734,736]})");
    local.gameBuild = 734;
    Check(f.Run(local).load.empty(), "overlapping variants selected a provider");
    for (auto body : {R"({"gameBuilds":[]})", R"({"gameBuilds":[734,734]})",
                      R"({"gameBuilds":[0,734]})", R"({"gameBuilds":734})",
                      R"({"gameBuilds":[true]})", R"({"gameBuilds":[734,"735"]})",
                      R"({"gameBuild":734,"gameBuilds":[734]})", R"({"gameBuilds":[734],"gameBuild":734})"}) {
        Fixture invalid;
        invalid.Add(L"bad", body);
        Check(invalid.Run(local).load.empty(), "invalid build list accepted");
    }
}

void BadGraph() {
    Fixture f;
    f.Add(L"a", R"({"dependencies":{"b":"*"}})");
    f.Add(L"b", R"({"dependencies":{"A":"*"}})");
    f.Add(L"before", R"({"dependencies":{"a":"*"}})");
    f.Add(L"self", R"({"dependencies":{"self":"*"}})");
    f.Add(L"chain", R"({"dependencies":{"before":"*"}})");
    f.Add(L"bad", R"({"dependencies":{"nonexistent":"*"},"conflicts":["ok"]})");
    f.Add(L"off", R"({"enabled":false,"conflicts":["ok"]})");
    f.Add(L"requiresOff", R"({"dependencies":{"off":"*"}})");
    f.Add(L"x", R"({"id":"same"})");
    f.Add(L"y", R"({"id":"SAME"})");
    f.Add(L"z", R"({"dependencies":{"same":"*"}})");
    f.Add(L"ok", R"({"conflicts":["off","absent","before"]})");
    auto p = f.Run();
    Check(Loaded(p) == std::vector<std::string>{"ok"}, "a broken chain affected independent plugins");
    Rejected(p, L"self.asi", "cycle");
    Rejected(p, L"a.asi", "cycle");
    Rejected(p, L"b.asi", "cycle");
    Rejected(p, L"before.asi", "unavailable: a");
    Rejected(p, L"chain.asi", "unavailable: before");
    Rejected(p, L"bad.asi", "nonexistent");
    Rejected(p, L"off.asi", "disabled");
    Rejected(p, L"requiresOff.asi", "dependency: off");
    Rejected(p, L"x.asi", "duplicate plugin ID: same");
    Rejected(p, L"y.asi", "duplicate plugin ID: same");
    Rejected(p, L"z.asi", "unavailable: same");
}

void InterfaceEligibility() {
    Fixture f;
    f.Add(L"healthy", R"({"id":"target","capabilities":["HOST.PORTABLE"]})");
    f.Add(L"ineligible", R"({"conflicts":["target"]})");
    f.Add(L"duplicate", R"({"id":"target"})");
    f.Add(L"legacy");
    f.Add(L"guest", R"({"api":"vise","capabilities":["host.portable"],"conflicts":["target"]})");
    f.Add(L"consumer", R"({"capabilities":["host.portable"],"dependencies":{"guest":"*"}})");
    Host portable{1, 18, 42, {"HOST.PORTABLE", "script_tick"}, false};
    const auto p = f.Run(portable);
    Check(Loaded(p) == std::vector<std::string>{"target"}, "ineligible interface vetoed a valid plugin");
    Rejected(p, L"legacy.asi", "host.portable opt-in");
    Rejected(p, L"duplicate.asi", "host.portable opt-in");
    Rejected(p, L"ineligible.asi", "host.portable opt-in");
    Rejected(p, L"guest.asi", "VISE already owns");
    Rejected(p, L"consumer.asi", "dependency: guest");
    portable.allowViseGuest = true;
    const auto allowed = f.Run(portable);
    Rejected(allowed, L"guest.asi", "conflicts with target");
    Rejected(allowed, L"healthy.asi", "conflicts with guest");

    Fixture external;
    external.Add(L"normal");
    external.Add(L"unavailable", R"({"api":"vise","conflicts":["normal"]})");
    const auto externalPlan = external.Run({1, 18, 42, {"host.vise", "script_tick"}, false});
    Check(Loaded(externalPlan) == std::vector<std::string>{"normal"}, "external VISE ownership");
    Rejected(externalPlan, L"unavailable.asi", "VISE already owns");
}

void Conflicts() {
    Fixture f;
    f.Add(L"x", R"({"conflicts":["Y"]})");
    f.Add(L"y", R"({"conflicts":["z"]})");
    f.Add(L"z");
    f.Add(L"client", R"({"dependencies":{"Y":"*"}})");
    f.Add(L"ok");
    auto p = f.Run();
    Check(Loaded(p) == std::vector<std::string>{"ok"}, "conflict resolution did not consider all pairs");
    Rejected(p, L"x.asi", "conflicts with y");
    Rejected(p, L"y.asi", "conflicts with x");
    Rejected(p, L"z.asi", "conflicts with y");
    Rejected(p, L"client.asi", "dependency unavailable: y");
}

void Malformed() {
    Fixture f;
    f.Add(L"test");
    for (const char* bytes : {
             "", "{", "null", "[]", "{} {}", R"({"enabled":1})", R"({"enabled":true,"enabled":false})",
             R"({"enabled":true,"en\u0061bled":true})", R"({"version":1})", R"({"version":"1.2"})",
             R"({"version":"1.2.3-beta"})", R"({"version":"1.2.4294967296"})", R"({"id":"\u041z"})",
             R"({"id":"a\u0000b"})", R"({"id":"../a"})", R"({"id":"bad id"})", R"({"id":null})",
             R"({"path":"outside.asi"})", R"({"minAbi":1.2})", R"({"minAbi":"1.02"})", R"({"minAbi":"0.1"})",
             R"({"gameBuild":0009})", R"({"gameBuild":"1"})", R"({"gameBuild":1e4})", R"({"gameBuild":+9})",
             R"({"gameBuild":0})", R"({"gameBuild":4294967296})", R"({"api":"VISE"})", R"({"api":false})",
             R"({"dependencies":[]})", R"({"dependencies":{"a":"*","A":"*"}})", R"({"dependencies":{"a":1}})",
             R"({"dependencies":{"x":"*"},"conflicts":["x"]})", R"({"conflicts":["test"]})",
             R"({"conflicts":["a","A"]})", R"({"capabilities":["host.larp","HOST.LARP"]})",
             R"({"capabilities":[null]})", R"({"capabilities":"keyboard"})"}) {
        f.Write(L"test.shvi.json", bytes);
        const auto p = f.Run();
        Check(p.hasManifests && p.load.empty() && p.rejected.front().hasManifest && !p.rejected.front().reason.empty(),
              std::string("malformed manifest accepted: ") + bytes);
    }
    f.Write(L"test.shvi.json", std::string(65537, ' '));
    Rejected(f.Run(), L"test.asi", "64 KiB");
    f.Write(L"test.shvi.json", R"({"id":"\u0041","api":"auto"})");
    Check(Loaded(f.Run()) == std::vector<std::string>{"a"}, "valid Unicode escape was rejected");
}

void UnsafePaths() {
    Fixture f;
    f.Add(L"valid");
    f.names.insert(f.names.end(), {L"..\\valid.asi", L"sub/valid.asi", L"C:\\valid.asi", L"test:alt.asi",
                                   L".hidden.asi", L"nul.asi", L"bad.exe", L"missing.asi", L"COM1.test.asi"});
    Check(Loaded(f.Run()) == std::vector<std::string>{"valid"}, "untrusted file name reached load order");
    auto dupe = BuildPlan(f.dir, {L"valid.asi", L"VALID.ASI"}, host);
    Check(dupe.load.empty() && dupe.rejected.size() == 2, "duplicate file name");
    auto missing = BuildPlan(f.dir / "missing", {L"a.asi"}, host);
    Check(missing.load.empty() && missing.hasManifests && HasManifests(f.dir / "missing"), "directory scan failure");
    fs::create_directory(f.dir / L"valid.shvi.json");
    Rejected(f.Run(), L"valid.asi", "manifest");
    f.Add(L"other");
    f.Write(L"target.json", "{}");
    std::error_code ec;
    fs::create_symlink(f.dir / "target.json", f.dir / "other.shvi.json", ec);
    if (!ec) {
        Rejected(f.Run(), L"other.asi", "linked");
    } else if (ec.value() == ERROR_PRIVILEGE_NOT_HELD) {
        std::cout << "Link test skipped. This account cannot create the fixture (" << ec.value() << ").\n";
    } else {
        throw std::runtime_error("failed to prepare symlink fixture: " + ec.message());
    }
}

void Boundaries() {
    Fixture f;
    f.Add(L"limited", std::string(65534, ' ') + "{}");
    Check(f.Run().load.size() == 1, "64 KiB manifest rejected");
    std::string text = "{\"conflicts\":[";
    for (int i = 0; i < 128; ++i) {
        if (i) text += ',';
        text += "\"item" + std::to_string(i) + "\"";
    }
    f.Write(L"limited.shvi.json", text + "]}");
    Check(f.Run().load.size() == 1, "128 conflicts rejected");
    f.Write(L"limited.shvi.json", text + ",\"overflow\"]}");
    Rejected(f.Run(), L"limited.asi", "conflicts");

    HANDLE lock = CreateFileW((f.dir / L"limited.shvi.json").c_str(), GENERIC_READ, 0, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(lock != INVALID_HANDLE_VALUE, "failed to open locked manifest fixture");
    auto plan = BuildPlan(f.dir, f.names, host);
    CloseHandle(lock);
    Rejected(plan, L"limited.asi", "unreadable");
    Check(plan.hasManifests && plan.load.empty(), "locked sidecar was treated as absent");
}

}  // namespace

int main() {
    try {
        Legacy();
        DependencyOrder();
        HostRequirements();
        RunnerVariants();
        BuildVariants();
        InterfaceEligibility();
        BadGraph();
        Conflicts();
        Malformed();
        UnsafePaths();
        Boundaries();
        std::cout << "Plugin plan checks passed: " << checks << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Plugin plan check failed: " << e.what() << '\n';
        return 1;
    }
}
