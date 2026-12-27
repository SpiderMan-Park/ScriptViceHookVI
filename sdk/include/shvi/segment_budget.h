/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "segment_targets.h"
#define SHVI_SEGMENT_BUDGET_SERVICE "shvi.segment_budget"
#define SHVI_SEGMENT_BUDGET_ABI_MAJOR 1u
#define SHVI_SEGMENT_BUDGET_ABI_MINOR 0u
#define SHVI_LOS_STANDARD_STARTS 4u
#define SHVI_LOS_TARGET_STARTS 6u
typedef struct shvi_los_usage_v1 {
    uint32_t frame,limit,starts,polls;
    uint32_t reused,frame_starts,in_flight,start_failures;
} shvi_los_usage_v1;
typedef struct shvi_segment_budget_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    /* Same batch, ownership, lifetime and one-call-per-frame rules as
     * segment_targets. A null target table means ordinary segments.
     * max_starts counts attempted native rays, including failed starts.
     * Zero allows validated completions only. No deferred launches.
     * usage may be null. Only use outputs after a return value of 1.
     * starts and polls are local to this call. frame_starts includes
     * other segment clients. in_flight counts tracked segment tickets.
     * Neither number describes the engine's free shape-test capacity. */
    int (*query)(uint64_t camera_token,const shvi_los_segment_v1* segments,
                 const shvi_los_target_v1* targets,uint32_t count,uint32_t max_starts,
                 shvi_los_result_v1* results,shvi_los_usage_v1* usage);
} shvi_segment_budget_v1;
static inline const shvi_segment_budget_v1* shvi_find_segment_budget(void){
    const shvi_segment_budget_v1* api=(const shvi_segment_budget_v1*)
        shvi_find_service(SHVI_SEGMENT_BUDGET_SERVICE,SHVI_SEGMENT_BUDGET_ABI_MAJOR);
    return api&&api->abi_major==1&&api->size>=sizeof(*api)&&api->query?api:NULL;
}
