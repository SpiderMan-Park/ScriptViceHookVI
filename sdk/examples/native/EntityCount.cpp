#include <shvi/shvi.h>
#include <cstdio>
static const shvi_api* host;
static void Describe(void*) {
    char text[128]{};
    int n=host->world_get_all(SHVI_ENTITY_VEHICLE,nullptr,0);
    if(n<0) host->log("Vehicle pool unavailable");
    else {
        std::snprintf(text,sizeof text,"Vehicles in the world pool: %d",n);
        host->log(text);
    }
}
extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    if(!shvi_api_compatible(api))return SHVI_E_ABI_MISMATCH;
    host=api;
    return api->script_register(SHVI_THIS_MODULE,Describe,nullptr);
}
extern "C" SHVI_PLUGIN_EXPORT void shvi_plugin_unload() {
    host->module_unregister(SHVI_THIS_MODULE);
}
