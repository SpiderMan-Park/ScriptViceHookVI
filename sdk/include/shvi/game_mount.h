/* Optional Windows x64 service. Include shvi/services.h for shvi_find_service.
 * Poll from an active script callback. A successful summary call alone does
 * not imply that any game resource has been requested, registered or drawn.
 * The table and counters belong to the runtime. The output belongs to you. */
#ifndef SHVI_GAME_MOUNT_H
#define SHVI_GAME_MOUNT_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SHVI_GAME_MOUNT_SERVICE "shvi.game_mount"
#define SHVI_GAME_MOUNT_ABI_MAJOR 1u
#define SHVI_GAME_MOUNT_ABI_MINOR 0u

enum shvi_game_mount_state {
    SHVI_GAME_MOUNT_OFF = 0,
    SHVI_GAME_MOUNT_WAITING = 1,
    SHVI_GAME_MOUNT_READY = 2,
    SHVI_GAME_MOUNT_FAILED = 3
};

#pragma pack(push, 8)
typedef struct shvi_game_mount_summary_v1 {
    uint32_t size, state, game_build;
    uint32_t platform_count, platform_hits; /* Unique game-side path redirects. */
    uint32_t stream_count, stream_registered; /* Unique add-ons registered. */
    uint32_t failures;
    char title_id[64];
    char detail[160];
} shvi_game_mount_summary_v1;

typedef struct shvi_game_mount_v1 {
    uint32_t size;
    uint16_t abi_major, abi_minor;
    int (*summary)(shvi_game_mount_summary_v1* out);
} shvi_game_mount_v1;
#pragma pack(pop)

#ifdef __cplusplus
}
#endif
#endif
