/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "shvi.h"
#define SHVI_CONTROLS_SERVICE "shvi.controls"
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
} shvi_controls_v1;
