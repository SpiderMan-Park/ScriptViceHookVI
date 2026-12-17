// VISE-only test plugin, no SHVI exports or imports.
#include <vise.h>
#include <shvi/vise_guest.h>
#include <windows.h>
#include <cstdlib>
static const vise_host_api_v1* host;
static vise_handle_t handle;
static const shvi_vise_host_v14* tasks;
static vise_handle_t subscription,script;
static int ticks,events,resumes;
static void VISE_CALL Receive(void*,vise_str_view_t name,vise_str_view_t json) {
    if (name.len!=5 || json.len!=2 || tasks->script_wait(host->ctx,0)!=VISE_ERR_UNAVAILABLE)
        std::abort();
    ++events;
}
static void VISE_CALL Fiber(void*) {
    for (;;) {
        ++resumes;
        if (resumes!=ticks || events!=ticks || tasks->script_wait(host->ctx,0)!=VISE_OK)
            std::abort();
    }
}
static void VISE_CALL Update(void*,double seconds) {
    if (seconds<0) std::abort();
    ++ticks;
    if (events!=ticks || resumes!=ticks-1 ||
        tasks->v13.emit_event(host->ctx,{"pulse",5},{"{}",2},SHVI_VISE_DEFERRED)!=VISE_OK)
        std::abort();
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
    const auto* extended=shvi_vise_guest_v12(api);
    shvi_vise_image_v1 image{};
    image.size=sizeof image;
    int32_t menu=-1;
    if(!extended || extended->target_image(api->ctx,&image)!=VISE_ERR_UNAVAILABLE ||
       image.base_address || image.coff_timestamp ||
       extended->is_menu_open(api->ctx,&menu)!=VISE_OK || menu ||
       api->query_capability(api->ctx,{"overlay",7},&available)!=VISE_OK || available)
        return VISE_ERR_INTERNAL;
    host=api;
    tasks=shvi_vise_guest_v14(api);
    if (!tasks || tasks->register_key(api->ctx,nullptr,nullptr,nullptr)!=VISE_ERR_NOT_SUPPORTED ||
        tasks->register_hud(api->ctx,nullptr,nullptr,nullptr)!=VISE_ERR_NOT_SUPPORTED ||
        tasks->v13.subscribe_event(api->ctx,{"pulse",5},Receive,nullptr,&subscription)!=VISE_OK ||
        tasks->v13.emit_event(api->ctx,{"pulse",5},{"{}",2},0)!=VISE_OK ||
        tasks->register_script(api->ctx,Fiber,nullptr,&script)!=VISE_OK || events || resumes)
        return VISE_ERR_INTERNAL;
    *out={sizeof(*out),1,4,{"fixture",7},{"1.0.0",5},{"test",4}};
    return host->register_tick(host->ctx,Update,nullptr,&handle);
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* api) {
    if (api!=host || events!=ticks || resumes!=ticks ||
        tasks->v13.emit_event(host->ctx,{"pulse",5},{},0)!=VISE_ERR_UNAVAILABLE ||
        tasks->v13.unsubscribe_event(api->ctx,subscription)!=VISE_OK ||
        tasks->unregister_script(api->ctx,script)!=VISE_OK ||
        host->unregister_tick(host->ctx,handle)!=VISE_OK ||
        host->unregister_tick(host->ctx,handle)!=VISE_ERR_NOT_FOUND) std::abort();
}
extern "C" __declspec(dllexport) int guest_ticks(){return ticks;}
