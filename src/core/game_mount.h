#pragma once
#include <shvi/game_mount.h>
#include <cstdint>
#include <optional>
#include <string>

namespace shvi::game_mount {
// An assets directory opts into early game routing. Without one, normal
// ASI startup proceeds independently.
std::optional<int> Start(const std::wstring& root, uint32_t build, uintptr_t image) noexcept;
void Tick(bool storyReady) noexcept;
void Block(const char* reason) noexcept;
const shvi_game_mount_v1* Api() noexcept;
}
