// Keep the direct ASI API on the same scheduler and game profile as shvi_plugin_load.
#define SHVIX extern "C" __declspec(dllexport)
#include "vice_backend_input.inc"
SHVIX void unloadHandlerRegister(HMODULE m,Entry f) try {
    if(m&&f)BeginDirect({m,nullptr,nullptr,f});
} catch(...) {}
SHVIX void scriptRegister(HMODULE m,Entry f){BeginDirect({m,f,nullptr});}
SHVIX void scriptRegisterAdditionalThread(HMODULE m,Entry f){scriptRegister(m,f);}
SHVIX void scriptUnregister(HMODULE m){
    if(!m||releasing)return;
    if(loadingBatch){loadingBatch->erase(m);return;}
    if(KnownPlugin(m))ApiModuleUnregister(m);
}
SHVIX void keyboardHandlerRegister(KeyboardHandler f){
    if(f)BeginDirect({ModuleOf(reinterpret_cast<void*>(f)),nullptr,f});
}
SHVIX void keyboardHandlerUnregister(KeyboardHandler f){
    if(!f||!g||releasing)return;
    if(loadingBatch)std::erase_if(loadingBatch->pending,[=](auto& e){return e.key==f;});
    else g->keys.RemoveMatching(KeyThunk,reinterpret_cast<void*>(f));
}
SHVIX void scriptWait(DWORD ms){ApiScriptWait(ms);}
SHVIX void nativeInit(uint64_t id){ApiNativeInit(id);}
SHVIX void nativePush64(uint64_t v){ApiNativePush64(v);}
SHVIX uint64_t* nativeCall(){return ApiNativeCall();}
SHVIX int shviLastError(){return staging.error;}
SHVIX int shviNativeExists(uint64_t id){return ApiNativeExists(id);}
SHVIX BOOL nativeExists(uint64_t id){return ApiNativeExists(id)!=0;}
SHVIX uint64_t shviNativeByName(const char* name){
    if(!name||!*name||strnlen_s(name,256)>=256)return 0;
    auto& catalog=db::Embedded();
    auto key=EngineHash(name);
    if(Conflict(catalog.Normalize(key)))return 0;
    if(key==EngineHash("UI_DRAW_TEXT")||key==EngineHash("UI_DRAW_RECT")||
       key==EngineHash("UI_DISABLE_MENU_CONTROLS")||key==EngineHash("STRING_HASH"))return key;
    if(optional::Lookup(key))return ApiNativeExists(key)?key:0;
    return catalog.Id(key);
}
SHVIX int getGameVersion(){return ApiGameBuild()==1794606036u?1021:0;}
SHVIX const char* shviVersion(){return build::directVersion;}
SHVIX const char* shviLanguage(){
    switch(PRIMARYLANGID(GetUserDefaultUILanguage())){
        case LANG_CHINESE:return "zh";
        case LANG_RUSSIAN:return "ru";
        case LANG_SPANISH:return "es";
        case LANG_TURKISH:return "tr";
        case LANG_GERMAN:return "de";
        default:return "en";
    }
}
SHVIX int getNativeCount(){return g && !g->guard.Latched()?g->boundCount:0;}
SHVIX void shviLog(const char* line){if(line)ApiLog(line);}
SHVIX void logLine(const char* line){shviLog(line);}
SHVIX void shviMark(int n){SHVI_LOG("mark %d",n);}
SHVIX int getPluginCount(){std::lock_guard life(serviceMutex);return servicesVisible&&g?g->accepted.load():0;}
SHVIX unsigned shviRejectedPlugins(){std::lock_guard life(serviceMutex);return servicesVisible&&g?g->rejected.load():0u;}
SHVIX int getPluginInfo(int index,char* out,int cap,uint32_t* error){
    std::lock_guard life(serviceMutex);
    if(!servicesVisible||!g||index<0||!out||cap<=0)return 0;
    std::lock_guard lock(g->publicationMu);
    if(static_cast<size_t>(index)>=g->published.size())return 0;
    auto& p=g->published[index];
    if(error)*error=static_cast<uint32_t>(p.rc);
    out[0]=0;
    return WideCharToMultiByte(CP_UTF8,0,p.name.c_str(),-1,out,cap,nullptr,nullptr)>0;
}
SHVIX const wchar_t* shviModsDir(){return g?g->pluginDir.c_str():L"";}
SHVIX int shviModFolder(HMODULE m,wchar_t* out,int cap){
    if(!m||!out||cap<=0)return 0;
    out[0]=0;
    if(!g||!KnownPlugin(m)||static_cast<size_t>(cap)<=g->pluginDir.size())return 0;
    std::copy_n(g->pluginDir.c_str(),g->pluginDir.size()+1,out);
    return static_cast<int>(g->pluginDir.size());
}
struct ShviStatus {int size,ready,natives,nativesSeen,ticks;unsigned scriptThread;uint64_t tickNative,gameBase;};
SHVIX void shviGetStatus(ShviStatus* s){
    if(!s||s->size<static_cast<int>(sizeof(*s)))return;
    *s={sizeof(*s),g&&g_pluginsRun.load()?1:0,getNativeCount(),0,
        g?static_cast<int>(g->frameNo.load()):0,g?g->scriptTid.load():0,0,reinterpret_cast<uint64_t>(ApiGameImage(nullptr))};
}
SHVIX BOOL gameInView(){
    if(vice_backend_input::active())return vice_backend_input::view();
    DWORD pid=0;
    return g&&!g->guard.Latched()&&GetWindowThreadProcessId(GetForegroundWindow(),&pid)&&pid==GetCurrentProcessId();
}
SHVIX int shviKeyDown(int vk){
    if(vice_backend_input::active())return !vice_control::obscured(_ReturnAddress())&&vice_backend_input::key(vk);
    return (vk>0&&vk<256&&gameInView()&&(GetAsyncKeyState(vk)&0x8000))?1:0;}
