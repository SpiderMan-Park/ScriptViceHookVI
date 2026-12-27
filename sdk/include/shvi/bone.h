/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

/* Keys use all 32 bits, including bit 31. Reserve empty and all-ones
 * requests. A resolved index is a different domain: zero can be the
 * root, and 0xffff (including zero-extended -1) is never dispatched. */
#ifdef __cplusplus
#define SHVI_BONE_INLINE static constexpr
#else
#define SHVI_BONE_INLINE static inline
#endif
SHVI_BONE_INLINE int shvi_bone_key_valid(uint32_t key) {
    return key != 0u && key != UINT32_MAX;
}
SHVI_BONE_INLINE int shvi_bone_index_valid(uint32_t index) {
    return index < UINT16_MAX;
}
/* Pack a key into the existing signed ABI field without narrowing an
 * out-of-range unsigned integer to a signed type. */
SHVI_BONE_INLINE int32_t shvi_bone_key_field(uint32_t key) {
    return key <= INT32_MAX ? (int32_t)key : -1 - (int32_t)(UINT32_MAX - key);
}
#undef SHVI_BONE_INLINE
