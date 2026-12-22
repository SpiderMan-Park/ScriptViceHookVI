// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "engine_call.h"
#include <shvi/story.h>
namespace shvi::optional {
struct Name { std::uint64_t key; unsigned arity; };
#define SHVI_STORY_ENTRY(symbol, n) Name{EngineHash(#symbol),n},
inline constexpr Name calls[]{ SHVI_STORY_CALLS(SHVI_STORY_ENTRY) };
#undef SHVI_STORY_ENTRY
inline constexpr const Name* Lookup(std::uint64_t key) noexcept {
    for (const auto& item:calls) if (key==item.key) return &item;
    return nullptr;
}
}
