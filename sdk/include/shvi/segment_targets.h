/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "segment_visibility.h"
#include "motion_sample.h"
#define SHVI_SEGMENT_TARGETS_SERVICE "shvi.segment_targets"
#define SHVI_SEGMENT_TARGETS_ABI_MAJOR 1u
#define SHVI_SEGMENT_TARGETS_ABI_MINOR 0u
#define SHVI_LOS_TARGET_RADIUS 0.35f
#define SHVI_LOS_TARGET_ORIGIN_TOLERANCE 0.05f
#define SHVI_LOS_TARGET_DRIFT 0.02f
#define SHVI_LOS_TARGET_MAX_AGE_MS 100u
#define SHVI_LOS_TARGET_TESTS 63u
#define SHVI_LOS_TARGET_HITS 12u
typedef struct shvi_los_target_v1 {
    shvi_entity_ref entity;
    uint64_t epoch,generation;
} shvi_los_target_v1;
typedef struct shvi_segment_targets_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    /* Same per-plugin frame gate and global budget as segment_visibility.
     * Pass one target per segment, zero-filled for ordinary segments. A null
     * table is equivalent to all-zero entries. Only B can be a target.
     * Target records require a matching motion sample from this script tick.
     * Bits 16 and 32 are eye to B and A to B with only the target excluded.
     * hit_mask is raw. Only accept VISIBLE with all tests complete. */
    int (*query)(uint64_t camera_token,const shvi_los_segment_v1* segments,
                 const shvi_los_target_v1* targets,uint32_t count,shvi_los_result_v1* results);
} shvi_segment_targets_v1;
static inline const shvi_segment_targets_v1* shvi_find_segment_targets(void){
    const shvi_segment_targets_v1* api=(const shvi_segment_targets_v1*)
        shvi_find_service(SHVI_SEGMENT_TARGETS_SERVICE,SHVI_SEGMENT_TARGETS_ABI_MAJOR);
    return api&&api->abi_major==1&&api->size>=sizeof(*api)&&api->query?api:NULL;
}
static inline int shvi_los_target_visible(const shvi_los_result_v1* result){
    return result&&result->state==SHVI_LOS_VISIBLE&&result->reason==SHVI_LOS_OK&&
        result->tested_mask==SHVI_LOS_TARGET_TESTS&&!(result->hit_mask&~SHVI_LOS_TARGET_HITS);
}
