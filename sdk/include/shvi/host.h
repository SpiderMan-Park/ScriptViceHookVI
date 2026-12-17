#pragma once
/* Cooperative, offline-only tick host. No game access, no native bridge.
 * Call from one dedicated thread in a host you control, outside its loader lock. */
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SHVI_HOST_SERVICE "shvi.host"
#define SHVI_HOST_ABI_MAJOR 1u

enum shvi_host_mode {
    SHVI_HOST_UNKNOWN = 0, SHVI_HOST_OFFLINE = 1,
    SHVI_HOST_TRANSITION = 2, SHVI_HOST_ONLINE = 3
};
typedef struct shvi_host_v1 {
    uint32_t size;
    uint16_t abi_major, abi_minor;
    /* The host's build key selects compatible plugins and data, not an
     * arbitrary game profile. Use a nonzero value. */
    int (*start)(uint32_t build);
    int (*tick)(uint32_t mode, int ready);
    int (*stop)(void);
} shvi_host_v1;
#ifdef __cplusplus
}
#endif
