// Synthetic receipts only. Build against the static service without loading a host.
#include "core/mount_service.h"
#include "core/sha256.h"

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
#include <string_view>
#include <thread>
#include <vector>

using shvi::mount::Api;
using shvi::mount::Start;
using shvi::mount::Stop;
namespace fs = std::filesystem;

namespace {
static_assert(sizeof(shvi_mount_summary_v1) == 264);
static_assert(sizeof(shvi_mount_info_v1) == 328);
static_assert(sizeof(shvi_mount_v1) == 40);
constexpr uint32_t build = 1794606036;
unsigned checks = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) throw std::runtime_error( \
    std::string("line ") + std::to_string(__LINE__) + ": " #expr); } while (false)

struct Fixture {
    fs::path dir = fs::current_path() / ("mount-" + std::to_string(GetCurrentProcessId()) +
                                         "-" + std::to_string(GetTickCount64()));
    Fixture() { CHECK(fs::create_directory(dir)); }
    ~Fixture() {
        Stop();
        std::error_code ec;
        // Each run owns only the new private fixture created above.
        if (dir.parent_path() == fs::current_path(ec)) fs::remove_all(dir, ec);
    }
};

struct Payload {
    std::string path;
    std::string bytes;
};

void Write(const fs::path& path, std::string_view bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
    CHECK(file.good());
}

std::string Receipt(const std::vector<Payload>& files) {
    std::string entries;
    size_t total = 0, stream = 0;
    for (auto& file : files) {
        if (!entries.empty()) entries += ',';
        entries += R"({"path":")" + file.path + R"(","bytes":)" + std::to_string(file.bytes.size()) +
                   R"(,"owners":["one","two"],"sha256":")" +
                   shvi::sha256::Hex(file.bytes.data(), file.bytes.size()) + R"("})";
        total += file.bytes.size();
        if (file.path.starts_with("stream/")) ++stream;
    }
    return R"({"game_build":)" + std::to_string(build) + R"(,"files":)" + std::to_string(files.size()) +
           R"(,"stream":)" + std::to_string(stream) + R"(,"total_bytes":)" + std::to_string(total) +
           R"(,"compared":0,"staged":true,"runtime_verified":false,"external_required":0,)"
           R"("external_verified":0,"title_id":null,"entries":[)" + entries + "]}";
}

std::string Replace(std::string text, const std::string& old, const std::string& value) {
    const auto at = text.find(old);
    CHECK(at != text.npos);
    text.replace(at, old.size(), value);
    return text;
}

void Stage(const fs::path& root, const std::vector<Payload>& files) {
    Write(root / "receipt.json", Receipt(files));
    for (const auto& file : files) Write(root / "Mount" / file.path, file.bytes);
}

shvi_mount_summary_v1 Summary() {
    shvi_mount_summary_v1 summary{};
    CHECK(Api()->summary(&summary) == SHVI_OK && summary.generation);
    return summary;
}

void Reject(const fs::path& root, int expected, uint32_t key = build) {
    Stop();
    CHECK(Start(root.wstring(), key) == expected);
    auto s = Summary();
    CHECK(s.scan_status == expected && !s.file_count && !s.total_bytes && s.detail[0]);
    shvi_mount_info_v1 e{};
    CHECK(Api()->entry(0, &e) == expected && !e.generation);
    CHECK(Api()->find("stream/test.zdd", &e) == expected);
    uint32_t written = ~0u;
    char buffer = '#';
    CHECK(Api()->read("stream/test.zdd", s.generation, 0, &buffer, 1, &written) == expected);
    CHECK(!written && buffer == '#');
    Stop();
}

void Ready(const fs::path& root) {
    Stop();
    const auto rc = Start(root.wstring(), build);
    if (rc != SHVI_OK) std::fprintf(stderr, "start failed %d: %s\n", rc, Summary().detail);
    CHECK(rc == SHVI_OK);
}

