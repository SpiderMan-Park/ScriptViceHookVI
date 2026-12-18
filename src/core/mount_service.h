#pragma once

#include <shvi/mount.h>
#include <cstdint>
#include <string>
#include <string_view>

namespace shvi::mount {

// Backward-compatible read-only service for plugins that request staged files.
int Start(const std::wstring& shviDir, std::uint32_t gameBuild) noexcept;
// Optional loose game resources. No descriptor, title or plugin dependency.
bool HasAssets(const std::wstring& root) noexcept;
int StartAssets(const std::wstring& root, std::uint32_t build) noexcept;
std::string SourcePath(std::uint64_t generation, std::uint32_t index);
void Stop() noexcept;
const shvi_mount_v1* Api() noexcept;

} // namespace shvi::mount
