// C ABI / direct-call bridge. Never let an unfinished call cross a yield.
struct Staging {
    uint64_t hash=0;
    uint64_t args[Invoker::kMaxArgs]{};
    alignas(16) uint64_t result[4]{};
    unsigned n=0;
    int error=SHVI_OK;
    bool pending=false;
    void* fiber=nullptr;
};
thread_local Staging staging;
thread_local int canvasDepth=0;
void closeClip(){
    draw::Item i;i.kind=draw::Item::Kind::ClipPop;
    draw::List().AddShape(std::move(i));--canvasDepth;
}
void ResetDispatch(){
    while(canvasDepth>0)closeClip();
    staging={};
    if(g && g->profile)g->profile->EndScriptContexts();
}
// The SDK permits native_exists on any thread. Publish a frozen set before
// starting any ASI rather than allowing concurrent access to the invoker cache.
static void ResolveCatalog(Core& c){
    c.bound.clear();
    auto add=[&](uint64_t key){
        if(c.denylist.Contains(key)||c.denylist.Contains(c.crossmap.Map(key)))return;
        if(c.invoker->HasMapped(key))c.bound.insert(key);
    };
    if(auto t=c.profile->LoadedNatives()){
        for(const auto& n:t->natives)if(!n.deny)add(EngineHash(n.name));
    }
    c.boundCount=static_cast<int>(c.bound.size());
    for (const auto& ext: optional::calls) add(ext.key);
    for(const char* n:{"UI_DRAW_RECT","UI_DRAW_TEXT","UI_DISABLE_MENU_CONTROLS","STRING_HASH",
        "PARAM_GET_FLOAT","PARAM_GET_INT","VI_GET_JASON_VEHICLE_SERVICE","VI_GET_JASON_VEHICLE_ITEM_SERIAL"})add(EngineHash(n));
}
static bool CanDispatch(){
    return g && !g->guard.Latched() && (FiberScheduler::InScript()||t_inTickCallback);
}
void ApiNativeInit(uint64_t hash) {
    auto& s=staging;
    s={};
    s.hash=hash;
    if(!CanDispatch()){s.error=SHVI_E_NOT_READY;return;}
    s.fiber=FiberScheduler::InScript()?GetCurrentFiber():nullptr;
    s.hash=db::Embedded().Normalize(hash);
    s.pending=true;
    if(g->portable) { s.error=SHVI_E_UNSUPPORTED; return; }
    if(!s.hash)s.error=SHVI_E_UNSUPPORTED;
}
void ApiNativePush64(uint64_t value) {
    auto& s=staging;
    if(!s.pending||s.n>=std::size(s.args)){s.error=SHVI_E_INVALID_ARG;return;}
    s.args[s.n++]=value;
}
uint64_t* ApiNativeCall() {
    auto& s=staging;
    std::memset(s.result,0,sizeof s.result);
    const auto* extension=optional::Lookup(s.hash);
    if(extension){
        s.result[0]=UINT64_MAX;
        if(s.n!=extension->arity && !s.error)s.error=SHVI_E_INVALID_ARG;
        if(!s.error && (!g || !g->bound.contains(s.hash)))s.error=SHVI_E_UNSUPPORTED;
    }
    if(!CanDispatch()){s.pending=false;s.error=SHVI_E_NOT_READY;return s.result;}
    if(!std::exchange(s.pending,false)||s.fiber!=(FiberScheduler::InScript()?GetCurrentFiber():nullptr)){
        s.error=SHVI_E_INVALID_ARG;return s.result;
    }
    if(s.error)return s.result;
    if(g->waitHash && s.hash==g->waitHash){
        if (!WaitInScript(s.n?static_cast<DWORD>(s.args[0]):0)) s.error=SHVI_E_NOT_READY;
        else s={};
        return s.result;
    }
    if(g->adapter){
        if(s.hash==EngineHash("UI_DRAW_RECT")&&s.n==5){
            draw::Rect(shvi_u2f(s.args[0]),shvi_u2f(s.args[1]),shvi_u2f(s.args[2]),shvi_u2f(s.args[3]),static_cast<uint32_t>(s.args[4]));
        }else if(s.hash==EngineHash("UI_DRAW_TEXT")&&s.n==7&&s.args[0]){
            draw::Text(reinterpret_cast<const char*>(s.args[0]),shvi_u2f(s.args[1]),shvi_u2f(s.args[2]),shvi_u2f(s.args[3]),
                static_cast<int>(s.args[4]),static_cast<uint32_t>(s.args[5]),static_cast<int>(s.args[6]));
        }else if(s.hash==EngineHash("STRING_HASH")&&s.n>0&&s.n<=2&&s.args[0]&&(!s.args[1])){
            s.result[0]=Joaat(reinterpret_cast<const char*>(s.args[0]));
        }else{
            auto id=db::Embedded().Id(s.hash);
            if(!id||!g->adapterNatives){s.error=SHVI_E_UNSUPPORTED;return s.result;}
            vise_native_ctx_v1 packet{};packet.size=sizeof packet;packet.arg_count=s.n;
            std::memcpy(packet.args,s.args,s.n*sizeof(uint64_t));
            auto rc=g->adapter->invoke_native(g->adapter->ctx,id,&packet);
            if(rc!=VISE_OK||packet.return_count>VISE_NATIVE_MAX_RETURNS)s.error=SHVI_E_FAILED;
            else std::memcpy(s.result,packet.returns,packet.return_count*sizeof(uint64_t));
        }
        return s.result;
    }
    if(!g->invoker||!g->guard.Allowed()){s.error=SHVI_E_BLOCKED;return s.result;}
    if(!g->invoker->HasMapped(s.hash)){s.error=SHVI_E_UNSUPPORTED;return s.result;}
    g->invoker->Begin(s.hash);
    for(size_t i=0;i<s.n;++i)g->invoker->Push64(s.args[i]);
    const auto* ret=g->invoker->Call();
    if(!ret||g->invoker->LastCallFailed())s.error=SHVI_E_FAILED;
    else std::memcpy(s.result,ret,sizeof s.result);
    return s.result;
}
int ApiNativeExists(uint64_t key) {
    if(!g||g->portable||g->guard.Latched()||!key)return 0;
    const auto h=db::Embedded().Normalize(key);
    if(g->adapter){
        if(h==EngineHash("UI_DRAW_RECT")||h==EngineHash("UI_DRAW_TEXT")||h==EngineHash("STRING_HASH"))return 1;
        return g->adapterNatives && db::Embedded().Id(h) && !Conflict(h);
    }
    return g->bound.contains(h);
}
void ApiScriptWait(uint32_t ms){
    staging={};
    if(!WaitInScript(ms)){staging.error=SHVI_E_NOT_READY;return;}
    staging={};
}
// No global array exists on VI. A mod can explicitly create a local token for an aligned,
// named 64-bit script field and resolve that token again after a mission or world change.
struct Field {uint32_t program,module,offset;bool operator==(const Field&)const=default;};
constexpr int kFieldBase=0x61000000;
static std::mutex fieldsMu;
static std::vector<Field> fields;
void* ApiStaticPtr(uint32_t,uint32_t,uint32_t);
int FieldToken(uint32_t program,uint32_t module,uint32_t offset) {
    if(!program || (offset&7) || offset>UINT32_MAX-7)return -1;
    std::lock_guard lock(fieldsMu);
    Field key{program,module,offset};
    auto it=std::find(fields.begin(),fields.end(),key);
    if(it!=fields.end())return kFieldBase+static_cast<int>(it-fields.begin());
    if(fields.size()>=8192)return -1;
    fields.push_back(key);return kFieldBase+static_cast<int>(fields.size()-1);
}
uint64_t* ApiGlobalPtr(int32_t index) {
    if(!CanDispatch()||!g->profile)return nullptr;
    if(index<kFieldBase)return g->profile->GlobalPtr(index);
    Field f;
    {std::lock_guard lock(fieldsMu);
        auto i=static_cast<size_t>(index-kFieldBase);
        if(i>=fields.size())return nullptr;
        f=fields[i];}
    auto* base=static_cast<unsigned char*>(ApiStaticPtr(f.program,f.module,f.offset));
    if(!base || (reinterpret_cast<uintptr_t>(base)&7u))return nullptr;
    if(ApiStaticPtr(f.program,f.module,f.offset+7)!=base+7)return nullptr;
    return reinterpret_cast<uint64_t*>(base);
}
