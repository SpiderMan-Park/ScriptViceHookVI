/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#define SHVI_MOTION_BLUR_SERVICE "shvi.motion_blur"
/* Optional per-tick, local D3D12 scene pass. Submit from a game tick.
 * All parameters use normalized units. focus identifies the vanishing point,
 * actor the protected pelvis position, meter the viewport height occupied
 * by one world unit at that depth. strength, brake, and pulse are 0..1.
 * Return 1 when queued, 0 when refused. No camera or render ownership is
 * transferred. Skipping a tick releases the effect without an explicit stop.
 * This service does not return pixels or permit custom shaders. */
typedef struct shvi_motion_blur_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    int (*submit)(float focus_x,float focus_y,float actor_x,float actor_y,
                  float meter,float strength,float brake,float pulse);
} shvi_motion_blur_v1;
