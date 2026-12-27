/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "services.h"
#include "shvi.h"

#define SHVI_ENTITY_UPDATE_SERVICE "shvi.entity_update"
#define SHVI_ENTITY_UPDATE_ABI_MAJOR 1u
#define SHVI_ENTITY_UPDATE_ABI_MINOR 0u

/* Optional read-only service. Use only from the caller's active offline
 * script turn. The query shares the profile's existing immediate-position
 * preflight. It submits no native, waits for no job, and reserves nothing.
 * SHVI_OK (zero) means idle at the instant observed. It does not prove that
 * a later command will be accepted or that an animation/physics step ran.
 * SHVI_E_NOT_READY includes busy, stale or unavailable observations.
 * Treat every nonzero result as no permission to begin an optional update.
 * Keep servicing cleanup and deadlines. Never cache readiness across turns. */
typedef struct shvi_entity_update_v1 {
    uint32_t size;
    uint16_t abi_major, abi_minor;
    int (*query)(shvi_entity_ref entity);
} shvi_entity_update_v1;

static inline int shvi_entity_update_supported(const shvi_entity_update_v1* api) {
    return api && api->size >= offsetof(shvi_entity_update_v1, query)+sizeof(api->query) &&
           api->abi_major == SHVI_ENTITY_UPDATE_ABI_MAJOR && api->query;
}
static inline const shvi_entity_update_v1* shvi_find_entity_update(void) {
    const shvi_entity_update_v1* api=(const shvi_entity_update_v1*)
        shvi_find_service(SHVI_ENTITY_UPDATE_SERVICE, SHVI_ENTITY_UPDATE_ABI_MAJOR);
    return shvi_entity_update_supported(api) ? api : NULL;
}
