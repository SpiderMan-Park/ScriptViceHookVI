/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "services.h"
#include "shvi.h"
#include <stdint.h>
#define SHVI_PED_GROUP_SERVICE "shvi.ped_group"
#define SHVI_PED_GROUP_ABI_MAJOR 1u
#define SHVI_PED_GROUP_ABI_MINOR 0u
/* Raw observations, never an authorization to affect a ped. Boolean fields
 * are -1 unknown/not queried, 0 false, 1 true. Suffix 0/1 selects the last
 * native argument. Its gameplay meaning is not established for this build.
 * A missing group, a negative result or an unknown field is not proof of
 * non-membership. Never interpret a group as a ped or as a scalar. */
enum shvi_group_result {
    SHVI_GROUP_OK=1, SHVI_GROUP_INVALID=-1, SHVI_GROUP_CONTEXT=-2,
    SHVI_GROUP_STALE=-3, SHVI_GROUP_UNAVAILABLE=-4
};
enum shvi_group_index {
    SHVI_GROUP_INDEX_UNKNOWN=0, SHVI_GROUP_INDEX_EMPTY=1,
    SHVI_GROUP_INDEX_MISSING=2, SHVI_GROUP_INDEX_LIVE=3
};
typedef struct shvi_ped_group_v1 {
    uint32_t size,frame;
    uint64_t epoch;
    shvi_entity_ref ped,group,leader;
    int32_t in_group_0,in_group_1,exists,leader_known;
    uint32_t index_state,tick;
} shvi_ped_group_v1;
typedef struct shvi_group_relation_v1 {
    uint32_t size,frame;
    uint64_t epoch;
    shvi_entity_ref ped,group;
    int32_t exists,leader,member_0,member_1;
    uint32_t tick,reserved;
} shvi_group_relation_v1;
typedef struct shvi_ped_group_api_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    /* Script tick only. Set out->size. 1 = a coherent observation, even
     * when a native is inconclusive. Negative = output left untouched.
     * relation requires a live group from read in the same world and frame.
     * Keep the original read for each of the player and partner. */
    int (*read)(shvi_entity_ref ped,shvi_ped_group_v1* out);
    int (*relation)(shvi_entity_ref ped,shvi_entity_ref group,shvi_group_relation_v1* out);
} shvi_ped_group_api_v1;
static inline const shvi_ped_group_api_v1* shvi_find_ped_group(void){
    const shvi_ped_group_api_v1* api=(const shvi_ped_group_api_v1*)
        shvi_find_service(SHVI_PED_GROUP_SERVICE,1);
    return api&&api->abi_major==1&&api->size>=sizeof(*api)&&api->read&&api->relation?api:NULL;
}
