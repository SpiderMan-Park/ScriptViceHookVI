/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "motion_sample.h"
#define SHVI_MOTION_CONTROL_SERVICE "shvi.motion_control"
#define SHVI_MOTION_CONTROL_ABI_MAJOR 1u
#define SHVI_MOTION_CONTROL_ABI_MINOR 3u

enum shvi_motion_cap {
    SHVI_MOVE_FRAME=1, SHVI_MOVE_FENCE=2, SHVI_MOVE_PHYSICAL_STEP=4,
    SHVI_MOVE_SPEED_LEASE=8, SHVI_MOVE_BINDING=16, SHVI_MOVE_IMPULSE=32,
    SHVI_MOVE_ENTITY_IMPULSE=64
};
enum shvi_force_space { SHVI_FORCE_WORLD=0, SHVI_FORCE_BODY=1 };
enum shvi_move_result {
    SHVI_MOVE_OK=1, SHVI_MOVE_INVALID=-1, SHVI_MOVE_BUSY=-2,
    SHVI_MOVE_STALE=-3, SHVI_MOVE_UNSUPPORTED=-4, SHVI_MOVE_DUPLICATE=-5,
    SHVI_MOVE_PROTECTED=-6, SHVI_MOVE_FAILED=-7, SHVI_MOVE_STOPPED=-8,
    SHVI_MOVE_NO_DATA=-9, SHVI_MOVE_COLLISION_UNREADY=-10
};
typedef struct shvi_move_receipt_v1 {
    uint32_t size;
    int32_t status;
    uint64_t id;
    uint32_t source,dispatched;
    /* Zero = no integration evidence. A later sample is observational. */
    uint32_t integration_known,reserved;
} shvi_move_receipt_v1;

/* Observed displacement from the actual host sample preceding this ID.
 * Times are observation times, not simulation deltas. No causality claim. */
typedef struct shvi_move_measurement_v1 {
    uint32_t size,frames;
    uint64_t id,generation,elapsed_us;
    shvi_motion_sample_v1 before,after;
    float dx,dy,dz,distance,dvx,dvy,dvz;
    uint32_t integration_known;
} shvi_move_measurement_v1;
typedef struct shvi_motion_control_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    /* Dynamic bitset. Check on a regular offline script tick. */
    uint32_t (*capabilities)(void);
    /* One immediate world-space velocity request from a fresh sample.
     * Select FRAME or FENCE. PHYSICAL_STEP is explicitly unsupported.
     * The caller initializes the output size. No retries or queued writes. */
    int (*velocity)(const shvi_motion_sample_v1* sample,uint32_t source,
                    float vx,float vy,float vz,shvi_move_receipt_v1* out);
    /* A later same-entity observation. Only valid for the latest command
     * within 1 second. R23N can return the caller's current same-tick
     * observation. A fresh read supersedes older samples. Check generation
     * before reuse. This cannot identify which force moved an actor. */
    int (*observe)(uint64_t id,shvi_motion_sample_v1* out);
    /* Retire the receipt. Does not set velocity to zero or undo physics. */
    int (*stop)(uint64_t id);
    /* 1.1. World-space center impulse. Shares the velocity deduplication key. */
    int (*impulse)(const shvi_motion_sample_v1* sample,uint32_t source,
                   float x,float y,float z,shvi_move_receipt_v1* out);
    /* 1.2. APPLY_FORCE_TO_ENTITY type 1 with zero offset and component 0.
     * Space selects a world or entity-relative vector. This is a distinct
     * operation from impulse(). Never retry or substitute another mode.
     * All three writes share one receipt slot and deduplication key. */
    int (*entity_impulse)(const shvi_motion_sample_v1* sample,uint32_t source,
                          uint32_t space,float x,float y,float z,shvi_move_receipt_v1* out);
    /* 1.3. Same acceptance rules as observe, additionally requires the
     * original focus and reader. Use instead of observe. Set out->size. */
    int (*measure)(uint64_t id,shvi_move_measurement_v1* out);
} shvi_motion_control_v1;
static inline int shvi_motion_has_measure(const shvi_motion_control_v1* api){
    return api&&api->abi_major==1&&api->abi_minor>=3&&
        api->size>=offsetof(shvi_motion_control_v1,measure)+sizeof(api->measure)&&api->measure;
}
static inline int shvi_motion_has_impulse(const shvi_motion_control_v1* api){
    return api&&api->abi_major==1&&api->abi_minor>=1&&
           api->size>=offsetof(shvi_motion_control_v1,impulse)+sizeof(api->impulse)&&
           api->impulse&&api->capabilities&&(api->capabilities()&SHVI_MOVE_IMPULSE)!=0;
}
static inline int shvi_motion_has_entity_impulse(const shvi_motion_control_v1* api){
    return api&&api->abi_major==1&&api->abi_minor>=2&&
           api->size>=offsetof(shvi_motion_control_v1,entity_impulse)+sizeof(api->entity_impulse)&&
           api->entity_impulse&&api->capabilities&&(api->capabilities()&SHVI_MOVE_ENTITY_IMPULSE)!=0;
}
static inline const shvi_motion_control_v1* shvi_find_motion_control(void){
    const shvi_motion_control_v1* api=(const shvi_motion_control_v1*)
        shvi_find_service(SHVI_MOTION_CONTROL_SERVICE,1);
    return api&&api->abi_major==1&&api->size>=offsetof(shvi_motion_control_v1,stop)+sizeof(api->stop)&&api->capabilities&&
           api->velocity&&api->observe&&api->stop ? api : NULL;
}
