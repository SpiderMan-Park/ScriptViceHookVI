/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "services.h"
#include "shvi.h"
#include "motion_fx.h"
#define SHVI_FX_DIAG_SERVICE "shvi.motion_fx_diag"
#define SHVI_FX_DIAG_ABI_MAJOR 1u
#define SHVI_FX_DIAG_ABI_MINOR 2u
enum shvi_fx_diag_reason {
    SHVI_FXD_NONE=0, SHVI_FXD_OK=1, SHVI_FXD_INVALID=2, SHVI_FXD_WORLD=3,
    SHVI_FXD_FAULT=4, SHVI_FXD_TOKEN=5, SHVI_FXD_EXPIRED=6, SHVI_FXD_RETIRING=7,
    SHVI_FXD_MISMATCH=8, SHVI_FXD_LIMIT=9, SHVI_FXD_POOL=10, SHVI_FXD_SERIAL=11,
    SHVI_FXD_OWNER=12, SHVI_FXD_ASSET_PENDING=13, SHVI_FXD_ASSET_UNKNOWN=14,
    SHVI_FXD_ENTITY=15, SHVI_FXD_MISSING_NATIVE=16, SHVI_FXD_ASSET_SELECT=17,
    SHVI_FXD_START_FAILED=18, SHVI_FXD_START_REJECTED=19, SHVI_FXD_AMBIGUOUS=20,
    SHVI_FXD_ABSENT=21, SHVI_FXD_EXISTENCE_UNKNOWN=22, SHVI_FXD_UPDATE_FAILED=23,
    SHVI_FXD_INTERNAL=24
};
enum shvi_fx_diag_op {
    SHVI_FXD_NO_OP=0, SHVI_FXD_EMIT=1, SHVI_FXD_EMIT_ASSET=2, SHVI_FXD_ATTACH=3
};
typedef struct shvi_fx_diag_v1 {
    uint32_t size,tick,limit,charged,active,pending,remove_sent,isolated,global_free,available;
    /* Capacity only. pending includes remove_sent. isolated is global-only.
     * owner_rc is a passive current probe, SHVI_OK means eligible.
     * No asset request, owner-tick request, cleanup or reservation is made. */
    int32_t owner_rc;
    uint32_t world_ready,fault;
    /* Read immediately after emit/emit_asset/attach on this script tick.
     * NONE means no matching record. input_token=0 means creation.
     * owner_checked gates attempt_owner_rc. asset_ready=-1 means unknown
     * or not checked. A native rejection can coexist with native_rc=0.
     * native_rc is meaningful only if native_error_valid is set. */
    uint32_t op,reason,asset,effect;
    int32_t input_token;
    uint32_t owner_checked;
    int32_t attempt_owner_rc,asset_ready;
    uint32_t native_error_valid;
    int32_t native_rc;
} shvi_fx_diag_v1;
enum shvi_fx_token_kind {
    SHVI_FX_AT_COORD=1, SHVI_FX_ON_ENTITY=2, SHVI_FX_ON_BONE=3
};
/* Last fully accepted parameters, not measured transforms or proof of rendering.
 * Position is a world point for AT_COORD and a local offset otherwise.
 * Bone is a resolved index, or -1. State uses shvi_fx_state. remaining_ms
 * measures the lease, not the particle lifetime. It is zero after retirement.
 * Even a negative presence read can leave lease time on an unreaped slot.
 * exists and entity_exists are native presence samples: -1 means unknown or
 * not queried. A positive sample does not establish native handle identity.
 * Cached, retiring and quarantined records never probe a native handle. */
typedef struct shvi_fx_token_v1 {
    uint32_t size,tick;
    int32_t token;
    uint32_t state,remaining_ms,asset,effect,kind;
    int32_t bone,exists;
    shvi_entity_ref entity;
    shvi_fx_vec3_v1 position,rotation;
    float scale;
    int32_t entity_exists;
} shvi_fx_token_v1;
/* Approximate age in host milliseconds. Last sample has no handle identity.
 * first_request_ms and submitted_ms are monotonic host timestamps. Zero
 * means no such event. No polling, removal, or native calls on read. */
typedef struct shvi_fx_cleanup_v1 {
    uint32_t size,state;
    int32_t token,last_exists;
    uint32_t owner_waits,readbacks;
    uint64_t first_request_ms,submitted_ms,last_check_ms,isolated_ms,confirmed_ms;
} shvi_fx_cleanup_v1;
typedef struct shvi_motion_fx_diag_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    /* Owning integrated script tick only. Initialize out->size. On failure
     * return 0 and leave output unchanged. No handles or other plugin IDs. */
    int (*read)(shvi_fx_diag_v1* out);
    /* 1.1. Inspect only a caller-owned token. Set out->size before calling.
     * Returns 1 for a matching record, including limited absence history.
     * Active records require an eligible script owner to probe presence.
     * Failure leaves output unchanged. Never renews, stops or reaps. */
    int (*inspect)(int token,shvi_fx_token_v1* out);
    /* 1.2. Owner only. Initialize out->size. Returns 1 on match. History
     * retains the most recent retired generation per slot until reuse. */
    int (*cleanup)(int token,shvi_fx_cleanup_v1* out);
} shvi_motion_fx_diag_v1;
static inline int shvi_fx_diag_has_cleanup(const shvi_motion_fx_diag_v1* api){
    return api&&api->abi_major==1&&api->abi_minor>=2&&
        api->size>=offsetof(shvi_motion_fx_diag_v1,cleanup)+sizeof(api->cleanup)&&api->cleanup;
}
static inline int shvi_fx_diag_has_inspect(const shvi_motion_fx_diag_v1* api){
    return api&&api->abi_major==1&&api->abi_minor>=1&&
        api->size>=offsetof(shvi_motion_fx_diag_v1,inspect)+sizeof(api->inspect)&&api->inspect;
}
static inline const shvi_motion_fx_diag_v1* shvi_find_motion_fx_diag(void){
    const shvi_motion_fx_diag_v1* api=(const shvi_motion_fx_diag_v1*)
        shvi_find_service(SHVI_FX_DIAG_SERVICE,SHVI_FX_DIAG_ABI_MAJOR);
    return api&&api->abi_major==1&&
        api->size>=offsetof(shvi_motion_fx_diag_v1,read)+sizeof(api->read)&&api->read?api:NULL;
}
