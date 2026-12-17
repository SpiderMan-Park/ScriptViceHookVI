// Synthetic data packs only. Every path lives in a freshly created test folder.
#include "core/resource_service.h"

#include <windows.h>
#include <winioctl.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using shvi::resources::Api;
using shvi::resources::Start;
using shvi::resources::Stop;

namespace {
constexpr uint32_t build = 12345;
unsigned checks = 0;
#define CHECK(expr) do { \
    ++checks; \
    if (!(expr)) throw std::runtime_error(std::string("line ") + std::to_string(__LINE__) + ": " #expr); \
} while (false)

struct Fixture {
    fs::path dir = fs::current_path() /
        (L"resources-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    Fixture() { CHECK(fs::create_directory(dir)); }
    ~Fixture() {
        Stop();
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }
};

void Write(const fs::path& path, std::string_view bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
    CHECK(file.good());
}

void Pack(const fs::path& root, const std::string& id, std::string fields = {},
          std::string files = R"({"shared/title":"value.txt"})", std::string_view data = "fixture") {
    const auto folder = root / "packs" / id;
    Write(folder / "pack.json", R"({"format":1,"id":")" + id + R"(","version":"1.0.0","files":)" +
        files + (fields.empty() ? "" : "," + fields) + "}");
    Write(folder / "value.txt", data);
}

shvi_resources_summary_v1 Summary() {
    shvi_resources_summary_v1 summary{};
    CHECK(Api()->summary(&summary) == SHVI_OK && summary.generation != 0);
    return summary;
}

shvi_pack_info_v1 GetPack(const char* folder) {
    const auto n = Summary().pack_count;
    for (uint32_t i = 0; i < n; ++i) {
        shvi_pack_info_v1 pack{};
        CHECK(Api()->pack(i, &pack) == SHVI_OK);
        if (std::strcmp(pack.folder, folder) == 0) return pack;
    }
    throw std::runtime_error(std::string("Missing diagnostic for ") + folder);
}

shvi_resource_info_v1 Find(const char* key) {
    shvi_resource_info_v1 result{};
    CHECK(Api()->find(key, &result) == SHVI_OK);
    CHECK(result.selected && std::strcmp(result.key, key) == 0);
    return result;
}

std::string Read(const shvi_resource_info_v1& info, uint64_t offset, uint32_t size) {
    std::string data(size + 1, '#');
    uint32_t written = ~0u;
    CHECK(Api()->read(info.key, info.generation, offset, data.data(), size, &written) == SHVI_OK);
    CHECK(written <= size && data[written] == '#');
    data.resize(written);
    return data;
}

void Lifecycle(const fs::path& root) {
    auto api = Api();
    CHECK(api && api->size == sizeof(*api) && api->abi_major == 1 && api->abi_minor == 0);
    shvi_resources_summary_v1 out{};
    CHECK(api->summary(&out) == SHVI_E_NOT_READY);
    CHECK(api->summary(nullptr) == SHVI_E_INVALID_ARG);
    CHECK(api->find("missing", nullptr) == SHVI_E_INVALID_ARG);
    CHECK(api->entry(0, nullptr) == SHVI_E_INVALID_ARG);
    CHECK(api->pack(0, nullptr) == SHVI_E_INVALID_ARG);
    CHECK(Start(root.wstring(), build) == SHVI_OK);
    auto empty = Summary();
    CHECK(empty.game_build == build && empty.pack_count == 0 && empty.scan_status == SHVI_OK);
    CHECK(!fs::exists(root / "packs"));
    shvi_resource_info_v1 info{};
    shvi_pack_info_v1 pack{};
    CHECK(api->entry(0, &info) == SHVI_RESOURCE_E_NOT_FOUND);
    CHECK(api->pack(0, &pack) == SHVI_RESOURCE_E_NOT_FOUND);
    CHECK(api->find("one", &info) == SHVI_RESOURCE_E_NOT_FOUND);
    CHECK(api->find(nullptr, &info) == SHVI_E_INVALID_ARG);
    std::array<char, SHVI_RESOURCE_KEY_CAPACITY> longKey;
    longKey.fill('x');
    CHECK(api->find(longKey.data(), &info) == SHVI_E_INVALID_ARG);
    for (auto bad : {"", ".", "..", "a/../b", "a./b", "/root", "root/", "a//b", "a\\b", "X", "a:b"})
        CHECK(api->find(bad, &info) == SHVI_E_INVALID_ARG);

    CHECK(Start(L"relative", build) == SHVI_RESOURCE_E_UNSAFE);
    CHECK(Summary().scan_status == SHVI_RESOURCE_E_UNSAFE);
    CHECK(Start(L"\\\\invalid\\not-a-local-drive", build) == SHVI_RESOURCE_E_UNSAFE);
    CHECK(Start((root / ".." / "other").wstring(), build) == SHVI_RESOURCE_E_UNSAFE);
    Stop();
    Stop();
    CHECK(api == Api() && api->summary(&out) == SHVI_E_NOT_READY && out.generation == 0);
}

void Priorities(const fs::path& root) {
    Pack(root, "zebra", R"("priority":5)", R"({"shared/title":"value.txt"})", "last");
    Pack(root, "base", R"("priority":-4)", R"({"shared/title":"value.txt","base/only":"value.txt"})", "base");
    Pack(root, "alpha", R"("priority":5,"game_build":12345,"requires":{"base":"1.0.0"})",
         R"({"shared/title":"value.txt"})", "winner");
    Pack(root, "off", R"("enabled":false,"priority":2147483647)");
    Pack(root, "wrong", R"("game_build":999,"priority":10)");
    Pack(root, "addon", R"("requires":{"alpha":"*","base":"1.0.0"})", "{}");
    CHECK(Start(root.wstring(), build) == SHVI_OK);
    auto s = Summary();
    CHECK(s.pack_count == 6 && s.active_count == 4 && s.rejected_count == 1 && s.disabled_count == 1);
    CHECK(s.resource_count == 2 && s.entry_count == 4 && s.conflict_count == 1);
    CHECK(GetPack("alpha").selected_count == 1 && GetPack("alpha").dependency_count == 1);
    CHECK(GetPack("off").state == SHVI_PACK_DISABLED && GetPack("wrong").state == SHVI_PACK_WRONG_BUILD);
    shvi_resource_info_v1 entry{};
    const char* order[] = {"base", "alpha", "zebra", "base"};
    for (uint32_t i = 0; i < s.entry_count; ++i) {
        CHECK(Api()->entry(i, &entry) == SHVI_OK);
        CHECK(!std::strcmp(entry.pack_id, order[i]) && entry.generation == s.generation);
        CHECK(entry.selected == (i < 2 ? 1u : 0u) && entry.providers == (i ? 3u : 1u));
    }
    CHECK(Api()->entry(s.entry_count, &entry) == SHVI_RESOURCE_E_NOT_FOUND && !entry.selected);
    auto chosen = Find("shared/title");
    CHECK(Api()->find(chosen.key, &chosen) == SHVI_OK);
    CHECK(!std::strcmp(chosen.pack_id, "alpha") && chosen.providers == 3 && chosen.bytes == 6);
    CHECK(Read(chosen, 0, 10) == "winner");
    CHECK(Read(chosen, 1, 2) == "in");
    CHECK(Read(chosen, 6, 4).empty());
    uint32_t n = ~0u;
    char scratch = '#';
    CHECK(Api()->read(chosen.key, s.generation, 0, nullptr, 0, &n) == SHVI_OK && n == 0);
    CHECK(Api()->read(chosen.key, s.generation, 0, nullptr, 1, &n) == SHVI_E_INVALID_ARG && !n);
    CHECK(Api()->read(chosen.key, s.generation, UINT64_MAX, &scratch, 1, &n) == SHVI_E_INVALID_ARG && !n);
    CHECK(Api()->read(chosen.key, s.generation, 0, &scratch, SHVI_RESOURCE_MAX_READ + 1, &n) == SHVI_RESOURCE_E_LIMIT);
    CHECK(Api()->read(chosen.key, s.generation, 0, &scratch, 1, nullptr) == SHVI_E_INVALID_ARG);
    CHECK(Api()->read("unknown", s.generation, 0, &scratch, 1, &n) == SHVI_RESOURCE_E_NOT_FOUND && !n);
    CHECK(scratch == '#');

    // Changing a winning file may not silently switch to a lower-priority provider.
    const auto data = root / "packs" / "alpha" / "value.txt";
    Write(data, "updated file");
    CHECK(Api()->read(chosen.key, s.generation, 0, &scratch, 1, &n) == SHVI_RESOURCE_E_STALE && !n);
    CHECK(Start(root.wstring(), build) == SHVI_OK && Summary().generation != s.generation);
    CHECK(Api()->read(chosen.key, s.generation, 0, &scratch, 1, &n) == SHVI_RESOURCE_E_STALE);
    auto updated = Find(chosen.key);
    CHECK(Read(updated, 0, 32) == "updated file");
    fs::rename(data, data.parent_path() / "old.txt");
    Write(data, "same length!");
    CHECK(Api()->read(updated.key, updated.generation, 0, &scratch, 1, &n) == SHVI_RESOURCE_E_STALE);
    CHECK(scratch == '#' && !n);
    CHECK(Start(root.wstring(), 0) == SHVI_OK);
    CHECK(GetPack("alpha").state == SHVI_PACK_WRONG_BUILD && GetPack("addon").state == SHVI_PACK_DEPENDENCY);
    CHECK(Read(Find("shared/title"), 0, 16) == "last");
    Stop();
    CHECK(Api()->read(chosen.key, s.generation, 0, &scratch, 1, &n) == SHVI_E_NOT_READY && !n);
}

void Dependencies(const fs::path& root) {
    Pack(root, "a", R"("requires":{"b":"*"})");
    Pack(root, "b", R"("requires":{"c":"*"})");
    Pack(root, "c", R"("requires":{"b":"1.0.0"})");
    Pack(root, "self", R"("requires":{"self":"*"})");
    Pack(root, "missing", R"("requires":{"absent":"*"})");
    Pack(root, "broken", R"("requires":{"missing":"*"})");
    Pack(root, "off", R"("enabled":false)");
    Pack(root, "disabled-parent", R"("requires":{"off":"*"})");
    Pack(root, "good");
    Pack(root, "version", R"("requires":{"good":"1.0.1"})");
    CHECK(Start(root.wstring(), build) == SHVI_OK);
    CHECK(Summary().active_count == 1 && Summary().rejected_count == 8);
    CHECK(GetPack("good").state == SHVI_PACK_ACTIVE);
    for (const auto* id : {"a", "missing", "broken", "disabled-parent", "version"})
        CHECK(GetPack(id).state == SHVI_PACK_DEPENDENCY && GetPack(id).detail[0]);
    for (const auto* id : {"b", "c", "self"}) CHECK(GetPack(id).state == SHVI_PACK_CYCLE);
    CHECK(Find("shared/title").providers == 1);
}

void InvalidPacks(const fs::path& root) {
    Pack(root, "dup", R"("enabled":true,"enabled":false)");
    Pack(root, "invalid", R"("priority":1.5)");
    Pack(root, "overflow", R"("priority":2147483648)");
    Pack(root, "escape", R"("requires":{"base":"\u00XX"})");
    Pack(root, "unknown", R"("typo":true)");
    Pack(root, "duplicate", {}, R"({"a":"value.txt","a":"value.txt"})");
    Pack(root, "invalidkey", {}, R"({"a/../b":"value.txt"})");
    Pack(root, "partial", {}, R"({"one":"value.txt","two":"missing.txt"})");
    Pack(root, "Uppercase");
    Write(root / "packs/wrongid/pack.json", R"({"id":"x","format":1,"version":"1.0.0","files":{}})");
    Write(root / "packs/badversion/pack.json", R"({"id":"badversion","format":1,"version":"v1","files":{}})");
    Write(root / "packs/large/pack.json", std::string(65537, 'x'));
    Write(root / "packs/notjson/pack.json", "not JSON");
    Write(root / "packs/invalidutf8/pack.json", "\xc0\xaf");
    Write(root / "packs/empty/value.txt", "no manifest");
    for (const auto* path : {"../value.txt", "/absolute", "dir//data", "value.txt:stream", "dir/./data",
                             "dir/../data", "dir../file", "a. /b", "NUL.txt", "com1", "File.DLL",
                             "dir\\u0000suffix", "test.asi", "a\\\\file", "//host/share", "e:/file"}) {
        static int index = 0;
        Pack(root, "path" + std::to_string(index++), {}, std::string("{\"test\":\"") + path + "\"}");
    }
    CHECK(Start(root.wstring(), build) == SHVI_OK);
    auto s = Summary();
    CHECK(!s.active_count && !s.resource_count && !s.entry_count && s.rejected_count == s.pack_count);
    CHECK(GetPack("large").state == SHVI_PACK_LIMIT);
    CHECK(GetPack("empty").state == SHVI_PACK_UNAVAILABLE);
    CHECK(GetPack("partial").state == SHVI_PACK_UNAVAILABLE);
    for (const auto* name : {"dup", "invalid", "overflow", "escape", "unknown", "duplicate", "invalidkey",
                             "Uppercase", "wrongid", "badversion", "notjson", "invalidutf8"})
        CHECK(GetPack(name).state == SHVI_PACK_INVALID);
    for (int i = 0; i < 16; ++i) CHECK(GetPack(("path" + std::to_string(i)).c_str()).state == SHVI_PACK_UNSAFE);
}

void Bytes(const fs::path& root) {
    Pack(root, "data", {}, R"({"audio/clip":"folder/caf\u00e9.dat","blank":"blank.bin"})");
    std::string payload(SHVI_RESOURCE_MAX_READ, '\0');
    payload[524288] = '\x7f';
    payload += "tail";
    Write(root / "packs/data/folder" / L"caf\u00e9.dat", payload);
    Write(root / "packs/data/blank.bin", "");
    CHECK(Start(root.wstring(), build) == SHVI_OK);
    auto audio = Find("audio/clip");
    CHECK(audio.bytes == payload.size());
    CHECK(Read(audio, 0, SHVI_RESOURCE_MAX_READ) == payload.substr(0, SHVI_RESOURCE_MAX_READ));
    CHECK(Read(audio, SHVI_RESOURCE_MAX_READ, 10) == "tail");
    CHECK(Read(Find("blank"), 0, 4).empty());
}

// A local directory junction works on NTFS without the developer-mode
// privilege needed for symbolic links. Both ends belong to this fixture.
void Junction(const fs::path& link, const fs::path& target) {
    struct MountPoint {
        DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
        WORD length = 0, reserved = 0;
        WORD offset = 0, bytes = 0, printOffset = 0, printBytes = 0;
        wchar_t text[4096]{};
    } data;
    const std::wstring native = L"\\??\\" + target.wstring();
    CHECK(native.size() < 4095);
    data.bytes = static_cast<WORD>(native.size() * sizeof(wchar_t));
    data.printOffset = data.bytes + sizeof(wchar_t);
    data.length = static_cast<WORD>(8 + data.printOffset + sizeof(wchar_t));
    std::memcpy(data.text, native.c_str(), data.bytes);
    CHECK(fs::create_directory(link));
    HANDLE directory = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    CHECK(directory != INVALID_HANDLE_VALUE);
    DWORD done = 0;
    BOOL created = DeviceIoControl(directory, FSCTL_SET_REPARSE_POINT, &data, 8 + data.length,
                                   nullptr, 0, &done, nullptr);
    CloseHandle(directory);
    CHECK(created);
}

void Links(const fs::path& root) {
    const auto outside = root / "outside";
    Write(outside / "data.txt", "foreign");
    const auto dir = root / "packs" / "linked";
    Pack(root, "linked", {}, R"({"file":"link.txt"})");
    fs::create_hard_link(outside / "data.txt", dir / "link.txt");
    Pack(root, "live", {}, R"({"file":"nested/data.txt"})");
    auto live = root / "packs/live/nested";
    Write(live / "data.txt", "public");
    CHECK(Start(root.wstring(), build) == SHVI_OK);
    CHECK(GetPack("linked").state == SHVI_PACK_UNSAFE);
    const auto file = Find("file");
    CHECK(Read(file, 0, 10) == "public");
    fs::rename(live, live.parent_path() / "original");
    char buffer[32]{};
    uint32_t n = 99;
    CHECK(Api()->read(file.key, file.generation, 0, buffer, sizeof buffer, &n) == SHVI_RESOURCE_E_STALE && !n);

    Junction(live, outside);
    CHECK(Api()->read(file.key, file.generation, 0, buffer, sizeof buffer, &n) == SHVI_RESOURCE_E_UNSAFE);
    CHECK(!n && !buffer[0]);
    Junction(root / "packs/redirect", outside);
    CHECK(Start(root.wstring(), build) == SHVI_OK);
    CHECK(GetPack("live").state == SHVI_PACK_UNSAFE && GetPack("redirect").state == SHVI_PACK_UNSAFE);
    CHECK(!Summary().resource_count);
    const auto rootLink = root / "redirect";
    Junction(rootLink, outside);
    CHECK(Start(rootLink.wstring(), build) == SHVI_RESOURCE_E_UNSAFE && !Summary().pack_count);
    CHECK(RemoveDirectoryW(rootLink.c_str()));
    CHECK(RemoveDirectoryW((root / "packs/redirect").c_str()));
    CHECK(RemoveDirectoryW(live.c_str()));
}

void Scale(const fs::path& root) {
    constexpr unsigned count = 512;
    for (unsigned i = 0; i < count; ++i) {
        std::string id = "p" + std::to_string(10000 + i);
        std::string dependency;
        if (i + 1 != count)
            dependency = R"("requires":{"p)" + std::to_string(10001 + i) + R"(":"*"})";
        Pack(root, id, dependency, R"({"all/keys":"value.txt"})", id);
    }
    CHECK(Start(root.wstring(), build) == SHVI_OK);
    auto s = Summary();
    CHECK(s.active_count == count && s.entry_count == count && s.conflict_count == 1 && s.resource_count == 1);
    auto winner = Find("all/keys");
    CHECK(winner.providers == count && Read(winner, 0, 10) == "p10000");
}

void Concurrent(const fs::path& root) {
    Pack(root, "concurrent");
    CHECK(Start(root.wstring(), build) == SHVI_OK);
    std::atomic<unsigned> complete{0}, failed{0};
    std::atomic<bool> done{false};
    std::vector<std::thread> threads;
    for (int i = 0; i < 3; ++i) {
        threads.emplace_back([&] {
            while (!done.load()) {
                shvi_resource_info_v1 info{};
                int rc = Api()->find("shared/title", &info);
                if (rc == SHVI_E_NOT_READY) { std::this_thread::yield(); continue; }
                if (rc) { ++failed; break; }
                char bytes[8]{};
                uint32_t n = 0;
                rc = Api()->read(info.key, info.generation, 0, bytes, sizeof bytes, &n);
                if (rc == SHVI_RESOURCE_E_STALE || rc == SHVI_E_NOT_READY) continue;
                if (rc || n != 7 || std::string_view(bytes, n) != "fixture") { ++failed; break; }
                ++complete;
            }
        });
    }
    const auto began = GetTickCount64();
    while (!complete && !failed && GetTickCount64() - began < 2000) Sleep(1);
    for (int i = 0; i < 10; ++i) {
        Stop();
        if (Start(root.wstring(), build) != SHVI_OK) ++failed;
    }
    done = true;
    for (auto& thread : threads) thread.join();
    CHECK(complete && !failed);
}
} // namespace

int main() {
    try {
        Fixture fixture;
        Lifecycle(fixture.dir / "empty");
        Priorities(fixture.dir / "order");
        Dependencies(fixture.dir / "dependencies");
        InvalidPacks(fixture.dir / "invalid");
        Bytes(fixture.dir / L"caf\u00e9");
        Links(fixture.dir / "links");
        Scale(fixture.dir / "scale");
        Concurrent(fixture.dir / "concurrent");
        std::printf("PASS: %u checks for isolated data packs, 512 providers and concurrent reads\n", checks);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Resource service test failed: %s\n", e.what());
        return 1;
    }
}
