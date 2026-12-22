/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#define SHVI_CANVAS_SERVICE "shvi.canvas"
/* All drawing on the local game tick. Coordinates and UVs normalized, line
 * thickness and font size relative to viewport height. Polygons are simple,
 * clockwise, 3..64 points. Images are static. Pixel input is straight BGRA.
 * Owners must release their own textures. Font 0 regular, 1 bold, 2 display. */
typedef struct shvi_canvas_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    void (*line)(float,float,float,float,float,uint32_t);
    void (*polygon)(const float*,int,uint32_t);
    void (*clip_begin)(float,float,float,float);
    void (*clip_end)(void);
    void (*text)(const char*,float,float,float,uint32_t,int,int);
    float (*width)(const char*,float,int);
    int (*pixels)(const uint32_t*,int,int);
    int (*update)(int,const uint32_t*,int,int);
    int (*info)(int,int*,int*,int*,int*);
    void (*release)(int);
    void (*region)(int,float,float,float,float,float,float,float,float,float);
} shvi_canvas_v1;
