// SPDX-License-Identifier: GPL-3.0-or-later
// MSVC x64, C++20. Include directories: Verification/reference and Hook/sdk/include.
// The two tables are independent C++ objects throughout. No host binary is loaded.
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <cstdio>
#include <type_traits>

#define COMMON_SLOTS(X) \
    X( 0, log)                     X( 1, game_name)                X( 2, game_build) \
    X( 3, is_blocked)              X( 4, script_register)          X( 5, module_unregister) \
    X( 6, script_wait)             X( 7, native_init)              X( 8, native_push64) \
    X( 9, native_call)             X(10, global_ptr)               X(11, keyboard_register) \
    X(12, tick_register)           X(13, world_get_all)            X(14, entity_ptr) \
    X(15, static_ptr)              X(16, present_register)         X(17, present_unregister) \
    X(18, native_exists)           X(19, script_function_call)     X(20, script_object_pin) \
    X(21, script_object_unpin)     X(22, hud_subtitle_show)        X(23, hud_subtitle_clear) \
    X(24, hud_help_show)           X(25, hud_help_clear)           X(26, script_context_enter) \
    X(27, script_context_leave)    X(28, script_native_task)       X(29, script_task_is_completed) \
    X(30, script_owner_tick)       X(31, input_block)              X(32, notify) \
    X(33, texture_load)            X(34, draw_image)               X(35, ped_create) \
    X(36, game_image)              X(37, game_find)                X(38, game_call) \
    X(39, game_hook)               X(40, game_unhook)

#define NEW_SLOTS(X) \
    X(41, game_tls,                void* (*)()) \
    X(42, native_hash_from_id,     uint64_t (*)(uint64_t)) \
    X(43, script_point_register,   int (*)(void*, uint64_t, void (*)(void*), void*)) \
    X(44, script_point_unregister, int (*)(uint64_t, void (*)(void*), void*)) \
    X(45, ui_texture_add,          int (*)(void*, const char*, const void*, uint32_t, uint64_t*)) \
    X(46, ui_texture_status,       int (*)(const char*)) \
    X(47, ui_texture_remove,       int (*)(const char*))

// Isolate the reference SDK's C-linkage definitions and shared include guard.
// No changes to either header, packing, record definitions or callback types.
namespace vh114 {
#define shvi_module_anchor  vh114_anchor
#define shvi_api_compatible vh114_compatible
#define shvi_f2u            vh114_f2u
#define shvi_u2f            vh114_u2f
#define shvi_p2u            vh114_p2u
#define shvi_engine_hash    vh114_engine_hash
#include <vicehook-0.35.0/shvi/shvi.h>
static_assert(SHVI_ABI_MAJOR == 1 && SHVI_ABI_MINOR == 14);

static const char* check(const shvi_api* api, uint32_t bytes) {
#define CHECK_OLD(i, field) \
    if (bool(SHVI_API_HAS(api, field)) != (bytes >= 8u + ((i) + 1u) * 8u)) return "1.14 " #field;
    COMMON_SLOTS(CHECK_OLD)
#undef CHECK_OLD
    return nullptr;
}
} // namespace vh114

#undef shvi_module_anchor
#undef shvi_api_compatible
#undef shvi_f2u
#undef shvi_u2f
#undef shvi_p2u
#undef shvi_engine_hash
#undef SHVI_H
#undef SHVI_API_HAS
#undef SHVI_ABI_MAJOR
#undef SHVI_ABI_MINOR
#undef SHVI_SDK_VERSION_MAJOR
#undef SHVI_SDK_VERSION_MINOR
#undef SHVI_SDK_VERSION_PATCH
#undef SHVI_SDK_VERSION_STRING
#undef SHVI_ENTITY_PED
#undef SHVI_ENTITY_VEHICLE
#undef SHVI_ENTITY_OBJECT
#undef SHVI_ENTITY_PICKUP
#include <shvi/shvi.h>

