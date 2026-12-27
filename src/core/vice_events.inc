// SPDX-License-Identifier: GPL-3.0-or-later
// A separate direct-import bus. PluginMessages and the SHVI toolkit ABI keep
// their original queue lengths, accepted payloads and dispatch budget.
namespace vice_events {
using Handler=void(*)(const char*,const char*,void*);
using U=std::uint64_t;
constexpr unsigned life=1,vehicle=2,wanted=4;
struct Slot {
    int id{};
    HMODULE owner{};
    Handler fn{};
    void* ctx{};
    std::string topic;
    unsigned interest{};
    cost::Ticket meter;
    DWORD loader{};
    std::atomic<bool> live{};
};
struct Event {std::string name,json;};
using Queue=std::vector<Event>;
static std::mutex mu;
static std::map<int,std::shared_ptr<Slot>> slots;
static int serial{};
static Queue queue;
static U revision{},lastEpoch{};
static bool paused{},observedWorld{};

static bool available(){
    return g&&!g->viceHost&&!g->portable&&!g->adapter&&g->guard.Allowed();
}
static bool valid(const char* name,bool subscription){
    if(!name||!*name)return false;
    if(subscription&&*name=='*')return name[1]==0;
    for(size_t i=0;name[i];++i){
        const char c=name[i];
        if(i>=128||!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
           c=='.'||c=='_'||c==':'||c=='-'))return false;
    }
    return true;
}
static unsigned watch(std::string_view key){
    if(key=="*")return life|vehicle|wanted;
    if(key=="player_spawned"||key=="player_died")return life;
    if(key=="entered_vehicle"||key=="left_vehicle")return vehicle;
    return key=="wanted_changed"?wanted:0u;
}
static int subscribe(HMODULE supplied,const char* name,Handler fn,void* ctx){
    if(releasing||!fn||!valid(name,true))return 0;
    // Resolve module membership before taking any lock also used from DllMain.
    auto owner=ModuleOf(reinterpret_cast<const void*>(fn));
    if(!owner||(supplied&&supplied!=owner))return 0;
    std::unique_lock service(serviceMutex,std::defer_lock);
    if(!loadingBatch)service.lock();
    if(!available()||(!loadingBatch&&(!servicesVisible||!KnownPlugin(owner))))return 0;
    auto s=std::make_shared<Slot>();
    s->owner=owner;s->fn=fn;s->ctx=ctx;s->topic=name;s->interest=watch(name);
    if(loadingBatch)s->loader=GetCurrentThreadId();
    else{s->meter=cost::bind(owner);s->live=true;}
    std::lock_guard lock(mu);
    if(!available()||g->retiring.load()==owner||slots.size()>=4096||serial==INT_MAX)return 0;
    s->id=++serial;
    slots.emplace(s->id,s);
    return s->id;
}
static void emptyCheck(){
    if(slots.empty()){++revision;queue.clear();}
}
// Resolve every registration staged on this loader turn, including failed attaches.
// The loader calls this outside DllMain, before making a plugin runnable.
static bool finishAttach(HMODULE accepted) noexcept {
    const auto saved=GetLastError();
    const auto loader=GetCurrentThreadId();
    bool any=false;
    {
        std::lock_guard lock(mu);
        for(auto i=slots.begin();i!=slots.end();){
            auto& s=*i->second;
            if(s.loader!=loader){++i;continue;}
            if(accepted==s.owner&&available()&&g->retiring.load()!=accepted){
                try{s.meter=cost::bind(accepted);s.loader=0;s.live=true;any=true;++i;continue;}
                catch(...){}
            }
            i=slots.erase(i);
        }
        emptyCheck();
    }
    SetLastError(saved);
    return any;
}
static bool unsubscribe(int id){
    std::lock_guard lock(mu);
    auto i=slots.find(id);
    if(i==slots.end())return false;
    i->second->live=false;
    slots.erase(i);emptyCheck();
    return true;
}
static void removeOwner(void* owner){
    std::lock_guard lock(mu);
    std::erase_if(slots,[=](const auto& e){
        if(e.second->owner!=owner)return false;
        e.second->live=false;
        return true;
    });
    emptyCheck();
}
static void reset(bool latch){
    std::lock_guard lock(mu);
    if(!paused){++revision;queue.clear();observedWorld=false;paused=true;}
    if(latch){
        for(auto& pair:slots)pair.second->live=false;
        slots.clear();
    }
}
static bool emit(const char* name,const char* json){
    if(releasing||!valid(name,false))return false;
    if(!json)json="null";
    const size_t n=strnlen_s(json,32769);
    if(n>32768||(n&&!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,json,int(n),nullptr,0)))return false;
    std::unique_lock service(serviceMutex,std::defer_lock);
    if(!loadingBatch)service.lock();
    if(!available()||(!loadingBatch&&!servicesVisible))return false;
    std::lock_guard lock(mu);
    if(slots.empty())return true;
    if(paused||queue.size()>=1024)return false;
    queue.push_back({name,std::string(json,n)});
    return true;
}