void Basic(const fs::path& root) {
    const auto* api = Api();
    CHECK(api->abi_major == 1 && !api->abi_minor && api->size == sizeof(shvi_mount_v1));
    shvi_mount_summary_v1 empty{};
    shvi_mount_info_v1 item{};
    CHECK(api->summary(nullptr) == SHVI_E_INVALID_ARG && api->summary(&empty) == SHVI_E_NOT_READY);
    CHECK(api->entry(0, nullptr) == SHVI_E_INVALID_ARG && api->entry(0, &item) == SHVI_E_NOT_READY);
    CHECK(api->find("name", nullptr) == SHVI_E_INVALID_ARG && api->find(nullptr, &item) == SHVI_E_INVALID_ARG);
    CHECK(api->read(nullptr, 0, 0, nullptr, 0, nullptr) == SHVI_E_INVALID_ARG);
    Reject(root, SHVI_MOUNT_E_NOT_FOUND);
    CHECK(!fs::exists(root / "Mount") && !fs::exists(root / "receipt.json"));
    Reject(L"relative", SHVI_MOUNT_E_UNSAFE);
    Reject(root / ".." / "bad", SHVI_MOUNT_E_UNSAFE);
    Reject(root / "absent" / ".." / "bad", SHVI_MOUNT_E_UNSAFE);
    Reject(L"\\\\server\\share", SHVI_MOUNT_E_UNSAFE);
    Reject(root, SHVI_MOUNT_E_BUILD, 0);
    CHECK(fs::create_directory(root / "orphan"));
    Reject(root / "orphan", SHVI_MOUNT_E_NOT_FOUND);
    CHECK(fs::create_directory(root / "orphan/Mount"));
    Reject(root / "orphan", SHVI_MOUNT_E_RECEIPT);
    Write(root / "partial/receipt.json", Receipt({{"stream/test.zdd", "abc"}}));
    Reject(root / "partial", SHVI_MOUNT_E_RECEIPT);
    const std::string data("abc\0xyz", 7);
    Stage(root, {{"stream/test+hi.zdd", data}, {"platform/data/sample.zmt", "test"}, {"common/b.dat", "demo"}});
    Reject(root, SHVI_MOUNT_E_BUILD, build + 1);
    Ready(root);
    auto summary = Summary();
    CHECK(summary.game_build == build && summary.file_count == 3 && summary.total_bytes == 15);
    CHECK(summary.stream_count == 1 && !summary.scan_status && !summary.external_verified && !summary.title_id[0]);
    CHECK(Start((root / "other").wstring(), build + 1) == SHVI_E_NOT_READY);
    CHECK(Summary().generation == summary.generation);
    CHECK(api->entry(3, &item) == SHVI_MOUNT_E_NOT_FOUND && !item.generation);
    CHECK(!api->entry(0, &item) && !std::strcmp(item.path, "common/b.dat"));
    CHECK(api->find("stream/missing.zdd", &item) == SHVI_MOUNT_E_NOT_FOUND);
    CHECK(api->find("stream/test+hi.zdd", &item) == SHVI_OK && item.owners == 2);
    CHECK(!api->find(item.path, &item) && item.bytes == 7 && item.generation == summary.generation);
    CHECK(shvi::sha256::Hex(data.data(), data.size()) == item.sha256);
    uint32_t n = ~0u;
    char out[12] = {};
    CHECK(!api->read(item.path, item.generation, 2, out, sizeof out, &n) && n == 5);
    CHECK(!std::memcmp(data.data() + 2, out, n));
    CHECK(!api->read(item.path, item.generation, 7, out, 1, &n) && !n);
    CHECK(!api->read(item.path, item.generation, 0, nullptr, 0, &n) && !n);
    CHECK(api->read(item.path, item.generation, 8, out, 1, &n) == SHVI_E_INVALID_ARG && !n);
    CHECK(api->read(item.path, item.generation, 0, nullptr, 1, &n) == SHVI_E_INVALID_ARG && !n);
    CHECK(api->read(item.path, item.generation, 0, out, SHVI_MOUNT_MAX_READ + 1, &n) == SHVI_MOUNT_E_LIMIT);
    Ready(root);
    CHECK(api->read(item.path, item.generation, 0, out, 1, &n) == SHVI_MOUNT_E_STALE && !n);
    std::array<char, SHVI_MOUNT_PATH_CAPACITY> longName;
    longName.fill('x');
    CHECK(api->find(longName.data(), &item) == SHVI_E_INVALID_ARG);
    for (auto path : {"", "stream/../bad.zmt", "COMMON/a.meta", "platform//test.dat", "stream/x/a.zmt",
                      "service/asset.dat", "stream/.bad.zdd", "stream/name.zdd:stream", "stream/con.zkit",
                      "stream/com1.zdd", "stream/alias.lua", "stream/alias.zip", "stream/alias.zsh", "C:/bad.dat",
                      "/common/test.meta", "platform/dot./a.xml", "common\\a.meta", "platform/a.exe"})
        CHECK(api->find(path, &item) == SHVI_E_INVALID_ARG);
    Stop();
    Stop();
}

