// SPDX-License-Identifier: GPL-3.0-or-later
template<class F> static int withMenu(F fn,int fail=0) noexcept {
    try{
        std::lock_guard guard(serviceMutex);
        if(servicesVisible&&g&&!g->guard.Latched())return fn(g->menus);
    }catch(...){}
    return fail;
}
SHVIX int menuPageAdd(void* module,const char* title){
    return withMenu([&](PluginMenu& m){
        auto owner=module?ModuleOf(module):nullptr;
        return KnownPlugin(owner)?m.Add(owner,title):0;
    });
}
SHVIX int menuItemAdd(int page,const shvi_menu_item* item){
    return withMenu([&](PluginMenu& m){
        auto owner=m.Owner(page);
        if(!owner||!item||item->size<sizeof(*item)||!KnownPlugin(static_cast<HMODULE>(owner)))return -1;
        if(item->callback&&!CallbackModule(owner,reinterpret_cast<const void*>(item->callback)))return -1;
        return m.Append(page,item);
    },-1);
}
SHVIX int menuItemSet(int p,int i,int v){return withMenu([&](PluginMenu& m){return m.Set(p,i,v,false);});}
SHVIX int menuPageOpen(int p){return withMenu([&](PluginMenu& m){return m.Open(p);});}
SHVIX uint32_t menuRegistryVersion(){return uint32_t(withMenu([](PluginMenu& m){return int(m.Version());}));}
SHVIX int menuPageList(int* ids,int cap){return withMenu([&](PluginMenu& m){return m.List(ids,cap);});}
SHVIX int menuPageInfo(int id,char* name,int cap){
    return withMenu([&](PluginMenu& m){return m.Describe(id,name,cap);},-1);
}
SHVIX int menuItemInfo(int id,int idx,shvi_menu_item* out,char* label,int cap,char* options,int len){
    return withMenu([&](PluginMenu& m){return m.Read(id,idx,out,label,cap,options,len)?out->kind:-1;},-1);
}
SHVIX int menuItemUse(int p,int i,int value){return withMenu([&](PluginMenu& m){return m.Set(p,i,value,true);});}
SHVIX int menuTakeOpen(){return withMenu([](PluginMenu& m){return m.Take();});}
static const shvi_menu_v1 menuApi={sizeof(shvi_menu_v1),1,0,menuPageAdd,menuItemAdd,menuItemSet,menuPageOpen,
    menuRegistryVersion,menuPageList,menuPageInfo,menuItemInfo,menuItemUse,menuTakeOpen};

