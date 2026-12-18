/* Immutable, read-only loose files for cooperating offline hosts and plugins.
 * See docs/MOUNT.md. The runtime owns this table, callers own output records. */
#ifndef SHVI_MOUNT_H
#define SHVI_MOUNT_H

#include "shvi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SHVI_MOUNT_SERVICE "shvi.mount"
#define SHVI_MOUNT_ABI_MAJOR 1u
#define SHVI_MOUNT_ABI_MINOR 0u
#define SHVI_MOUNT_MAX_READ 1048576u
#define SHVI_MOUNT_PATH_CAPACITY 241u
#define SHVI_MOUNT_MAX_FILES 8192u

#define SHVI_MOUNT_E_NOT_FOUND (-120)
#define SHVI_MOUNT_E_STALE     (-121)
#define SHVI_MOUNT_E_IO        (-122)
#define SHVI_MOUNT_E_LIMIT     (-123)
#define SHVI_MOUNT_E_UNSAFE    (-124)
#define SHVI_MOUNT_E_RECEIPT   (-125)
#define SHVI_MOUNT_E_BUILD     (-126)
#define SHVI_MOUNT_E_INTEGRITY (-127)

#pragma pack(push, 8)
typedef struct shvi_mount_summary_v1 {
    uint64_t generation;
    uint64_t total_bytes;
    uint32_t game_build;
    uint32_t file_count;
    uint32_t stream_count;
    uint32_t external_verified; /* External comparisons reported by a staged source. Zero for loose mods. */
    int32_t scan_status;        /* Nonzero means that no file is published. */
    char title_id[64];          /* Empty for a stage without an external title dependency. */
    char detail[160];
} shvi_mount_summary_v1;

typedef struct shvi_mount_info_v1 {
    uint64_t generation;
    uint64_t bytes;
    uint32_t owners;           /* Number of distinct contributing pack IDs. */
    char path[SHVI_MOUNT_PATH_CAPACITY];
    char sha256[65];           /* Lowercase hex, verified while opening the stage. */
} shvi_mount_info_v1;

typedef struct shvi_mount_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;

    int (*summary)(shvi_mount_summary_v1* out);
    /* Entries use zero-based ordinal path order. Paths are lowercase ASCII with forward slashes. */
    int (*entry)(uint32_t index, shvi_mount_info_v1* out);
    int (*find)(const char* path, shvi_mount_info_v1* out);
    /* Read up to 1 MiB at a time. Failure leaves the buffer untouched and written at zero.
     * A successful read at EOF returns zero bytes. Use a single generation throughout a read. */
    int (*read)(const char* path, uint64_t generation, uint64_t offset,
                void* destination, uint32_t capacity, uint32_t* written);
} shvi_mount_v1;
#pragma pack(pop)

#ifdef __cplusplus
}
#endif
#endif