void Malformed(const fs::path& root) {
    const Payload one{"stream/test.zdd", "abc"};
    Stage(root, {one});
    const auto path = root / "receipt.json";
    const auto original = Receipt({one});
    const auto invalid = [&](std::string text, int code = SHVI_MOUNT_E_RECEIPT) {
        Write(path, text);
        Reject(root, code);
    };
    invalid(Receipt({one, one}));
    invalid(Receipt({{"stream/../evil.dat", "x"}}), SHVI_MOUNT_E_UNSAFE);
    invalid(Receipt({{"stream/aux.dat", "x"}}), SHVI_MOUNT_E_UNSAFE);
    invalid(Replace(original, "1794606036", "true"));
    invalid(Replace(original, "1794606036", "01794606036"));
    invalid(Replace(original, "1794606036", "1.794606036e9"));
    invalid(Replace(original, "1794606036", "1794606036,\"game_build\":1794606036"));
    invalid(Replace(original, "\"staged\":true", "\"staged\":false"));
    invalid(Replace(original, "\"runtime_verified\":false", "\"runtime_verified\":true"));
    invalid(Replace(original, "\"external_required\":0", "\"external_required\":1"));
    invalid(Replace(original, "\"owners\":[\"one\",\"two\"]", "\"owners\":[]"));
    invalid(Replace(original, "\"total_bytes\":3", "\"total_bytes\":4"));
    invalid(Replace(original, "\"files\":1", "\"files\":3"));
    invalid(Replace(original, "\"stream\":1", "\"stream\":0"));
    invalid(Replace(original, "\"bytes\":3", "\"bytes\":17179869185"), SHVI_MOUNT_E_LIMIT);
    invalid(Replace(original, "\"bytes\":3", "\"bytes\":18446744073709551616"));
    invalid(Replace(original, "\"bytes\":3", "\"bytes\":3,\"bytes\":3"));
    invalid(Replace(original, "test.zdd", "TEST.zdd"), SHVI_MOUNT_E_UNSAFE);
    invalid(Replace(original, "test.zdd", "x\\u00gg.zdd"));
    invalid(std::string(8 * 1024 * 1024 + 1, ' '), SHVI_MOUNT_E_LIMIT);
    auto external = Replace(original, "\"title_id\":null", "\"title_id\":\"kit_demo\"");
    external = Replace(external, "\"external_required\":0", "\"external_required\":5");
    external = Replace(external, "\"external_verified\":0", "\"external_verified\":5");
    Write(path, external);
    Ready(root);
    const auto summary = Summary();
    CHECK(summary.external_verified == 5 && std::string_view(summary.title_id) == "kit_demo");
    Stop();
    invalid(Receipt({one, {"stream/missing.zdd", "not here"}}), SHVI_MOUNT_E_INTEGRITY);
    invalid(Receipt({{one.path, "abcd"}}), SHVI_MOUNT_E_INTEGRITY);
    invalid(Receipt({{one.path, "xyz"}}), SHVI_MOUNT_E_INTEGRITY);
    Write(root / "Mount/stream/extra.zdd", "undeclared");
    invalid(original);
}

// Both ends of each junction are inside the private test directory.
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
    const Payload one{"stream/test.zdd", "payload"};
    Stage(root, {one});
    Ready(root);
    auto s = Summary();
    auto stream = root / "Mount/stream";
    auto elsewhere = root / "elsewhere";
    fs::rename(stream, elsewhere);
    char out = '#';
    uint32_t n = 42;
    CHECK(Api()->read(one.path.c_str(), s.generation, 0, &out, 1, &n) == SHVI_MOUNT_E_STALE && !n);
    Junction(stream, elsewhere);
    CHECK(Api()->read(one.path.c_str(), s.generation, 0, &out, 1, &n) == SHVI_MOUNT_E_UNSAFE && !n && out == '#');
    Reject(root, SHVI_MOUNT_E_UNSAFE);
    CHECK(RemoveDirectoryW(stream.c_str()));
    fs::rename(elsewhere, stream);
    const auto link = root / "link";
    Junction(link, root / "Mount");
    Reject(link, SHVI_MOUNT_E_UNSAFE);
    CHECK(RemoveDirectoryW(link.c_str()));
    fs::create_hard_link(stream / "test.zdd", root / "alias.dat");
    Reject(root, SHVI_MOUNT_E_UNSAFE);
    const auto second = root / "second";
    Stage(second, {one});
    fs::create_hard_link(second / "receipt.json", second / "copy.json");
    Reject(second, SHVI_MOUNT_E_UNSAFE);
}

