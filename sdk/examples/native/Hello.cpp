// Copy this file as a starting point for a new Windows x64 ASI.
#include <shvi/shvi.h>

static const shvi_api* host;
static bool reported;
static void FirstTick(void*) {
    if (!reported) {
        reported=true;
        host->log("Hello from a story-mode plugin.");
    }
}
extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    if (!shvi_api_compatible(api)) return SHVI_E_ABI_MISMATCH;
    host=api;
    reported=false;
    return api->tick_register(SHVI_THIS_MODULE, FirstTick, nullptr);
}
extern "C" SHVI_PLUGIN_EXPORT void shvi_plugin_unload() {
    if(host) host->module_unregister(SHVI_THIS_MODULE);
    host=nullptr;
}
