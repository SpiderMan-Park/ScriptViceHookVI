#pragma once
/* Binary-compatible extension of the bundled VISE 1.1 guest prefix.
 * Include this with the bundled vise.h. Newer VISE SDKs already describe
 * these slots in their own host tables. The external host stays at 1.1. */
#include <vise.h>
#include "vise_draw.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct shvi_vise_image_v1 {
    uint32_t size;
    uint32_t coff_timestamp;
    uint64_t base_address;
    uint64_t image_size;
    vise_str_view_t build;
} shvi_vise_image_v1;

typedef struct shvi_vise_host_v12 {
    vise_host_api_v1 base;
    vise_status_t (VISE_CALL *is_menu_open)(void* ctx, int32_t* open);
    vise_status_t (VISE_CALL *target_image)(void* ctx, shvi_vise_image_v1* image);
} shvi_vise_host_v12;

enum {
    SHVI_VISE_DEFERRED=1, SHVI_VISE_EXCLUDE_SELF=2,
    SHVI_VISE_MOD_SHIFT=1, SHVI_VISE_MOD_CTRL=2, SHVI_VISE_MOD_ALT=4, SHVI_VISE_MOD_REPEAT=8
};
typedef void (VISE_CALL *shvi_vise_event_fn)(void*, vise_str_view_t, vise_str_view_t);
typedef void (VISE_CALL *shvi_vise_script_fn)(void*);
typedef void (VISE_CALL *shvi_vise_key_fn)(void*, uint32_t, int32_t, uint32_t);

typedef struct shvi_vise_host_v13 {
    shvi_vise_host_v12 v12;
    vise_status_t (VISE_CALL *subscribe_event)(void*, vise_str_view_t, shvi_vise_event_fn, void*, vise_handle_t*);
    vise_status_t (VISE_CALL *unsubscribe_event)(void*, vise_handle_t);
    vise_status_t (VISE_CALL *emit_event)(void*, vise_str_view_t, vise_str_view_t, uint32_t);
} shvi_vise_host_v13;

typedef struct shvi_vise_host_v14 {
    shvi_vise_host_v13 v13;
    vise_status_t (VISE_CALL *register_script)(void*, shvi_vise_script_fn, void*, vise_handle_t*);
    vise_status_t (VISE_CALL *unregister_script)(void*, vise_handle_t);
    vise_status_t (VISE_CALL *script_wait)(void*, double);
    vise_status_t (VISE_CALL *register_hud)(void*, shvi_vise_hud_fn, void*, vise_handle_t*);
    vise_status_t (VISE_CALL *unregister_hud)(void*, vise_handle_t);
    vise_status_t (VISE_CALL *register_key)(void*, shvi_vise_key_fn, void*, vise_handle_t*);
    vise_status_t (VISE_CALL *unregister_key)(void*, vise_handle_t);
} shvi_vise_host_v14;

/* Append-only wire format through VISE 1.10. The optional pause and hook
 * services are unavailable on this host. Their descriptors stay opaque.
 * Use query_capability before accessing any optional service. */
struct vise_pause_entry_desc_v1;
struct vise_hook_desc_v1;
typedef void (VISE_CALL *shvi_vise_log_line_fn)(void*,uint64_t,vise_log_level_t,vise_str_view_t);
typedef struct shvi_vise_host_v110 {
    shvi_vise_host_v14 v14;
    vise_status_t (VISE_CALL *register_pause_entry)(void*,const struct vise_pause_entry_desc_v1*,vise_handle_t*);
    vise_status_t (VISE_CALL *unregister_pause_entry)(void*,vise_handle_t);
    vise_status_t (VISE_CALL *set_pause_page_active)(void*,vise_handle_t,int32_t);
    vise_status_t (VISE_CALL *return_to_pause_entry)(void*,vise_handle_t);
    vise_status_t (VISE_CALL *register_hook)(void*,const struct vise_hook_desc_v1*,vise_handle_t*);
    vise_status_t (VISE_CALL *unregister_hook)(void*,vise_handle_t);
    vise_status_t (VISE_CALL *read_log)(void*,uint64_t,shvi_vise_log_line_fn,void*,uint64_t*);
} shvi_vise_host_v110;

static inline const shvi_vise_host_v110* shvi_vise_guest_v110(const vise_host_api_v1* host) {
    if (!host || host->size < sizeof(shvi_vise_host_v110) ||
        host->abi_major != 1 || host->abi_minor < 10) return NULL;
    return (const shvi_vise_host_v110*)host;
}

static inline const shvi_vise_host_v12* shvi_vise_guest_v12(const vise_host_api_v1* host) {
    if (!host || host->size < sizeof(shvi_vise_host_v12) ||
        host->abi_major != 1 || host->abi_minor < 2) return NULL;
    return (const shvi_vise_host_v12*)host;
}

static inline const shvi_vise_host_v13* shvi_vise_guest_v13(const vise_host_api_v1* host) {
    if (!host || host->size < sizeof(shvi_vise_host_v13) ||
        host->abi_major != 1 || host->abi_minor < 3) return NULL;
    return (const shvi_vise_host_v13*)host;
}
static inline const shvi_vise_host_v14* shvi_vise_guest_v14(const vise_host_api_v1* host) {
    if (!host || host->size < sizeof(shvi_vise_host_v14) ||
        host->abi_major != 1 || host->abi_minor < 4) return NULL;
    return (const shvi_vise_host_v14*)host;
}

#ifdef __cplusplus
}
static_assert(sizeof(vise_host_api_v1) == 88);
static_assert(sizeof(shvi_vise_host_v110)==240 && offsetof(shvi_vise_host_v110,v14)==0);
static_assert(offsetof(shvi_vise_host_v110,register_pause_entry)==184 &&
              offsetof(shvi_vise_host_v110,register_hook)==216 &&
              offsetof(shvi_vise_host_v110,read_log)==232);
static_assert(offsetof(shvi_vise_host_v12, is_menu_open) == 88);
static_assert(sizeof(shvi_vise_host_v12) == 104 && sizeof(shvi_vise_image_v1) == 40);
static_assert(sizeof(shvi_vise_host_v13) == 128 && offsetof(shvi_vise_host_v13,subscribe_event)==104);
static_assert(sizeof(shvi_vise_host_v14) == 184 && offsetof(shvi_vise_host_v14,register_script)==128);
#endif
