// SPDX-License-Identifier: GPL-3.0-or-later
// Boundary for direct-import story-mode plugins. Keep SHVI's own ABI intact.
// These functions are forwarded by the optional import DLL, never a second loader.
namespace vice {
static_assert(sizeof(shvi_entity_ref)==16 && sizeof(shvi_position_v1)==16);
static_assert(sizeof(shvi_mouse_v1)==24 && sizeof(shvi_pad_v1)==12);
static int text(std::string_view s,char* dst,int cap) noexcept {
    if(dst && cap>0){
        size_t end=(std::min)(s.size(),static_cast<size_t>(cap-1));
        while(end && end<s.size() && (static_cast<unsigned char>(s[end])&0xc0u)==0x80u)--end;
        if(end)std::memcpy(dst,s.data(),end);
        dst[end]=0;
    }
    return static_cast<int>((std::min)(s.size(),size_t(INT_MAX)));
}
static bool has(std::string_view key) noexcept {
    static constexpr std::string_view names[]{
#define SHVI_VH_ENTRY(label, target) #label,
#include "vice_exports.inc"
#undef SHVI_VH_ENTRY
    };
    return std::binary_search(std::begin(names),std::end(names),key);
}
}
// Unknown ViceHook revision. This provider exports a subset; 2.0.0 belongs to
// the SHVI SDK, not to the ViceHook contract.
SHVIX uint32_t shviViceVersion(){return 0;}
SHVIX uint64_t* shviViceNativeCall(){
    thread_local vice_values::ReturnArea storage;
    ApiNativeCall();
    return storage.assign(staging.result);
}
SHVIX int64_t shviViceMoneyGet(int which){
    const int account=vice_values::bucket(which);
    return account<0?-1:moneyGet(account);
}
// Never substitute an absolute balance setter for a transaction.
SHVIX BOOL shviViceMoneyAdd(int,int64_t){return FALSE;}
SHVIX uint32_t shviViceGameVersion(){
    return g&&!g->guard.Latched()?ApiGameBuild():0u;
}
SHVIX int shviViceGameBuildName(char* dst,int cap){
    return vice::text(shviViceGameVersion()==1794606036u?"Xbox Series 1.0.2.1":"",dst,cap);
}
SHVIX void setPerfLog(BOOL on){ timing::enable(on!=FALSE); }
SHVIX int shviViceHookBuild(char* dst,int cap){
    return vice::text("ScriptViceHookVI " SHVI_SDK_VERSION_STRING " / R12 compatibility",dst,cap);
}
SHVIX int shviViceLayerName(char* dst,int cap){
    shvi_session_v1 s{};
    if(ReadSession(&s)!=SHVI_OK)return vice::text("",dst,cap);
    return vice::text(s.host,dst,cap);
}
SHVIX void* getGameImage(size_t* size){return ApiGameImage(size);}
// ViceHook indexes the whole published load report, including rejections.
// Preserve the historic SHVI direct export's count of accepted plugins.
SHVIX int shviVicePluginCount(){
    std::lock_guard life(serviceMutex);
    if(!servicesVisible||!g)return 0;
    std::lock_guard lock(g->publicationMu);
    return static_cast<int>(g->published.size());
}
SHVIX int getPluginNeeds(int index,char* out,int cap) try {
    if(out&&cap>0)*out=0;
    std::lock_guard life(serviceMutex);
    if(!servicesVisible||!g||index<0)return 0;
    std::lock_guard lock(g->publicationMu);
    if(static_cast<size_t>(index)>=g->published.size())return 0;
    const auto& row=g->published[static_cast<size_t>(index)];
    if(row.rc==SHVI_OK)return 0;
    if(!row.reason.empty())return vice::text(row.reason,out,cap);
    return vice::text("Plugin startup failed. Check the build, ABI and required libraries.",out,cap);
} catch(...){return 0;}
SHVIX float getPluginTime(int index,float* most){
    if(most)*most=-1.f;
    cost::Ticket meter;
    {
        std::lock_guard life(serviceMutex);
        if(!servicesVisible||!g||index<0)return -1.f;
        std::lock_guard lock(g->publicationMu);
        if(static_cast<size_t>(index)>=g->published.size())return -1.f;
        const auto& row=g->published[static_cast<size_t>(index)];
        if(!row.module || row.rc!=SHVI_OK)return -1.f;
        meter=row.costTicket;
    }
    if(!meter)return -1.f;
    const auto report=meter->read(cost::microseconds()/1000);
    if(most)*most=report.high;
    return report.average;
}
SHVIX int shviVicePluginInfo(int index,char* out,int cap,uint32_t* error){
    if(error)*error=ERROR_NOT_FOUND;
    if(out&&cap>0)*out=0;
    try {
        std::lock_guard life(serviceMutex);
        if(!servicesVisible||!g||index<0)return -1;
        std::lock_guard lock(g->publicationMu);
        if(static_cast<size_t>(index)>=g->published.size())return -1;
        const auto& p=g->published[static_cast<size_t>(index)];
        if(error)*error=p.loaderError?p.loaderError:p.rc==SHVI_OK?0u:
            p.planRejected?0x20564802u:ERROR_DLL_INIT_FAILED;
        return vice::text(Narrow(p.name),out,cap);
    } catch(...){return -1;}
}
SHVIX int shviViceFeature(const char* name){
    if(!name || strnlen_s(name,96)>=96 || !vice::has(name))return -1;
    const std::string_view key(name);
    if(key=="getHookBuild"||key=="getHookFeature"||key=="getHookVersion")return 1;
    if(!g||g->guard.Latched())return 0;
    if(key=="moneyAdd")return 0;
    if(key=="drawImagePart"||key=="getImageInfo"||key=="createTextureFromPixels"||
       key=="setTexturePixels"||key=="releaseTexture")return ProbeCapability("canvas");
    int rc=getHookFeature(name);
    if(rc>=0)return rc>0;
    if(key=="getGameBase"||key=="getGameImage")return g->host.exe!=nullptr;
    if(key=="getGameVersion"||key=="getGameBuildName")return ApiGameBuild()!=0;
    if(key=="blockGameInput")return input::Supported()!=0;
    if(key=="keyIsDown")return ProbeCapability("keyboard");
    if(key=="drawImage"||key=="createTexture"||key=="getTextWidth"||
       key=="drawText"||key=="drawRect"||key=="showNotification")return ProbeCapability("canvas");
    if(key=="spawnPed"||key=="nativeInit"||key=="nativeCall"||key=="nativeExists"||
       key=="nativePush64"||key=="getNativeCount")return ProbeCapability("natives");
    return ProbeCapability("script_tick");
}
