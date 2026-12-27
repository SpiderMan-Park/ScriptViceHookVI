#pragma once
/* Optional services are independent of the 392-byte SHVI 1.18 table.
 * Keep a table only for the lifetime of the loaded runtime. All records
 * belong to the caller. Strings in the records use UTF-8. */
#include <stdint.h>
#include <windows.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SHVI_RUNTIME_SERVICE "shvi.runtime"
#define SHVI_RUNTIME_ABI_MAJOR 1u

enum shvi_session_mode {
    SHVI_SESSION_IDLE = 0, SHVI_SESSION_LOADING = 1, SHVI_SESSION_ACTIVE = 2,
    SHVI_SESSION_PAUSED = 3, SHVI_SESSION_BLOCKED = 4
};
typedef struct shvi_session_v1 {
    uint32_t size, state, build, ticks, accepted, rejected, natives;
    char runtime[32], host[24], profile[64];
} shvi_session_v1;

typedef struct shvi_plugin_v1 {
    uint32_t size;
    int32_t result;
    char file[320], id[128], version[64], reason[256];
} shvi_plugin_v1;

typedef struct shvi_runtime_v1 {
    uint32_t size;
    uint16_t abi_major, abi_minor;
    int (*session)(shvi_session_v1* out);
    /* Query "script_cleanup" from an active script tick, never cache a
     * load-time miss. Reports native hot-reload support, not current tick
     * ownership, the presence of a plugin export or process-exit cleanup. */
    int (*has)(const char* capability);
    int (*plugin)(uint32_t index, shvi_plugin_v1* out);
    /* Advisory claims for cooperating plugins. The first owner holds a name
     * until it releases it or unregisters. Pass SHVI_THIS_MODULE. */
    int (*claim)(void* module, const char* name);
    int (*release)(void* module, const char* name);
} shvi_runtime_v1;

typedef const void* (*shvi_query_service_fn)(const char*, uint32_t);
static inline const void* shvi_find_service(const char* name, uint32_t major) {
    HMODULE dll = GetModuleHandleW(L"ScriptHookVI.dll");
    shvi_query_service_fn query = dll ?
        (shvi_query_service_fn)(void*)GetProcAddress(dll, "shvi_query_service") : NULL;
    return query ? query(name, major) : NULL;
}
#ifdef __cplusplus
}
#endif
