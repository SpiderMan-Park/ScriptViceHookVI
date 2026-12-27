// GENERIC. Thread-safe file + debugger log.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace shvi::log {

void Init(const std::wstring& path);   // an empty path closes the file and keeps OutputDebugString
// Automatic runner only, after the runtime is pinned for the entire process.
void EnablePinnedQueue();
void Write(const char* fmt, ...);      // printf-style, appends '\n'
// VISE logs use levels 0..4. Ordinary host/plugin diagnostics default to INFO.
void WriteMessage(std::uint32_t level, const char* data, std::size_t size) noexcept;
using HistorySink = bool (*)(void* user, std::uint64_t sequence, std::uint32_t level,
                             const char* data, std::size_t size);
// Calls the sink outside all log locks on this thread. The buffer is borrowed
// for one invocation. On cancellation last remains at the last successful line.
bool ReadHistory(std::uint64_t after, HistorySink fn, void* user, std::uint64_t* last) noexcept;

}  // namespace shvi::log

#define SHVI_LOG(...) ::shvi::log::Write(__VA_ARGS__)
