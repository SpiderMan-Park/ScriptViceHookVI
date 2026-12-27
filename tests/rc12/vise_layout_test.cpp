// SPDX-License-Identifier: GPL-3.0-or-later
// Reference: ViceHook 296720ae49d532964265d8c34fccac133ae66fa0,
// sdk/compat/vise/vise.h. Keep it outside all production include paths.
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <shvi/vise_guest.h>
static_assert(VISE_ABI_MAJOR == 1 && VISE_ABI_MINOR == 1);
static_assert(VISE_NATIVE_MAX_ARGS == 32 && VISE_NATIVE_MAX_RETURNS == 4);

// Isolate the three sets of C declarations. Rename only the C-linkage
// inline helpers, leaving even the compatibility predicates intact.
#undef VISE_H
#undef VISE_ABI_MINOR
#define vise_handle_valid client_handle_valid
#define vise_host_compatible client_compatible
#define vise_status_name client_status_name
namespace client {
#include "../../sdk/compat/vise14/vise.h"
static_assert(VISE_ABI_MAJOR == 1 && VISE_ABI_MINOR == 4);
}
#undef vise_status_name
#undef vise_host_compatible
#undef vise_handle_valid
#undef VISE_H
#undef VISE_ABI_MINOR
#define vise_handle_valid ref_handle_valid
#define vise_host_compatible ref_compatible
#define vise_status_name ref_status_name
namespace ref {
#include "reference/vise-1.10/vise.h"
static_assert(VISE_ABI_MAJOR == 1 && VISE_ABI_MINOR == 10);
}
#undef vise_status_name
#undef vise_host_compatible
#undef vise_handle_valid

// Normalize only the independently declared record names; compare actual
// types recursively, including callback arguments, const, and array bounds.
template<class T> struct Canon { using type = T; };
template<class T> using CanonT = typename Canon<T>::type;
template<class T> struct Canon<const T> { using type = const CanonT<T>; };
template<class T> struct Canon<T*> { using type = CanonT<T>*; };
template<class R, class... A> struct Canon<R (VISE_CALL *)(A...)> {
    using type = CanonT<R> (VISE_CALL *)(CanonT<A>...);
};
#define MAP(local, name) \
    template<> struct Canon<client::name> { using type = local; }; \
    template<> struct Canon<ref::name> { using type = local; }
#define RECORD(local, name) \
    MAP(local, name); \
    static_assert(sizeof(local) == sizeof(client::name) && sizeof(local) == sizeof(ref::name)); \
    static_assert(alignof(local) == alignof(client::name) && alignof(local) == alignof(ref::name))
RECORD(vise_status_t, vise_status_t);
RECORD(vise_log_level_t, vise_log_level_t);
RECORD(vise_str_view_t, vise_str_view_t);
RECORD(vise_handle_t, vise_handle_t);
RECORD(vise_native_ctx_v1, vise_native_ctx_v1);
RECORD(vise_plugin_info_v1, vise_plugin_info_v1);
RECORD(shvi_vise_image_v1, vise_target_image_info_v1);
MAP(vise_host_api_v1, vise_host_api_v1);
MAP(shvi_vise_draw_v1, vise_draw_api_v1);
#undef RECORD
#undef MAP

