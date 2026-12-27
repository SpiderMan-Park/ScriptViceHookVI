/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "camera_lease.h"
#define SHVI_CAMERA_VIEW_SERVICE "shvi.camera_view"
#define SHVI_CAMERA_VIEW_ABI_MAJOR 1u
#define SHVI_CAMERA_VIEW_ABI_MINOR 0u
typedef struct shvi_camera_reading_v1 {
    uint32_t size,frame;
    uint64_t token;
    shvi_camera_pose_v1 measured;
    float eye_x,eye_y,eye_z;
    float eye_error;
} shvi_camera_reading_v1;
typedef struct shvi_camera_view_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    /* Lease owner only. Supply out->size. No renewal, activation or writes.
     * The measured script camera uses degrees, order 2. The final rendered
     * eye is a separate world-space sample. eye_error is their distance in
     * metres. This is not a projection matrix or authority to draw a ray.
     * 1 on a coherent read, otherwise zero with the output unchanged. */
    int (*read)(uint64_t token,shvi_camera_reading_v1* out);
} shvi_camera_view_v1;
static inline const shvi_camera_view_v1* shvi_find_camera_view(void){
    const shvi_camera_view_v1* api=(const shvi_camera_view_v1*)
        shvi_find_service(SHVI_CAMERA_VIEW_SERVICE,SHVI_CAMERA_VIEW_ABI_MAJOR);
    return api&&api->abi_major==1&&api->size>=sizeof(*api)&&api->read?api:NULL;
}
