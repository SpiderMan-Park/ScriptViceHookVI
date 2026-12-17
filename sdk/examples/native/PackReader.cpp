#include <shvi/resources.h>
#include <shvi/services.h>
#include <cstdio>
extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    if(!shvi_api_compatible(api)) return SHVI_E_ABI_MISMATCH;
    const auto* resources=static_cast<const shvi_resources_v1*>(shvi_find_service(SHVI_RESOURCES_SERVICE,1));
    if(!resources || resources->size<sizeof(*resources)) return SHVI_E_UNSUPPORTED;
    shvi_resource_info_v1 entry{};
    char title[128]{};
    uint32_t n=0;
    if(resources->find("demo/title",&entry) || entry.bytes>=sizeof(title) ||
       resources->read(entry.key,entry.generation,0,title,sizeof(title)-1,&n) || n!=entry.bytes){
        api->log("PackReader requires packs/demo/pack.json and title.txt");
        return SHVI_E_NOT_READY;
    }
    char line[256]{};
    std::snprintf(line,sizeof line,"PackReader [%s] %s",entry.pack_id,title);
    api->log(line);
    return SHVI_OK;
}
