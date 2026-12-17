#include <shvi/shvi.h>
#include <shvi/services.h>
#include <atomic>

static const shvi_api* host;
static std::atomic<bool> down, requested;
static void OnKey(uint32_t key,int pressed,void*) {
    if(key==VK_F3 && !down.exchange(pressed!=0) && pressed) requested=true;
}
static void OnTick(void*) {
    if (requested.exchange(false)) host->notify("ScriptViceHookVI | F3 received",2000);
}
extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    if(!shvi_api_compatible(api))return SHVI_E_ABI_MISMATCH;
    auto* service=static_cast<const shvi_runtime_v1*>(shvi_find_service(SHVI_RUNTIME_SERVICE,1));
    if(!service || service->size < sizeof(*service) || service->abi_major != SHVI_RUNTIME_ABI_MAJOR ||
       !service->has("present") || !service->has("keyboard"))return SHVI_E_UNSUPPORTED;
    if(service->claim(SHVI_THIS_MODULE,"input.f3")!=SHVI_OK)return SHVI_E_FAILED;
    host=api;
    int rc=api->keyboard_register(OnKey,nullptr);
    return rc==SHVI_OK ? api->tick_register(SHVI_THIS_MODULE,OnTick,nullptr) : rc;
}
extern "C" SHVI_PLUGIN_EXPORT void shvi_plugin_unload() {
    if(host) host->module_unregister(SHVI_THIS_MODULE);
    host=nullptr;
}
