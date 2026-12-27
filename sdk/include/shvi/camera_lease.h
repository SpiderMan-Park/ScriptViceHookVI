/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "services.h"
#include <stddef.h>
#include <stdint.h>

/* Optional owner-tick service on the integrated 1.0.2.1 profile.
 * Position is world-space. Rotation and FOV use degrees, order 2.
 * A missing provider or zero acquisition means keep gameplay view.
 * TTL cleanup is host-owned and independent of the hot reload switch. */
#define SHVI_CAMERA_LEASE_SERVICE "shvi.camera_lease"
#define SHVI_CAMERA_LEASE_ABI_MAJOR 1u
#define SHVI_CAMERA_LEASE_ABI_MINOR 5u
enum shvi_camera_update {
    SHVI_CAMERA_REJECTED=0, SHVI_CAMERA_APPLIED=1, SHVI_CAMERA_SETTLING=2
};
enum shvi_camera_reason {
    SHVI_CAMERA_NONE=0, SHVI_CAMERA_EXPIRED=1, SHVI_CAMERA_CONTEXT=2,
    SHVI_CAMERA_FOCUS=3, SHVI_CAMERA_OWNER=4, SHVI_CAMERA_INVALID_POSE=5,
    SHVI_CAMERA_SET_FAILED=6, SHVI_CAMERA_READBACK=7, SHVI_CAMERA_SESSION=8,
    SHVI_CAMERA_RELEASE_REQUESTED=9, SHVI_CAMERA_PENDING_TIMEOUT=10
};
typedef struct shvi_camera_status_v1 {
    uint32_t size,reason;
    uint64_t token,remaining_ms,late_ms;
    uint32_t pending,retiring,closed,gameplay_confirmed;
} shvi_camera_status_v1;
#define SHVI_CAMERA_LEASE_PENDING_MS 400u
#define SHVI_CAMERA_LEASE_TTL_MS 180u

#define SHVI_CAMERA_MAX_TTL_MS 500u
#define SHVI_CAMERA_MAX_PENDING_MS 900u
typedef struct shvi_camera_timing_v1 {
    uint32_t size,lease_ms,activation_ms,renewals;
    uint64_t token,started_ms,confirmed_ms,last_renew_ms;
    uint64_t last_tick_gap_ms,max_tick_gap_ms,last_renew_gap_ms,max_renew_gap_ms;
} shvi_camera_timing_v1;

typedef struct shvi_camera_pose_v1 {
    uint32_t size;
    float x,y,z;
    float rot_x,rot_y,rot_z;
    int32_t rotation_order;
    float fov_degrees;
} shvi_camera_pose_v1;

/* A provider may publish this service only when it can validate normal
 * gameplay, exclude transfers and story cameras, prove camera identity on
 * every mutation, and retire its own generation on expiry or owner loss.
 * Token zero is invalid. Never pass tokens to camera natives. Renew on
 * script ticks. On failure discard the token and do not force rendering. */
