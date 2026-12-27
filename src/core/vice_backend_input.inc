// SPDX-License-Identifier: GPL-3.0-or-later
// Optional child mode. Resolve only documented exports of the already
// admitted host. No window subclass, device poll, DLL load or second hook.
namespace vice_backend_input {
struct Api {
    void (*keyboardHandlerRegister)(KeyboardHandler){};
    void (*keyboardHandlerUnregister)(KeyboardHandler){};
    BOOL (*gameInView)(){};
    BOOL (*keyIsDown)(int){};
    int (*keyToText)(DWORD,char*,int){};
    BOOL (*getPadState)(shvi_pad_v1*){};
    int (*getPadKind)(){};
    BOOL (*getMouseState)(shvi_mouse_v1*){};
    void (*blockGameInput)(uint32_t){};
    void (*blockGameKey)(int){};
    BOOL (*holdGamePad)(HMODULE,const char*,uint32_t){};
    int (*inputOwnerPush)(HMODULE,const char*,uint32_t){};
    BOOL (*inputOwnerPop)(int){};
    BOOL (*inputOwnerIsTop)(int){};
    int (*inputOwnerTop)(char*,int){};
    int (*inputClaim)(HMODULE,const char*,const int*,int,const char*){};
    void (*inputRelease)(int){};
    int (*inputConflicts)(int,char*,int){};
    int (*inputClaimsText)(char*,int){};
    bool resolve(HMODULE host){
#define SHVI_INPUT_IMPORT(name) if(!(name=std::bit_cast<decltype(name)>(GetProcAddress(host,#name))))return false
        SHVI_INPUT_IMPORT(keyboardHandlerRegister);
        SHVI_INPUT_IMPORT(keyboardHandlerUnregister);
        SHVI_INPUT_IMPORT(gameInView);
        SHVI_INPUT_IMPORT(keyIsDown);
        SHVI_INPUT_IMPORT(keyToText);
        SHVI_INPUT_IMPORT(getPadState);
        SHVI_INPUT_IMPORT(getPadKind);
        SHVI_INPUT_IMPORT(getMouseState);
        SHVI_INPUT_IMPORT(blockGameInput);
        SHVI_INPUT_IMPORT(blockGameKey);
        SHVI_INPUT_IMPORT(holdGamePad);
        SHVI_INPUT_IMPORT(inputOwnerPush);
        SHVI_INPUT_IMPORT(inputOwnerPop);
        SHVI_INPUT_IMPORT(inputOwnerIsTop);
        SHVI_INPUT_IMPORT(inputOwnerTop);
        SHVI_INPUT_IMPORT(inputClaim);
        SHVI_INPUT_IMPORT(inputRelease);
        SHVI_INPUT_IMPORT(inputConflicts);
        SHVI_INPUT_IMPORT(inputClaimsText);
#undef SHVI_INPUT_IMPORT
        return true;
    }
};
static_assert(sizeof(shvi_pad_v1)==12 && offsetof(shvi_pad_v1,ry)==10);
static_assert(sizeof(shvi_mouse_v1)==24 && offsetof(shvi_mouse_v1,wheel)==20);

// ViceHook owns a single loaded ASI. It receives that module's real handle,
// while local records keep each child plugin's owner and cleanup separate.
struct Lease {void* child{};int id{};};
struct Session {
    Api api;
    HMODULE self{};
    KeyboardHandler relay{};
    std::mutex registry,mouse;
    std::array<Lease,64> owners{};
    std::array<Lease,4096> claims{};
    std::atomic<void*> tracker{};
    bool closing{};
    HWND window{};
    int width{},height{},x=-1,y=-1;
    void release(void* child,bool clearClaims){
        std::lock_guard lock(registry);
        for(auto& r:owners)if(r.id && (!child||child==r.child)){
            api.inputOwnerPop(r.id);
            r={};
        }
        if(clearClaims)for(auto& r:claims)if(r.id && (!child||child==r.child)){
            api.inputRelease(r.id);
            r={};
        }
    }
    void loseFocus(){
        if(!window)return;
        window=nullptr;x=y=-1;
        tracker.store(nullptr);
        if(g){g->mouseHistory.reset();++g->keyEpoch;}
    }
};
static std::atomic<std::shared_ptr<Session>> connection;
static std::atomic<bool> enabled{};
static bool active(){return enabled.load(std::memory_order_acquire);}
static bool allowed(){
    // g_pluginsRun is the release-published offline decision. guard.Allowed()
    // also reads script-thread-only arming data and must not run on workers.
    return g && g_pluginsRun.load(std::memory_order_acquire) && !g->guard.Latched();
}
static auto current(){
    auto p=connection.load(std::memory_order_acquire);
    if(p&&!allowed())p.reset();
    return p;
}
static bool view(){
    auto s=current();
    return s && s->api.gameInView();
}
static bool key(int vk){
    if(vk<=0 || vk>=255)return false;
    auto s=current();
    return s && s->api.keyIsDown(vk);
}
static int text(uint32_t vk,char* out,int cap){
    auto s=current();
    return s?s->api.keyToText(vk,out,cap):0;
}
static int pad(shvi_pad_v1* out){
    auto s=current();
    shvi_pad_v1 value{};
    if(!s || !s->api.gameInView() || !s->api.getPadState(&value))return 0;
    *out=value;
    return 1;
}
static int kind(){
    auto s=current();
    return s?s->api.getPadKind():0;
}
static bool readMouse(const Session& s,shvi_mouse_v1& sample){
    sample={};sample.size=sizeof(sample);
    return s.api.gameInView() && s.api.getMouseState(&sample) &&
        std::isfinite(sample.x) && std::isfinite(sample.y);
}
static int mouse(shvi_mouse_v1* out){
    auto s=current();
    shvi_mouse_v1 value{};
    if(!s || !readMouse(*s,value))return 0;
    *out=value;
    return 1;
}

// gameInView includes controllers on an unobscured second monitor. Keyboard
// focus is stricter. Verify the host mouse window before and after sampling.
// Position deltas are client pixels only. Never manufacture raw device counts.
static uint32_t focus(){
    auto s=current();
    if(!s)return 0;
    std::lock_guard lock(s->mouse);
    const HWND win=GetForegroundWindow();
    DWORD pid{};
    const auto tid=win?GetWindowThreadProcessId(win,&pid):0;
    GUITHREADINFO info{};info.cbSize=sizeof(info);
    RECT client{};
    shvi_mouse_v1 point{};
    if(!tid || pid!=GetCurrentProcessId() || !readMouse(*s,point) ||
       !GetClientRect(win,&client) || client.right<=0 || client.bottom<=0 ||
       !GetGUIThreadInfo(tid,&info) || !MouseHistory::focused(win,GetForegroundWindow(),info.hwndFocus)){
        s->loseFocus();
        return 0;
    }
    if(s->window!=win || s->width!=client.right || s->height!=client.bottom){
        s->loseFocus();
        s->window=win;s->width=client.right;s->height=client.bottom;
    }
    const int x=point.inside && point.x>=0 && point.x<1?int(double(point.x)*s->width):-1;
    const int y=point.inside && point.y>=0 && point.y<1?int(double(point.y)*s->height):-1;
    if(s->x!=x || s->y!=y){
        s->x=x;s->y=y;
        g->mouseHistory.position(x,y,s->width,s->height,GetTickCount64());
    }
    return g->mouseHistory.focusEpoch();
}
static void track(void* child){
    if(auto s=connection.load())s->tracker.store(child);
}
static bool muted(void* child){
    auto s=current();
    if(!s)return true;
    std::lock_guard lock(s->registry);
    // The host filters keyboard callbacks by relay module (the ASI), but
    // polls by caller module (the service DLL). If the ASI itself is below
    // another module, no child gets presses. With a local owner on top,
    // only sibling owners below it are muted. Unowned hotkeys stay live.
    bool childStacked=false;
    int topId{};
    for(const auto& r:s->owners)if(r.id){
        if(!topId){
            char ignored[1]{};
            topId=s->api.inputOwnerTop(ignored,1);
            if(topId<=0)return false;
        }
        if(r.child==child)childStacked=true;
    }
    if(!topId)return false;
    for(const auto& r:s->owners)if(r.id==topId)return childStacked && r.child!=child;
    return true;
}
static bool allowDown(void* child){return !muted(child);}
static void onKey(DWORD vk,WORD count,BYTE scan,BOOL extended,BOOL alt,BOOL before,BOOL up){
    auto s=current();
    if(!s || !vk || vk>=255)return;
    const bool button=vk>=0xc3 && vk<=0xda;
    const auto epoch=button?0u:focus();
    if(!up && !(button?view():epoch!=0))return;
    if(epoch && (!before||up) && (up||!muted(s->tracker.load())))
        g->mouseHistory.onEdge(vk,!up,GetTickCount64());
    const ViceKeyEvent ev{vk,count,scan,extended,alt,before,up};
    struct Scope {
        const ViceKeyEvent* prior=viceKeyEvent;
        ~Scope(){viceKeyEvent=prior;}
    } scope;
    viceKeyEvent=&ev;
    // A menu on top suppresses presses, not releases of already-held keys.
    g->keys.RunFiltered(up?nullptr:allowDown,vk,up?0:1);
}
static bool attach(HMODULE host,HMODULE self,KeyboardHandler relay) try {
    if(!host || !self || host==self || active() || input::Supported())return false;
    auto s=std::make_shared<Session>();
    if(!s->api.resolve(host))return false;
    s->self=self;
    s->relay=relay?relay:onKey;
    std::shared_ptr<Session> empty;
    if(!connection.compare_exchange_strong(empty,s))return false;
    input::ExternalReader(key);
    try{
        s->api.keyboardHandlerRegister(s->relay);
    }catch(...){
        connection.store({});
        input::ExternalReader(nullptr);
        try{s->api.keyboardHandlerUnregister(s->relay);}catch(...){}
        return false;
    }
    enabled.store(true,std::memory_order_release);
    return true;
}catch(...){return false;}
static void tick(){
    if(active())focus();
}
static int submit(uint32_t flags,int vk){
    auto s=connection.load();
    if(!s)return SHVI_E_UNSUPPORTED;
    if(g && g->guard.Latched())return SHVI_E_BLOCKED;
    if(!allowed())return SHVI_E_NOT_READY;
    if(flags)s->api.blockGameInput(flags);
    if(vk)s->api.blockGameKey(vk);
    return SHVI_OK; // void export: accepted for this frame, not a device receipt
}
static int block(uint32_t flags){return (flags&~15u)?SHVI_E_INVALID_ARG:submit(flags,0);}
static int blockKey(int vk){return vk<1||vk>254?SHVI_E_INVALID_ARG:submit(0,vk);}
static void publish(){
    if(!active())return;
    auto s=current();
    if(!s || !s->api.gameInView())return;
    const auto& state=input::State();
    if(const auto flags=state.Pending())s->api.blockGameInput(flags);
    state.ForEachPendingKey([&](int vk){if(vk<=254)s->api.blockGameKey(vk);});
}
static int hold(HMODULE child,const char* name,uint32_t mask){
    auto s=current();
    if(!s || !child || g->retiring.load()==child || !vice_input::cleanMask(mask))return 0;
    return s->api.holdGamePad(s->self,name,vice_input::cleanMask(mask))!=0;
}
static int push(HMODULE child,const char* name,uint32_t mask){
    auto s=current();
    if(!s || !child || !name || !*name || strnlen_s(name,101)>100 || mask&~15u)return 0;
    std::lock_guard lock(s->registry);
    if(s->closing || g->retiring.load()==child)return 0;
    for(auto& r:s->owners)if(!r.id){
        const int id=s->api.inputOwnerPush(s->self,name,mask);
        if(id<=0)return 0;
        r={child,id};
        return id;
    }
    return 0;
}
static bool pop(int id){
    auto s=connection.load();
    if(!s || id<=0)return false;
    std::lock_guard lock(s->registry);
    for(auto& r:s->owners)if(r.id==id){
        r={};
        return s->api.inputOwnerPop(id)!=0;
    }
    return false;
}
static int top(char* name,int cap){
    auto s=current();
    if(name&&cap>0)*name=0;
    return s?s->api.inputOwnerTop(name,cap):0;
}
static int isTop(int id){
    auto s=current();
    return s && id>0 && s->api.inputOwnerIsTop(id);
}
static int claim(HMODULE child,const char* owner,const int* keys,int count,const char* label){
    auto s=connection.load();
    if(!s || !g || g->guard.Latched() || !child || !keys || count<1 || count>3 || !label || !*label)return 0;
    for(int i=0;i<count;++i){
        if(keys[i]<1||keys[i]>254)return 0;
        for(int j=0;j<i;++j)if(keys[i]==keys[j])return 0;
    }
    std::lock_guard lock(s->registry);
    if(s->closing || g->retiring.load()==child)return 0;
    for(auto& r:s->claims)if(!r.id){
        const int id=s->api.inputClaim(s->self,owner,keys,count,label);
        if(id<=0)return 0;
        r={child,id};
        return id;
    }
    return 0;
}
static void release(int id){
    auto s=connection.load();
    if(!s || id<=0)return;
    std::lock_guard lock(s->registry);
    for(auto& r:s->claims)if(r.id==id){
        r={};
        s->api.inputRelease(id);
        return;
    }
}
static int conflicts(int id,char* out,int cap){
    auto s=current();
    return s?s->api.inputConflicts(id,out,cap):-1;
}
static int claims(char* out,int cap){
    auto s=current();
    return s?s->api.inputClaimsText(out,cap):0;
}
static void removeOwner(void* child){
    if(auto s=connection.load();s && child){
        s->release(child,true);
        auto prior=child;
        s->tracker.compare_exchange_strong(prior,nullptr);
    }
}
static void reset(){
    if(auto s=connection.load()){
        s->release(nullptr,false);
        std::lock_guard lock(s->mouse);
        s->loseFocus();
    }
}
static void detach(){
    auto s=connection.exchange({});
    if(!s)return;
    {std::lock_guard lock(s->registry);s->closing=true;}
    s->api.keyboardHandlerUnregister(s->relay);
    s->release(nullptr,true);
    {std::lock_guard lock(s->mouse);s->loseFocus();}
    input::ExternalReader(nullptr);
    enabled.store(false,std::memory_order_release);
}
} // namespace vice_backend_input