#define VALUE(a, b) static_assert(int(a) == int(client::b) && int(a) == int(ref::b))
VALUE(VISE_OK, VISE_OK);
VALUE(VISE_ERR_INVALID_ARG, VISE_ERR_INVALID_ARG);
VALUE(VISE_ERR_ABI_MISMATCH, VISE_ERR_ABI_MISMATCH);
VALUE(VISE_ERR_NOT_SUPPORTED, VISE_ERR_NOT_SUPPORTED);
VALUE(VISE_ERR_ALREADY_REGISTERED, VISE_ERR_ALREADY_REGISTERED);
VALUE(VISE_ERR_OUT_OF_MEMORY, VISE_ERR_OUT_OF_MEMORY);
VALUE(VISE_ERR_NOT_FOUND, VISE_ERR_NOT_FOUND);
VALUE(VISE_ERR_UNAVAILABLE, VISE_ERR_UNAVAILABLE);
VALUE(VISE_ERR_INTERNAL, VISE_ERR_INTERNAL);
VALUE(VISE_LOG_TRACE, VISE_LOG_TRACE);
VALUE(VISE_LOG_DEBUG, VISE_LOG_DEBUG);
VALUE(VISE_LOG_INFO, VISE_LOG_INFO);
VALUE(VISE_LOG_WARN, VISE_LOG_WARN);
VALUE(VISE_LOG_ERROR, VISE_LOG_ERROR);
VALUE(SHVI_VISE_DEFERRED, VISE_EVENT_EMIT_DEFERRED);
VALUE(SHVI_VISE_EXCLUDE_SELF, VISE_EVENT_EMIT_EXCLUDE_SELF);
VALUE(SHVI_VISE_MOD_SHIFT, VISE_KEY_MOD_SHIFT);
VALUE(SHVI_VISE_MOD_CTRL, VISE_KEY_MOD_CTRL);
VALUE(SHVI_VISE_MOD_ALT, VISE_KEY_MOD_ALT);
VALUE(SHVI_VISE_MOD_REPEAT, VISE_KEY_MOD_REPEAT);
#undef VALUE

#define MATCH(local, name) \
    static_assert(std::is_same_v<local, CanonT<client::name>> && std::is_same_v<local, CanonT<ref::name>>)
MATCH(vise_plugin_entry_fn, vise_plugin_entry_fn);
MATCH(vise_plugin_shutdown_fn, vise_plugin_shutdown_fn);
#undef MATCH

#define FIELD(local, name, field) \
    static_assert(offsetof(local, field) == offsetof(client::name, field) && \
                  offsetof(local, field) == offsetof(ref::name, field)); \
    static_assert(std::is_same_v<decltype(local::field), CanonT<decltype(client::name::field)>> && \
                  std::is_same_v<decltype(local::field), CanonT<decltype(ref::name::field)>>)
#define SAME(name, field) FIELD(name, name, field)
SAME(vise_str_view_t, data);
SAME(vise_str_view_t, len);
SAME(vise_handle_t, id);
SAME(vise_handle_t, generation);
SAME(vise_native_ctx_v1, size);
SAME(vise_native_ctx_v1, arg_count);
SAME(vise_native_ctx_v1, return_count);
SAME(vise_native_ctx_v1, flags);
SAME(vise_native_ctx_v1, args);
SAME(vise_native_ctx_v1, returns);
SAME(vise_plugin_info_v1, size);
SAME(vise_plugin_info_v1, abi_major);
SAME(vise_plugin_info_v1, abi_minor);
SAME(vise_plugin_info_v1, name);
SAME(vise_plugin_info_v1, version);
SAME(vise_plugin_info_v1, author);
FIELD(shvi_vise_image_v1, vise_target_image_info_v1, size);
FIELD(shvi_vise_image_v1, vise_target_image_info_v1, coff_timestamp);
FIELD(shvi_vise_image_v1, vise_target_image_info_v1, base_address);
FIELD(shvi_vise_image_v1, vise_target_image_info_v1, image_size);
FIELD(shvi_vise_image_v1, vise_target_image_info_v1, build);

static_assert(offsetof(shvi_vise_host_v12, base) == 0 && offsetof(shvi_vise_host_v13, v12) == 0 &&
              offsetof(shvi_vise_host_v14, v13) == 0);
