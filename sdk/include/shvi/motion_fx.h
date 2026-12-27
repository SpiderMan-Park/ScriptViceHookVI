/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "shvi.h"
#define SHVI_MOTION_FX_ABI_MINOR 3u
enum shvi_fx_state {
    SHVI_FX_UNKNOWN=0, SHVI_FX_LIVE=1, SHVI_FX_RETIRING=2,
    SHVI_FX_REMOVE_SENT=3, SHVI_FX_ISOLATED=4, SHVI_FX_ABSENT=5
};
#define SHVI_MOTION_FX_HAS(api, member) ((api) && (api)->abi_major == 1 && \
    (api)->size >= offsetof(shvi_motion_fx_v1, member) + sizeof((api)->member) && (api)->member)
typedef struct shvi_fx_vec3_v1 { float x,y,z; } shvi_fx_vec3_v1;
#define SHVI_MOTION_FX_SERVICE "shvi.motion_fx"
/* Optional local game tick service, v1. Load "core" first. effect is a nonzero
 * 32-bit effect name hash. Pass 0 to create or your previous positive token
 * to move, resize and renew that effect. ttl_ms is 1..600, scale (0, 10].
 * At most 12 loops per plugin. An expired or foreign token cannot be renewed.
 * emit returns a positive token or 0, stop returns 1 on acceptance or 0.
 * Minor 1 checks removal on a later script-owner tick.
 * Do not pass tokens to native calls. Cleanup runs at the next eligible tick.
 * No ownership of the caller's asset request is taken. */
typedef struct shvi_motion_fx_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    int (*emit)(int token,uint32_t effect,float x,float y,float z,float scale,uint32_t ttl_ms);
    int (*stop)(int token);
    /* v1.2. Setters affect a live, owned token only and never renew it.
     * Use engine-space Euler values. RGB and alpha are each in [0,1].
     * Success means dispatch, not that the authored FX supports tint. */
    int (*orient)(int token,float x,float y,float z);
    int (*colour)(int token,float r,float g,float b);
    int (*alpha)(int token,float value);
    /* Caller loads and retains the asset. Both return a positive token,
     * or 0 on failure. Renew with the same asset, effect and attachment.
     * A bone of -1 binds the entity itself. Otherwise pass a resolved index (0..65534). */
    int (*emit_asset)(int token,uint32_t asset,uint32_t effect,shvi_fx_vec3_v1 position,
                      shvi_fx_vec3_v1 rotation,float scale,uint32_t ttl_ms);
    int (*attach)(int token,uint32_t asset,uint32_t effect,shvi_entity_ref entity,int32_t bone,
                  shvi_fx_vec3_v1 offset,shvi_fx_vec3_v1 rotation,float scale,uint32_t ttl_ms);
    /* 1.3. Query from the owning script tick. asset_ready is -1 on error,
     * 0 when not loaded, 1 when loaded. status returns a shvi_fx_state.
     * UNKNOWN also covers expired history and foreign tokens. */
    int (*asset_ready)(uint32_t asset);
    int (*status)(int token);
} shvi_motion_fx_v1;
