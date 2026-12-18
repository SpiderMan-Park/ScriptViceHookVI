#include <shvi/shvi.h>
#include <shvi/services.h>
#include <shvi/resources.h>
#include <cstdlib>
#include <cstring>

static const shvi_runtime_v1* runtime;
static const shvi_api* table;
static int ticks;
static void OnFrame(void*) {
    if (table->native_exists(0x582C0998B0981713ull)) std::abort();
    ++ticks;
}
extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* a) {
    if (!shvi_api_compatible(a))return SHVI_E_ABI_MISMATCH;
    table=a;
    runtime=static_cast<const shvi_runtime_v1*>(shvi_find_service(SHVI_RUNTIME_SERVICE,1));
    if (!runtime || !runtime->has("host.portable") || runtime->has("host.integrated") ||
        runtime->has("natives"))return SHVI_E_FAILED;
    const auto* packs=static_cast<const shvi_resources_v1*>(shvi_find_service(SHVI_RESOURCES_SERVICE,1));
    shvi_resource_info_v1 info{};
    char text[16]{};
    uint32_t bytes{};
    if (!packs || packs->find("ui/title",&info) || packs->read(info.key,info.generation,0,text,sizeof(text),&bytes)
        || bytes!=6 || std::memcmp(text,"sample",6))return SHVI_E_FAILED;
    if(runtime->claim(SHVI_THIS_MODULE,"input.f4")!=SHVI_OK) return SHVI_E_FAILED;
    return a->tick_register(SHVI_THIS_MODULE,OnFrame,nullptr);
}
extern "C" SHVI_PLUGIN_EXPORT void shvi_plugin_unload() {
    if(runtime->release(SHVI_THIS_MODULE,"input.f4")!=SHVI_OK)std::abort();
    table->module_unregister(SHVI_THIS_MODULE);
}
extern "C" __declspec(dllexport) int fixture_ticks(){return ticks;}
