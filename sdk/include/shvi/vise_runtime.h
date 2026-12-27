/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <shvi/shvi.h>
#include <shvi/services.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Optional R12 service. A VISE client must still use its host for tick
 * registration. No additional fields are appended to either SDK table. */
#define SHVI_VISE_RUNTIME_SERVICE "shvi.vise.runtime"
typedef struct shvi_vise_runtime_v1 {
    uint32_t size;
    uint16_t abi_major, abi_minor;
    /* Only during vise_plugin_init on its calling thread. Pass that exact
     * host pointer and SHVI_THIS_MODULE. Never use after shutdown. */
    const shvi_api* (*bind)(const void* vise_host,void* module);
} shvi_vise_runtime_v1;
static inline const shvi_api* shvi_vise_runtime(const void* host,void* module) {
    const shvi_vise_runtime_v1* binding=(const shvi_vise_runtime_v1*)
        shvi_find_service(SHVI_VISE_RUNTIME_SERVICE,1);
    return binding && binding->size>=sizeof(*binding) && binding->abi_major==1 &&
        binding->bind ? binding->bind(host,module) : NULL;
}
#ifdef __cplusplus
}
#endif
