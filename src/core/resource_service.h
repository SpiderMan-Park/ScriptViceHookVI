#pragma once

#include <shvi/resources.h>
#include <cstdint>
#include <string>

namespace shvi::resources {

// Pass the selected ScriptHookVI root. The service appends "packs" itself.
// A missing directory is an empty catalog. Invalid packs are listed individually.
int Start(const std::wstring& shviDir, std::uint32_t gameBuild) noexcept;

// Stop waits for in-progress API calls, then releases the current catalog.
void Stop() noexcept;
const shvi_resources_v1* Api() noexcept;

} // namespace shvi::resources