namespace {
using Old = vh114::shvi_api;
using New = shvi_api;
static_assert(SHVI_ABI_MAJOR == 1 && SHVI_ABI_MINOR == 18);
static_assert(sizeof(void*) == 8 && sizeof(Old) == 336 && sizeof(New) == 392);
static_assert(alignof(Old) == 8 && alignof(New) == 8);
static_assert(std::is_standard_layout_v<Old> && std::is_standard_layout_v<New>);
static_assert(std::is_trivially_copyable_v<Old> && std::is_trivially_copyable_v<New>);

// Verify each record before mapping its nominal type across the two headers.
#define RECORD(T, bytes) \
    static_assert(std::is_standard_layout_v<vh114::T> && std::is_standard_layout_v<T>); \
    static_assert(sizeof(vh114::T) == (bytes) && sizeof(T) == (bytes)); \
    static_assert(alignof(vh114::T) == 8 && alignof(T) == 8)
#define MEMBER(T, f, off) \
    static_assert(offsetof(vh114::T, f) == (off) && offsetof(T, f) == (off)); \
    static_assert(std::is_same_v<decltype(vh114::T::f), decltype(T::f)>)
MEMBER(shvi_api, size, 0);
MEMBER(shvi_api, abi_major, 4);
MEMBER(shvi_api, abi_minor, 6);
RECORD(shvi_entity_ref, 16);
MEMBER(shvi_entity_ref, lo, 0);
MEMBER(shvi_entity_ref, hi, 8);
RECORD(shvi_present_info, 56);
MEMBER(shvi_present_info, struct_size, 0);
MEMBER(shvi_present_info, width, 4);
MEMBER(shvi_present_info, height, 8);
MEMBER(shvi_present_info, format, 12);
MEMBER(shvi_present_info, swap_chain, 16);
MEMBER(shvi_present_info, device, 24);
MEMBER(shvi_present_info, queue, 32);
MEMBER(shvi_present_info, command_list, 40);
MEMBER(shvi_present_info, back_buffer_index, 48);
#undef MEMBER
#undef RECORD

// Only nominal record names change. Preserve qualifiers, indirection, return
// types and all parameter types, including those of nested present callbacks.
template<class T> struct Map { using type = T; };
template<class T> using Mapped = typename Map<T>::type;
template<> struct Map<vh114::shvi_entity_ref> { using type = shvi_entity_ref; };
template<> struct Map<vh114::shvi_present_info> { using type = shvi_present_info; };
template<> struct Map<Old> { using type = New; };
template<class T> struct Map<const T> { using type = const Mapped<T>; };
template<class T> struct Map<T*> { using type = Mapped<T>*; };
template<class R, class... A> struct Map<R (*)(A...)> { using type = Mapped<R> (*)(Mapped<A>...); };
static_assert(std::is_same_v<Mapped<vh114::shvi_plugin_load_fn>, shvi_plugin_load_fn>);
static_assert(std::is_same_v<vh114::shvi_plugin_unload_fn, shvi_plugin_unload_fn>);

#define SLOT(i, f) \
    static_assert(offsetof(Old, f) == 8u + 8u * (i) && offsetof(New, f) == offsetof(Old, f), #f " offset"); \
    static_assert(std::is_same_v<Mapped<decltype(Old::f)>, decltype(New::f)>, #f " type");
COMMON_SLOTS(SLOT)
#undef SLOT
#define TAIL(i, f, signature) \
    static_assert(offsetof(New, f) == 8u + 8u * (i), #f " offset"); \
    static_assert(std::is_same_v<decltype(New::f), signature>, #f " type");
NEW_SLOTS(TAIL)
#undef TAIL
static_assert(offsetof(New, game_tls) == sizeof(Old));
static_assert(offsetof(New, ui_texture_remove) + sizeof(New::ui_texture_remove) == sizeof(New));

// The new SHVI_API_HAS requires an explicit null check. Size only proves
// presence, so check both the negotiated revision and the pointer before use.
bool canRemove(const New* api) {
    return api && api->abi_major == 1 && api->abi_minor >= 18 &&
           SHVI_API_HAS(api, ui_texture_remove) && api->ui_texture_remove;
}
int mockRemove(const char*) { return SHVI_OK; }
const char* check(const New* api, uint32_t bytes) {
#define CHECK_NEW(i, field) \
    if (bool(SHVI_API_HAS(api, field)) != (bytes >= 8u + ((i) + 1u) * 8u)) return "1.18 " #field;
#define CHECK_TAIL(i, field, signature) CHECK_NEW(i, field)
    COMMON_SLOTS(CHECK_NEW)
    NEW_SLOTS(CHECK_TAIL)
#undef CHECK_TAIL
#undef CHECK_NEW
    return nullptr;
}
} // namespace

int main() {
    Old oldApi{};
    New newApi{};
    oldApi.abi_major = newApi.abi_major = 1;
    oldApi.abi_minor = 14;
    newApi.abi_minor = 18;
    if (canRemove(nullptr) || vh114::check(nullptr, 0)) return 1;
    newApi.size = sizeof(New);
    if (canRemove(&newApi)) return 2;
    newApi.ui_texture_remove = mockRemove;
    // Test every partial slot, exact limits and an enlarged future table.
    // Only size and header fields are read before a member is known to fit.
    for (uint32_t bytes = 0; bytes <= sizeof(New) + 8; ++bytes) {
        oldApi.size = newApi.size = bytes;
        const char* error = vh114::check(&oldApi, bytes);
        if (!error) error = check(&newApi, bytes);
        if (error) {
            std::fprintf(stderr, "FAIL %s at size %u\n", error, bytes);
            return 3;
        }
        if (bool(vh114::vh114_compatible(&oldApi)) != (bytes >= sizeof(Old)) ||
            bool(shvi_api_compatible(&newApi)) != (bytes >= sizeof(New)) ||
            canRemove(&newApi) != (bytes >= sizeof(New))) return 4;
    }
    newApi.abi_minor = 14;
    if (canRemove(&newApi)) return 5;
    newApi.abi_major = oldApi.abi_major = 2;
    newApi.abi_minor = 18;
    if (shvi_api_compatible(&newApi) || vh114::vh114_compatible(&oldApi) || canRemove(&newApi)) return 6;
    std::puts("PASS x64 SHVI 1.14 -> 1.18: 41 matching slots (336 bytes), 7 appended (392 bytes).");
    std::puts("PASS size 0..400, null table, missing callback, old minor and wrong major. Layout only.");
    return 0;
}
