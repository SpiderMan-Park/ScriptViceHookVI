#pragma once

#include <shvi/mount.h>
#include <cstdint>
#include <string>

namespace shvi::mount {

// A session owns one immutable stage at shviDir/{receipt.json,Mount/}.
// Any scan failure publishes diagnostics only. Stop before starting another session.
int Start(const std::wstring& shviDir, std::uint32_t gameBuild) noexcept;
void Stop() noexcept;
const shvi_mount_v1* Api() noexcept;

} // namespace shvi::mount