struct Seen {
    U epoch{},version{};
    shvi_entity_ref ped{};
    uint32_t frame{};
    unsigned watched{};
    int dead=-1,inVehicle=-1,level=-1;
};
// Script-turn state only. No native invocation under the bus lock. All
// comparisons use two validated observations of the same field and session.
static Seen prior;
static void poll(Queue& events,unsigned bits,U version){
    if(!bits||!vice_world::ready()){prior={};return;}
    vice_state::Sample sample;
    Seen now;
    now.epoch=sample.turn.epoch;now.version=version;now.watched=bits;
    U raw{};
    if(motion_sample::clockRead&&motion_sample::entering.epoch==now.epoch)
        now.frame=motion_sample::entering.frame;
    else if(sample.read("GET_FRAME_COUNT",{},raw))now.frame=uint32_t(raw);
    else{prior={};return;}
    const bool continuous=prior.epoch==now.epoch&&prior.version==version;
    if(continuous&&now.frame==prior.frame)return;
    const Seen old=std::exchange(prior,Seen{});
    if(!sample.player(now.ped))return;
    const auto ped=now.ped;
    auto* identity=motion_sample::identityOf(ped);
    if(!identity||sample.flag("DOES_ENTITY_EXIST",{ped.lo,ped.hi})!=1)return;
    if(bits&life)now.dead=sample.flag("IS_PED_DEAD_OR_DYING",{ped.lo,ped.hi,1});
    if((bits&vehicle)&&sample.read("GET_VEHICLE_PED_IS_USING",{ped.lo,ped.hi,0},raw)){
        const shvi_entity_ref car{raw,staging.result[1]};
        if(vice_world::empty(car))now.inVehicle=0;
        else if(motion_sample::identityOf(car)&&sample.flag("IS_ENTITY_A_VEHICLE",{car.lo,car.hi})==1)
            now.inVehicle=1;
    }
    if((bits&wanted)&&sample.read("GET_PLAYER_WANTED_LEVEL",{ped.lo,ped.hi},raw)&&uint32_t(raw)<=INT_MAX)
        now.level=int(uint32_t(raw));
    shvi_entity_ref again{};
    if(!sample.player(again)||!vice_world::same(ped,again)||motion_sample::identityOf(again)!=identity||
       !sample.read("GET_FRAME_COUNT",{},raw)||uint32_t(raw)!=now.frame||!sample.live())return;
    prior=now;
    if(!continuous||uint32_t(now.frame-old.frame)>=0x80000000u)return;
    auto post=[&](const char* topic,std::string text="{}"){
        if(events.size()<1024)events.push_back({topic,std::move(text)});
    };
    if((bits&old.watched&life)&&(!vice_world::same(old.ped,ped)||(old.dead==1&&now.dead==0)))post("player_spawned");
    if(old.dead==0&&now.dead==1)post("player_died");
    if(old.inVehicle>=0&&now.inVehicle>=0&&old.inVehicle!=now.inVehicle)
        post(now.inVehicle?"entered_vehicle":"left_vehicle");
    if(old.level>=0&&now.level>=0&&old.level!=now.level)
        post("wanted_changed","{\"level\":"+std::to_string(now.level)+",\"was\":"+std::to_string(old.level)+"}");
}
static bool invokeCpp(const Slot& s,const Event& e){
    try{s.fn(e.name.c_str(),e.json.c_str(),s.ctx);return true;}
    catch(...){return false;}
}
static bool invoke(const Slot& s,const Event& e){
    __try{return invokeCpp(s,e);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// PluginCodeTurn serializes this routine with module unload. t_inTickCallback
// permits native calls, without entering a waitable script fiber.
static void tick() noexcept try {
    if(!available()||!g_pluginsRun.load()||!t_inTickCallback)return;
    std::vector<std::shared_ptr<Slot>> listeners;
    Queue events;
    unsigned bits=0;
    U version{};
    {
        std::lock_guard lock(mu);
        paused=false;
        const U epoch=motion_fx::worldReady?motion_sample::clockState.epoch:0;
        if(observedWorld&&lastEpoch!=epoch){queue.clear();++revision;}
        lastEpoch=epoch;observedWorld=true;
        if(slots.empty()){prior={};return;}
        for(const auto& entry:slots)if(entry.second->live){
            listeners.push_back(entry.second);
            bits|=entry.second->interest;
        }
        if(listeners.empty()){prior={};return;}
        queue.swap(events);version=revision;
    }
    poll(events,bits,version);
    for(const auto& e:events)for(const auto& s:listeners){
        if((s->topic!="*"&&s->topic!=e.name)||!s->live.load())continue;
        if(!available()||!g_pluginsRun.load())return;
        if(g->retiring.load()==s->owner)continue;
        cost::Slice visit(s->meter);
        const bool ok=invoke(*s,e);
        visit.finish();
        ResetDispatch();
        if(!ok){
            unsubscribe(s->id);
            SHVI_LOG("vice: event handler %d module=%p topic=%s faulted, removed",s->id,
                     static_cast<void*>(s->owner),e.name.c_str());
        }
    }
}catch(...){prior={};SHVI_LOG("vice: event delivery aborted");}
}
SHVIX int shviViceEventSubscribe(HMODULE m,const char* name,vice_events::Handler fn,void* ctx) try {
    return vice_events::subscribe(m,name,fn,ctx);
}catch(...){return 0;}
SHVIX BOOL shviViceEventUnsubscribe(int id) try{return vice_events::unsubscribe(id);}catch(...){return FALSE;}
SHVIX BOOL shviViceEventEmit(const char* name,const char* json) try{return vice_events::emit(name,json);}catch(...){return FALSE;}
