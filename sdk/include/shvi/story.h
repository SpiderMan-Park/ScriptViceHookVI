/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
/* Optional offline profile calls. Probe each name with native_exists. The
 * original SHVI ABI, resource services and plugin lifecycle do not change.
 * Arguments are ordinary SHVI slots, no pointers cross the extension API.
 * The list is also used by the host to validate arity before dispatch. */
#define SHVI_STORY_CALLS(X) \
    X(VI_MONEY_BALANCE, 1) \
    X(VI_MONEY_BUCKET_SET, 2) \
    X(VI_MISSION_UI_ACTION, 1) \
    X(VI_CUTSCENES_PLAYING, 0) \
    X(VI_SKIP_CUTSCENES, 0) \
    X(VI_VEHICLE_PLATE_READ, 2) \
    X(VI_VEHICLE_PLATE_SET, 3) \
    X(VI_WALLET_LIMIT, 1) \
    X(VI_FAST_OPENING, 1) \
    X(VI_SNOW_LEVEL, 1) \
    X(VI_INVENTORY_SLOT_FITS, 4) \
    X(VI_INVENTORY_ADD_AT, 4) \
    X(VI_SCRIPT_PIN_READY, 0)
enum shvi_story_bucket {
    SHVI_STORY_WALLET = 0, SHVI_STORY_BANK = 1,
    SHVI_STORY_STASH = 2, SHVI_STORY_TOTAL_READ_ONLY = 3
};
enum shvi_story_action {
    SHVI_STORY_SKIP_STAGE = 0, SHVI_STORY_RESTART_STAGE = 1,
    SHVI_STORY_RESTART_MISSION = 2, SHVI_STORY_QUIT_MISSION = 3
};
/* VI_MONEY_BALANCE(i32 bucket) -> i64 dollars or negative on failure.
 * VI_MONEY_BUCKET_SET(i32 bucket,i64 dollars) -> i32 0 accepted. Verify
 * balance on a later tick. Pocket cap 20,000 or 99,999,999 with an active limit lift.
 * VI_FAST_OPENING and VI_WALLET_LIMIT(i32 set): -1 reads, 0/1 writes.
 * Return 0/1 or -1 if unavailable. Restore prior values on release.
 * VI_SNOW_LEVEL(i32): -2 reads, -1 natural, 0..1000 override in permille.
 * Returns the level or -2 on error. Affects vehicles and vegetation.
 * VI_INVENTORY_SLOT_FITS(u32 item,u32 slot,u64 parent_lo,u64 parent_hi):
 * i32 room, -1 no such parent, -2 unavailable. Current story actor only.
 * VI_INVENTORY_ADD_AT(same args): i32 0 dispatched, positive refused,
 * negative unavailable. Check the resulting child GUID before equipping.
 * VI_MISSION_UI_ACTION(i32 action) -> i32 1 submitted. No completion promise.
 * VI_CUTSCENES_PLAYING() and VI_SKIP_CUTSCENES() -> i32 count, negative on error.
 * VI_VEHICLE_PLATE_READ(u64 lo,u64 hi) -> u64 packed text or UINT64_MAX.
 * VI_VEHICLE_PLATE_SET(u64 lo,u64 hi,u64 text) -> i32 1 if read back.
 * Plate text is 1..8 uppercase ASCII letters, spaces and digits, first letter
 * in the least significant byte, zero-filled. Omit leading/trailing spaces.
 * VI_SCRIPT_PIN_READY() -> i32 1 when a pin can be attempted this callback.
 * A preflight is not a pin. The object must still be pinned before yielding.
 * All operations require the local game callback and a permitted session. */
