#include "log.h"
#include "frame_timing.h"
#include "vise_history.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace shvi::log {
namespace {
std::mutex g_mutex;
FILE* g_file = nullptr;
history::Ring recent;

// Own each formatted message here. No plugin pointer, script context or game
// object may outlive the caller. The consumer never holds the queue lock over I/O.
constexpr unsigned kSlots = 512;
struct Line { char text[2112]; };
Line pending[kSlots]{};
std::mutex queueMutex;
std::atomic<bool> queued{false};
unsigned head = 0, count = 0;
unsigned long long omitted = 0;
bool draining = false;
PTP_WORK output = nullptr;

// Worker-generated diagnostics already have a sink. Do not enqueue them again.
void RecordWarning(const char* body) {
    history::Text text;
    history::normalize(text, body, std::strlen(body));
    recent.append(history::kWarn, text);
}

void Print(const char* text) {
    std::lock_guard lock(g_mutex);
    const auto start = GetTickCount64();
    OutputDebugStringA(text);
    if (g_file) {
        fputs(text, g_file);
        fflush(g_file);
        const auto elapsed = GetTickCount64() - start;
        if (elapsed >= 50 && queued.load(std::memory_order_relaxed)) {
            char body[96];
            snprintf(body, sizeof(body), "log: worker output took %llu ms", elapsed);
            RecordWarning(body);
            fprintf(g_file, "[%.12s] %s\n", text + 1, body);
            fflush(g_file);
        }
    }
}

void CALLBACK Drain(PTP_CALLBACK_INSTANCE, void*, PTP_WORK) {
    for (;;) {
        Line next;
        unsigned long long lost = 0;
        {
            std::lock_guard lock(queueMutex);
            if (count) {
                next = pending[head];
                head = (head + 1) % kSlots;
                --count;
            } else if (omitted) {
                lost = omitted;
                omitted = 0;
            } else {
                draining = false;
                return;
            }
        }
        if (lost) {
            char body[96];
            snprintf(body, sizeof(body), "[log] queue saturated: %llu messages omitted", lost);
            RecordWarning(body);
            snprintf(next.text, sizeof(next.text), "%s\n", body);
        }
        Print(next.text);
    }
}

void Enqueue(const char* text, const char* body) {
    // Leave room for receipts, service failures and shutdown markers when a
    // diagnostic build emits high-rate traces. Never flush on the game thread.
    const bool verbose = std::strncmp(body, "[plugin] [FV ", 13) == 0 &&
        !std::strstr(body, "[FV fieldRead]") && !std::strstr(body, "[FV trial] menu");
    std::lock_guard lock(queueMutex);
    if (count >= (verbose ? kSlots - 64 : kSlots)) {
        ++omitted;
        return;
    }
    auto& line = pending[(head + count) % kSlots];
    std::memcpy(line.text, text, std::strlen(text) + 1);
    ++count;
    if (!draining) {
        draining = true;
        SubmitThreadpoolWork(output);
    }
}

void Publish(std::uint32_t level, const char* data, std::size_t size, const char* label) {
    // Bound reads of borrowed plugin views just like printf messages. A final
    // newline terminates its line; it does not generate an extra blank line.
    if (size > history::kBytes) size = history::kBytes;
    std::size_t offset = 0;
    do {
        const auto start = offset;
        while (offset < size && data[offset] != '\n' && data[offset] != '\r') ++offset;
        history::Text body;
        history::normalize(body, data + start, offset - start);
        recent.append(level, body);

        // The in-memory record is available immediately even if the separate
        // diagnostics queue must shed traces. Neither lock spans sink I/O.
        const bool async = queued.load(std::memory_order_acquire);
        if (!async || output) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            char line[sizeof(Line::text)];
            snprintf(line, sizeof(line), "[%02u:%02u:%02u.%03u] %s%s\n", t.wHour, t.wMinute,
                     t.wSecond, t.wMilliseconds, label, body.bytes);
            if (async) Enqueue(line, body.bytes);
            else Print(line);
        }
        if (offset < size && data[offset++] == '\r' && offset < size && data[offset] == '\n') ++offset;
    } while (offset < size);
}
}  // namespace

void EnablePinnedQueue() {
    // Called once by StartPinned. The work item and this DLL have process
    // lifetime. On failure retain memory history only; never fall back to
    // synchronous file I/O on the pinned game thread.
    output = CreateThreadpoolWork(Drain, nullptr, nullptr);
    queued.store(true, std::memory_order_release);
    if (!output) RecordWarning("[log] background queue unavailable; memory history only");
}

void Init(const std::wstring& path) {
    std::lock_guard lock(g_mutex);
    const auto split=path.find_last_of(L"\\/");
    const auto flag=split!=std::wstring::npos ? GetFileAttributesW(
        (path.substr(0,split+1)+L"frame-times.on").c_str()) : INVALID_FILE_ATTRIBUTES;
    timing::enable(flag!=INVALID_FILE_ATTRIBUTES && !(flag&FILE_ATTRIBUTE_DIRECTORY));
    if (g_file) fclose(g_file);
    g_file = path.empty() ? nullptr : _wfsopen(path.c_str(), L"w", _SH_DENYWR);
}

void Write(const char* fmt, ...) {
    if (!fmt) return;
    char body[history::kBytes + 1];
    va_list ap;
    va_start(ap, fmt);
    const int size = vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    if (size >= 0) Publish(history::kInfo, body, static_cast<std::size_t>(size), "");
}

void WriteMessage(std::uint32_t level, const char* data, std::size_t size) noexcept {
    if (data) Publish(level <= 4 ? level : history::kInfo, data, size, "[vise] ");
}

bool ReadHistory(std::uint64_t after, HistorySink fn, void* user, std::uint64_t* last) noexcept {
    return recent.read(after, fn, user, last);
}

}  // namespace shvi::log
