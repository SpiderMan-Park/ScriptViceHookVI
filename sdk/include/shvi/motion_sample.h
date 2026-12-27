/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "services.h"
#include "shvi.h"
#include <stddef.h>
#include <stdint.h>

#define SHVI_MOTION_SAMPLE_SERVICE "shvi.motion_sample"
#define SHVI_MOTION_SAMPLE_ABI_MAJOR 1u
#define SHVI_MOTION_SAMPLE_ABI_MINOR 3u
#define SHVI_SAMPLE_FENCE_SEEN 1u
#define SHVI_SAMPLE_FENCE_INTERVAL 2u
#define SHVI_SAMPLE_FRAME_TIME 4u
/* For booleans test the VALID bit first. Airborne=false does not prove
 * ground support, and collision history is not a contact manifold. */
#define SHVI_SAMPLE_SCRIPT_READ 16u
#define SHVI_SAMPLE_AIR_VALID 32u
#define SHVI_SAMPLE_IN_AIR 64u
#define SHVI_SAMPLE_HIT_VALID 128u
#define SHVI_SAMPLE_COLLIDED 256u
#define SHVI_SAMPLE_LOADED_VALID 512u
#define SHVI_SAMPLE_LOADED 1024u
#define SHVI_SAMPLE_WAIT_VALID 2048u
#define SHVI_SAMPLE_WAIT_COLLISION 4096u
#define SHVI_SAMPLE_WATER_VALID 8192u
#define SHVI_SAMPLE_IN_WATER 16384u
#define SHVI_SAMPLE_SYSTEM_STEP 8u
/* 1.3. Epoch tracks the observed world, independent of script worker
 * and focus. Foreground is advisory. Writes still recheck focus. */
#define SHVI_SAMPLE_CUTSCENE_VALID 32768u
#define SHVI_SAMPLE_CUTSCENE_ACTIVE 65536u
#define SHVI_SAMPLE_FOREGROUND 131072u

/* All *_us values use one host monotonic clock. The optional fence is a
 * script-thread observation after the existing experimental fence returns.
 * Neither a fence nor a game frame identifies an engine integration step.
 * Compare sequences only within one epoch and for the same entity. */
typedef struct shvi_motion_sample_v1 {
    uint32_t size,flags;
    uint64_t epoch,observed_us,fence_seq,fence_us,fence_gap_us;
    shvi_entity_ref entity;
    uint32_t tick,frame,game_ms;
    float frame_time,system_step;
    float x,y,z,vx,vy,vz,speed;
} shvi_motion_sample_v1;

typedef struct shvi_motion_samples_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    /* Offline integrated script tick only. Set out->size before calling.
     * 1 = fresh read, 0 = no sample and output unchanged. Use before
     * submitting new movement. No native runs inside the fence observer. */
    int (*read)(shvi_entity_ref entity,shvi_motion_sample_v1* out);
    /* 1.2. A host observation generation, not an engine allocation ID.
     * Zero means unknown. Cache alongside the returned sample, not later. */
    uint64_t (*generation)(const shvi_motion_sample_v1* sample);
} shvi_motion_samples_v1;
static inline uint64_t shvi_motion_generation(const shvi_motion_samples_v1* api,
                                            const shvi_motion_sample_v1* sample){
    return api&&api->abi_major==1&&api->abi_minor>=2&&api->size>=sizeof(*api)&&
           api->generation?api->generation(sample):0;
}

static inline const shvi_motion_samples_v1* shvi_find_motion_samples(void) {
    const shvi_motion_samples_v1* api=(const shvi_motion_samples_v1*)
        shvi_find_service(SHVI_MOTION_SAMPLE_SERVICE,SHVI_MOTION_SAMPLE_ABI_MAJOR);
    return api && api->size>=offsetof(shvi_motion_samples_v1,read)+sizeof(api->read) &&
           api->abi_major==SHVI_MOTION_SAMPLE_ABI_MAJOR && api->read ? api : NULL;
}
