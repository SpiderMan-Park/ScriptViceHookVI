#pragma once
#include "profiles.h"
#include <shvi/mount.h>
#include <string_view>

namespace shvi::game_mount {
inline constexpr uint64_t modBudget = uint64_t{1} << 30;
inline constexpr uint64_t sessionBudget = 4 * modBudget;
inline constexpr uint32_t sourceLimit = 250;
inline bool Admissible(const shvi_mount_summary_v1& stage) noexcept {
    return !stage.scan_status && stage.game_build == profiles::scarlett.build &&
           !stage.title_id[0] && !stage.external_verified &&
           stage.file_count <= SHVI_MOUNT_MAX_FILES && stage.file_count > 0 &&
           stage.file_count >= stage.stream_count && stage.total_bytes > 0 && stage.total_bytes <= sessionBudget;
}
inline bool PlatformTable(std::string_view path) noexcept {
    return path.starts_with("platform/") && path.ends_with(".zmt") && path.size()>13 &&
           path.find("..")==path.npos && path.rfind('.')==path.find('.');
}
inline bool StreamAsset(std::string_view path) noexcept {
    if (!path.starts_with("stream/")) return false;
    path.remove_prefix(7);
    const auto end = path.rfind('.');
    if (!end || end == path.npos || path.front() == '.') return false;
    const auto stem = path.substr(0,end);
    if (stem.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_+-") != stem.npos) return false;
    const auto suffix = path.substr(end);
    return suffix == ".zdd" || suffix == ".zfid" || suffix == ".zkit" || suffix == ".zsm";
}
}
