// Direct import ASIs call scriptRegister from DllMain. Stage those registrations
// until the loader has returned a valid module. Failed attaches never publish them.
using KeyboardHandler=void(*)(DWORD,WORD,BYTE,BOOL,BOOL,BOOL,BOOL);
// Preserve metadata on the synchronous ViceHook keyboard dispatch. Ordinary
// SHVI window messages keep the existing two-field callback contract.
struct ViceKeyEvent {
    DWORD key;
    WORD repeats;
    BYTE scan;
    BOOL extended,alt,previous,up;
};
static thread_local const ViceKeyEvent* viceKeyEvent{};
using Entry=void(*)();
struct Registration {
    HMODULE owner;
    Entry script;
    KeyboardHandler key;
    Entry onUnload{};
};
struct AttachBatch {
    std::vector<Registration> pending;
    void erase(HMODULE m){
        std::erase_if(pending,[&](auto& p){return p.owner==m;});
    }
};
static thread_local AttachBatch* loadingBatch=nullptr;
static thread_local HMODULE releasing=nullptr;
static thread_local HMODULE initializingModule=nullptr;
struct Retire{
    HMODULE old;
    explicit Retire(HMODULE m):old(g->retiring.exchange(m)){}
    ~Retire(){g->retiring.store(old);}
};
static void DirectThunk(void* p){reinterpret_cast<Entry>(p)();}
static void KeyThunk(uint32_t vk,int down,void* data) {
    if (down && vice_control::muted(ModuleOf(data)))return;
    auto fn=reinterpret_cast<KeyboardHandler>(data);
    if(const auto* e=viceKeyEvent;e && e->key==vk && (e->up==FALSE)==(down!=0)){
        fn(vk,e->repeats,e->scan,e->extended,e->alt,e->previous,e->up);
        return;
    }
    DWORD code=MapVirtualKeyW(vk,MAPVK_VK_TO_VSC_EX);
    bool alt=(GetKeyState(VK_MENU)&0x8000)!=0;
    fn(vk,1,static_cast<BYTE>(code),code>255,alt,!down,!down);
}
static bool PublishRegistration(Registration e) {
    if(!g||!e.owner||g->guard.Latched()||e.owner==g->retiring.load())return false;
    if(e.onUnload){
        if(ModuleOf(reinterpret_cast<const void*>(e.onUnload))!=e.owner)return false;
        return g->unloadHandlers.add(e.owner,e.onUnload,[&]{
            return g && !g->guard.Latched() && g->retiring.load()!=e.owner;
        });
    }
    if(e.script){
        if(ModuleOf(reinterpret_cast<void*>(e.script))!=e.owner)return false;
        return g->scheduler.Add(e.owner,DirectThunk,reinterpret_cast<void*>(e.script))>0;
    }
    if(!e.key||ModuleOf(reinterpret_cast<void*>(e.key))!=e.owner)return false;
    return g->keys.Add(e.owner,KeyThunk,reinterpret_cast<void*>(e.key));
}
static bool ValidDir(const std::wstring& dir) {
    const DWORD a=GetFileAttributesW(dir.c_str());
    return a!=INVALID_FILE_ATTRIBUTES && (a&FILE_ATTRIBUTE_DIRECTORY) && !(a&FILE_ATTRIBUTE_REPARSE_POINT);
}
static bool KnownPlugin(HMODULE h) {
    if(!g||!h||g->retiring.load()==h)return false;
    if(h==initializingModule)return true;
    std::lock_guard lock(g->publicationMu);
    return std::any_of(g->published.begin(),g->published.end(),[=](auto& p){return p.module==h&&p.rc==SHVI_OK;});
}
static void BeginDirect(Registration r){
    if(!g||!r.owner||releasing||(!r.script&&!r.key&&!r.onUnload))return;
    if(loadingBatch){
        if(loadingBatch->pending.size()<512)loadingBatch->pending.push_back(r);
    }else if(KnownPlugin(r.owner))PublishRegistration(r);
}
static void ReleaseMod(HMODULE mod){
    if(g)(void)g->unloadHandlers.take(mod);
    auto old=std::exchange(releasing,mod);
    cost::forget(mod);
    FreeLibrary(mod);
    releasing=old;
}
void RecordCount(){
    if(!g)return;
    std::lock_guard lock(g->publicationMu);
    for(auto& p:g->plugins)
        if(p.module && p.rc==SHVI_OK && !p.costTicket)p.costTicket=cost::bind(p.module);
    g->published=g->plugins;
    int accepted=0;
    for(auto& p:g->plugins)if(p.module && p.rc==SHVI_OK)++accepted;
    g->accepted=accepted;
    g->rejected=static_cast<unsigned>(g->plugins.size())-static_cast<unsigned>(accepted);
}


