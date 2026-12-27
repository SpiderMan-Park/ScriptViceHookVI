/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "services.h"
#define SHVI_SEGMENT_VISIBILITY_SERVICE "shvi.segment_visibility"
#define SHVI_SEGMENT_VISIBILITY_ABI_MAJOR 1u
#define SHVI_SEGMENT_VISIBILITY_ABI_MINOR 0u
#define SHVI_LOS_BATCH 16u
#define SHVI_LOS_STARTS_PER_FRAME 6u
#define SHVI_LOS_MAX_IN_FLIGHT 6u
#define SHVI_LOS_POLLS_PER_FRAME 32u
#define SHVI_LOS_MAX_AGE_MS 150u
#define SHVI_LOS_MAX_AGE_FRAMES 2u
#define SHVI_LOS_MAX_LENGTH 4.0f
#define SHVI_LOS_MAX_RANGE 120.0f
#define SHVI_LOS_EYE_TOLERANCE 0.15f
#define SHVI_LOS_POINT_TOLERANCE 0.08f
enum shvi_los_state {
    SHVI_LOS_UNKNOWN=0, SHVI_LOS_PENDING=1, SHVI_LOS_VISIBLE=2,
    SHVI_LOS_OCCLUDED=3, SHVI_LOS_EXPIRED=4
};
enum shvi_los_reason {
    SHVI_LOS_OK=0, SHVI_LOS_INVALID=1, SHVI_LOS_VIEW=2, SHVI_LOS_UNLOADED=3,
    SHVI_LOS_BUDGET=4, SHVI_LOS_NATIVE=5, SHVI_LOS_MOVED=6, SHVI_LOS_TIMEOUT=7,
    SHVI_LOS_SESSION=8, SHVI_LOS_UNSUPPORTED=9, SHVI_LOS_REPEAT=10
};
typedef struct shvi_los_point_v1 {float x,y,z;} shvi_los_point_v1;
typedef struct shvi_los_segment_v1 {
    uint32_t key; /* Nonzero, unique within batch, stable across frames. */
    shvi_los_point_v1 a,b;
} shvi_los_segment_v1;
typedef struct shvi_los_result_v1 {
    uint32_t key,state,reason,frame,age_ms;
    /* Bits 1,2,4 = eye to A, midpoint, B. Bit 8 = A to B. */
    uint32_t tested_mask,hit_mask;
} shvi_los_result_v1;
typedef struct shvi_segment_visibility_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    /* Integrated script tick. Submit the whole batch once per game frame.
     * camera_token=0 for gameplay, otherwise a currently owned camera lease.
     * Returns 1 if results were written, 0 for invalid buffers or context.
     * Only VISIBLE may draw, for this frame only. Collision samples, not
     * a depth buffer. Never substitute a previous result or a different view. */
    int (*query)(uint64_t camera_token,const shvi_los_segment_v1* segments,
                 uint32_t count,shvi_los_result_v1* results);
} shvi_segment_visibility_v1;
static inline const shvi_segment_visibility_v1* shvi_find_segment_visibility(void){
    const shvi_segment_visibility_v1* api=(const shvi_segment_visibility_v1*)
        shvi_find_service(SHVI_SEGMENT_VISIBILITY_SERVICE,SHVI_SEGMENT_VISIBILITY_ABI_MAJOR);
    return api&&api->abi_major==1&&api->size>=sizeof(*api)&&api->query?api:NULL;
}
