/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "shvi.h"
#include <stddef.h>
#define SHVI_CONTROLS_SERVICE "shvi.controls"
/* Check only the prefix through the last member that will be called.
 * Passing a local pointer variable avoids repeated evaluation. */
#define SHVI_CONTROLS_HAS(api, member) ((api) && (api)->abi_major == 1 && \
    (api)->size >= offsetof(shvi_controls_v1, member) + sizeof((api)->member) && (api)->member)
typedef struct shvi_pad_v1 {
    uint16_t buttons;
    uint8_t lt,rt;
    int16_t lx,ly,rx,ry;
} shvi_pad_v1;
typedef struct shvi_mouse_v1 {
    uint32_t size;
    float x,y;
    int32_t inside;
    uint32_t buttons;
    int32_t wheel;
} shvi_mouse_v1;
/* v1.1. Read a baseline on opening a local picker. Subtract cumulative
 * dx/dy on subsequent samples with the same epoch. Raw mouse counts are
 * relative device units, not client pixels. A changed move_seq provides
 * the last non-centre normalized client position for games without raw
 * mouse messages. Do not add both sources. Times use GetTickCount64.
 * Focus/viewport changes invalidate prior samples. No global input hooks. */
typedef struct shvi_mouse_history_v1 {
    uint32_t size,epoch,raw_seq,move_seq;
    int64_t dx,dy;
    float x,y;
    uint64_t raw_ms,move_ms;
} shvi_mouse_history_v1;
/* v1.2. Two independent cumulative streams. Raw counts come only from
 * relative WM_INPUT. move_dx/dy are client pixels between WM_MOUSEMOVE
 * positions, excluding centre resets. Never sum the streams. Sample a
 * baseline on open and after every epoch change. Times use GetTickCount64.
 * dx and move_dx increase right, dy and move_dy increase down.
 * Prefer raw_seq changes and stick to raw input for that gesture. Use
 * move_seq only if raw is absent. Window motion can be coalesced. No
 * messages means no motion. A focus_epoch of zero or a change cancels
 * the gesture, including a pending key release. On hosts with no keyboard
 * subscriber, allow a game tick for the initial window binding. */
typedef struct shvi_relative_mouse_v1 {
    uint32_t size,epoch,raw_seq,move_seq;
    int64_t dx,dy,move_dx,move_dy;
    uint64_t raw_ms,move_ms;
} shvi_relative_mouse_v1;
/* v1.3. The latest down and up of one explicitly selected keyboard VK.
 * Event times use the GetTickCount64 clock. Sequence zero means absent.
 * Matching nonzero sequences identify a completed gesture. Read each
 * completion once. A newer down may supersede an unread gesture. */
typedef struct shvi_key_edges_v1 {
    uint32_t size,vk,focus_epoch,held;
    uint32_t down_seq,up_seq;
    uint64_t down_ms,up_ms;
    shvi_relative_mouse_v1 down,up;
} shvi_key_edges_v1;
/* Foreground window only. Wheel is cumulative while window events are
 * registered. Use size=sizeof(shvi_mouse_v1). The pad backend is XInput.
 * Inventory grants can yield. Check readback before requesting another grant.
 * money_add reports submission only, use money_get on a later game tick. */
typedef struct shvi_controls_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    int (*key_text)(uint32_t,char*,int);
    int (*mouse)(shvi_mouse_v1*);
    int (*pad)(shvi_pad_v1*);
    int (*pad_kind)(void);
    int (*item_count)(shvi_entity_ref,uint32_t);
    int (*give_item)(shvi_entity_ref,uint32_t,int);
    int64_t (*money_get)(int);
    int (*money_add)(int,int64_t);
    /* Optional tail. Test size and function before calling. Set out->size. */
    int (*mouse_history)(shvi_mouse_history_v1* out);
    /* Optional v1.2 tail. focus_epoch returns zero when unavailable or
     * unfocused. Compare for inequality, including across missed frames.
     * physical_key_down reads the high bit before this host's block_key.
     * relative_mouse requires out->size and returns 1 on a valid snapshot. */
    uint32_t (*focus_epoch)(void);
    int (*physical_key_down)(int vk);
    int (*relative_mouse)(shvi_relative_mouse_v1* out);
    /* Optional v1.3 tail. Request before the first press from a registered
     * plugin. Repeat each foreground tick, use 0 to release. One exclusive
     * slot, no key masking. Focus loss drops the request and both samples.
     * The owner reads a coherent copy with out->size initialized. */
    int (*track_key)(int vk);
    int (*key_edges)(int vk,shvi_key_edges_v1* out);
    /* Optional v1.4 tail. Same physical levels as physical_key_down. Supply
     * 1..64 virtual keys (1..254) and a byte per output. Returns the common
     * foreground epoch, or zero without writing any levels if focus changed. */
    uint32_t (*physical_keys)(const uint8_t* keys,uint32_t count,uint8_t* levels);
} shvi_controls_v1;
