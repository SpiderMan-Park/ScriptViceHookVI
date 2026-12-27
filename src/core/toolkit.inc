// SPDX-License-Identifier: GPL-3.0-or-later
// Independent SHVI convenience calls. The original ABI remains append-only.
namespace toolkit {
using Ref=shvi_entity_ref;
using Pos=shvi_position_v1;
using U=std::uint64_t;
static int copyText(const char* text,char* dst,int cap){
    if(!dst||cap<=0)return 0;
    dst[0]=0;
    if(!text||!*text)return 0;
    auto n=std::strlen(text);
    if(n>=static_cast<size_t>(cap))return 0;
    std::memcpy(dst,text,n+1);return static_cast<int>(n);
}
static bool call(const char* key,std::initializer_list<U> args,U& result){
    if(!CanDispatch()||!ApiNativeExists(EngineHash(key)))return false;
    ApiNativeInit(EngineHash(key));
    for(auto a:args)ApiNativePush64(a);
    auto out=ApiNativeCall();
    if(!out||staging.error!=SHVI_OK)return false;
    result=out[0];return true;
}
static bool yes(const char* key,std::initializer_list<U> args){
    U result=0;return call(key,args,result)&&result!=0;
}
static bool allowed(){
    return CanDispatch()&&FiberScheduler::InScript()&&!guestNoYield&&g->profile&&
        !g->portable&&!g->adapter&&ApiGameBuild()==1794606036u;
}
static int block(int vk){
    if(vice_backend_input::active())return vice_backend_input::blockKey(vk);
    if(vk<1||vk>255)return SHVI_E_INVALID_ARG;
    if(!CanDispatch())return SHVI_E_NOT_READY;
    if(!(input::Supported()&input::kBlockKeyboard))return SHVI_E_UNSUPPORTED;
    input::State().RequestKey(vk);
    return SHVI_OK;
}
static bool valid(Ref r){return (r.lo|r.hi)!=0;}
// Only the game thread owns this slot. It outlives a cancelled plugin fiber.
// Never poll an unpinned object or repeat a submitted task.
static void reap(){
    auto& slot=g->toolkitTask;
    if(!slot.task||!slot.pin||slot.suspended)return;
    int32_t complete=0;
    if(ApiScriptTaskIsCompleted(slot.task,&complete)==SHVI_OK&&complete&&
       ApiScriptObjectUnpin(slot.pin)==SHVI_OK)slot.task=slot.pin=0;
}
static bool waitTask(const char* key,U type,const U* data,uint32_t count,U deadline){
    if(!allowed()||!ApiNativeExists(EngineHash(key))||GetTickCount64()>=deadline||
       !yes("VI_SCRIPT_PIN_READY",{}))return false;
    auto& slot=g->toolkitTask;
    if(slot.suspended||slot.task)return false;
    U task=0;
    const auto rc=ApiScriptNativeTask(EngineHash(key),type,data,count,&task);
    if(!task)return false;
    if(rc!=SHVI_OK||ApiScriptObjectPin(task,&slot.pin)!=SHVI_OK||!slot.pin){
        slot.suspended=true;
        SHVI_LOG("toolkit: submitted but unpinned, creation suspended for this session");
        return false;
    }
    slot.task=task;
    const auto serial=++slot.serial;
    while(slot.serial==serial&&slot.task){
        if(GetTickCount64()>=deadline||!WaitInScript(0)||!allowed())return false;
    }
    return true;
}
static bool same(Ref a,Ref b){return a.lo==b.lo&&a.hi==b.hi;}
static bool nearbyResult(Ref ref,Pos where,U model){
    U id=0;
    if(!valid(ref)||!call("GET_ENTITY_MODEL",{ref.lo,ref.hi},id)||id!=model)return false;
    ApiNativeInit(EngineHash("GET_ENTITY_COORDS"));ApiNativePush64(ref.lo);ApiNativePush64(ref.hi);ApiNativePush64(0);
    auto result=ApiNativeCall();
    if(!result||staging.error)return false;
    const float dx=shvi_u2f(result[0])-where.x,dy=shvi_u2f(result[0]>>32)-where.y,dz=shvi_u2f(result[1])-where.z;
    return dx*dx+dy*dy<=1.0f&&std::abs(dz)<=2.0f;
}
static int create(bool car,U model,Pos pos,float heading,Ref* out){
    if(!out)return 0;
    *out={};
    if(!model||!std::isfinite(heading)||!(std::abs(pos.x)<30000.f&&std::abs(pos.y)<30000.f&&
       std::abs(pos.z)<8000.f)||!allowed()||!yes("HAS_MODEL_LOADED",{model}))return 0;
    U isCar=0,isPed=0;
    if(!call("IS_MODEL_A_VEHICLE",{model},isCar)||car!=(isCar!=0)||
       (!car&&(!call("IS_MODEL_A_PED",{model},isPed)||isPed)))return 0;
    const auto end=GetTickCount64()+8000;
    for(;;){
        const int ready=ApiScriptOwnerTick();
        if(ready==SHVI_OK)break;
        if(ready!=SHVI_E_NOT_READY)return 0;
        if(GetTickCount64()>=end||!WaitInScript(0)||!allowed())return 0;
    }
    const int kind=car?SHVI_ENTITY_VEHICLE:SHVI_ENTITY_OBJECT;
    constexpr int limit=8192;
    auto data=std::unique_ptr<Ref[]>(new(std::nothrow) Ref[limit*2]{});
    if(!data)return 0;
    auto prior=data.get(),current=prior+limit;
    int before=ApiWorldGetAll(kind,prior,limit);
    if(before<0||before>limit)return 0;
    const auto less=[](Ref a,Ref b){return a.lo<b.lo||(a.lo==b.lo&&a.hi<b.hi);};
    std::sort(prior,prior+before,less);
    const U xy=shvi_f2u(pos.x)|(shvi_f2u(pos.y)<<32);
    U vehicle[13]={model,0,0,0xffffffff00000000ULL,xy,shvi_f2u(pos.z),shvi_f2u(heading),0x10100,0,0,0xbf80000000000000ULL};
    U object[10]={model,xy,shvi_f2u(pos.z),0,1,0,1,0,0,0};
    if(!waitTask(car?"VI_CREATE_VEHICLE_ASYNC":"VI_CREATE_OBJECT_ASYNC",
        car?0xB160382E3F59FF92ULL:0x5A67CA801EB43EC7ULL,car?vehicle:object,car?13u:10u,end))return 0;
    Ref candidate{};
    do{
        const auto n=ApiWorldGetAll(kind,current,limit);
        if(n<0||n>limit)return 0;
        Ref hit{};
        for(int i=0;i<n;++i){
            auto r=current[i];
            if(!valid(r)||std::binary_search(prior,prior+before,r,less)||!nearbyResult(r,pos,model))continue;
            if(valid(hit)&&!same(hit,r))return 0;
            hit=r;
        }
        if(valid(hit)&&same(candidate,hit)){*out=hit;return 1;}
        candidate=hit;
    }while(GetTickCount64()<end&&WaitInScript(0)&&allowed());
    return 0;
}
}
SHVIX uint32_t getHookVersion(){return (SHVI_SDK_VERSION_MAJOR<<16)|(SHVI_SDK_VERSION_MINOR<<8)|SHVI_SDK_VERSION_PATCH;}
SHVIX int getHookBuild(char* dst,int cap){return toolkit::copyText(build::version,dst,cap);}
SHVIX int getLayerName(char* dst,int cap){
    shvi_session_v1 s{};ReadSession(&s);return toolkit::copyText(s.host,dst,cap);
}
SHVIX int getGameBuildName(char* dst,int cap){
    shvi_session_v1 s{};ReadSession(&s);return toolkit::copyText(s.profile,dst,cap);
}
SHVIX void blockGameKey(int vk){toolkit::block(vk);}
SHVIX int worldGetAll(int kind,shvi_entity_ref* out,int cap){
    if(kind<0||kind>SHVI_ENTITY_PICKUP)return SHVI_E_INVALID_ARG;
    return ApiWorldGetAll(static_cast<uint32_t>(kind),out,cap);
}
SHVIX int spawnVehicle(uint64_t key,shvi_position_v1 p,float heading,shvi_entity_ref* out){
    return toolkit::create(true,key,p,heading,out);
}
SHVIX int spawnObject(uint64_t key,shvi_position_v1 p,shvi_entity_ref* out){
    return toolkit::create(false,key,p,0,out);
}
SHVIX int itemCount(shvi_entity_ref p,uint32_t id);
namespace toolkit {
static bool heldWeapon(Ref p,uint32_t key,bool& held) {
    U bits{};
    if(!call("HAS_PED_GOT_WEAPON",{p.lo,p.hi,key,0,0},bits))return false;
    held=(bits&255u)!=0;
    return true;
}
static int issueItem(Ref p,uint32_t key,int amount,bool weapon) {
    if(!allowed()||!valid(p)||!key||amount<1||amount>65535||
       !yes("DOES_ENTITY_EXIST",{p.lo,p.hi})||!yes("IS_ENTITY_A_PED",{p.lo,p.hi})||
       !(weapon?yes("IS_WEAPON_VALID",{key}):yes("_ITEMDATABASE_IS_KEY_VALID",{key,0})))return 0;
    const int before=itemCount(p,key);
    bool had=false;
    if(!heldWeapon(p,key,had)||(!weapon && (before<0||before>INT_MAX-amount)))return 0;
    if(weapon&&had)return 1;
    const auto request=vice_values::grant(p.lo,p.hi,key,amount,weapon);
    const auto end=GetTickCount64()+5000;
    // ApiScriptNativeTask appends the tenth (task) cell itself.
    if(!waitTask("VI_GIVE_ITEM_TO_PED_ASYNC",vice_values::inventoryTask,request.data(),
        static_cast<uint32_t>(request.size()),end))return 0;
    do {
        if(!yes("DOES_ENTITY_EXIST",{p.lo,p.hi})||!yes("IS_ENTITY_A_PED",{p.lo,p.hi}))return 0;
        bool has=false;
        if(!heldWeapon(p,key,has))return 0;
        if(vice_values::received(weapon,before,itemCount(p,key),had,has))return 1;
    }while(GetTickCount64()<end&&WaitInScript(0)&&allowed());
    return 0;
}
}
SHVIX int giveWeapon(shvi_entity_ref p,uint32_t key){return toolkit::issueItem(p,key,1,true);}
SHVIX int vehiclePlateGet(shvi_entity_ref v,char* dst,int cap){
    if(!dst||cap<=0)return 0;
    dst[0]=0;uint64_t u=0;
    if(!toolkit::valid(v)||!toolkit::call("VI_VEHICLE_PLATE_READ",{v.lo,v.hi},u)||u==UINT64_MAX||!u)return 0;
    char name[9]{};std::memcpy(name,&u,8);
    return toolkit::copyText(name,dst,cap)>0;
}
SHVIX int vehiclePlateSet(shvi_entity_ref v,const char* text){
    if(!toolkit::valid(v)||!text)return 0;
    const auto len=strnlen_s(text,9);
    if(len<1||len>8||text[0]==' '||text[len-1]==' ')return 0;
    uint64_t u=0;
    for(size_t i=0;i<len;++i){
        const char ch=text[i];
        if(!(ch==' '||(ch>='A'&&ch<='Z')||(ch>='0'&&ch<='9')))return 0;
        u|=uint64_t(ch)<<(8*i);
    }
    uint64_t result=0;
    return toolkit::call("VI_VEHICLE_PLATE_SET",{v.lo,v.hi,u},result)&&result==1;
}
static int ViceVehicleFeature(std::string_view);
static int VicePresentFeature(std::string_view);
static int ViceMapFeature(std::string_view);
static int ViceHudFeature(std::string_view key);
static int ViceStylesFeature(std::string_view key);
static int VicePedFeature(std::string_view key);
static int ViceCardsFeature(std::string_view key);
static int ViceWorldFeature(std::string_view key);
SHVIX int getHookFeature(const char* name){
    if(!name||strnlen_s(name,96)>=96)return -1;
    const std::string_view key(name);
    if (const int ok=ViceVehicleFeature(key); ok>=0) return ok;
    if(key=="layerBegin"||key=="layerEnd"||key=="layerDraw"||key=="layerFree")
        return vice_layers::enabled()&&ProbeCapability("canvas");
    if (const int ok=VicePresentFeature(key); ok>=0) return ok;
    if (const int ok=ViceMapFeature(key); ok>=0) return ok;
    for (auto n:{"getFlowState","getFlowActiveNodes","flowRun","autosaveRunning",
                 "holdGameSaves","phoneAppAdd","phoneAppRemove","phoneAppShown"}) if(key==n)return 0;
    if(key=="drawImagePartSdf"||key=="beginMask"||key=="endMask")
        return vice_layers::enabled()&&ProbeCapability("canvas");
    if (const int ok=ViceStylesFeature(key); ok>=0) return ok;
    for (auto n:{"drawImageAdd","drawGradient","drawImageFrame","preloadTextures","getTextHeight"})
        if(key==n)return ProbeCapability("canvas");
    if (const int ok=VicePedFeature(key); ok>=0) return ok;
    if (const int ok=ViceCardsFeature(key); ok>=0) return ok;
    if (const int ok=ViceHudFeature(key); ok>=0) return ok;
    if (const int ok=ViceWorldFeature(key); ok>=0) return ok;
    if(key=="getHookBuild"||key=="getHookVersion"||key=="getHookFeature")return 1;
    if(key=="gameState")return ProbeCapability("script_tick")&&ProbeCapability("natives")&&ApiGameBuild()==1794606036u&&g&&!g->adapter&&!g->portable&&!g->guard.Latched();
    if(key=="unloadHandlerRegister")return ProbeCapability("script_cleanup");
    if(key=="eventSubscribe"||key=="eventUnsubscribe"||key=="eventEmit")return ProbeCapability("messages");
    if(key=="getLayerName"||key=="getGameBuildName")return ProbeCapability("script_tick");
    if(key=="blockGameKey")return ProbeCapability("keyboard")&&(input::Supported()&input::kBlockKeyboard);
    if(key=="worldGetAll")return ProbeCapability("entities")&&ProbeCapability("natives");
    const auto probe=[](const char* n){return ProbeCapability("natives")&&ApiNativeExists(EngineHash(n));};
    for(auto n:{"menuPageAdd","menuItemAdd","menuItemSet","menuPageOpen","menuRegistryVersion","menuPageList",
                "menuPageInfo","menuItemInfo","menuItemUse","menuTakeOpen"})if(key==n)return ProbeCapability("script_tick");
    if(key=="getMouseState"||key=="keyToText"||key=="getPadState"||key=="getPadKind")return ProbeCapability("keyboard");
    for(auto n:{"drawLine","drawPoly","clipBegin","clipEnd","drawTextFont","getTextWidthFont","createTextureFromPixels",
                 "setTexturePixels","getImageInfo","releaseTexture","drawImagePart"})if(key==n)return ProbeCapability("canvas");
    for(auto n:{"audioPlay","audioStop","audioPlaying","audioVolume","audioState","audioPlayAt","audioMove","audioError"})if(key==n)return ProbeCapability("script_tick");
    if(key=="moneyGet")return probe("VI_MONEY_BALANCE");
    if(key=="moneyAdd")return probe("VI_MONEY_BALANCE")&&probe("VI_MONEY_BUCKET_SET");
    if((key=="giveItem"||key=="giveWeapon") && (!probe("HAS_PED_GOT_WEAPON")||ApiGameBuild()!=1794606036u))return 0;
    if(key=="itemCount"||key=="giveItem")return probe("_INVENTORY_GET_INVENTORY_ID_FROM_PED")&&
        probe("_INVENTORY_GET_INVENTORY_IS_VALID")&&probe("_INVENTORY_GET_INVENTORY_ITEM_COUNT_WITH_ITEMID")&&
        (key=="itemCount"||(probe("VI_SCRIPT_PIN_READY")&&probe("_ITEMDATABASE_IS_KEY_VALID")&&probe("VI_GIVE_ITEM_TO_PED_ASYNC")));
    if(key=="vehiclePlateGet")return probe("VI_VEHICLE_PLATE_READ");
    if(key=="vehiclePlateSet")return probe("VI_VEHICLE_PLATE_SET");
    if(key=="spawnVehicle"||key=="spawnObject"||key=="giveWeapon"){
        if(!probe("VI_SCRIPT_PIN_READY")||ApiGameBuild()!=1794606036u)return 0;
        if(key=="giveWeapon")return probe("VI_GIVE_ITEM_TO_PED_ASYNC")&&probe("IS_ENTITY_A_PED");
        return probe(key=="spawnVehicle"?"VI_CREATE_VEHICLE_ASYNC":"VI_CREATE_OBJECT_ASYNC")&&
               probe("IS_MODEL_A_VEHICLE")&&(key=="spawnVehicle"||probe("IS_MODEL_A_PED"));
    }
    if(key=="hudSubtitle"||key=="hudSubtitleClear")return ProbeCapability("natives")&&ApiGameBuild()==1794606036u;
    return -1;
}
SHVIX uint32_t hudSubtitle(const char* text,int ms){
    if(!CanDispatch()||ApiHudSubtitleShow(text,ms)!=SHVI_OK)return 0;
    if(++g->subtitleSequence==0)++g->subtitleSequence;
    return g->subtitleSequence;
}
SHVIX int hudSubtitleClear(uint32_t id){
    if(!CanDispatch()||!id||g->subtitleSequence!=id||ApiHudSubtitleClear()!=SHVI_OK)return 0;
    ++g->subtitleSequence;
    return 1;
}
SHVIX int eventSubscribe(void* module,const char* topic,shvi_message_fn fn,void* ctx){
    try {
        std::lock_guard lock(serviceMutex);
        if(!servicesVisible||g->guard.Latched())return 0;
        auto owner=CallbackModule(module,reinterpret_cast<const void*>(fn));
        if(!owner||!KnownPlugin(owner))return 0;
        return g->messages.Subscribe(owner,topic,fn,ctx);
    }catch(...){return 0;}
}
SHVIX int eventUnsubscribe(int id){
    std::lock_guard lock(serviceMutex);
    return servicesVisible&&g->messages.Unsubscribe(id);
}
SHVIX int eventEmit(const char* topic,const char* body){
    try {
        std::lock_guard lock(serviceMutex);
        return servicesVisible&&!g->guard.Latched()&&g->messages.Emit(topic,body);
    }catch(...){return 0;}
}
static const shvi_toolkit_v1 toolkitApi={sizeof(shvi_toolkit_v1),1,0,getHookVersion,getHookBuild,
    getLayerName,getGameBuildName,toolkit::block,worldGetAll,spawnVehicle,spawnObject,giveWeapon,
    vehiclePlateGet,vehiclePlateSet,ApiHudSubtitleShow,ApiHudSubtitleClear,ApiHudHelpShow,ApiHudHelpClear,getHookFeature,hudSubtitle,hudSubtitleClear,
    eventSubscribe,eventUnsubscribe,eventEmit};
