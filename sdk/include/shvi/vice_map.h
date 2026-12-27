/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "toolkit.h"

/* VI map calls use opaque game marker ids owned by the creating plugin.
 * A following marker freezes at its last point when the entity disappears.
 * A successful manual move detaches it. A new world invalidates all ids.
 * Marker calls require a registered script fiber. Raw blip-pool size writes
 * and record inspection are unsupported, including mapMarkerScale and
 * mapMarkerInfo. Check getHookFeature before using optional operations. */
typedef struct shvi_vice_marker_info {
    uint32_t style, sprite, category;
    float scale;
} shvi_vice_marker_info;
typedef int (*shvi_vice_marker_add_fn)(shvi_position_v1, uint32_t);
typedef int (*shvi_vice_marker_follow_fn)(shvi_entity_ref, uint32_t);
typedef int (*shvi_vice_marker_move_fn)(int, shvi_position_v1);
typedef int (*shvi_vice_marker_remove_fn)(int);
typedef int (*shvi_vice_marker_hash_fn)(int, uint32_t);
typedef int (*shvi_vice_marker_scale_fn)(int, float);
typedef int (*shvi_vice_marker_info_fn)(int, shvi_vice_marker_info*);

/* Entity tags are shared metadata, not permissions. Owner names are at
 * most 64 bytes. A null/empty owner removes a tag or lists all active tags.
 * Read returns the byte count before truncation. List returns the number
 * before truncation. A tag survives plugin unload, never a world change. */
typedef int (*shvi_vice_owner_set_fn)(shvi_entity_ref, const char*);
typedef int (*shvi_vice_owner_get_fn)(shvi_entity_ref, char*, int);
typedef int (*shvi_vice_owned_by_fn)(const char*, shvi_entity_ref*, int);
