/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "motion_control.h"
#include "bone.h"
#define SHVI_ENTITY_LINK_SERVICE "shvi.entity_link"
#define SHVI_ENTITY_LINK_ABI_MAJOR 1u
#define SHVI_ENTITY_LINK_ABI_MINOR 1u
#define SHVI_ENTITY_LINK_TTL_MS 250u
enum shvi_link_result {
    SHVI_LINK_OK=1, SHVI_LINK_INVALID=-1, SHVI_LINK_CONTEXT=-2, SHVI_LINK_STALE=-3,
    SHVI_LINK_UNAVAILABLE=-4, SHVI_LINK_BUSY=-5, SHVI_LINK_PROTECTED=-6,
    SHVI_LINK_UNLOADED=-7, SHVI_LINK_BLOCKED=-8, SHVI_LINK_UNCONFIRMED=-9,
    SHVI_LINK_COLLISION=-10, SHVI_LINK_TAKEN=-11, SHVI_LINK_NO_IMPULSE=-12
};
typedef struct shvi_link_request_v1 {
    uint32_t size;
    int32_t bone_id; /* 32-bit key via shvi_bone_key_field(). Not a resolved index. */
    shvi_entity_ref child,parent;
    float x,y,z; /* local offset in metres */
} shvi_link_request_v1;
/* Opt-in two-stage release. Only begin_release on a live lease can arm it.
 * No force is queued. Poll status on later script callbacks, recheck intent
 * and target policy, then explicitly launch once while READY. Never follow
 * a synchronous release with begin_release. No launch on timeout or cancel. */
#define SHVI_LINK_MAX_WINDOW_MS 1000u
#define SHVI_LINK_READY_MS 400u
enum shvi_link_stage {
    SHVI_LINK_HELD=1, SHVI_LINK_WAITING=2, SHVI_LINK_READY=3, SHVI_LINK_SENT=4,
    SHVI_LINK_FAILED=5, SHVI_LINK_CANCELLED=6, SHVI_LINK_EXPIRED=7,
    SHVI_LINK_CLEANING=8, SHVI_LINK_RELEASED=9 /* cleanup only, never launch */
};
typedef struct shvi_link_status_v1 {
    uint32_t size,stage;
    uint64_t token,epoch;
    shvi_entity_ref child,parent;
    int32_t result; /* WAITING can report CONTEXT or UNCONFIRMED. */
    uint32_t remaining_ms,detach_attempted,detach_confirmed;
    shvi_move_receipt_v1 receipt;
} shvi_link_status_v1;

typedef struct shvi_entity_link_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    int (*available)(void);
    int (*attach)(const shvi_link_request_v1* request,uint64_t* token);
    int (*renew)(uint64_t token);
    /* 1 = detached with collision enabled. If impulse is 1, also require
     * a dispatched world impulse. No deferred impulse or automatic retry.
     * Read the optional launch command via shvi.motion_control.observe. */
    int (*release)(uint64_t token,int impulse,float x,float y,float z,shvi_move_receipt_v1* launch);
    /* 1.1. window_ms in [1,1000] covers the entire handoff. Returns 1
     * for accepted (WAITING or READY), negative for immediate rejection.
     * READY lasts at most 400 ms and never extends the original deadline.
     * Status is owner-only, 1 on a matching report, 0 otherwise. Initialize
     * out->size. A new binding supersedes the single report. */
    int (*begin_release)(uint64_t token,uint32_t window_ms);
    int (*status)(uint64_t token,shvi_link_status_v1* out);
    /* Single attempt, world center impulse. A dispatch failure is terminal.
     * cancel only revokes a handoff, it does not interrupt detach cleanup. */
    int (*launch)(uint64_t token,float x,float y,float z,shvi_move_receipt_v1* out);
    int (*cancel)(uint64_t token);
} shvi_entity_link_v1;
static inline int shvi_link_has_handoff(const shvi_entity_link_v1* api){
    return api&&api->abi_major==1&&api->abi_minor>=1&&
        api->size>=offsetof(shvi_entity_link_v1,cancel)+sizeof(api->cancel)&&
        api->begin_release&&api->status&&api->launch&&api->cancel;
}
static inline const shvi_entity_link_v1* shvi_find_entity_link(void){
    const shvi_entity_link_v1* api=(const shvi_entity_link_v1*)shvi_find_service(SHVI_ENTITY_LINK_SERVICE,1);
    return api&&api->abi_major==1&&api->size>=offsetof(shvi_entity_link_v1,release)+sizeof(api->release)&&api->available&&api->attach&&
           api->renew&&api->release ? api : NULL;
}
