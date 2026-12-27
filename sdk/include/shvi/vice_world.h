/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "toolkit.h"

/* Direct export signatures for the VI offline profile. Load by name and
 * check getHookFeature before use. No fields appended to shvi_api.
 * The compatibility library maps worldGetAll to shviViceWorldGetAll.
 * Kinds 0/1/2 are peds/vehicles/objects. Pickup queries are unsupported.
 * Lists return their total before truncation, -1 on failure. Use cap 0
 * and a null destination to count. No new script handles are requested. */
typedef struct shvi_vice_ray_hit {
    shvi_position_v1 pos, normal;
    shvi_entity_ref entity;
} shvi_vice_ray_hit;
typedef struct shvi_vice_script_spawns {
    uint32_t thread, script;
    int vehicles, peds, objects;
} shvi_vice_script_spawns;

/* raycast: 1 hit, 0 confirmed clear, -1 unavailable. Output zero unless hit.
 * worldToScreen: normalized top-left origin, -1 on either axis on failure.
 * worldGetNear: strict positive radius, 3D distance, nearest first.
 * poolCapacity: any thread. All other calls require the current script turn.
 * scriptSpawnCount(s): registered script only. Limits 120/98/0 are observed
 * on 1.0.2.1, not pool capacities. Zero means an unknown object limit. */
typedef int (*shvi_vice_raycast_fn)(const shvi_position_v1*, const shvi_position_v1*,
    int, shvi_entity_ref, int, shvi_vice_ray_hit*);
typedef int (*shvi_vice_project_fn)(const shvi_position_v1*, float*, float*);
typedef int (*shvi_vice_all_fn)(int, shvi_entity_ref*, int);
typedef int (*shvi_vice_near_fn)(int, const shvi_position_v1*, float, shvi_entity_ref*, int);
typedef int (*shvi_vice_capacity_fn)(int, int*, int*);
typedef int (*shvi_vice_spawn_count_fn)(int, int*, int*);
typedef int (*shvi_vice_spawn_counts_fn)(shvi_vice_script_spawns*, int);
