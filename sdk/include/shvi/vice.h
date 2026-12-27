/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <shvi/services.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Read-only capability discovery. Does not add fields to shvi_api.
 * Link genuine ViceHook plugins to the public ViceHook SDK. Do not use
 * getHookVersion() or a symbol name as a test for gameplay availability. */
#define SHVI_VICE_SERVICE "shvi.vicehook"
#define SHVI_VICE_CONTRACT_VERSION 0x002300u
#define SHVI_VICE_LOCAL 1u
#define SHVI_VICE_OFFICIAL 2u
typedef struct shvi_vice_snapshot_v1 {
    uint32_t size;
    uint32_t provider;           /* LOCAL compatibility or OFFICIAL host */
    uint32_t contract_version;   /* baseline being compared */
    uint32_t host_version;       /* zero without the official runtime */
    uint32_t contract_count;
    uint32_t matched_exports;    /* static import surface, NOT ready features */
    uint32_t active;             /* the offline gate is open */
    uint32_t reserved;
} shvi_vice_snapshot_v1;

typedef struct shvi_vice_entry_v1 {
    uint32_t size;
    uint32_t exported;          /* in the provider's declared import table */
    char name[64];
    char since[16];             /* public SDK revision where first introduced */
} shvi_vice_entry_v1;

typedef struct shvi_vice_v1 {
    uint32_t size;
    uint16_t abi_major, abi_minor;
    /* snapshot / entry return nonzero on success. Index is zero-based in
     * sorted name order. Both only read cached, immutable metadata. */
    int (*snapshot)(shvi_vice_snapshot_v1* out);
    int (*entry)(uint32_t index,shvi_vice_entry_v1* out);
    /* Check once in an active script tick and again on session changes.
     * -1 unknown to this contract or not exported, 0 unavailable/paused,
     * 1 the selected provider advertises the feature. Execution still
     * requires the documented context and the call's own success check. */
    int (*feature)(const char* name);
} shvi_vice_v1;

static inline const shvi_vice_v1* shvi_find_vice(void) {
    const shvi_vice_v1* api=(const shvi_vice_v1*)shvi_find_service(SHVI_VICE_SERVICE,1);
    return api && api->abi_major==1 && api->size>=sizeof(*api)?api:NULL;
}
#ifdef __cplusplus
}
#endif