static_assert(sizeof(shvi_pad_v1)==sizeof(XINPUT_GAMEPAD)&&sizeof(shvi_mouse_v1)==24);
SHVIX int getPadState(shvi_pad_v1* out){
    if(!out)return 0;
    *out={};
    if(vice_backend_input::active()){
        if((!CanDispatch()&&!viceKeyEvent)||vice_control::obscured(_ReturnAddress()))return 0;
        return vice_backend_input::pad(out);
    }
    if(!CanDispatch()||!gameInView())return 0;
    if(vice_control::obscured(_ReturnAddress()))return 0;
    // A disconnected port can take milliseconds to enumerate. Several
    // callers poll in the same frame. Only back off an explicit absence,
    // never retain buttons, and continue polling connected pads directly.
    static std::atomic<ULONGLONG> absentUntil[XUSER_MAX_COUNT]{};
    const auto now=GetTickCount64();
    XINPUT_STATE st{};
    for(DWORD i=0;i<XUSER_MAX_COUNT;++i){
        if(now<absentUntil[i].load(std::memory_order_relaxed))continue;
        const auto start=timing::active()?timing::stamp():0;
        const auto result=input::PollPad(i,&st);
        if (start) {
            const auto us=timing::stamp()-start;
            if (us>=2000) SHVI_LOG("[perf pad] t=%llu port=%lu us=%llu rc=%lu",start,i,us,result);
        }
        absentUntil[i].store(result==ERROR_DEVICE_NOT_CONNECTED?now+96u+17u*i:0,std::memory_order_relaxed);
        if(result==ERROR_SUCCESS){std::memcpy(out,&st.Gamepad,sizeof(*out));return 1;}
    }
    return 0;
}
SHVIX int getPadKind(){
    if(vice_backend_input::active())return CanDispatch()||viceKeyEvent?vice_backend_input::kind():0;
    shvi_pad_v1 p{};return getPadState(&p);
}
SHVIX int getMouseState(shvi_mouse_v1* out){
    if(!out||out->size<sizeof(*out))return 0;
    *out={};out->size=sizeof(*out);
    if(vice_backend_input::active()){
        if(vice_control::obscured(_ReturnAddress()))return 0;
        return vice_backend_input::mouse(out);
    }
    std::lock_guard lock(serviceMutex);
    if(!servicesVisible||!gameInView())return 0;
    if(vice_control::obscured(_ReturnAddress()))return 0;
    HWND win=GetForegroundWindow();POINT pt{};RECT r{};
    DWORD id=0;
    if(!win||!GetWindowThreadProcessId(win,&id)||id!=GetCurrentProcessId()||
        !GetCursorPos(&pt)||!ScreenToClient(win,&pt)||!GetClientRect(win,&r)||r.right<1||r.bottom<1)return 0;
    out->inside=PtInRect(&r,pt);out->x=float(pt.x)/float(r.right);out->y=float(pt.y)/float(r.bottom);
    out->buttons=uint32_t(shviKeyDown(VK_LBUTTON)|shviKeyDown(VK_RBUTTON)*2|shviKeyDown(VK_MBUTTON)*4);
    out->wheel=g->wheelTotal.load();
    return 1;
}
static int getMouseHistory(shvi_mouse_history_v1* out){
    if(!out||out->size<sizeof(*out))return 0;
    *out={};out->size=sizeof(*out);
    std::lock_guard lock(serviceMutex);
    if(!servicesVisible||!gameInView())return 0;
    if(vice_backend_input::active()){
        if(vice_control::obscured(_ReturnAddress())||!vice_backend_input::focus())return 0;
        *out=g->mouseHistory.snapshot();
        return 1;
    }
    const auto win=g->window.load();
    if(!win||win!=GetForegroundWindow())return 0;
    *out=g->mouseHistory.snapshot();
    return 1;
}
// The script thread may differ from the window thread. GetFocus() on the
// caller's thread would silently drop input on those hosts.
static uint32_t foregroundEpochLocked(const char** detail=nullptr,bool requestWindow=true){
    // Report the original decision. Do not resample focus to explain a failure.
    auto deny=[&](const char* why)->uint32_t{if(detail)*detail=why;return 0;};
    if(!servicesVisible)return deny("services_hidden");
    if(vice_backend_input::active()){
        const auto epoch=vice_backend_input::focus();
        if(!epoch)return deny("host_focus");
        if(detail)*detail="ok";
        return epoch;
    }
    if(!gameInView())return deny("game_not_in_view");
    HWND win=g->window.load();
    if(!win){
        if(requestWindow)g->wantsWindowInput.store(true);
        return deny("window_missing");
    }
    if(win!=GetForegroundWindow())return deny("window_not_foreground");
    DWORD pid=0;
    const DWORD thread=GetWindowThreadProcessId(win,&pid);
    GUITHREADINFO gui{};
    gui.cbSize=sizeof(gui);
    if(!thread||pid!=GetCurrentProcessId())return deny("window_owner");
    if(!GetGUIThreadInfo(thread,&gui))return deny("gui_query");
    const auto foreground=GetForegroundWindow();
    if(!MouseHistory::focused(win,foreground,gui.hwndFocus))
        return deny(win!=foreground?"foreground_changed":"keyboard_focus");
    const auto epoch=g->mouseHistory.focusEpoch();
    if(!epoch)return deny("epoch_unavailable");
    if(detail)*detail="ok";
    return epoch;
}
static uint32_t getFocusEpoch(){
    std::lock_guard lock(serviceMutex);
    return foregroundEpochLocked();
}
static uint32_t getPhysicalKeys(const uint8_t* keys,uint32_t count,uint8_t* levels){
    if(!keys||!levels||!count||count>64)return 0;
    if(vice_backend_input::active()&&vice_control::obscured(_ReturnAddress()))return 0;
    uint8_t staged[64]{};
    timing::Span meter(timing::active());
    uint32_t epoch{};
    {
        std::lock_guard lock(serviceMutex);
        meter.mark("lock");
        epoch=foregroundEpochLocked();
        if(!epoch)return 0;
        meter.mark("focus");
        for(uint32_t i=0;i<count;++i){
            const int vk=keys[i];
            if(vk<1||vk>254)return 0;
            staged[i]=uint8_t(input::PhysicalKeyDown(vk));
        }
        meter.mark("keys");
        if(epoch!=foregroundEpochLocked())return 0;
    }
    std::memcpy(levels,staged,count);
    meter.mark("refocus");
    if(meter.max>=2000)
        SHVI_LOG("[perf keys] t=%llu n=%u top=%s max=%llu",meter.start,count,meter.name,meter.max);
    return epoch;
}
static int getPhysicalKeyDown(int vk){
    if(vice_backend_input::active()&&vice_control::obscured(_ReturnAddress()))return 0;
    timing::Span meter(timing::active());
    int result{};
    {
        std::lock_guard lock(serviceMutex);
        meter.mark("lock");
        const auto epoch=foregroundEpochLocked();
        meter.mark("focus");
        result=epoch && input::PhysicalKeyDown(vk);
        meter.mark("key");
        if(result)result=epoch==foregroundEpochLocked()?1:0;
    }
    meter.mark("refocus");
    if (meter.max>=2000)
        SHVI_LOG("[perf keys] t=%llu top=%s max=%llu",meter.start,meter.name,meter.max);
    return result;
}
static int getRelativeMouse(shvi_relative_mouse_v1* out){
    if(!out||out->size<sizeof(*out))return 0;
    *out={};out->size=sizeof(*out);
    if(vice_backend_input::active()&&vice_control::obscured(_ReturnAddress()))return 0;
    std::lock_guard lock(serviceMutex);
    const auto epoch=foregroundEpochLocked();
    if(!epoch)return 0;
    const auto sample=g->mouseHistory.relative();
    if(epoch!=foregroundEpochLocked())return 0;
    *out=sample;
    return 1;
}
static void* canvasOwner(void* caller);
__declspec(noinline) static int trackKey(int vk){
    std::lock_guard lock(serviceMutex);
    if(!servicesVisible||!g||g->guard.Latched())return 0;
    void* owner=canvasOwner(_ReturnAddress());
    if(!owner)return 0;
    if(vk&&vice_backend_input::active()&&vice_backend_input::muted(owner))return 0;
    const auto epoch=vk?foregroundEpochLocked():0u;
    if(!g->mouseHistory.track(owner,vk,epoch))return 0;
    if(vk&&epoch!=foregroundEpochLocked()){
        g->mouseHistory.removeOwner(owner);
        return 0;
    }
    if(vice_backend_input::active())vice_backend_input::track(vk?owner:nullptr);
    return 1;
}
__declspec(noinline) static int getKeyEdges(int vk,shvi_key_edges_v1* out){
    if(!out||out->size<sizeof(*out))return 0;
    *out={};out->size=sizeof(*out);
    std::lock_guard lock(serviceMutex);
    const auto epoch=foregroundEpochLocked();
    if(!epoch)return 0;
    void* owner=canvasOwner(_ReturnAddress());
    if(vice_backend_input::active()&&vice_backend_input::muted(owner))return 0;
    shvi_key_edges_v1 sample{};
    if(!g->mouseHistory.readEdges(owner,vk,epoch,sample)||epoch!=foregroundEpochLocked())return 0;
    *out=sample;
    return 1;
}
SHVIX int keyToText(uint32_t vk,char* text,int cap){
    if(!text||cap<=0)return 0;
    text[0]=0;
    if(vk==0||vk>254||!gameInView())return 0;
    if(vice_backend_input::active()){
        if(vice_control::obscured(_ReturnAddress()))return 0;
        return vice_backend_input::text(vk,text,cap);
    }
    BYTE keys[256]{};
    for(auto k:{VK_SHIFT,VK_CONTROL,VK_MENU})keys[k]=(GetAsyncKeyState(k)&0x8000)?128:0;
    keys[VK_CAPITAL]=BYTE(GetKeyState(VK_CAPITAL)&1);
    auto layout=GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(),nullptr));
    wchar_t chars[8]{};
    int n=ToUnicodeEx(vk,MapVirtualKeyExW(vk,MAPVK_VK_TO_VSC,layout),keys,chars,8,4,layout);
    if(n<=0||n>8||chars[0]<32)return 0;
    int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,chars,n,nullptr,0,nullptr,nullptr);
    if(bytes<=0||bytes>=cap)return 0;
    n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,chars,n,text,cap-1,nullptr,nullptr);
    text[n]=0;return n;
}
SHVIX int itemCount(shvi_entity_ref p,uint32_t id){
    using namespace toolkit;
    U inventory=0,value=0;
    if(!id||!valid(p)||!yes("DOES_ENTITY_EXIST",{p.lo,p.hi})||!yes("IS_ENTITY_A_PED",{p.lo,p.hi})||
       !call("_INVENTORY_GET_INVENTORY_ID_FROM_PED",{p.lo,p.hi},inventory)||int32_t(inventory)<0||
       !yes("_INVENTORY_GET_INVENTORY_IS_VALID",{inventory})||
       !call("_INVENTORY_GET_INVENTORY_ITEM_COUNT_WITH_ITEMID",{inventory,id,0},value)||int32_t(value)<0)return -1;
    return int32_t(value);
}
SHVIX int giveItem(shvi_entity_ref p,uint32_t id,int amount){
    return toolkit::issueItem(p,id,amount,false);
}
SHVIX int64_t moneyGet(int account){
    uint64_t value=0;
    if(account<0||account>3||!toolkit::call("VI_MONEY_BALANCE",{uint32_t(account)},value)||int64_t(value)<0)return -1;
    return int64_t(value);
}
SHVIX int moneyAdd(int account,int64_t delta){
    if(account<0||account>2||!delta)return 0;
    auto was=moneyGet(account);
    int64_t limit=account==0?20000:999999999;
    if(was<0||was>limit||delta<1-was||delta>limit-was)return 0;
    uint64_t result=0;
    return toolkit::call("VI_MONEY_BUCKET_SET",{uint32_t(account),uint64_t(was+delta)},result)&&int32_t(result)==0;
}
static const shvi_controls_v1 controlsApi={sizeof(shvi_controls_v1),1,4,keyToText,getMouseState,
    getPadState,getPadKind,itemCount,giveItem,moneyGet,moneyAdd,getMouseHistory,
    getFocusEpoch,getPhysicalKeyDown,getRelativeMouse,trackKey,getKeyEdges,getPhysicalKeys};