SAME(vise_host_api_v1, size);
SAME(vise_host_api_v1, abi_major);
SAME(vise_host_api_v1, abi_minor);
SAME(vise_host_api_v1, ctx);
SAME(vise_host_api_v1, log);
SAME(vise_host_api_v1, register_tick);
SAME(vise_host_api_v1, unregister_tick);
SAME(vise_host_api_v1, query_capability);
SAME(vise_host_api_v1, register_ui);
SAME(vise_host_api_v1, unregister_ui);
SAME(vise_host_api_v1, invoke_native);
SAME(vise_host_api_v1, invoke_interface);
SAME(vise_host_api_v1, resolve_native_name);
#undef SAME
#define HOST(ver, field) FIELD(shvi_vise_host_v##ver, vise_host_api_v1, field)
HOST(12, is_menu_open);
HOST(12, target_image);
HOST(13, subscribe_event);
HOST(13, unsubscribe_event);
HOST(13, emit_event);
HOST(14, register_script);
HOST(14, unregister_script);
HOST(14, script_wait);
HOST(14, register_hud);
HOST(14, unregister_hud);
HOST(14, register_key);
HOST(14, unregister_key);
#undef HOST
#define HUD(field) FIELD(shvi_vise_draw_v1, vise_draw_api_v1, field)
HUD(size);
HUD(ctx);
HUD(viewport_width);
HUD(viewport_height);
HUD(draw_rect);
HUD(draw_rect_outline);
HUD(draw_line);
HUD(draw_text);
HUD(measure_text);
#undef HUD
#undef FIELD

using Host = ref::vise_host_api_v1;
using Hud = ref::vise_draw_api_v1;
static_assert(sizeof(client::vise_host_api_v1) == sizeof(shvi_vise_host_v14));
static_assert(sizeof(client::vise_draw_api_v1) == sizeof(shvi_vise_draw_v1));
static_assert(offsetof(Host, register_pause_entry) == sizeof(shvi_vise_host_v14));
static_assert(offsetof(Host, register_hook) == 216 && offsetof(Host, read_log) == 232);
static_assert(sizeof(Host) == 240 && sizeof(Host)==sizeof(shvi_vise_host_v110));
static_assert(offsetof(Host, register_pause_entry)==offsetof(shvi_vise_host_v110, register_pause_entry));
static_assert(offsetof(Host, unregister_pause_entry)==offsetof(shvi_vise_host_v110, unregister_pause_entry));
static_assert(offsetof(Host, set_pause_page_active)==offsetof(shvi_vise_host_v110, set_pause_page_active));
static_assert(offsetof(Host, return_to_pause_entry)==offsetof(shvi_vise_host_v110, return_to_pause_entry));
static_assert(offsetof(Host, register_hook)==offsetof(shvi_vise_host_v110, register_hook));
static_assert(offsetof(Host, unregister_hook)==offsetof(shvi_vise_host_v110, unregister_hook));
static_assert(offsetof(Host, read_log)==offsetof(shvi_vise_host_v110, read_log));
static_assert(offsetof(Hud, draw_text_px) == sizeof(shvi_vise_draw_v1));
static_assert(offsetof(Hud, draw_rect_gradient) == 80 && sizeof(Hud) == 136);
static_assert(offsetof(ref::vise_pause_entry_desc_v1, icon_kind) == 48 &&
              sizeof(ref::vise_pause_entry_desc_v1) == 64);

// Check both real compatibility predicates at their boundaries. Do not
// cast a short guest table to the larger 1.10 type, even in this test.
int main() {
    shvi_vise_host_v14 guest{};
    auto& base = guest.v13.v12.base;
    base.size = sizeof guest;
    base.abi_major = 1;
    base.abi_minor = 4;
    if (shvi_vise_guest_v14(&base) != &guest) return 1;
    client::vise_host_api_v1 api{};
    api.size = base.size;
    api.abi_major = base.abi_major;
    api.abi_minor = base.abi_minor;
    if (!client::client_compatible(&api) || client::client_compatible(nullptr)) return 2;
    --api.size;
    if (client::client_compatible(&api)) return 3;
    ++api.size;
    --api.abi_minor;
    if (client::client_compatible(&api)) return 4;
    ++api.abi_minor;
    ++api.abi_major;
    if (client::client_compatible(&api)) return 5;
    Host full{};
    full.abi_major = 1;
    full.abi_minor = 10;
    full.size = base.size;
    if (ref::ref_compatible(&full)) return 6;
    full.size = sizeof full;
    full.abi_minor = 4;
    if (ref::ref_compatible(&full)) return 7;
    full.abi_minor = 10;
    return ref::ref_compatible(&full) ? 0 : 8;
}