void Chunks(const fs::path& root) {
    const auto api = Api();
    std::string payload(SHVI_MOUNT_MAX_READ + 500003, '\0');
    for (size_t i = 0; i < payload.size(); ++i) payload[i] = char((i * 41 + i / 251) & 255);
    const auto* name = "platform/data/test.zmt";
    Stage(root, {{name, payload}});
    Ready(root);
    auto summary = Summary();
    std::vector<char> buffer(SHVI_MOUNT_MAX_READ + 1);
    uint32_t n = 0;
    for (uint32_t offset : {0u, 170000u, 262144u, 262143u, 524286u, 1500000u}) {
        std::fill(buffer.begin(), buffer.end(), '#');
        CHECK(!api->read(name, summary.generation, offset, buffer.data(), SHVI_MOUNT_MAX_READ, &n));
        CHECK(n == (std::min)(uint64_t{SHVI_MOUNT_MAX_READ}, summary.total_bytes - offset));
        CHECK(!std::memcmp(buffer.data(), payload.data() + offset, n) && buffer[n] == '#');
    }
    auto path = root / "Mount" / name;
    auto when = fs::last_write_time(path);
    std::string changed = payload;
    changed[262144] ^= 1;
    Write(path, changed);
    fs::last_write_time(path, when);
    std::fill(buffer.begin(), buffer.end(), '#');
    CHECK(api->read(name, summary.generation, 262143, buffer.data(), 2, &n) == SHVI_MOUNT_E_STALE);
    CHECK(!n && buffer[0] == '#' && buffer[1] == '#');
    Write(path, payload);
    Ready(root);
    summary = Summary();
    fs::rename(path, root / "saved.dat");
    Write(path, payload);
    fs::last_write_time(path, when);
    CHECK(api->read(name, summary.generation, 0, buffer.data(), 3, &n) == SHVI_MOUNT_E_STALE && !n);
    Ready(root);
    summary = Summary();
    fs::rename(root / "receipt.json", root / "saved.json");
    CHECK(api->read(name, summary.generation, 0, buffer.data(), 3, &n) == SHVI_MOUNT_E_STALE && !n);
    Stop();
}

void Concurrent(const fs::path& root) {
    Stage(root, {{"stream/test.zdd", "ready"}});
    Ready(root);
    auto generation = Summary().generation;
    std::atomic_uint reads = 0, bad = 0;
    std::atomic_bool stop = false;
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < 3; ++i) workers.emplace_back([&] {
        while (!stop) {
            char out[5]{};
            uint32_t n = 42;
            const auto rc = Api()->read("stream/test.zdd", generation, 0, out, sizeof out, &n);
            if (!rc && n == 5 && !std::memcmp(out, "ready", n)) ++reads;
            else if (rc != SHVI_E_NOT_READY || n != 0) ++bad;
        }
    });
    const auto end = GetTickCount64() + 3000;
    while (reads < 15 && GetTickCount64() < end && !bad) Sleep(1);
    Stop();
    stop = true;
    for (auto& w : workers) w.join();
    CHECK(reads >= 15 && bad == 0);
    shvi_mount_summary_v1 info{};
    CHECK(Api()->summary(&info) == SHVI_E_NOT_READY);
}

// Optionally exercise a stage produced by sdk/tools/mount.py in an offline fixture.
void Existing(const fs::path& root) {
    Ready(root);
    auto summary = Summary();
    CHECK(summary.file_count > 0);
    for (uint32_t i = 0; i < summary.file_count; ++i) {
        shvi_mount_info_v1 info{};
        CHECK(!Api()->entry(i, &info));
        std::array<char, 4096> bytes{};
        uint32_t n = 0;
        CHECK(!Api()->read(info.path, summary.generation, 0, bytes.data(), static_cast<uint32_t>(bytes.size()), &n));
        CHECK(n == (std::min)(info.bytes, static_cast<uint64_t>(bytes.size())));
    }
    std::printf("Verified %u externally staged files\n", summary.file_count);
    Stop();
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        Fixture fixture;
        Basic(fixture.dir);
        Malformed(fixture.dir / "errors");
        Links(fixture.dir / "links");
        Chunks(fixture.dir / "chunks");
        Concurrent(fixture.dir / "concurrent");
        if (argc == 2) Existing(fs::absolute(argv[1]));
        std::printf("PASS: %u mount checks\n", checks);
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "FAIL: %s\n", ex.what());
        Stop();
        return 1;
    }
}
