/* Read-only data packs for ScriptViceHookVI. See docs/RESOURCES.md.
 * The host owns the function table. All other outputs are caller-owned copies.
 * These v1 records have fixed layouts. New functions may be appended to the table. */
#ifndef SHVI_RESOURCES_H
#define SHVI_RESOURCES_H

#include "shvi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SHVI_RESOURCES_SERVICE "shvi.resources"
#define SHVI_RESOURCES_ABI_MAJOR 1u
#define SHVI_RESOURCES_ABI_MINOR 0u

#define SHVI_RESOURCE_MAX_READ 1048576u
#define SHVI_RESOURCE_KEY_CAPACITY 192u
#define SHVI_PACK_ID_CAPACITY 64u
#define SHVI_PACK_VERSION_CAPACITY 32u

/* Functions also use SHVI_OK, SHVI_E_INVALID_ARG, SHVI_E_NOT_READY and SHVI_E_FAILED. */
#define SHVI_RESOURCE_E_NOT_FOUND (-100)
#define SHVI_RESOURCE_E_STALE     (-101)
#define SHVI_RESOURCE_E_IO        (-102)
#define SHVI_RESOURCE_E_LIMIT     (-103)
#define SHVI_RESOURCE_E_UNSAFE    (-104)

#define SHVI_PACK_ACTIVE       1u
#define SHVI_PACK_DISABLED     2u
#define SHVI_PACK_INVALID      3u
#define SHVI_PACK_WRONG_BUILD  4u
#define SHVI_PACK_DEPENDENCY   5u
#define SHVI_PACK_CYCLE        6u
#define SHVI_PACK_UNSAFE       7u
#define SHVI_PACK_LIMIT        8u
#define SHVI_PACK_UNAVAILABLE  9u

#pragma pack(push, 8)
typedef struct shvi_resources_summary_v1 {
    uint64_t generation;
    uint32_t game_build;
    uint32_t pack_count;       /* All discovered pack directories, including rejected packs. */
    uint32_t active_count;
    uint32_t disabled_count;
    uint32_t rejected_count;
    uint32_t entry_count;      /* All providers from active packs, including shadowed entries. */
    uint32_t resource_count;   /* Number of distinct keys. */
    uint32_t conflict_count;   /* Number of keys with more than one provider. */
    int32_t scan_status;       /* A root scan error leaves an empty, diagnostic-only catalog. */
    char detail[160];
} shvi_resources_summary_v1;

typedef struct shvi_pack_info_v1 {
    uint64_t generation;
    uint32_t state;            /* SHVI_PACK_* */
    int32_t priority;
    uint32_t game_build;       /* Zero if the manifest is build-independent. */
    uint32_t dependency_count;
    uint32_t file_count;
    uint32_t selected_count;
    char id[SHVI_PACK_ID_CAPACITY];
    char version[SHVI_PACK_VERSION_CAPACITY];
    char folder[256];          /* Directory name only. Truncated at a UTF-8 boundary if needed. */
    char detail[160];
} shvi_pack_info_v1;

typedef struct shvi_resource_info_v1 {
    uint64_t generation;
    uint64_t bytes;
    int32_t priority;
    uint32_t selected;         /* 1 for the winner of this key, 0 if shadowed. */
    uint32_t providers;
    char key[SHVI_RESOURCE_KEY_CAPACITY];
    char pack_id[SHVI_PACK_ID_CAPACITY];
} shvi_resource_info_v1;

typedef struct shvi_resources_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;

    /* Zero-based enumeration. Every output includes its catalog generation. */
    int (*summary)(shvi_resources_summary_v1* out);
    int (*pack)(uint32_t index, shvi_pack_info_v1* out);
    int (*entry)(uint32_t index, shvi_resource_info_v1* out);
    int (*find)(const char* key, shvi_resource_info_v1* out);

    /* Read the selected provider. Use the generation returned by find().
     * capacity <= SHVI_RESOURCE_MAX_READ. At EOF, success writes zero bytes.
     * A stale generation or changed file requires a fresh catalog. */
    int (*read)(const char* key, uint64_t generation, uint64_t offset,
                void* destination, uint32_t capacity, uint32_t* written);
} shvi_resources_v1;
#pragma pack(pop)

#ifdef __cplusplus
}
#endif
#endif