typedef struct shvi_camera_lease_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    uint64_t (*acquire)(const shvi_camera_pose_v1* pose);
    /* Both mutations independently revalidate ownership at point of use.
     * renew returns 1 only after applying the pose and renewing the lease.
     * release returns 1 only after safe restoration and retirement.
     * Failure returns 0 and must never overwrite another camera. */
    int (*renew)(uint64_t token,const shvi_camera_pose_v1* pose);
    int (*release)(uint64_t token);
    /* ABI 1.1. Read-only, never renews. Return 1 only for this caller,
     * session, generation and live bound entity, before expiry, while
     * this exact camera is rendering without interpolation or takeover.
     * Any mismatch, uncertainty or invalid token returns 0. */
    int (*owns)(uint64_t token);
    /* ABI 1.2. Optional deferred activation. begin returns zero on refusal
     * or a token that is either live or waiting for a rendering tick.
     * Only owns grants permission to proceed. While pending, keep the
     * original pose, skip movement and renewal, or release to cancel.
     * No polling extends either deadline. The host alone promotes a
     * waiting token and starts its regular TTL on confirmed rendering. */
    uint64_t (*begin)(const shvi_camera_pose_v1* pose);
    int (*pending)(uint64_t token);
    /* 1.3. Last token, owner only. A historical read never renews the lease.
     * closed means retired bookkeeping, not proof that gameplay returned. */
    int (*status)(uint64_t token,shvi_camera_status_v1* out);
    /* 1.4. Opt-in for slow callbacks. lease_ms 180..500, activation_ms
     * 400..900. Same proof, owner, transition and focus rules as begin().
     * Timing is monotonic host time, no renewal on reads. Set out->size. */
    uint64_t (*begin_timed)(const shvi_camera_pose_v1* pose,uint32_t lease_ms,uint32_t activation_ms);
    int (*timing)(uint64_t token,shvi_camera_timing_v1* out);
    /* 1.5. Optional. APPLIED is a confirmed renewal. SETTLING means a
     * submitted pose is waiting for a later host frame, without extending
     * the original deadline. Do not advance inputs or send another pose.
     * A read never promotes the token. Resume only after settling returns
     * zero AND owns returns one. release still cancels a waiting update.
     * REJECTED is terminal. The legacy renew function remains binary. */
    int (*renew_checked)(uint64_t token,const shvi_camera_pose_v1* pose);
    int (*settling)(uint64_t token);
} shvi_camera_lease_v1;

/* The v1.0 prefix remains intact. New consumers require the proof
 * callback before acquiring a lease. Never read past a shorter table. */
static inline int shvi_camera_lease_supported(const shvi_camera_lease_v1* c) {
    return c && c->size>=offsetof(shvi_camera_lease_v1,owns)+sizeof(c->owns) &&
           c->abi_major==SHVI_CAMERA_LEASE_ABI_MAJOR &&
           c->abi_minor>=1u &&
           c->acquire && c->renew && c->release && c->owns;
}

static inline int shvi_camera_lease_has_status(const shvi_camera_lease_v1* c) {
    return shvi_camera_lease_supported(c)&&c->abi_minor>=3u&&c->size>=offsetof(shvi_camera_lease_v1,status)+sizeof(c->status)&&c->status;
}
static inline int shvi_camera_lease_has_timing(const shvi_camera_lease_v1* c) {
    return shvi_camera_lease_has_status(c)&&c->abi_minor>=4u&&
        c->size>=offsetof(shvi_camera_lease_v1,timing)+sizeof(c->timing)&&c->begin_timed&&c->timing;
}
static inline int shvi_camera_lease_has_checked(const shvi_camera_lease_v1* c) {
    return shvi_camera_lease_has_timing(c)&&c->abi_minor>=5u&&
        c->size>=offsetof(shvi_camera_lease_v1,settling)+sizeof(c->settling)&&c->renew_checked&&c->settling;
}
static inline int shvi_camera_lease_can_begin(const shvi_camera_lease_v1* c) {
    return shvi_camera_lease_supported(c) && c->abi_minor>=2u &&
           c->size>=offsetof(shvi_camera_lease_v1,pending)+sizeof(c->pending) &&
           c->begin && c->pending;
}

static inline int shvi_camera_lease_pending(const shvi_camera_lease_v1* c,uint64_t token) {
    return token!=0 && shvi_camera_lease_can_begin(c) && c->pending(token)==1;
}

static inline int shvi_camera_lease_owns(const shvi_camera_lease_v1* c,uint64_t token) {
    return token!=0 && shvi_camera_lease_supported(c) && c->owns(token)==1;
}

static inline const shvi_camera_lease_v1* shvi_find_camera_lease(void) {
    const shvi_camera_lease_v1* c=(const shvi_camera_lease_v1*)
        shvi_find_service(SHVI_CAMERA_LEASE_SERVICE,SHVI_CAMERA_LEASE_ABI_MAJOR);
    return shvi_camera_lease_supported(c) ? c : NULL;
}
