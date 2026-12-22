/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#include <stddef.h>
#define SHVI_SOUND_SERVICE "shvi.sound"
/* Local PCM WAV below the plugin directory, 16-bit mono or stereo.
 * Caller owns returned positive ID. Volume is in [0,1]. No master-volume changes. */
typedef struct shvi_sound_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    int (*play)(const wchar_t*,float,int);
    int (*stop)(int);
    int (*volume)(int,float);
    int (*playing)(int);
    int (*state)(int,uint64_t*,float*);
} shvi_sound_v1;
