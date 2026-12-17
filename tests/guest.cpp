// VISE-only test plugin, no SHVI exports or imports.
#include <vise.h>
#include <windows.h>
#include <cstdlib>
static const vise_host_api_v1* host;
static vise_handle_t handle;
static int ticks;
static void VISE_CALL Update(void*,double seconds) {
    if (seconds<0) std::abort();
    ++ticks;
}
VISE_PLUGIN_ENTRY(const vise_host_api_v1* api,vise_plugin_info_v1* out) {
    if(!vise_host_compatible(api))return VISE_ERR_ABI_MISMATCH;
    int32_t available{};
    if(api->query_capability(api->ctx,{"script_tick",11},&available)!=VISE_OK||!available)
        return VISE_ERR_NOT_SUPPORTED;
    if(api->query_capability(api->ctx,{"natives",7},&available)!=VISE_OK||available)
        return VISE_ERR_NOT_SUPPORTED;
    if(api->register_ui(api->ctx,{},nullptr,nullptr,nullptr)!=VISE_ERR_NOT_SUPPORTED)
        return VISE_ERR_INTERNAL;
    host=api;
    *out={sizeof(*out),1,1,{"fixture",7},{"1.0.0",5},{"test",4}};
    return host->register_tick(host->ctx,Update,nullptr,&handle);
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* api) {
    if (api!=host || host->unregister_tick(host->ctx,handle)!=VISE_OK ||
        host->unregister_tick(host->ctx,handle)!=VISE_ERR_NOT_FOUND) std::abort();
}
extern "C" __declspec(dllexport) int guest_ticks(){return ticks;}
