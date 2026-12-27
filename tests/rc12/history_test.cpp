// Compile this single translation unit. Exercise the production logger and its
// actual work queue with an in-memory debugger sink; no game, plugin or log file.
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "history_test:%d: %s\n", \
    __LINE__, #test); std::fflush(stderr); std::_Exit(1); } } while (false)

namespace {
std::atomic<bool> blocked{}, entered{}, pinned{};
std::atomic<unsigned> inlineIo{};
const DWORD mainThread = GetCurrentThreadId();
void testDebug(const char*) {
    if (!pinned.load()) return;
    if (GetCurrentThreadId() == mainThread) { ++inlineIo; return; }
    entered = true;
    const auto start = GetTickCount64();
    while (blocked.load()) {
        CHECK(GetTickCount64() - start < 5000);
        Sleep(1);
    }
}
}
#define OutputDebugStringA testDebug
#include "core/log.cpp"
#undef OutputDebugStringA

namespace {
using namespace shvi::log;
using Seq = std::uint64_t;
struct Row { Seq seq; std::uint32_t level; std::string body; };
using Rows = std::vector<Row>;
bool collect(void* arg, Seq seq, std::uint32_t level, const char* data, std::size_t size) {
    auto& rows = *static_cast<Rows*>(arg);
    CHECK(size <= 2048 && level <= 4);
    CHECK(size == 0 || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data,
                                         static_cast<int>(size), nullptr, 0) > 0);
    CHECK(rows.empty() || seq == rows.back().seq + 1);
    rows.push_back({seq, level, std::string(data, size)});
    CHECK(rows.back().body.find_first_of("\r\n\0", 0, 3) == std::string::npos);
    return true;
}
Rows readSince(Seq after) {
    Rows rows;
    Seq last = 0;
    CHECK(ReadHistory(after, collect, &rows, &last));
    CHECK(rows.size() <= 512 && last == (rows.empty() ? after : rows.back().seq));
    return rows;
}
void input() {
    CHECK(readSince(0).empty());
    Seq last = 0;
    CHECK(!ReadHistory(42, nullptr, nullptr, &last) && last == 42);
    CHECK(!ReadHistory(0, collect, nullptr, nullptr));
    Write("core %u", 12u);
    SHVI_LOG("[plugin] %s", "plain");
    const char view[] = {'o','k','x'};
    WriteMessage(4, view, 2);
    WriteMessage(0, "first\r\nsecond\n", 14);
    WriteMessage(1, "", 0);
    WriteMessage(3, nullptr, 100);
    auto rows = readSince(0);
    CHECK(rows.size() == 6 && rows.front().seq == 1);
    CHECK(rows[0].body == "core 12" && rows[0].level == 2);
    CHECK(rows[1].body == "[plugin] plain" && rows[1].level == 2);
    CHECK(rows[2].body == "ok" && rows[2].level == 4);
    CHECK(rows[3].body == "first" && rows[4].body == "second" && rows[4].level == 0);
    CHECK(rows[5].body.empty() && rows[5].level == 1);
    CHECK(readSince(6).empty() && readSince(UINT64_MAX).empty());

    std::string exact(2044, 'A');
    exact += "\xf0\x9f\x93\x8e";
    Write("%s!", exact.c_str());
    const auto cut = std::string(2047, 'B') + "\xe4\xb8\xad";
    WriteMessage(3, cut.data(), cut.size());
    const char malformed[] = "x\0\xed\xa0\x80\xc0\xaf\xf4\x90\x80\x80y";
    WriteMessage(97, malformed, sizeof(malformed) - 1);
    rows = readSince(6);
    CHECK(rows.size() == 3 && rows[0].body == exact);
    CHECK(rows[1].level == 3 && rows[1].body == std::string(2047, 'B'));
    CHECK(rows[2].level == 2 && rows[2].body.front() == 'x' && rows[2].body.back() == 'y');
    const auto cancel = [](void*, Seq seq, std::uint32_t, const char*, std::size_t) { return seq != 8; };
    CHECK(!ReadHistory(6, cancel, nullptr, &last) && last == 7);
}
void reenter() {
    const auto before = readSince(0);
    Rows outer;
    const auto sink = [](void* arg, Seq seq, std::uint32_t level, const char* data, std::size_t size) {
        CHECK(GetCurrentThreadId() == mainThread);
        if (seq == 1) {
            for (int i = 0; i < 515; ++i) Write("nested %d", i);
            const auto inner = readSince(0);
            CHECK(inner.size() == 512 && inner.front().body == "nested 3" && inner.back().body == "nested 514");
        }
        // The original bytes must remain valid even after all ring slots wrapped.
        return collect(arg, seq, level, data, size);
    };
    Seq last = 0;
    CHECK(ReadHistory(0, sink, &outer, &last));
    CHECK(outer.size() == before.size() && last == before.back().seq);
    for (std::size_t i = 0; i < outer.size(); ++i)
        CHECK(outer[i].body == before[i].body && outer[i].level == before[i].level);
    const auto late = readSince(last);
    CHECK(late.size() == 512 && late.front().seq == last + 4 && late.back().seq == last + 515);
}
void concurrent() {
    const Seq start = readSince(0).back().seq;
    std::atomic<unsigned> done{};
    std::atomic<bool> go{};
    std::thread writers[4];
    for (unsigned i = 0; i < 4; ++i) writers[i] = std::thread([&, i] {
        while (!go.load()) std::this_thread::yield();
        const std::string payload(256, static_cast<char>('A' + i));
        for (int j = 0; j < 500; ++j) WriteMessage(i, payload.data(), payload.size());
        ++done;
    });
    go = true;
    Seq cursor = start;
    do {
        const auto rows = readSince(cursor);
        for (const auto& e : rows) {
            CHECK(e.seq > cursor && e.body == std::string(256, static_cast<char>('A' + e.level)));
            cursor = e.seq;
        }
        std::this_thread::yield();
    } while (done.load() != 4);
    for (auto& w : writers) w.join();
    const auto tail = readSince(start);
    CHECK(tail.size() == 512 && tail.back().seq == start + 2000);
}
void saturation() {
    blocked = true;
    pinned = true;
    EnablePinnedQueue();
    CHECK(output != nullptr);
    Write("held by worker");
    const auto start = GetTickCount64();
    while (!entered.load()) { CHECK(GetTickCount64() - start < 5000); Sleep(1); }
    const auto cursor = readSince(0).back().seq;
    for (int i = 0; i < 540; ++i) Write("queued %d", i);
    const auto full = readSince(cursor);
    CHECK(full.size() == 512 && full.front().seq == cursor + 29 && full.back().body == "queued 539");
    CHECK(inlineIo.load() == 0);
    blocked = false;
    WaitForThreadpoolWorkCallbacks(output, FALSE);
    CloseThreadpoolWork(output);
    output = nullptr;
    const auto note = readSince(full.back().seq);
    CHECK(note.size() == 1 && note[0].level == 3 && note[0].body.find("28 messages omitted") != std::string::npos);
    // A missing pinned work item must stay memory-only, never synchronous.
    Write("memory only");
    const auto memory = readSince(note[0].seq);
    CHECK(inlineIo.load() == 0 && memory.size() == 1 && memory.front().body == "memory only");
}
}
int main() {
    input();
    reenter();
    concurrent();
    saturation();
    std::puts("history_test: PASS (host, views, UTF-8, cursors, reentry, concurrent writers, saturation)");
}
