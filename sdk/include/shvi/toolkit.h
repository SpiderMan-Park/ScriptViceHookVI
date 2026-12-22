/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "shvi.h"
#define SHVI_TOOLKIT_SERVICE "shvi.toolkit"
#define SHVI_TOOLKIT_ABI_MAJOR 1u
/* Optional service. Query major 1 using shvi_find_service. No changes to shvi_api.
 * Keys last one tick. Use SHVI_ENTITY_* for enumeration. Spawn calls yield and
 * require a registered script fiber, a streamed model, and the offline profile.
 * A timeout does not cancel a game task. Never automatically retry a timeout. */
typedef void (*shvi_message_fn)(const char* topic,const char* utf8,void* context);
typedef struct shvi_position_v1 { float x,y,z,reserved; } shvi_position_v1;
typedef struct shvi_toolkit_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    uint32_t (*version)(void);
    int (*version_text)(char*,int);
    int (*host_name)(char*,int);
    int (*game_name)(char*,int);
    int (*block_key)(int);
    int (*enumerate)(int,shvi_entity_ref*,int);
    int (*vehicle_create)(uint64_t,shvi_position_v1,float,shvi_entity_ref*);
    int (*object_create)(uint64_t,shvi_position_v1,shvi_entity_ref*);
    int (*give_weapon)(shvi_entity_ref,uint32_t);
    int (*plate_get)(shvi_entity_ref,char*,int);
    int (*plate_set)(shvi_entity_ref,const char*);
    int (*subtitle)(const char*,int32_t);
    int (*subtitle_clear)(void);
    int (*help)(const char*,int32_t,uint64_t*);
    int (*help_clear)(uint64_t);
    /* Query a toolkit export in a game callback. 1 available, 0 unavailable, -1 unknown.
     * The subtitle handle protects a newer tagged subtitle from an old clear. */
    int (*feature)(const char*);
    uint32_t (*subtitle_tagged)(const char*,int);
    int (*clear_tagged)(uint32_t);
    /* Register from your module. Delivery is on a later game tick without yielding.
     * Context lifetime must cover any callback already executing. */
    int (*subscribe)(void* module,const char* topic,shvi_message_fn,void* context);
    int (*unsubscribe)(int subscription);
    int (*emit)(const char* topic,const char* utf8);
} shvi_toolkit_v1;
