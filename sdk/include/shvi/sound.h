/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#include <stddef.h>
#define SHVI_SOUND_SERVICE "shvi.sound"
/* Pass a local pointer variable. Check only the member being used. */
#define SHVI_SOUND_HAS(api, member) ((api) && (api)->abi_major == 1 && \
    (api)->size >= offsetof(shvi_sound_v1, member) + sizeof((api)->member) && (api)->member)
/* Packed xyz plus an ignored fourth cell, matching the direct sound ABI.
 * This is not the script VM's padded 24-byte vector. */
typedef struct shvi_sound_point_v1 { float x,y,z,reserved; } shvi_sound_point_v1;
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
    /* v1.1 optional tail. Only the calling plugin's active token is accepted.
     * pan attenuates the opposite side on FL/FR stereo output. Zero restores
     * the original routing. Other output layouts return zero without writes.
     * pitch is a frequency ratio and changes playback speed, too. Both
     * setters return 1 on acceptance, 0 on failure. Volume is independent. */
    int (*pan)(int token,float balance); /* -1 left, 0 original, +1 right */
    int (*pitch)(int token,float ratio); /* 0.5 to 2.0, 1 original */
    /* v1.2 optional tail. Prepare the output device during activation.
     * No file I/O, source voice, playback, token or volume change.
     * Returns 1 if the device is ready. A failed attempt never blocks play. */
    int (*prepare)(void);
    /* v1.3 optional tail. During the initial shvi_plugin_load only. Prefetch
     * a validated WAV for this owner, using the exact relative path used in
     * play. No token or playback. Zero leaves normal play available. */
    int (*preload)(const wchar_t* path);
    /* v1.4 optional tail. A local WAV heard by the gameplay camera. Silent
     * before its first camera sample. Linear attenuation to zero at range
     * metres. Moving it or changing its source level takes effect on the
     * next tick. state() reports the attenuated volume. Losing focus or
     * unloading the owner stops its voices, without changing master volume.
     * error() is the calling thread's last play/play_at failure in UTF-8.
     * Returns its full byte length, excluding the optional terminator. */
    int (*play_at)(const wchar_t* path,shvi_sound_point_v1 position,float range,float volume,int loop);
    int (*move)(int token,shvi_sound_point_v1 position);
    int (*error)(char* out,int capacity);
} shvi_sound_v1;
