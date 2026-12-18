// GENERIC. Thread-safe file + debugger log.
#pragma once
#include <string>

namespace shvi::log {

void Init(const std::wstring& path);   // an empty path closes the file and keeps OutputDebugString
void Write(const char* fmt, ...);      // printf-style, appends '\n'

}  // namespace shvi::log

#define SHVI_LOG(...) ::shvi::log::Write(__VA_ARGS__)
