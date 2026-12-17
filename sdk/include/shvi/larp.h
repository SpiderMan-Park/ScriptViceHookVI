/* Windows additions for this Larp build. Core API and argument lifetimes are in shvi.h. */
#pragma once
#include "shvi.h"
#ifdef __cplusplus
extern "C" {
#endif
/* A token refers to a named 8-byte aligned field, not a global array index.
   Use inside a script callback. Re-resolve the pointer every frame. The token
   remains valid for this process only. -1 indicates an invalid token request. */
__declspec(dllimport) int shviStaticSlot(uint32_t program, uint32_t module, uint32_t byteOffset);
__declspec(dllimport) void* shviStaticPtr(uint32_t program, uint32_t module, uint32_t byteOffset);
__declspec(dllimport) uint64_t* getGlobalPtr(int token);
__declspec(dllimport) int worldGetAllPeds(shvi_entity_ref* out, int cap);
__declspec(dllimport) int worldGetAllVehicles(shvi_entity_ref* out, int cap);
__declspec(dllimport) int worldGetAllObjects(shvi_entity_ref* out, int cap);
__declspec(dllimport) void* shviEntityPtr(const shvi_entity_ref* ref);
__declspec(dllimport) uint64_t shviNativeByName(const char* name);
__declspec(dllimport) int shviLastError(void);
#ifdef __cplusplus
}
#endif