SHVIX void blockGameInput(uint32_t flags){
    if(vice_backend_input::active()){vice_backend_input::block(flags);return;}
    ApiInputBlock(flags);
}
SHVIX void showNotification(const char* text){ApiNotify(text,0);}
SHVIX int createTexture(const char* path){
    uint32_t id=0;auto* mod=FiberScheduler::Owner();
    if(!mod)mod=ModuleOf(_ReturnAddress());
    if(!mod||!g||!KnownPlugin(static_cast<HMODULE>(mod)))return -1;
    return ApiTextureLoad(mod,path,&id)==SHVI_OK?static_cast<int>(id):-1;
}
#include "vice_layers.inc"
#include "vice_masks.inc"
SHVIX void drawImage(int tex,float x,float y,float w,float h,float opacity){
    if(tex<=0||!std::isfinite(opacity)||opacity<=0)return;
    auto a=static_cast<uint32_t>(std::clamp(opacity,0.f,1.f)*255.f+.5f);
    if(vice_layers::local.ticket){
        if(vice_layers::paint()&&w>0&&std::isfinite(x)&&std::isfinite(y)&&
           std::isfinite(w)&&std::isfinite(h)&&image_route::TextureExists(uint32_t(tex)))
            draw::List().AddImage(uint32_t(tex),x,y,w,h,0xffffff00u|a);
        return;
    }
    ApiDrawImage(static_cast<uint32_t>(tex),x,y,w,h,0xffffff00u|a);
}
SHVIX void drawRect(float x,float y,float w,float h,uint32_t rgba){
    if(vice_layers::paint()&&w>0&&w<8&&h>0&&h<8&&std::isfinite(x)&&std::isfinite(y))draw::Rect(x,y,w,h,rgba);
}
SHVIX void drawText(const char* text,float x,float y,float size,uint32_t rgba,int align){
    if(!vice_layers::paint()||!text||size<=0||!(size<=1)||!std::isfinite(x)||!std::isfinite(y))return;
    if(strnlen_s(text,4097)>4096)return;
    draw::Text(text,x,y,size/overlay::kTextScale,0,rgba,align);
}
static float measureLabel(const char* text,float size,int face){
    if(!CanDispatch()||!text||!(size>0&&size<=1))return 0;
    size_t n=strnlen_s(text,4097);
    if(n==0||n>4096)return 0;
    if(vice_backend_draw::active())return vice_backend_draw::measure(text,size,face);
    auto str=Widen(text); if(str.empty())return 0;
    auto state=overlay::GetStatus();
    auto w=state.width?state.width:1920u,h=state.height?state.height:1080u;
    HDC dc=CreateCompatibleDC(nullptr);if(!dc)return 0;
    auto font=CreateFontW(-std::max(1,static_cast<int>(size*h+.5f)),0,0,0,face==1||face==2?FW_BOLD:FW_NORMAL,0,0,0,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,face==2?L"Impact":L"Segoe UI");
    if(!font){DeleteDC(dc);return 0;}
    auto old=SelectObject(dc,font); SIZE bounds{};
    auto measured=GetTextExtentPoint32W(dc,str.c_str(),static_cast<int>(str.size()),&bounds);
    SelectObject(dc,old);DeleteObject(font);DeleteDC(dc);
    return measured?static_cast<float>(bounds.cx)/static_cast<float>(w):0;
}
SHVIX int worldGetAllPeds(shvi_entity_ref* out,int cap){return ApiWorldGetAll(SHVI_ENTITY_PED,out,cap);}
SHVIX int worldGetAllVehicles(shvi_entity_ref* out,int cap){return ApiWorldGetAll(SHVI_ENTITY_VEHICLE,out,cap);}
SHVIX int worldGetAllObjects(shvi_entity_ref* out,int cap){return ApiWorldGetAll(SHVI_ENTITY_OBJECT,out,cap);}
SHVIX void* shviEntityPtr(const shvi_entity_ref* ref){return ApiEntityPtr(ref);}
SHVIX int shviStaticSlot(uint32_t p,uint32_t m,uint32_t offset){return FieldToken(p,m,offset);}
SHVIX void* shviStaticPtr(uint32_t p,uint32_t m,uint32_t offset){return ApiStaticPtr(p,m,offset);}
SHVIX uint64_t* getGlobalPtr(int index){return ApiGlobalPtr(index);}
SHVIX void* getGameBase(){return ApiGameImage(nullptr);}
struct Vec4{float x,y,z,w;};
SHVIX BOOL spawnPed(uint64_t model,Vec4 pos,float heading,shvi_entity_ref* out){
    if(!std::isfinite(pos.x)||!std::isfinite(pos.y)||!std::isfinite(pos.z)||!std::isfinite(heading))return FALSE;
    return ApiPedCreate(model,pos.x,pos.y,pos.z,heading,8000,out)==SHVI_OK;
}
#include "toolkit.inc"
#include "menu.inc"
SHVIX float getTextWidth(const char* text,float size){return measureLabel(text,size,0);}
#include "canvas.inc"
// Keep SHVI's canvas bindings above. Vice text has a different font ABI and
// can also be drawn and measured by a registered plugin on a worker thread.
#include "vice_styles.inc"
#include "sound.inc"
#include "motion_fx.inc"
#include "motion_sample.inc"
#include "motion_control.inc"
#include "entity_update.inc"
#include "entity_link.inc"
#include "ped_group.inc"
#include "camera_lease.inc"
#include "segment_visibility.inc"
#include "vice_world.inc"
#include "vice_ped.inc"
#include "vice_abi.inc"
#include "vice_format.inc"
#include "vice_control.inc"
#include "vice_state.inc"
#include "vice_events.inc"
#include "vice_hud.inc"
#include "vice_cards.inc"
#include "vice_config.inc"
#include "vice_map.inc"
#include "vice_vehicle.inc"
#include "vice_story.inc"
#include "vice_present.inc"
#undef SHVIX
