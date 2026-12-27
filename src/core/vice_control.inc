// SPDX-License-Identifier: GPL-3.0-or-later
// These are advisory input claims and a separate foreground menu stack.
// No callback, filesystem call or key poll occurs with registry.guard held.
namespace vice_control {
static std::mutex guard;
static vice_input::Registry registry;
static std::atomic<unsigned> stacked{};
static std::atomic<std::uint64_t> lastTurn{};
static std::atomic<std::uint32_t> queuedBlock{};
static void reset(){
    std::lock_guard lock(guard);
    registry.owners.clear();
    registry.pads.clear();
    stacked.store(0,std::memory_order_release);
    lastTurn.store(0,std::memory_order_release);
    queuedBlock.store(0,std::memory_order_release);
}
static void removeOwner(void* mod){
    std::lock_guard lock(guard);
    registry.remove(mod);
    stacked.store(static_cast<unsigned>(registry.owners.size()),std::memory_order_release);
}
static bool muted(void* mod){
    if(vice_backend_input::active())return vice_backend_input::muted(mod);
    if(!stacked.load(std::memory_order_acquire))return false;
    std::lock_guard lock(guard);
    return registry.muted(mod);
}
static bool obscured(void* pc){
    if(!vice_backend_input::active()&&!stacked.load(std::memory_order_acquire))return false;
    auto* mod=FiberScheduler::InScript()?FiberScheduler::Owner():ModuleOf(pc);
    return muted(mod);
}
static void publish(){
    if(vice_backend_input::active()){
        char scratch[1]{};
        stacked.store(vice_backend_input::top(scratch,1)>0?1u:0u,std::memory_order_release);
        lastTurn.store(GetTickCount64(),std::memory_order_release);
        return;
    }
    std::uint32_t flags=queuedBlock.exchange(0,std::memory_order_acq_rel),pad=0;
    {
        std::lock_guard lock(guard);
        if(!registry.owners.empty()) flags|=registry.owners.back().block;
        pad=registry.consume();
    }
    if((flags||pad) && gameInView()){
        input::State().Request(flags&input::kBlockAll);
        input::State().RequestPad(pad);
    }
    lastTurn.store(GetTickCount64(),std::memory_order_release);
}
static bool live(HMODULE mod){
    return g && !g->guard.Latched() && mod && KnownPlugin(mod);
}
static std::string label(HMODULE mod,const char* tag){
    if(tag && *tag)return strnlen_s(tag,129)<=128?std::string(tag):std::string();
    wchar_t path[1024]{};
    DWORD n=GetModuleFileNameW(mod,path,1024);
    if(!n||n>=1024)return {};
    auto* p=wcsrchr(path,L'\\');
    return Narrow(p?p+1:path);
}
}
SHVIX int keyIsDown(int vk){
    if(vice_backend_input::active())
        return !vice_control::obscured(_ReturnAddress())&&vice_backend_input::key(vk);
    const auto stamp=vice_control::lastTurn.load(std::memory_order_acquire);
    if(!stamp||GetTickCount64()-stamp>=500||vk<=0||vk>=255||
       !gameInView()||vice_control::obscured(_ReturnAddress()))return 0;
    if(vk>=0xc3&&vk<=0xda){
        shvi_pad_v1 p{};
        if(!getPadState(&p))return 0;
        // Windows VK_GAMEPAD_* order. Sticks are directional, never synthesized as keys.
        static constexpr uint16_t bits[]={0x1000,0x2000,0x4000,0x8000,0x0200,0x0100,0,0,
            1,2,4,8,0x10,0x20,0x40,0x80};
        const auto index=vk-0xc3;
        if(index==6)return p.rt>XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
        if(index==7)return p.lt>XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
        if(index<16)return (p.buttons&bits[index])!=0;
        int axis[]{int(p.ly),-int(p.ly),int(p.lx),-int(p.lx),int(p.ry),-int(p.ry),int(p.rx),-int(p.rx)};
        return index<=23 && axis[index-16]>16384;
    }
    return input::PhysicalKeyDown(vk);
}
SHVIX void shviViceBlockInput(uint32_t flags){
    if(vice_backend_input::active()){vice_backend_input::block(flags);return;}
    if(g&&!g->guard.Latched()&&g_pluginsRun.load())
        vice_control::queuedBlock.fetch_or(flags&input::kBlockAll,std::memory_order_release);
}
SHVIX int holdGamePad(HMODULE module,const char* owner,uint32_t mask){
    if(!vice_control::live(module)||!(input::Supported()&input::kBlockPadNav)||!g_pluginsRun.load())return 0;
    try {
        if(vice_backend_input::active()){
            auto who=vice_control::label(module,owner);
            return !who.empty()&&vice_backend_input::hold(module,who.c_str(),mask);
        }
        std::lock_guard lock(vice_control::guard);
        return g->retiring.load()!=module&&vice_control::registry.hold(module,mask);
    }catch(...){return 0;}
}
SHVIX int inputOwnerPush(HMODULE mod,const char* name,uint32_t block){
    if(!vice_control::live(mod)||!name||strnlen_s(name,129)>128||block&~15u)return 0;
    try{
        if(vice_backend_input::active()){
            const int id=vice_backend_input::push(mod,name,block);
            if(id)vice_control::stacked.store(1,std::memory_order_release);
            return id;
        }
        std::lock_guard lock(vice_control::guard);
        if(g->retiring.load()==mod)return 0;
        const int id=vice_control::registry.push(mod,name,block);
        vice_control::stacked.store(static_cast<unsigned>(vice_control::registry.owners.size()),std::memory_order_release);
        return id;
    }catch(...){return 0;}
}
SHVIX int inputOwnerPop(int id){
    if(vice_backend_input::active()){
        const bool ok=vice_backend_input::pop(id);
        if(ok)vice_control::publish();
        return ok;
    }
    std::lock_guard lock(vice_control::guard);
    bool changed=vice_control::registry.pop(id);
    vice_control::stacked.store(static_cast<unsigned>(vice_control::registry.owners.size()),std::memory_order_release);
    return changed;
}
SHVIX int inputOwnerIsTop(int id){
    if(vice_backend_input::active())return vice_backend_input::isTop(id);
    std::lock_guard lock(vice_control::guard);
    const auto& list=vice_control::registry.owners;
    return !list.empty()&&list.back().id==id;
}
SHVIX int inputOwnerTop(char* name,int cap){
    if(vice_backend_input::active())return vice_backend_input::top(name,cap);
    std::lock_guard lock(vice_control::guard);
    const auto& list=vice_control::registry.owners;
    vice::text(list.empty()?std::string_view{}:std::string_view(list.back().name),name,cap);
    return list.empty()?0:list.back().id;
}
SHVIX int inputClaim(HMODULE mod,const char* owner,const int* keys,int count,const char* label){
    if(!vice_control::live(mod)||!label||strnlen_s(label,257)>256)return 0;
    try {
        auto who=vice_control::label(mod,owner);
        if(vice_backend_input::active())
            return who.empty()?0:vice_backend_input::claim(mod,who.c_str(),keys,count,label);
        std::lock_guard lock(vice_control::guard);
        if(g->retiring.load()==mod)return 0;
        return vice_control::registry.claim(mod,std::move(who),label,keys,count);
    } catch(...) {return 0;}
}
SHVIX void inputRelease(int id){
    if(vice_backend_input::active()){vice_backend_input::release(id);return;}
    std::lock_guard lock(vice_control::guard);
    std::erase_if(vice_control::registry.claims,[id](auto& c){return c.id==id;});
}
SHVIX int inputConflicts(int id,char* out,int cap){
    if(out&&cap>0)*out=0;
    if(vice_backend_input::active())return vice_backend_input::conflicts(id,out,cap);
    try {
        std::string s;int n;
        {std::lock_guard lock(vice_control::guard);n=vice_control::registry.conflicts(id,s);}
        vice::text(s,out,cap);return n;
    }catch(...){return -1;}
}
SHVIX int inputClaimsText(char* out,int cap){
    if(out&&cap>0)*out=0;
    if(vice_backend_input::active())return vice_backend_input::claims(out,cap);
    try {
        std::string s;
        {
            std::lock_guard lock(vice_control::guard);
            for(auto& c:vice_control::registry.claims){
                if(!s.empty())s+='\n';
                s+=c.name+" | "+c.label+" |";
                for(auto k:c.keys)if(k)s+=" "+std::to_string(k);
            }
        }
        return vice::text(s,out,cap);
    }catch(...){return 0;}
}
